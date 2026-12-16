// Checks of asset collision (src/proxy.cpp) against what is drawn, and in the simulation, without a graphics card:
// sizes and mass, where rays meet the proxy and the render mesh, how assets come to rest, standing against a wall, and
// gaps between walls a person fits through or does not. Uses the benchmark assets if built (cmake --build build --target
// assets), else the test fixture.
#include "ecology.h"
#include "proxy.h"
#include "sim.h"
#include "yda.h"
#include "yda_stream.h"
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <memory>
#include <random>
#include <glm/gtc/quaternion.hpp>

using glm::dvec3;
static int failed = 0;
static void check(bool ok, const char* what, double value) {
    printf("%s  %s (%g)\n", ok ? "ok  " : "FAIL", what, value);
    failed += !ok;
}
static void run(Sim& s, double seconds) {
    for (int i = 0; i < int(seconds / Sim::STEP + 0.5); ++i) s.step();
}

struct Loaded {
    std::string name;
    std::vector<uint8_t> bytes;
    std::optional<yda::Asset> asset;
    std::shared_ptr<const Proxy> proxy;
    std::vector<glm::dvec3> P;   // LOD 0
    std::vector<uint32_t> I;
    double tol = 0, ignored = 0;
};

static std::unique_ptr<Loaded> load(const std::string& path) {
    auto l = std::make_unique<Loaded>();
    l->name = std::filesystem::path(path).stem().string();
    std::ifstream f(path, std::ios::binary);
    l->bytes.assign(std::istreambuf_iterator<char>(f), {});
    std::string err;
    l->asset = yda::Asset::open(l->bytes, &err);
    if (!l->asset || !l->asset->verify(&err)) {
        printf("FAIL  %s: %s\n", path.c_str(), err.c_str());
        ++failed;
        return nullptr;
    }
    const auto shapes = l->asset->shapes();
    l->proxy = shapes ? make_proxy(*shapes, &err) : nullptr;
    if (!l->proxy) {
        printf("FAIL  %s: no proxy: %s\n", path.c_str(), err.c_str());
        ++failed;
        return nullptr;
    }
    const auto m = l->asset->mesh(0);
    for (uint32_t i = 0; i < m->vertex_count; ++i) l->P.push_back(dvec3(m->vertices[i].position[0], m->vertices[i].position[1], m->vertices[i].position[2]));
    for (uint32_t i = 0; i < m->index_count; ++i) l->I.push_back(m->index(i));
    const yda::Header& h = l->asset->header();
    l->tol = std::max(0.01, 0.03 * h.radius);   // as yda/validate.py grades COLLISION_FIT
    l->ignored = yda::meta_number(l->asset->meta(), "collision", "ignored_area").value_or(0);
    return l;
}

// Nearest hit of the render mesh, metres along a unit direction; < 0 for none.
static double render_ray(const Loaded& l, const dvec3& o, const dvec3& d) {
    double best = -1;
    for (size_t t = 0; t + 2 < l.I.size(); t += 3) {
        const dvec3 a = l.P[l.I[t]], e1 = l.P[l.I[t + 1]] - a, e2 = l.P[l.I[t + 2]] - a;
        const dvec3 p = glm::cross(d, e2);
        const double det = glm::dot(e1, p);
        if (std::abs(det) < 1e-14) continue;
        const dvec3 s = o - a;
        const double u = glm::dot(s, p) / det;
        if (u < 0 || u > 1) continue;
        const dvec3 q = glm::cross(s, e1);
        const double v = glm::dot(d, q) / det;
        if (v < 0 || u + v > 1) continue;
        const double h = glm::dot(e2, q) / det;
        if (h > 0 && (best < 0 || h < best)) best = h;
    }
    return best;
}

