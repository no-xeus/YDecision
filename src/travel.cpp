#include "travel.h"
#include "rivers.h"
#include <algorithm>
#include <cstdio>
#include <fstream>
#include <sstream>

using glm::dvec3;

// The highest ground found within `spread` radians around a direction.
static dvec3 peak(const Body& b, const dvec3& around, double spread) {
    const dvec3 a = glm::normalize(glm::cross(around, dvec3(0.3, 1, 0.2))), c = glm::cross(around, a);
    dvec3 best = around;
    for (int i = 0; i < 4000; ++i) {   // a sunflower spiral
        const double r = spread * std::sqrt(i / 4000.0), t = i * 2.39996323;
        const dvec3 d = glm::normalize(around + (a * std::cos(t) + c * std::sin(t)) * r);
        if (b.height(d) > b.height(best)) best = d;
    }
    return best;
}
// The most level ground within `spread` metres, for standing and piling things up.
static dvec3 local_level(const Body& b, const dvec3& around, double spread) {
    const dvec3 a = glm::normalize(glm::cross(around, dvec3(0.3, 1, 0.2))), c = glm::cross(around, a);
    dvec3 best = around;
    double least = 1e30;
    for (int i = 0; i < 1500; ++i) {
        const double r = spread / b.radius * std::sqrt(i / 1500.0), t = i * 2.39996323;
        const dvec3 d = glm::normalize(around + (a * std::cos(t) + c * std::sin(t)) * r);
        double lo = 1e30, hi = -1e30;
        for (int k = 0; k < 9; ++k) {
            const double h = b.height(glm::normalize(d + (a * double(k % 3 - 1) + c * double(k / 3 - 1)) * (7 / b.radius)));
            lo = std::min(lo, h), hi = std::max(hi, h);
        }
        if (b.kind == Kind::Planet && lo <= b.sea) continue;
        if (hi - lo < least) least = hi - lo, best = d;
    }
    return best;
}
dvec3 level(const Body& b, const dvec3& around, double spread) {
    auto best = local_level(b, around, spread);
    if (!b.rivers || b.height(best) > b.sea) return best;
    // The entire search disc is underwater. Use the nearest drainage sample
    // with dry ground, checking the full-resolution height before accepting it.
    double closest = -2;
    for (size_t i = 0; i < b.rivers->ground.size(); ++i) {
        if (b.rivers->ground[i] <= b.sea) continue;
        const auto d = b.rivers->centre(int(i));
        const double alignment = glm::dot(d,around);
        if (alignment > closest && b.height(d) > b.sea) {
            closest = alignment;
            best = d;
        }
    }
    return local_level(b,best,spread);
}

// Looks at a peak from `away` metres off, where the sun is to one side and the ground lowest.
static Camera before(const Body& b, const dvec3& top, double away, double above, double down) {
    const dvec3 sun = glm::normalize(-b.pos), side = glm::normalize(glm::cross(top, sun)), front = glm::cross(side, top);
    dvec3 best = top;
    double lowest = 1e30;
    for (int i = -8; i <= 8; ++i) {
        const double t = (i < 0 ? -1 : 1) * (0.9 + std::abs(i) * 0.08);
        const dvec3 d = glm::normalize(top + (front * std::cos(t) + side * std::sin(t)) * (away / b.radius));
        if (b.height(d) < lowest) lowest = b.height(d), best = d;
    }
    if (above < 10) best = level(b, best, 2000);
    return camera_at(b, best, above, top - best, down);
}
std::vector<Place> places(const World& w) {
    const Body &p = w.bodies[0], &m = w.bodies[1];
    const dvec3 sun = glm::normalize(-p.pos), north(0, 1, 0), side = glm::normalize(glm::cross(sun, north));
    const dvec3 day = glm::normalize(sun + side * 0.9 + north * 0.35), late = glm::normalize(sun * 0.75 + side + north * 0.2);
    std::vector<Place> out;
    Camera c;
    c.pos = p.pos + glm::normalize(sun + side * 0.9 + north * 0.3) * (3.2 * p.radius);
    c.look_along(p.pos - c.pos, north);
    out.push_back({"planet from space", c, false});
    out.push_back({"planet, 40 km up", before(p, peak(p, day, 0.3), 150e3, 40e3, 0.30), false});
    const dvec3 top = peak(p, late, 0.25);
    out.push_back({"planet, 1500 m up", before(p, top, 30e3, 1500, 0.05), false});
    out.push_back({"planet, standing", before(p, top, 14e3, 1.7, -0.10), true});
    const dvec3 msun = glm::normalize(-m.pos), facing = glm::normalize(p.pos - m.pos);
    const dvec3 msite = glm::normalize(facing * 0.22 + glm::normalize(msun - facing * glm::dot(msun, facing)) * 0.5 + glm::cross(msun, facing) * 0.8);
    out.push_back({"moon from space", c, false});
    out.back().cam.pos = m.pos + glm::normalize(msun + glm::cross(msun, north) * 0.9) * 8.0e5;
    out.back().cam.look_along(m.pos - out.back().cam.pos, north);
    out.push_back({"moon, standing, planet in the sky", camera_at(m, level(m, msite, 2000), 1.7, facing, -0.12), true});
    // Separate level sites on the same planet, close enough to fly between.
    const dvec3 home = glm::normalize(out[3].cam.pos - p.pos);
    const dvec3 across = glm::normalize(glm::cross(out[3].cam.forward(), home));
    for (double distance : {-1800.0, 1800.0}) {
        const dvec3 dir = level(p, glm::normalize(home + across * (distance / p.radius)), 400);
        out.push_back({distance < 0 ? "rail settlement" : "transit district",
                       camera_at(p, dir, 1.7, out[3].cam.forward(), 0.13), true});
    }
    if (p.radius != PlanetProfile::legacy_radius) return out;
    // Fixed daylight samples on the legacy planet. Keep gameplay indices unchanged.
    auto review = [&](const char* name, dvec3 d) {
        out.push_back({name, camera_at(p, glm::normalize(d), 2.4, north, .17), false});
    };
    review("ecology forest edge", {-.32873920789164,-.751945,-.57140987930712});
    review("ecology plain", {-.36259411002895,-.711575,-.60181935059228});
    review("ecology dunes", {-.35748919464033,-.572845,-.73759750656466});
    review("ecology snowline", {-.33393516872549,-.588615,.73621986176908});
    review("ecology coast", {-.36024718262123,-.890205,-.27884946725512});
    review("ecology river", {-.43599946759965,.253485,-.86351017308879});
    return out;
}