// Distance from a point to the render mesh.
static double render_distance(const Loaded& l, const dvec3& x) {
    double best = 1e30;
    for (size_t t = 0; t + 2 < l.I.size(); t += 3) {
        const dvec3 a = l.P[l.I[t]], b = l.P[l.I[t + 1]], c = l.P[l.I[t + 2]];
        // Ericson, Real-Time Collision Detection 5.1.5
        const dvec3 ab = b - a, ac = c - a, ap = x - a;
        const double d1 = glm::dot(ab, ap), d2 = glm::dot(ac, ap);
        dvec3 q;
        if (d1 <= 0 && d2 <= 0) q = a;
        else {
            const dvec3 bp = x - b;
            const double d3 = glm::dot(ab, bp), d4 = glm::dot(ac, bp);
            const dvec3 cp = x - c;
            const double d5 = glm::dot(ab, cp), d6 = glm::dot(ac, cp);
            const double vc = d1 * d4 - d3 * d2, vb = d5 * d2 - d1 * d6, va = d3 * d6 - d5 * d4;
            if (d3 >= 0 && d4 <= d3) q = b;
            else if (d6 >= 0 && d5 <= d6) q = c;
            else if (vc <= 0 && d1 >= 0 && d3 <= 0) q = a + ab * (d1 / (d1 - d3));
            else if (vb <= 0 && d2 >= 0 && d6 <= 0) q = a + ac * (d2 / (d2 - d6));
            else if (va <= 0 && d4 - d3 >= 0 && d5 - d6 >= 0) q = b + (c - b) * ((d4 - d3) / ((d4 - d3) + (d5 - d6)));
            else {
                const double den = 1 / (va + vb + vc);
                q = a + ab * (vb * den) + ac * (vc * den);
            }
        }
        best = std::min(best, glm::length(x - q));
    }
    return best;
}