Camera low_sun(const Body& b, double high, double above, double turn, double down) {
    const dvec3 sun = glm::normalize(-b.pos), side = glm::normalize(glm::cross(sun, dvec3(0.2, 1, 0)));
    dvec3 d = sun * std::sin(high) + side * std::cos(high);
    const dvec3 ahead = glm::normalize(sun - d * glm::dot(sun, d));
    if (above < 10) d = level(b, peak(b, d, 0.01), 3000);
    return camera_at(b, d, above, glm::angleAxis(turn, d) * ahead, above < 10 ? -0.06 : down);
}

// Something level to look along, also when asked to look straight up.
static dvec3 along_ground(const dvec3& v, const dvec3& up) {
    const dvec3 f = v - up * glm::dot(v, up);
    if (glm::length(f) > 1e-3 * glm::length(v) && glm::length(v) > 0) return glm::normalize(f);
    return glm::normalize(glm::cross(up, std::abs(up.y) < 0.9 ? dvec3(0, 1, 0) : dvec3(1, 0, 0)));
}

double orbit_height(const Body& b) { return b.air.density > 0 ? b.air.top + 50e3 : b.high + 70e3; }

Spot here(const World& w, const Sim& sim, const Camera& cam) {
    Spot s;
    dvec3 at = cam.pos, vel(0), facing = cam.forward();
    bool stands = false;
    double tall = 0;
    if (sim.present()) {
        const Person p = sim.person_now();
        at = p.feet, vel = p.vel, stands = p.on_ground;
        if (p.aboard) {
            const ShipState h = sim.ship_now();
            at = h.pos, vel = h.vel, facing = h.rot * dvec3(0, 0, -1), stands = h.legs >= 3;
            tall = h.pos == at ? h.height : 0;
        }
    }
    const Body& b = w.nearest(at);
    s.body = int(&b - w.bodies.data());
    s.dir = glm::normalize(at - b.pos);
    s.facing = along_ground(facing, s.dir);
    s.above = std::max(tall > 0 ? tall : b.altitude(at), 0.0);
    const double r = glm::length(at - b.pos), round = std::sqrt(b.pull) * b.radius / std::sqrt(r);
    const double side = glm::length(vel - s.dir * glm::dot(vel, s.dir));
    if (stands || (!sim.present() && s.above < 5)) s.at = Spot::Ground, s.above = 0;
    else if (w.air(at) == 0 && side > round * 0.9 && side < round * 1.1) s.at = Spot::Orbit, s.facing = along_ground(vel, s.dir);
    else s.at = Spot::Air;
    return s;
}

void call_ship(Sim& sim, const World& w, const Camera& c, double ahead) {
    const Body& b = w.nearest(c.pos);
    const dvec3 up = glm::normalize(c.pos - b.pos), front = along_ground(c.forward(), up);
    // A ship call must stay local, even when the map would snap to a distant coast.
    const dvec3 dir = local_level(b, glm::normalize(c.pos + front * ahead - b.pos), 7);
    const dvec3 at = b.pos + dir * (b.radius + b.height(dir)), away = along_ground(at - c.pos, dir);
    if (sim.has_ship()) sim.move_ship(at, away);
    else sim.put_ship(at, away);
}

bool right_ship(Sim& sim, const World& w) {
    if (!sim.has_ship()) return false;
    const ShipState h = sim.ship_now();
    const Body& b = w.nearest(h.pos);
    const dvec3 up = glm::normalize(h.pos - b.pos);
    if (glm::dot(h.rot * dvec3(0, 1, 0), up) > 0.7 || b.altitude(h.pos) > 12 || glm::length(h.vel) > 5) return false;
    sim.move_ship(h.pos, along_ground(h.rot * dvec3(0, 0, -1), up));
    return true;
}

void travel(Sim& sim, const World& w, Camera& cam, const Spot& to, Way way) {
    const Body& b = w.bodies[size_t(to.body)];
    const dvec3 up = glm::normalize(to.dir), front = along_ground(to.facing, up);
    const double above = to.at == Spot::Ground ? 0 : std::max(to.above, 5.0);
    const dvec3 ground = b.pos + up * (b.radius + b.height(up));
    dvec3 vel(0);
    if (to.at == Spot::Orbit) vel = front * (std::sqrt(b.pull / glm::length(ground + up * above - b.pos)) * b.radius);

    if (way == Way::Ship) {
        if (!sim.has_ship()) sim.put_ship(ground, front, above);
        const bool in = sim.present() && sim.person_now().aboard;
        if (!in) sim.leave();      // so that all goes to the ship, not to where one stood
        sim.move_ship(ground, front, above, vel);
        if (!in) sim.board();
        // Falling round the planet needs no thrust, and the computer would only brake it.
        sim.computer().assist = to.at != Spot::Orbit;
    } else {
        sim.leave();
        if (way == Way::Camera) {
            const double scale = cam.speed_scale;
            cam = camera_at(b, up, std::max(above, 1.7), front, to.at == Spot::Ground ? 0 : 0.2);
            cam.speed_scale = scale;
            return;
        }
        sim.enter(ground + up * (above + 0.02), front, vel);
        if (way == Way::FootAndShip) {
            if (to.at == Spot::Ground) {
                Camera eyes;
                eyes.pos = sim.person_now().eyes;
                eyes.rot = sim.person_now().rot;
                call_ship(sim, w, eyes, 20);
            } else {
                const dvec3 beside = ground + front * 18.0;
                if (!sim.has_ship()) sim.put_ship(beside, front, above);
                sim.move_ship(beside, front, above, vel);
            }
            sim.computer().assist = to.at != Spot::Orbit;
        }
    }
    const Person p = sim.person_now();
    cam.pos = p.eyes;
    cam.rot = p.rot;
    cam.vel = p.vel;
}

static const char* const AT[] = {"ground", "air", "orbit"};

std::vector<Spot> load_spots(const World& w, const std::string& path) {
    std::vector<Spot> out;
    std::ifstream f(path);
    for (std::string line; std::getline(f, line);) {
        std::istringstream in(line);
        std::string at, body;
        Spot s;
        if (!(in >> at >> body >> s.dir.x >> s.dir.y >> s.dir.z >> s.above >> s.facing.x >> s.facing.y >> s.facing.z)) continue;
        std::getline(in >> std::ws, s.name);
        int known = 0;
        for (int i = 0; i < 3; ++i)
            if (at == AT[i]) s.at = Spot::At(i), ++known;
        for (size_t i = 0; i < w.bodies.size(); ++i)
            if (body == w.bodies[i].name) s.body = int(i), ++known;
        const double d = glm::length(s.dir), a = glm::length(s.facing);
        if (known != 2 || !(d > 0.5 && d < 2 && a > 0.5 && a < 2 && s.above >= 0 && s.above < 1e9)) continue;
        out.push_back(s);
    }
    return out;
}

bool save_spots(const World& w, const std::string& path, const std::vector<Spot>& spots) {
    const std::string fresh = path + ".new";
    {
        std::ofstream f(fresh);
        f.precision(17);
        for (const Spot& s : spots) {
            f << AT[s.at] << ' ' << w.bodies[size_t(s.body)].name << ' ' << s.dir.x << ' ' << s.dir.y << ' ' << s.dir.z << ' ' << s.above << ' '
              << s.facing.x << ' ' << s.facing.y << ' ' << s.facing.z << ' ' << s.name << '\n';
        }
        if (!f.flush()) return false;
    }
    return std::rename(fresh.c_str(), path.c_str()) == 0;   // whole or not at all
}