static void shape_checks(const Loaded& l) {
    printf("-- %s\n", l.name.c_str());
    const yda::Header& h = l.asset->header();
    const Proxy& p = *l.proxy;
    // Size: the proxy's bounds against the drawn bounds. The proxy is never larger than what is drawn. It may fall short
    // only where parts that do not collide stick out (a handle above a lid): ignored_area is their share of the drawn
    // surface, not a length, so what lies beyond the proxy's bounds is measured as a share of the drawn surface too.
    double over = 0, short_of = 0;
    for (int k = 0; k < 3; ++k) {
        over = std::max({over, double(h.bounds_min[k] - p.lo[k]), double(p.hi[k] - h.bounds_max[k])});
        short_of = std::max({short_of, double(p.lo[k] - h.bounds_min[k]), double(h.bounds_max[k] - p.hi[k])});
    }
    check(over <= 2 * l.tol, "proxy no larger than the drawn bounds, m beyond them", over);
    if (short_of <= 2 * l.tol || l.ignored == 0) check(short_of <= 2 * l.tol, "proxy bounds match the drawn bounds, largest shortfall m", short_of);
    else {
        // Drawn surface whose triangles lie beyond the proxy's bounds grown by 2 tol, as a share of the whole.
        double outside = 0, total = 0;
        for (size_t t = 0; t + 2 < l.I.size(); t += 3) {
            const dvec3 a = l.P[l.I[t]], b = l.P[l.I[t + 1]], c = l.P[l.I[t + 2]], m = (a + b + c) / 3.0;
            const double area = glm::length(glm::cross(b - a, c - a)) / 2;
            total += area;
            bool in = true;
            for (int k = 0; k < 3; ++k) in &= m[k] >= p.lo[k] - 2 * l.tol && m[k] <= p.hi[k] + 2 * l.tol;
            if (!in) outside += area;
        }
        const double share = outside / std::max(total, 1e-30);
        printf("      proxy %.1f mm short of the drawn bounds; %.2f%% of the drawn surface beyond it, %.2f%% does not collide\n", short_of * 1e3,
               share * 100, l.ignored * 100);
        check(share <= l.ignored + 0.005, "proxy short of the drawn bounds only by parts that do not collide, share of the drawn surface beyond", share);
    }
    check(std::abs(p.lo.y - h.bounds_min[1]) <= l.tol, "proxy bottom where the drawn bottom is, m", p.lo.y - h.bounds_min[1]);
    const double box = double(h.bounds_max[0] - h.bounds_min[0]) * (h.bounds_max[1] - h.bounds_min[1]) * (h.bounds_max[2] - h.bounds_min[2]);
    check(p.volume > 0.2 * box && p.volume < 1.1 * box, "proxy volume, share of its bounds", p.volume / box);

    // Rays from all round at the asset: where both meet it, how far the collision surface is from the drawn one; where
    // only one does, whether the other comes within tol of the ray.
    std::mt19937 rng(7);
    std::normal_distribution<double> n;
    std::uniform_real_distribution<double> u(0, 1);
    const dvec3 mid((h.bounds_min[0] + h.bounds_max[0]) / 2, (h.bounds_min[1] + h.bounds_max[1]) / 2, (h.bounds_min[2] + h.bounds_max[2]) / 2);
    const double R = h.radius * 1.2;
    std::vector<double> apart;
    int both = 0, solid = 0, hole = 0, any = 0;
    constexpr int RAYS = 800;
    for (int r = 0; r < RAYS; ++r) {
        dvec3 d = glm::normalize(dvec3(n(rng), n(rng), n(rng)));
        if (d.y > 0.2) d.y = -d.y;   // from above and the sides more than from below, as a person meets things
        d = glm::normalize(d);
        const dvec3 e = glm::normalize(glm::cross(d, std::abs(d.y) < 0.9 ? dvec3(0, 1, 0) : dvec3(1, 0, 0))), f = glm::cross(d, e);
        const double a = u(rng) * 6.2832, w = std::sqrt(u(rng)) * h.radius;
        const dvec3 o = mid - d * (2 * R) + (e * std::cos(a) + f * std::sin(a)) * w;
        const double tr = render_ray(l, o, d), sp = proxy_ray(p, o, d * (4 * R)), tp = sp <= 1 ? sp * 4 * R : -1;
        if (tr < 0 && tp < 0) continue;
        ++any;
        if (tr >= 0 && tp >= 0) {
            ++both;
            apart.push_back(render_distance(l, o + d * tp));   // how far the collision surface is from the drawn one
            continue;
        }
        // Only one: does the other one come within tol of the ray?
        bool near = false;
        for (const dvec3& side : {e, -e, f, -f}) {
            const dvec3 o2 = o + side * l.tol;
            near |= tr < 0 ? render_ray(l, o2, d) >= 0 : proxy_ray(p, o2, d * (4 * R)) <= 1;
        }
        if (!near) (tr < 0 ? solid : hole) += 1;
    }
    std::sort(apart.begin(), apart.end());
    const double median = apart.empty() ? 1e9 : apart[apart.size() / 2], p90 = apart.empty() ? 1e9 : apart[apart.size() * 9 / 10];
    printf("      %d of %d rays meet it, %d both; collision surface off the drawn one: median %.1f mm, 90%% %.1f mm; tolerance %.1f mm\n", any, RAYS, both, median * 1e3, p90 * 1e3, l.tol * 1e3);
    // Within the tolerance yda/validate.py grades the proxy's coverage by.
    check(median <= l.tol, "collision and render surfaces agree, median m", median);
    check(p90 <= 2 * l.tol + (l.ignored > 0 ? 0.05 : 0), "collision and render surfaces agree, 90% within m", p90);
    check(solid <= any / 50, "no solid where nothing is drawn, share of rays", double(solid) / std::max(any, 1));
    check(hole <= any * (l.ignored + 0.02), "nothing drawn that is not solid (beyond parts that do not collide), share of rays", double(hole) / std::max(any, 1));
}

// A level place on the first planet, and axes along its ground.
struct Site {
    dvec3 up, e, f, feet;
};
static Site flat_site(const Body& b, dvec3 around) {
    around = glm::normalize(around);
    const dvec3 e0 = glm::normalize(glm::cross(around, dvec3(0.1, 1, 0.3))), f0 = glm::cross(around, e0);
    dvec3 best = around;
    double least = 1e9;
    for (int i = 0; i < 3000; ++i) {
        const double r = 0.02 * std::sqrt(i / 3000.0), t = i * 2.39996;
        const dvec3 d = glm::normalize(around + (e0 * std::cos(t) + f0 * std::sin(t)) * r);
        double lo = 1e9, hi = -1e9;
        for (int k = 0; k < 25; ++k) {
            const double hgt = b.height(glm::normalize(d + (e0 * double(k % 5 - 2) + f0 * double(k / 5 - 2)) * (3.0 / b.radius)));
            lo = std::min(lo, hgt), hi = std::max(hi, hgt);
        }
        if (hi - lo < least) least = hi - lo, best = d;
    }
    Site s;
    s.up = best;
    s.e = glm::normalize(glm::cross(best, dvec3(0.1, 1, 0.3)));
    s.f = glm::cross(s.e, s.up);
    s.feet = b.pos + best * (b.radius + b.height(best));
    return s;
}
static dvec3 ground(const Body& b, const dvec3& near) {
    const dvec3 u = glm::normalize(near - b.pos);
    return b.pos + u * (b.radius + b.height(u));
}
// Asset axes x, y, z onto e, up, f.
static glm::dquat turn(const Site& s) { return glm::quat_cast(glm::dmat3(s.e, s.up, s.f)); }

int main() {
    std::vector<std::unique_ptr<Loaded>> assets;
    const std::string folder = YD_ASSETS;
    for (const char* name : {"crate_industrial", "drum_fuel", "boulder", "wall_module"})
        if (std::filesystem::exists(folder + "/" + name + ".yda"))
            if (auto l = load(folder + "/" + name + ".yda")) assets.push_back(std::move(l));
    if (assets.empty()) {
        printf("(no benchmark assets in %s: the fixture alone)\n", folder.c_str());
        if (auto l = load(folder + "/test/test_fixture.yda")) assets.push_back(std::move(l));
    }
    check(!assets.empty(), "assets to check", double(assets.size()));
    for (const auto& l : assets) shape_checks(*l);

    World world;
    Body& b = world.bodies[0];
    auto named = [&](const char* n) -> const Loaded* {
        for (const auto& l : assets)
            if (l->name == n) return l.get();
        return nullptr;
    };

    // Moving assets: dropped from a little above the ground, each comes to lie on its bottom, drawn on the ground.
    printf("-- at rest\n");
    {
        const Site s = flat_site(b, dvec3(0.4, 0.8, -0.3));
        Sim sim(world);
        sim.enter(s.feet + s.f * 6.0, s.f);   // nearby, so the ground is there
        run(sim, 1);
        std::vector<std::pair<uint32_t, const Loaded*>> dropped;
        int k = 0;
        for (const auto& l : assets) {
            if (!l->proxy->movable || l->name == "wall_module" || l->name == "boulder") continue;
            const dvec3 at = ground(b, s.feet + s.e * (1.5 * k++)) + s.up * 0.3;
            dropped.push_back({sim.add({.pos = at, .rot = turn(s), .density = 100, .proxy = l->proxy, .asset = 1}), l.get()});
        }
        run(sim, 4);
        for (const auto& [id, l] : dropped) {
            const Thing t = sim.thing(id);
            const dvec3 up = glm::normalize(t.pos - b.pos);
            const double tilt = glm::degrees(std::acos(std::clamp(glm::dot(t.rot * dvec3(0, 1, 0), up), -1.0, 1.0)));
            const double drawn = b.altitude(t.pos) + l->asset->header().bounds_min[1];   // the drawn bottom above the ground
            printf("      %s: drawn bottom %.1f mm above the ground, tilted %.2f degrees, %s, %.1f kg\n", l->name.c_str(), drawn * 1e3, tilt,
                   t.asleep ? "asleep" : "awake", t.mass);
            check(std::abs(drawn) <= l->tol, (l->name + " rests with its drawn bottom on the ground, m").c_str(), drawn);
            check(tilt < 4, (l->name + " stands upright, degrees").c_str(), tilt);
            check(std::abs(t.mass - 100 * l->proxy->volume) < 0.01 * t.mass, (l->name + " weighs its density times its volume, kg").c_str(), t.mass);
        }
    }

    // Ground changed by an impact (src/ecology.h, P7): the crater is in the collision tiles as it is in what is drawn, so an
    // asset dropped into it comes to rest on its floor, below where the ground was.
    printf("-- on damaged ground\n");
    {
        const Site s = flat_site(b, dvec3(-0.3, 0.7, 0.6));
        const double before = b.altitude(s.feet + s.up * 10.0) - 10;
        Ecology e(b.radius);
        e.weather.emplace(b);
        e.civilisation.found(*e.weather, s.feet - b.pos);
        check(e.apply({e.sequence() + 1, e.weather->hour, Ecology::Action::Crash, s.feet - b.pos}), "an impact is recorded", 1);
        b.scars = e.scars();
        const double depth = (b.altitude(s.feet + s.up * 10.0) - 10) - before;   // the point 10 m up is now further above the ground
        check(depth > 1, "the impact lowers the ground, m", depth);
        Sim sim(world);
        sim.enter(s.feet + s.f * 6.0, s.f);
        run(sim, 1);
        std::vector<std::pair<uint32_t, const Loaded*>> dropped;
        for (const auto& l : assets)
            if (l->proxy->movable && l->name != "wall_module" && l->name != "boulder" && dropped.empty())
                dropped.push_back({sim.add({.pos = ground(b, s.feet) + s.up * 0.3, .rot = turn(s), .density = 100, .proxy = l->proxy, .asset = 1}), l.get()});
        run(sim, 4);
        for (const auto& [id, l] : dropped) {
            const Thing t = sim.thing(id);
            const double drawn = b.altitude(t.pos) + l->asset->header().bounds_min[1];
            printf("      %s in a %.2f m crater: drawn bottom %.1f mm above the damaged ground, %s\n", l->name.c_str(), depth, drawn * 1e3,
                   t.asleep ? "asleep" : "awake");
            check(std::abs(drawn) <= std::max(l->tol, 0.05), (l->name + " rests on the crater floor, m").c_str(), drawn);
        }
        b.scars.reset();
    }

    const Loaded* wall = named("wall_module");
    if (!wall) {
        printf("(no wall module: no walls to walk at)\n");
        return failed ? 1 : 0;
    }
    const yda::Header& wh = wall->asset->header();
    const double face = wh.bounds_max[2], half_len = wall->proxy->hi.x;

    // A wall stays put, and a person walking at it stops at its drawn face.
    printf("-- walls\n");
    {
        const Site s = flat_site(b, dvec3(-0.6, 0.5, 0.6));
        Sim sim(world);
        const dvec3 at = ground(b, s.feet + s.f * 3.0);
        sim.fixed({{wall->proxy, at, turn(s)}});
        // Away past the origin's reach and back first: the wall's body moves with the origin (Sim follow).
        sim.enter(ground(b, s.feet + s.e * 5000.0), s.f);
        run(sim, 0.5);
        sim.enter(s.feet, s.f);
        run(sim, 1);
        sim.want({.move = {0, 1}});
        run(sim, 4);
        const double gap = glm::dot(at - sim.person_now().feet, s.f) - face - Sim::WIDE;   // between the person and the drawn face
        check(std::abs(gap) < 0.05, "walking at a wall stops at its drawn face after the origin moved twice, m from it", gap);
    }

    // Two walls end to end with a gap between them: a gap wider than a person lets them through, a narrower one does not.
    for (const double width : {0.9, 0.45}) {
        const Site s = flat_site(b, dvec3(0.7, -0.2, 0.5));
        Sim sim(world);
        const dvec3 mid = ground(b, s.feet + s.f * 3.0);
        const double out = half_len + width / 2;
        sim.fixed({{wall->proxy, ground(b, mid + s.e * out), turn(s)}, {wall->proxy, ground(b, mid - s.e * out), turn(s)}});
        sim.enter(s.feet, s.f);
        run(sim, 1);
        sim.want({.move = {0, 1}});
        run(sim, 5);
        const double beyond = glm::dot(sim.person_now().feet - mid, s.f);
        char what[96];
        if (width > 2 * Sim::WIDE) {
            snprintf(what, sizeof what, "through a %.2f m gap between walls, m past them", width);
            check(beyond > 1.5, what, beyond);
        } else {
            snprintf(what, sizeof what, "not through a %.2f m gap, m short of the walls' face", width);
            check(beyond < -face, what, -beyond);
        }
    }
    return failed ? 1 : 0;
}
