#include "vessel.h"

#include "craft/joints.h"
#include "craft/layout.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <set>

using glm::dquat;
using glm::dvec3;
using namespace craft;

namespace {


dvec3 vec(const json::Value* v, dvec3 fallback = dvec3(0)) {
    if (!v || !v->is(json::Value::Array) || v->items.size() != 3) return fallback;
    return {v->items[0].n, v->items[1].n, v->items[2].n};
}
Box box_of(const json::Value* v) { return v ? Box{vec(v->get("min")), vec(v->get("max"))} : Box{}; }
std::string str(const json::Value* v) { return v && v->is(json::Value::String) ? v->s : ""; }
double dist(const Box& b, const dvec3& p) { return glm::length(glm::max(glm::max(b.min - p, p - b.max), dvec3(0))); }

// Ray against a box: the entry distance along `dir` (unit), or -1.
double ray_box(const dvec3& from, const dvec3& dir, const Box& b) {
    double t0 = 0, t1 = 1e30;
    for (int i = 0; i < 3; ++i) {
        if (std::abs(dir[i]) < 1e-12) {
            if (from[i] < b.min[i] || from[i] > b.max[i]) return -1;
            continue;
        }
        double a = (b.min[i] - from[i]) / dir[i], c = (b.max[i] - from[i]) / dir[i];
        if (a > c) std::swap(a, c);
        t0 = std::max(t0, a), t1 = std::min(t1, c);
        if (t0 > t1) return -1;
    }
    return t0;
}

uint32_t key_of(const std::string& s) { return uint32_t(fnv1a(s) & 0x7fffffff) | 1u; }

}  // namespace

struct Vessel::Impl {
    std::unique_ptr<Definition> def;
    Compiled comp;
    std::unique_ptr<Systems> sys;
    std::unique_ptr<CraftBody> body;
    std::filesystem::path dir;                      // the dressing folder
    // Dressing (tools/craft_assets.py): files by room, LOD node, type and opening.
    std::map<std::string, std::string> types;
    std::map<std::string, std::vector<std::string>> rooms;   // a room's pieces: one file, or a list (fixed, moving, glass)
    std::map<std::string, std::vector<std::string>> exterior, standins;
    std::vector<std::string> whole;
    struct Leaf { std::string file; Box box; };
    std::map<std::string, Leaf> leaves;
    std::map<std::string, dvec3> offsets;       // asset file -> its origin in ship axes (rooms, plating, stand-ins)
    std::vector<dvec3> feet;                        // lowest hull points that touch the ground, ship axes
    std::map<std::string, int> joint_of;            // asset file -> the joint that poses it (definition assets[].joint)
    std::vector<int> gear;                          // landing-gear components
    std::vector<double> gear_compression, gear_load;
    struct Contact { dvec3 p{0}; double k = 0, c = 0, travel = 0; int leg = -1; };
    // What can touch the ground now, ship axes: locked-down wheels (posed by their joints) and the structure's feet.
    std::vector<Contact> contacts(double share_k, double share_c) const;
    bool locked(int component) const;
    std::vector<Box> hull;                          // what hits trees: structure and large outside parts, ship axes
    double radius = 1;                              // of the hull about the origin
    std::vector<Tree> trees;                        // near the ship at the last look
    dvec3 trees_at{1e30};
    double trees_age = 0;
    State::Motion was;                              // the step before
    Forces f;                                       // the last step's, ground included
    Medium air;
    Controls controls;
    Environment env;
    std::string arrival;
    std::string cycling;                        // an airlock door that opens once the lock's other doors are shut
    std::string confirm;                        // a sealing opening asked once against the interlock
    double clearance = 1e9;
    int wheels = 0, surfaces = 0;
    std::vector<int> helms, beds;
    std::unique_ptr<Panel> panel;                   // cockpit controls, gauges, lamps, screens, procedures (or none)
    Flight flight;                                  // what the panel reads, from the last step
    // Joint-bound meshes drawn from one shared file (switch levers, needles): asset index -> file, by room.
    std::map<std::string, std::vector<std::pair<int, std::string>>> instances;

    std::string file(const std::string& rel) const { return (dir / rel).string(); }
    State::Motion& motion() { return sys->state_for_flight().motion.value(); }
    const State::Motion& motion() const { return *sys->state().motion; }
};

bool Vessel::Impl::locked(int ci) const {
    const int j = def->components[size_t(ci)].joint;
    if (j < 0) return true;
    const Joint& jt = def->joints[size_t(j)];
    const auto it = sys->state().joints.find(jt.id);
    const double v = it == sys->state().joints.end() ? jt.rest : it->second;
    return std::abs(v - jt.rest) <= (jt.kind == "hinge" ? 0.5 : 0.005);   // at its down stop (test preset tolerance)
}

std::vector<Vessel::Impl::Contact> Vessel::Impl::contacts(double share_k, double share_c) const {
    std::vector<Contact> out;
    const auto poses = joint_poses(*def, sys->state());
    for (size_t g = 0; g < gear.size(); ++g) {
        const int ci = gear[g];
        const Component& k = def->components[size_t(ci)];
        const ComponentType& t = def->type_of(k);
        if (!locked(ci) || sys->state().components.at(k.id).condition <= 0) continue;
        out.push_back({part_pose(*def, poses, ci).apply(k.at), k.cap(t, "spring_n_m", share_k), k.cap(t, "damping_n_s_m", share_c),
                       k.cap(t, "travel_m", 0.2), int(g)});
    }
    for (const dvec3& p : feet) out.push_back({p, share_k, share_c, 0, -1});
    return out;
}

Vessel::~Vessel() = default;
const Definition& Vessel::def() const { return *m_->def; }
const Compiled& Vessel::compiled() const { return m_->comp; }
Systems& Vessel::systems() { return *m_->sys; }
const Systems& Vessel::systems() const { return *m_->sys; }
CraftBody& Vessel::body() { return *m_->body; }

std::unique_ptr<Vessel> Vessel::open(const std::string& ship, const std::string& dressing, std::string& error) {
    Loaded l = load(ship);
    if (!l.ok()) {
        error = "cannot load " + ship;
        for (const auto& x : l.diagnostics) if (x.error) { error += ": " + x.code + " " + x.message; break; }
        return nullptr;
    }
    // No dressing folder: simulation only (tests), nothing to draw.
    auto text = dressing.empty() ? std::optional<std::string>("{\"rooms\":{}}") : json::read_file(dressing + "/dressing.json");
    json::Error je;
    auto dj = text ? json::parse(*text, &je) : std::nullopt;
    if (!dj) {
        error = "no benchmark geometry in " + dressing + " (cmake --build build --target craft_assets)";
        return nullptr;
    }
    std::unique_ptr<Vessel> v(new Vessel);
    auto& m = *(v->m_ = std::make_unique<Impl>());
    m.def = std::make_unique<Definition>(std::move(*l.def));
    const Definition& d = *m.def;
    m.comp = compile(d);
    if (!dressing.empty() && (str(dj->get("ship")) != d.id || str(dj->get("definition")) != m.comp.definition)) {
        error = "benchmark geometry is out of date for " + d.id + " (cmake --build build --target craft_assets)";
        return nullptr;
    }
    m.dir = dressing;
    auto names = [&](const json::Value* o, std::map<std::string, std::string>& out) {
        if (o) for (const auto& [k, x] : o->members) out[k] = m.file(x.s);
    };
    auto lists = [&](const json::Value* o, std::map<std::string, std::vector<std::string>>& out) {
        if (o) for (const auto& [k, x] : o->members) for (const auto& f : x.items) out[k].push_back(m.file(f.s));
    };
    if (const auto* o = dj->get("rooms"))
        for (const auto& [k, x] : o->members) {
            if (!x.items.empty()) for (const auto& f : x.items) m.rooms[k].push_back(m.file(f.s));
            else if (!x.s.empty()) m.rooms[k].push_back(m.file(x.s));
        }
    names(dj->get("types"), m.types);
    lists(dj->get("exterior"), m.exterior);
    lists(dj->get("standins"), m.standins);
    if (const auto* w = dj->get("whole_exterior")) for (const auto& f : w->items) m.whole.push_back(m.file(f.s));
    if (const auto* o = dj->get("offsets"))   // where a ship-space piece's own origin lies, ship axes
        for (const auto& [k, x] : o->members)
            if (x.items.size() == 3) m.offsets[m.file(k)] = dvec3(x.items[0].n, x.items[1].n, x.items[2].n);
    if (const auto* o = dj->get("leaves"))
        for (const auto& [k, x] : o->members) m.leaves[k] = {m.file(str(x.get("file"))), box_of(x.get("box"))};

    if (const auto* o = dj->get("instances"))   // {asset id: {file, room}}: one mesh, many joint-posed places
        for (const auto& [k, x] : o->members) {
            const int ai = d.find("asset", k);
            if (ai >= 0) m.instances[str(x.get("room"))].push_back({ai, m.file(str(x.get("file")))});
        }

    State s = fresh(d, 1.0);
    s.motion = State::Motion{"world"};
    m.sys = std::make_unique<Systems>(d, std::move(s));
    m.body = std::make_unique<CraftBody>(d, m.comp);
    // What touches the ground: the bottom corners and middles of the structure, or of the whole ship when it has none.
    std::vector<Box> lows;
    for (const auto& st : d.structure) lows.push_back(st.box);
    if (lows.empty()) lows.push_back(m.comp.lod[0].bounds);
    double bottom = 1e30;
    for (const Box& b : lows) bottom = std::min(bottom, b.min.y);
    for (const Box& b : lows) {
        if (b.min.y > bottom + 0.5) continue;
        for (double x : {b.min.x, b.mid().x, b.max.x})
            for (double z : {b.min.z, b.mid().z, b.max.z}) m.feet.push_back({x, b.min.y, z});
    }
    m.hull = lows;
    for (const auto& c : d.components) {   // wings, fins, engines, radiators: as tools/craft_assets.py's silhouette parts
        const auto& t = d.type_of(c);
        if (c.compartment >= 0 || std::max({t.size.x, t.size.y, t.size.z}) < 1.5) continue;
        m.hull.push_back({c.at - dvec3(t.size.x / 2, 0, t.size.z / 2), c.at + dvec3(t.size.x / 2, t.size.y, t.size.z / 2)});
    }
    for (const Box& b : m.hull)
        for (int k = 0; k < 8; ++k)
            m.radius = std::max(m.radius, glm::length(dvec3(k & 1 ? b.max.x : b.min.x, k & 2 ? b.max.y : b.min.y, k & 4 ? b.max.z : b.min.z)));
    for (const auto& a : d.assets)        // meshes the definition binds to a joint, by their dressing file
        if (a.joint >= 0) m.joint_of[m.file(a.id + ".yda")] = a.joint;
    for (size_t i = 0; i < d.components.size(); ++i) {
        const auto& t = d.type_of(d.components[i]);
        if (t.family == "landing_gear") m.gear.push_back(int(i));
        if (t.family == "reaction_wheel") ++m.wheels;
        if (t.family == "aero_surface") ++m.surfaces;
        if (t.family == "seat" && d.components[i].cap(t, "helm") > 0) m.helms.push_back(int(i));
        if (t.family == "bed") m.beds.push_back(int(i));
    }
    m.gear_compression.assign(m.gear.size(), 0);
    m.gear_load.assign(m.gear.size(), 0);
    if (!d.controls.empty() || !d.indicators.empty() || !d.displays.empty() || !d.procedures.empty()) m.panel = std::make_unique<Panel>(d);
    m.was = m.motion();
    m.sys->step({}, m.env);
    m.body->sync(m.sys->state());
    return v;
}

// ---- placing

void Vessel::set_down(const World& w, const dvec3& ground, const dvec3& forward) {
    const Body& b = w.nearest(ground);
    const dvec3 up = glm::normalize(ground - b.pos);
    const dvec3 front = glm::normalize(forward - up * glm::dot(forward, up));
    const dquat rot = glm::normalize(glm::quat_cast(glm::dmat3(glm::cross(front, up), up, -front)));
    // The lowest of what can touch (locked wheels, else the structure) rests on the highest ground under it.
    const auto touch = m_->contacts(1, 1);
    double lowest = 1e30;
    for (const auto& c : touch) lowest = std::min(lowest, c.p.y);
    if (touch.empty()) lowest = 0;
    double high = -1e30;
    for (const auto& c : touch)
        if (c.p.y < lowest + 0.3) high = std::max(high, b.height(glm::normalize(ground + rot * dvec3(c.p.x, 0, c.p.z) - b.pos)));
    if (high < -1e29) high = b.height(up);
    auto& mo = m_->motion();
    mo.pos = b.pos + up * (b.radius + high - lowest + 0.02);
    mo.rot = rot, mo.vel = dvec3(0), mo.omega = dvec3(0);
    m_->was = mo;
    m_->sys->set_switch("gravity", false);          // artificial gravity adds to the planet's: off on the ground
    parked_ = true;
    contacts_ = 4;
    std::fill(m_->gear_load.begin(), m_->gear_load.end(), 0.0);   // placed anew: no contact from before
    std::fill(m_->gear_compression.begin(), m_->gear_compression.end(), 0.0);
}

void Vessel::set_above(const World& w, const dvec3& ground, const dvec3& forward, double height, double sink) {
    set_down(w, ground, forward);
    const Body& b = w.nearest(ground);
    auto& mo = m_->motion();
    const dvec3 up = glm::normalize(mo.pos - b.pos);
    mo.pos += up * height;
    mo.vel = -up * sink;
    m_->was = mo;
    parked_ = false;
    contacts_ = 0;
}

void Vessel::put_in_orbit(const World& w, const dvec3& over, const dvec3& forward, double height) {
    const Body& b = w.nearest(over);
    const dvec3 up = glm::normalize(over - b.pos);
    const dvec3 front = glm::normalize(forward - up * glm::dot(forward, up));
    const double r = b.radius + b.high + height, gm = b.pull * b.radius * b.radius;
    auto& mo = m_->motion();
    mo.pos = b.pos + up * r;
    mo.rot = glm::normalize(glm::quat_cast(glm::dmat3(glm::cross(front, up), up, -front)));
    mo.vel = front * std::sqrt(gm / r);
    mo.omega = dvec3(0);
    m_->was = mo;
    m_->sys->set_switch("gravity", true);
    parked_ = false;
    contacts_ = 0;
    std::fill(m_->gear_load.begin(), m_->gear_load.end(), 0.0);
}

ShipFrame Vessel::frame() const { return frame_of(m_->motion()); }
ShipFrame Vessel::frame_between(double t) const {
    State::Motion a = m_->was;
    const State::Motion& b = m_->motion();
    if (glm::length(b.pos - a.pos) > 5e3) return frame_of(b);   // a jump: no sweep through space
    a.pos = glm::mix(a.pos, b.pos, t);
    a.vel = glm::mix(a.vel, b.vel, t);
    a.rot = glm::normalize(glm::slerp(a.rot, b.rot, t));
    a.omega = b.omega;
    return frame_of(a);
}

// ---- the step

static double open_share(const State& s, const Opening& o);
// An airlock cycle: once every other door of the lock is shut, the waiting door opens through its valve (the lock's
// own air goes out, or comes in from the ship), which the pressure interlock would otherwise refuse.
static void cycle(Systems& sys, const Definition& d, std::string& cycling) {
    if (cycling.empty()) return;
    const int k = d.find("opening", cycling);
    if (k < 0) return cycling.clear();
    const Opening& o = d.openings[size_t(k)];
    const int lock = o.between[0] != EXTERIOR && d.compartments[size_t(o.between[0])].kind == "airlock" ? o.between[0] : o.between[1];
    for (const Opening& other : d.openings)
        if (&other != &o && (other.between[0] == lock || other.between[1] == lock) && open_share(sys.state(), other) > 0.02) return;
    sys.command(cycling, true, true);
    cycling.clear();
}

// A region open to the outside: a breach into its room, or (no room behind it) its structure layer gone.
static bool holed(const Definition& d, const State& st, const DamageRegion& r) {
    for (const auto& b : st.breaches) if (b.id == "dmg_" + r.id) return true;
    if (r.compartment >= 0) return false;
    const auto it = st.damage.find(r.id);
    if (it == st.damage.end()) return false;
    for (size_t k = 0; k < r.layers.size() && k < it->second.size(); ++k)
        if (r.layers[k].kind == "structure" && it->second[k] <= 0) return true;
    (void)d;
    return false;
}

// The point of a box nearest `p` (ship axes), and the way out of it: inside, through the nearest face.
static double box_contact(const Box& b, const dvec3& p, dvec3& at, dvec3& out) {
    at = glm::clamp(p, b.min, b.max);
    const dvec3 d = p - at;
    const double l = glm::length(d);
    if (l > 1e-9) { out = d / l; return l; }
    double best = 1e30;
    for (int a = 0; a < 3; ++a)
        for (int sd : {-1, 1}) {
            const double depth = sd > 0 ? b.max[a] - p[a] : p[a] - b.min[a];
            if (depth < best) best = depth, out = dvec3(0), out[a] = sd;
        }
    return -best;
}

// Trunks against the hull: each tree's trunk (a cylinder from its root along its up) pushes on the hull box it reaches
// into, with a stiff spring and damper; pushed past what it holds (Tree::breaks_at), it is felled, and the ship loses
// the speed that breaking it took (40 MPa wood, 0.3 m of fracture travel: test presets).
void Vessel::trees_step(Impl& m, State::Motion& mo, const Forces& f, const glm::dmat3& R, const Body& b, double dt,
                        dvec3& F, dvec3& T, dvec3& knock) {
    trees.touching = 0, trees.force_n = 0;
    if (!vegetation || b.kind != Kind::Planet) { trees.near = 0; return; }
    if (b.altitude(mo.pos) - m.radius > 40) { m.trees.clear(), m.trees_at = dvec3(1e30), trees.near = 0; return; }
    m.trees_age += dt;
    if (glm::length(mo.pos - m.trees_at) > 3 || m.trees_age > 2) {
        m.trees = vegetation->near(mo.pos, m.radius + 4);
        m.trees.erase(std::remove_if(m.trees.begin(), m.trees.end(), [](const Tree& t) { return !t.solid(); }), m.trees.end());
        m.trees_at = mo.pos, m.trees_age = 0;
    }
    trees.near = m.trees.size();
    const double mass = f.mass.mass_kg, k = mass * 400, damp = 2 * std::sqrt(k * mass) * 0.7;
    const glm::dmat3 Rt = glm::transpose(R);
    for (size_t i = 0; i < m.trees.size();) {
        const Tree& t = m.trees[i];
        double pen = 0;
        dvec3 at{0}, out{0};
        const dvec3 a = Rt * (t.root - mo.pos), dir = Rt * t.up;
        for (const Box& h : m.hull)
            for (int s = 0; s <= 8; ++s) {
                dvec3 c, o;
                const dvec3 p = a + dir * (t.trunk * s / 8);
                const double d = box_contact(h, p, c, o);
                if (t.radius - d > pen) pen = t.radius - d, at = c, out = o;
            }
        if (pen <= 0) { ++i; continue; }
        // `out` points from the hull to the trunk (ship axes); the hull is pushed the other way.
        const dvec3 n = R * out, r = at - f.mass.com;
        const dvec3 v = mo.vel + R * glm::cross(mo.omega, r);
        const double vn = glm::dot(v, n);   // the hull's speed into the trunk
        const double push = std::max(0.0, k * pen + damp * vn);
        const double up_trunk = glm::dot(mo.pos + R * at - t.root, t.up);
        const double holds = t.breaks_at(up_trunk);
        if (push > holds) {
            const double energy = holds * 0.3;
            if (vn > 0) knock -= n * std::min(vn, energy / (mass * vn));
            ++trees.felled;
            char note[128];
            std::snprintf(note, sizeof note, "felled a %.0f m tree (%.0f kN against %.0f kN)", t.height, push / 1e3, holds / 1e3);
            trees.last = note;
            vegetation->fell(t);
            m.trees.erase(m.trees.begin() + long(i));
            continue;
        }
        ++trees.touching;
        trees.force_n += push;
        F -= n * push;
        T += glm::cross(r, Rt * (-n * push));
        ++i;
    }
}

std::vector<Tree> Vessel::trees_inside(Vegetation& veg) const {
    std::vector<Tree> out;
    const State::Motion& mo = m_->motion();
    const glm::dmat3 Rt = glm::transpose(glm::dmat3(glm::mat3_cast(mo.rot)));
    for (const Tree& t : veg.near(mo.pos, m_->radius + 4)) {
        if (!t.solid()) continue;
        const dvec3 a = Rt * (t.root - mo.pos), dir = Rt * t.up;
        bool in = false;
        for (const Box& h : m_->hull)
            for (int s = 0; s <= 8 && !in; ++s) {
                dvec3 c, o;
                in = box_contact(h, a + dir * (t.trunk * s / 8), c, o) < t.radius + 0.5;
            }
        if (in) out.push_back(t);
    }
    return out;
}

void Vessel::step(const World& w, double dt) {
    const auto t0 = std::chrono::steady_clock::now();
    Impl& m = *m_;
    Systems& sys = *m.sys;
    m.was = m.motion();
    State::Motion& mo = m.motion();
    const Body& b = w.nearest(mo.pos);
    const double rho = w.air(mo.pos);
    // The world gives density; pressure and temperature follow an isothermal 288 K atmosphere (test preset).
    m.air = {rho, rho * 287.05 * 288, rho > 0 ? 288.0 : 3.0, w.gravity(mo.pos), dvec3(0)};
    m.env = rho > 1e-6 ? Environment{m.air.pressure_pa, 288, 0.2314, 288} : Environment::vacuum();
    m.env.load_g = glm::transpose(glm::mat3_cast(mo.rot)) * m.air.gravity;

    // The helm: throttle and stick, with rate damping when assisted.
    Controls& c = m.controls;
    c = {};
    if (piloted) {
        c.throttle = helm.throttle;
        dvec3 cmd = helm.stick;
        c.hand = glm::clamp(helm.stick, dvec3(-1), dvec3(1));
        const bool assist = m.panel && m.panel->command(sys.state(), "assist") ? *m.panel->command(sys.state(), "assist") > 0.5 : helm.assist;
        if (assist) {
            const dvec3 w_local = mo.omega;   // ship axes: x pitch, -y yaw right, -z roll right
            cmd += -dvec3(w_local.x, -w_local.y, -w_local.z) * 10.0;
        }
        cmd = glm::clamp(cmd, dvec3(-1), dvec3(1));
        c.attitude = cmd;
        c.pitch = cmd.x, c.yaw = cmd.y, c.roll = cmd.z, c.flap = commanded("flap").value_or(helm.flap);
        c.gimbal_trim = assist;
    }
    const bool moving = in_transit(sys.state());
    if (parked_ && (c.throttle > 0.01 || moving || glm::length(c.attitude) > 0.05)) parked_ = false;
    sys.step(c, m.env);
    cycle(sys, *m.def, m.cycling);
    if (const std::string a = travel(sys, dt); !a.empty()) m.arrival = a;
    if (parked_) {
        m.f = forces(sys, mo, m.air, c);
        m.f.force = dvec3(0), m.f.accel = dvec3(0), m.f.alpha = dvec3(0), m.f.torque = dvec3(0);
        mo.vel = dvec3(0), mo.omega = dvec3(0);
    } else {
        Forces f = forces(sys, mo, m.air, c);
        // The ground: each touching point pushes out along the local up, with friction along the ground. Ships with
        // lifting surfaces roll on their (assumed) wheels lengthwise while the throttle is open; otherwise they skid.
        const glm::dmat3 R = glm::mat3_cast(mo.rot);
        dvec3 F{0}, T{0};
        contacts_ = 0;
        m.clearance = 1e9;
        const double share = f.mass.mass_kg / std::max<size_t>(m.feet.size(), 1);
        const double k = share * 9.81 * 25, damp = 2 * std::sqrt(k * share) * 0.9;
        const bool rolls = m.surfaces > 0 && c.throttle > 0.02;
        std::fill(m.gear_compression.begin(), m.gear_compression.end(), 0.0);
        std::fill(m.gear_load.begin(), m.gear_load.end(), 0.0);
        for (const auto& ct : m.contacts(k, damp)) {
            const dvec3& p = ct.p;
            const dvec3 at = mo.pos + R * p;
            const double alt = b.altitude(at);
            m.clearance = std::min(m.clearance, alt);
            if (alt >= 0 || alt < -5) continue;
            ++contacts_;
            const dvec3 up = glm::normalize(at - b.pos);
            const dvec3 r = p - f.mass.com;
            const dvec3 v = mo.vel + R * glm::cross(mo.omega, r);
            const double vn = glm::dot(v, up);
            double n = std::max(0.0, ct.k * -alt - ct.c * vn);
            if (ct.leg >= 0) {
                // A wheel on its strut: its own spring and damper over its travel, then the structure's hard stop.
                if (-alt > ct.travel) n += std::max(0.0, k * (-alt - ct.travel) - damp * vn);
                m.gear_compression[size_t(ct.leg)] = std::min(-alt, ct.travel);
                m.gear_load[size_t(ct.leg)] = n;
            }
            dvec3 vt = v - up * vn, ft{0};
            const dvec3 along = R * dvec3(0, 0, -1);
            const double mu_side = 0.8, mu_along = rolls ? 0.03 : 0.8;
            const dvec3 va = along * glm::dot(vt, along), vs = vt - va;
            auto fric = [&](const dvec3& vel, double mu) {
                const double s = glm::length(vel);
                if (s < 1e-6) return dvec3(0);
                return -vel / s * std::min(mu * n, s * share / dt * 0.5);   // never more than stops it in two steps
            };
            ft = fric(va, mu_along) + fric(vs, mu_side);
            const dvec3 world_force = up * n + ft;
            F += world_force;
            T += glm::cross(r, glm::transpose(R) * world_force);
        }
        dvec3 knock{0};   // speed lost felling trees this step
        trees_step(m, mo, f, R, b, dt, F, T, knock);
        f.force += F;
        f.accel = f.force / f.mass.mass_kg;
        f.torque += T;
        f.alpha += T / glm::max(f.mass.inertia, dvec3(1));
        if (contacts_ > 0) f.alpha -= mo.omega * 2.0;   // the ground's own damping of rocking (test preset)
        integrate(mo, f, dt, !in_transit(sys.state()));
        mo.vel += knock;
        m.f = f;
        // At rest on the ground with nothing pushing: parked, so a standing ship does not jitter.
        if (contacts_ > 2 && glm::length(mo.vel) < 0.05 && glm::length(mo.omega) < 0.01 && c.throttle < 0.01) parked_ = true;
    }
    if (parked_) {
        m.clearance = 1e9;
        for (const auto& ct : m.contacts(1, 1)) m.clearance = std::min(m.clearance, b.altitude(mo.pos + mo.rot * ct.p));
    }
    if (m.panel) {
        // What the panel reads from flight: attitude over the nearest body (north toward its +y pole, provisional),
        // the altimeter above its sea, and the load factor at the pilot's seat.
        Flight& fl = m.flight;
        const dvec3 up = glm::normalize(mo.pos - b.pos);
        const glm::dmat3 R = glm::mat3_cast(mo.rot);
        const dvec3 fwd = R * dvec3(0, 0, -1), right = R * dvec3(1, 0, 0), top = R * dvec3(0, 1, 0);
        dvec3 north = dvec3(0, 1, 0) - up * up.y;
        if (glm::length(north) < 1e-6) north = dvec3(0, 0, -1) - up * -up.z;
        north = glm::normalize(north);
        const dvec3 east = glm::cross(north, up), flat = fwd - up * glm::dot(fwd, up);
        fl.pitch = glm::degrees(std::asin(std::clamp(glm::dot(fwd, up), -1.0, 1.0)));
        fl.roll = glm::degrees(std::atan2(-glm::dot(right, up), glm::dot(top, up)));
        fl.heading = glm::length(flat) > 1e-6 ? std::fmod(glm::degrees(std::atan2(glm::dot(flat, east), glm::dot(flat, north))) + 360.0, 360.0) : 0;
        fl.altitude = glm::length(mo.pos - b.pos) - b.radius - b.sea;
        fl.clearance = m.clearance;
        fl.vertical_speed = glm::dot(mo.vel, up);
        fl.speed = glm::length(mo.vel);
        fl.airspeed = m.f.airspeed, fl.aoa = m.f.aoa_deg, fl.q = m.f.q_pa, fl.mass = m.f.mass.mass_kg;
        fl.thrust = glm::length(sys.snapshot().thrust);
        const dvec3 seat_eye = m.helms.empty() ? m.comp.lod[0].bounds.mid() : seat(m.helms[0]).eyes;
        fl.g = -craft::felt(m.f, mo, m.air, seat_eye, 0).y / 9.80665;
        double cap = 0, have = 0;
        for (size_t i = 0; i < m.def->components.size(); ++i) {
            const auto& t = m.def->type_of(m.def->components[i]);
            if (t.family == "tank" && t.tags.count("contents") && t.tags.at("contents") == "propellant") {
                const double cp = m.def->components[i].cap(t, "capacity_kg");
                cap += cp, have += cp * sys.state().fill(*m.def, int(i));
            }
        }
        fl.propellant = cap > 0 ? have / cap : 0;
        fl.outside_pa = m.env.pressure_pa;
        fl.seated = piloted;
        fl.weight_on_wheels = parked_;
        for (double l : m.gear_load) fl.weight_on_wheels |= l > 0;
        m.panel->step(sys, fl, dt);
        for (auto& e : m.panel->take_events()) events.push_back(std::move(e));
        if (events.size() > 256) events.erase(events.begin(), events.end() - 256);
    }
    m.body->sync(sys.state());
    step_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
}

const Panel* Vessel::panel() const { return m_->panel.get(); }
Panel* Vessel::panel() { return m_->panel.get(); }
const Flight& Vessel::flight() const { return m_->flight; }
std::optional<double> Vessel::commanded(const std::string& input) const {
    return m_->panel ? m_->panel->command(m_->sys->state(), input) : std::nullopt;
}
std::string Vessel::run_procedure(const std::string& id) {
    if (!m_->panel) return "NO_PANEL";
    const int p = m_->def->find("procedure", id);
    if (p < 0) return "NO_PROCEDURE";
    return m_->panel->run(*m_->sys, m_->flight, p);
}

std::string Vessel::ready(const World& w, double most_s) {
    if (!m_->panel || m_->def->find("procedure", "startup") < 0) return "";
    const int p = m_->def->find("procedure", "startup");
    const craft::Scope at{*m_->def, m_->sys->state(), m_->sys->snapshot(), m_->flight, m_->panel.get()};
    if (m_->panel->current(at, p) >= int(m_->def->procedures[size_t(p)].steps.size())) return "";
    if (const std::string why = run_procedure("startup"); !why.empty()) return why;
    for (int i = 0; i < int(most_s * 120) && m_->panel->running().active; ++i) step(w, 1.0 / 120);
    const auto& r = m_->panel->running();
    return r.finished && !r.failed ? "" : r.status.empty() ? "TIMEOUT" : r.status;
}

std::vector<VesselLamp> Vessel::lamps(double between) const {
    std::vector<VesselLamp> out;
    if (!m_->panel) return out;
    const ShipFrame fr = frame_between(between);
    const Definition& d = *m_->def;
    for (size_t i = 0; i < d.indicators.size(); ++i) {
        const Indicator& x = d.indicators[i];
        out.push_back({fr.to_world(x.at), fr.rot * x.normal, x.size, glm::vec3(x.colour), m_->panel->lamp(int(i)), int(i)});
    }
    return out;
}

std::vector<VesselScreen> Vessel::screens(double between) const {
    std::vector<VesselScreen> out;
    if (!m_->panel) return out;
    const ShipFrame fr = frame_between(between);
    const Definition& d = *m_->def;
    for (size_t i = 0; i < d.displays.size(); ++i) {
        const Display& x = d.displays[i];
        out.push_back({int(i), fr.to_world(x.at), fr.rot * x.right, fr.rot * x.up, m_->panel->powered(int(i))});
    }
    return out;
}

std::string Vessel::take_arrival() {
    std::string a;
    std::swap(a, m_->arrival);
    return a;
}

dvec3 Vessel::felt(const dvec3& local) const {
    const int r = room_at(*m_->def, local, 0.3);
    const auto& rooms = m_->sys->snapshot().rooms;
    const double art = r >= 0 && size_t(r) < rooms.size() ? rooms[size_t(r)].gravity_m_s2 : 0;
    return craft::felt(m_->f, m_->motion(), m_->air, local, art);
}

Vessel::Readings Vessel::readings(const World& w) const {
    const Impl& m = *m_;
    const Definition& d = *m.def;
    const Snapshot& sn = m.sys->snapshot();
    Readings r;
    const auto& mo = m.motion();
    const Body& b = w.nearest(mo.pos);
    r.body = b.name;
    r.speed = glm::length(mo.vel);
    r.vertical = glm::dot(mo.vel, glm::normalize(mo.pos - b.pos));
    r.clearance = m.clearance;
    r.airspeed = m.f.airspeed, r.aoa = m.f.aoa_deg, r.q = m.f.q_pa, r.mass = m.f.mass.mass_kg;
    r.thrust_n = glm::length(sn.thrust);
    double cap = 0;
    for (size_t i = 0; i < d.components.size(); ++i) {
        const auto& t = d.type_of(d.components[i]);
        if (t.family == "tank" && t.tags.count("contents") && t.tags.at("contents") == "propellant") {
            const double c = d.components[i].cap(t, "capacity_kg");
            cap += c, r.propellant_kg += c * m.sys->state().fill(d, int(i));
        }
        if (t.family == "reaction_wheel" && i < sn.parts.size() && sn.parts[i].working) r.wheels = true;
        if (t.family == "aero_surface") r.surfaces = true;
    }
    r.propellant_share = cap > 0 ? r.propellant_kg / cap : 0;
    r.generated_w = sn.generated_w, r.demand_w = sn.demand_w, r.battery_w = sn.battery_w;
    r.alerts = sn.alerts;
    for (const auto& a : envelope(*m.sys, m.f, m.air)) r.envelope += (r.envelope.empty() ? "" : ", ") + a.code;
    r.route = route_view(*m.sys);
    auto it = m.sys->state().switches.find("gravity");
    r.gravity = it != m.sys->state().switches.end() && it->second;
    const dvec3 helm_at = m.helms.empty() ? m.comp.lod[0].bounds.mid() : seat(m.helms[0]).eyes;
    r.felt_g = glm::length(felt(helm_at)) / 9.80665;
    // Landing gear: each leg's place from its joint, its load and compression from the last step's ground contact.
    const glm::dmat3 R = glm::mat3_cast(mo.rot);
    const auto touch = m.contacts(1, 1);
    for (size_t g = 0; g < m.gear.size(); ++g) {
        const Component& k = d.components[size_t(m.gear[g])];
        Readings::Leg leg;
        leg.id = k.id;
        leg.travel_m = k.cap(d.type_of(k), "travel_m", 0.2);
        leg.locked = m.locked(m.gear[g]);
        if (k.joint >= 0) {
            const Joint& jt = d.joints[size_t(k.joint)];
            const auto& st = m.sys->state();
            const double v = st.joints.count(jt.id) ? st.joints.at(jt.id) : jt.rest;
            const double up = std::abs(jt.lo - jt.rest) > std::abs(jt.hi - jt.rest) ? jt.lo : jt.hi;
            leg.down = std::abs(up - jt.rest) > 1e-9 ? std::clamp((v - up) / (jt.rest - up), 0.0, 1.0) : 1;
            const auto tg = st.joint_targets.find(jt.id);
            leg.moving = tg != st.joint_targets.end() && tg->second != v;
            for (const auto& a : sn.alerts)
                if ((a.code == "JOINT_STUCK" || a.code == "JOINT_WAIT") && a.subject == jt.id) leg.stuck = true, leg.why = a.detail;
            for (const Joint& f : d.joints) {
                if (f.follows != k.joint) continue;
                const double fv = st.joints.count(f.id) ? st.joints.at(f.id) : f.rest;
                leg.doors = std::min(leg.doors, open_share(f, fv));
            }
        }
        leg.compression_m = g < m.gear_compression.size() ? m.gear_compression[g] : 0;
        leg.load_n = g < m.gear_load.size() ? m.gear_load[g] : 0;
        for (const auto& ct : touch)    // parked: no forces are worked out, so ask the ground directly
            if (ct.leg == int(g) && parked_ && b.altitude(mo.pos + R * ct.p) < 0.05) leg.load_n = std::max(leg.load_n, 1.0);
        r.weight_on_wheels |= leg.load_n > 0;
        r.gear.push_back(leg);
    }
    return r;
}

bool Vessel::gear_down() const {   // from the commanded joint targets, so it survives a save and reload
    const Definition& d = *m_->def;
    for (int ci : m_->gear) {
        const int j = d.components[size_t(ci)].joint;
        if (j < 0) continue;
        const auto& tg = m_->sys->state().joint_targets;
        const auto it = tg.find(d.joints[size_t(j)].id);
        if (it != tg.end() && it->second != d.joints[size_t(j)].rest) return false;
    }
    return true;
}

std::string Vessel::gear(bool down) {
    Impl& m = *m_;
    const Definition& d = *m.def;
    if (!down) {
        bool wow = parked_;
        for (double l : m.gear_load) wow |= l > 0;
        if (wow && !m.gear.empty()) return "WEIGHT_ON_WHEELS";
    }
    for (int ci : m.gear) {
        const int j = d.components[size_t(ci)].joint;
        if (j < 0) continue;
        const Joint& jt = d.joints[size_t(j)];
        const double up = std::abs(jt.lo - jt.rest) > std::abs(jt.hi - jt.rest) ? jt.lo : jt.hi;
        m.sys->command_joint(jt.id, down ? jt.rest : up);
    }
    return "";
}

std::string Vessel::jump(const dvec3& target) {
    if (in_transit(m_->sys->state())) return "ROUTE_BUSY";
    if (m_->sys->state().route && (m_->sys->state().route->phase == "arrived" || m_->sys->state().route->phase == "dropped")) cancel_route(*m_->sys);
    const std::string why = plan_jump(*m_->sys, target);
    if (why.empty()) parked_ = false;
    return why;
}

// ---- people

Vessel::Seat Vessel::seat(int ci) const {
    const Definition& d = *m_->def;
    const Component& k = d.components[size_t(ci)];
    const auto& t = d.type_of(k);
    Seat s;
    s.helm = t.family == "seat" && k.cap(t, "helm") > 0;
    const glm::dmat3 R = glm::mat3_cast(k.rot);
    if (t.family == "bed") {
        s.feet = k.at + R * dvec3(0, t.size.y, 0);
        s.eyes = s.feet + dvec3(0, 0.35, 0);
    } else {
        s.feet = k.at + R * dvec3(0, 0.05, 0);
        s.eyes = k.at + R * dvec3(0, 1.15, 0.05);
    }
    // Stand up beside it, on the floor of its room, towards the room's middle.
    const int room = k.compartment;
    dvec3 mid = room >= 0 ? d.compartments[size_t(room)].volumes[0].mid() : k.at;
    double floor = room >= 0 ? d.compartments[size_t(room)].volumes[0].min.y : k.at.y;
    dvec3 toward = mid - k.at;
    toward.y = 0;
    const double len = glm::length(toward);
    s.exit = k.at + (len > 1e-6 ? toward / len : dvec3(0, 0, 1)) * (0.5 * std::max(t.size.x, t.size.z) + 0.45);
    s.exit.y = floor + 0.02;
    if (room >= 0) {
        const Box& b = d.compartments[size_t(room)].volumes[0];
        s.exit = glm::clamp(s.exit, b.min + dvec3(0.35, 0, 0.35), b.max - dvec3(0.35, 0, 0.35));
        s.exit.y = floor + 0.02;
    }
    return s;
}

static dvec3 face_normal(const Definition& d, const Opening& o, int room) {
    // Out of `room` through the opening: towards the nearest face of the room's box.
    const Box& b = d.compartments[size_t(room)].volumes[0];
    for (const Box& v : d.compartments[size_t(room)].volumes)
        if (v.contains(o.at, 0.7)) return [&] {
            const double dx0 = std::abs(o.at.x - v.min.x), dx1 = std::abs(v.max.x - o.at.x), dy0 = std::abs(o.at.y - v.min.y), dy1 = std::abs(v.max.y - o.at.y),
                         dz0 = std::abs(o.at.z - v.min.z), dz1 = std::abs(v.max.z - o.at.z);
            const double least = std::min({dx0, dx1, dy0, dy1, dz0, dz1});
            if (least == dx0) return dvec3(-1, 0, 0);
            if (least == dx1) return dvec3(1, 0, 0);
            if (least == dz0) return dvec3(0, 0, -1);
            if (least == dz1) return dvec3(0, 0, 1);
            if (least == dy0) return dvec3(0, -1, 0);
            return dvec3(0, 1, 0);
        }();
    return glm::normalize(o.at - b.mid());
}

static int inner_room(const Opening& o) { return o.between[0] == EXTERIOR ? o.between[1] : o.between[0]; }

dvec3 Vessel::inside_of(int oi) const {
    const Definition& d = *m_->def;
    const Opening& o = d.openings[size_t(oi)];
    const int room = inner_room(o);
    const dvec3 n = face_normal(d, o, room);
    const Box& b = d.compartments[size_t(room)].volumes[0];
    dvec3 p = o.at - n * 0.9;
    p = glm::clamp(p, b.min + dvec3(0.35, 0, 0.35), b.max - dvec3(0.35, 0, 0.35));
    p.y = b.min.y + 0.02;
    for (const Box& v : d.compartments[size_t(room)].volumes) if (v.contains(o.at, 0.7)) p.y = v.min.y + 0.02;
    return p;
}

dvec3 Vessel::outside_of(int oi) const {
    const Definition& d = *m_->def;
    const Opening& o = d.openings[size_t(oi)];
    const int room = inner_room(o);
    dvec3 n = face_normal(d, o, room);
    // Past the hull: through the ship's bounds along the face's way out.
    const Box& all = m_->comp.lod[0].bounds;
    dvec3 p = o.at;
    for (double s = 0.5; s < 60; s += 0.5) {
        p = o.at + n * s;
        if (!all.contains(p, 0.3)) break;
        bool inside = false;
        for (const auto& st : d.structure) inside |= st.box.contains(p, 0.3);
        if (!inside && s > 1) break;
    }
    if (std::abs(n.y) > 0.5) p += dvec3(0, 0, 1.5);   // a roof hatch: step off beside it
    return p;
}

int Vessel::nearest_exterior(const dvec3& local, double reach) const {
    const Definition& d = *m_->def;
    int best = -1;
    double most = reach;
    for (size_t i = 0; i < d.openings.size(); ++i) {
        const Opening& o = d.openings[i];
        if ((o.between[0] != EXTERIOR && o.between[1] != EXTERIOR) || o.passage == "equipment") continue;
        const double dd = std::min(glm::length(outside_of(int(i)) - local), glm::length(o.at - local));
        if (dd < most) most = dd, best = int(i);
    }
    return best;
}

static double open_share(const State& s, const Opening& o) {
    if (o.kind == "stair" || o.kind == "ladder" || o.kind == "lift") return 1;
    auto it = s.openings.find(o.id);
    return it == s.openings.end() ? 0 : it->second.pos;
}

Vessel::Use Vessel::reach(const dvec3& eye, const dvec3& look, bool outside) const {
    const Impl& m = *m_;
    const Definition& d = *m.def;
    const State& st = m.sys->state();
    Use best;
    double nearest = 2.2;
    char text[192];
    if (outside) {
        // What is looked at on the hull first: a part mounted outside, or damage (serviced from the ground); else a door.
        const auto poses = joint_poses(d, st);
        double hit_at = 3.0;
        int part = -1, region = -1;
        for (size_t i = 0; i < d.components.size(); ++i) {
            if (d.components[i].compartment >= 0) continue;
            const Aabb a = posed_box(d, poses, int(i));
            const double t = ray_box(eye, look, {a.min, a.max});
            if (t >= 0 && t < hit_at) hit_at = t, part = int(i);
        }
        for (size_t i = 0; i < d.regions.size(); ++i) {
            const double t = ray_box(eye, look, d.regions[i].box);
            if (t < 0 || t > 3.0) continue;
            bool hole = false, burst = false;
            hole = holed(d, st, d.regions[i]);
            for (int c : d.regions[i].connections) burst |= st.broken.count(d.connections[size_t(c)].id) > 0;
            if (hole || burst) region = int(i), hit_at = std::min(hit_at, t);
        }
        // A door one stands at, nearer than what is looked at, still comes first.
        const int door = nearest_exterior(eye - dvec3(0, 1.6, 0), 3.5);
        const double door_d = door >= 0 ? glm::length(d.openings[size_t(door)].at - eye) : 1e30;
        if (hit_at > door_d) part = region = -1;
        if (region >= 0) {
            const DamageRegion& r = d.regions[size_t(region)];
            bool hole = false, burst = false;
            hole = holed(d, st, r);
            for (int c : r.connections) burst |= st.broken.count(d.connections[size_t(c)].id) > 0;
            best = {Use::Region, region, ""};
            snprintf(text, sizeof text, "%s%s%s   R  %s", r.id.c_str(), hole ? ": breach" : "", burst ? ", lines burst" : "", hole ? "patch the breach (15 min)" : "reconnect (10 min)");
            best.hint = text;
            return best;
        }
        if (part >= 0) {
            const Component& k = d.components[size_t(part)];
            const auto& t = d.type_of(k);
            const auto& p = st.components.at(k.id);
            const bool worn = p.condition < 0.999;
            best = {Use::Part, part, ""};
            snprintf(text, sizeof text, "%s %s: %s, %.0f%%   E  switch %s%s", t.family.c_str(), k.id.c_str(), p.on ? "on" : "off", p.condition * 100, p.on ? "off" : "on",
                     worn ? "   R  replace" : "");
            best.hint = text;
            return best;
        }
        const int oi = door;
        if (oi < 0) return best;
        const Opening& o = d.openings[size_t(oi)];
        best.kind = open_share(st, o) > 0.85 ? Use::Exit : Use::Opening;
        best.index = oi;
        snprintf(text, sizeof text, best.kind == Use::Exit ? "E  go aboard through %s" : "E  open %s from outside", o.id.c_str());
        best.hint = text;
        return best;
    }
    // Cockpit controls: the one whose touch sphere the look passes through first, within arm's length.
    if (m.panel) {
        double at_t = 1.2;
        int pick = -1;
        const int room = room_at(d, eye, 0.3);
        for (size_t i = 0; i < d.controls.size(); ++i) {
            const Control& c = d.controls[i];
            if (c.compartment >= 0 && room >= 0 && c.compartment != room) continue;
            const dvec3 to = c.at - eye;
            const double t = glm::dot(to, look);
            if (t <= 0 || t > at_t) continue;
            const double miss = glm::length(to - look * t);
            if (miss <= std::max(c.reach, 0.012)) at_t = t, pick = int(i);
        }
        if (pick >= 0) {
            const Control& c = d.controls[size_t(pick)];
            const int pos = m.panel->position(st, pick), n = int(c.positions.size());
            const bool guarded = c.kind == "guarded" && !m.panel->guard(st, pick) && pos == c.initial;
            const int next = c.momentary ? (c.initial == 0 ? 1 : 0) : n == 2 ? 1 - pos : c.kind == "rotary" ? (pos + 1) % n : std::min(pos + 1, n - 1);
            if (guarded) snprintf(text, sizeof text, "%s: %s, guarded   E  lift the guard", c.id.c_str(), c.positions[size_t(pos)].c_str());
            else if (c.momentary) snprintf(text, sizeof text, "%s   E  press", c.id.c_str());
            else snprintf(text, sizeof text, "%s: %s   E  %s%s", c.id.c_str(), c.positions[size_t(pos)].c_str(), c.positions[size_t(next)].c_str(),
                          n > 2 ? "   Shift+E  back" : "");
            best = {Use::Control, pick, text};
            return best;
        }
    }
    // Openings: their aperture's middle within reach and looked at.
    for (size_t i = 0; i < d.openings.size(); ++i) {
        const Opening& o = d.openings[i];
        if (o.kind == "stair" || o.passage == "equipment") continue;
        const dvec3 to = o.at - eye;
        const double dd = glm::length(to);
        if (dd > 2.4 || glm::dot(to / std::max(dd, 1e-6), look) < 0.55) continue;
        if (dd < nearest) {
            nearest = dd;
            const bool ext = o.between[0] == EXTERIOR || o.between[1] == EXTERIOR;
            const double share = open_share(st, o);
            best.kind = ext && share > 0.85 ? Use::Exit : Use::Opening;
            best.index = int(i);
            if (best.kind == Use::Exit) snprintf(text, sizeof text, "E  step outside through %s", o.id.c_str());
            else if (o.kind == "lift") snprintf(text, sizeof text, "%s (always open)", o.id.c_str());
            else snprintf(text, sizeof text, "E  %s %s%s", share > 0.5 ? "shut" : "open", o.id.c_str(), share > 0.02 && share < 0.98 ? " (moving)" : "");
            best.hint = text;
        }
    }
    // Parts: the first box the look meets, within reach.
    const auto poses = joint_poses(d, st);
    double hit_at = 2.6;
    int part = -1;
    for (size_t i = 0; i < d.components.size(); ++i) {
        const Aabb a = posed_box(d, poses, int(i));
        const double t = ray_box(eye, look, {a.min, a.max});
        if (t >= 0 && t < hit_at) hit_at = t, part = int(i);
    }
    if (part >= 0 && hit_at < nearest + 0.3) {
        const Component& k = d.components[size_t(part)];
        const auto& t = d.type_of(k);
        const auto& p = st.components.at(k.id);
        const auto& sp = m.sys->snapshot().parts[size_t(part)];
        best = {};
        best.index = part;
        if (t.family == "seat") best.kind = Use::Seat, snprintf(text, sizeof text, "E  sit %s", k.cap(t, "helm") > 0 ? "at the helm" : "down");
        else if (t.family == "bed") best.kind = Use::Bed, snprintf(text, sizeof text, "E  sleep (until arrival, at most 8 h)");
        else {
            best.kind = Use::Part;
            const bool worn = p.condition < 0.999;
            snprintf(text, sizeof text, "%s %s: %s, %.0f%%, %.0f K%s   E  switch %s%s%s", t.family.c_str(), k.id.c_str(), !p.on ? "off" : sp.working ? "working" : "not working",
                     p.condition * 100, p.temp_k, sp.repairing ? ", nanotech repairing" : "", p.on ? "off" : "on", worn ? "   R  replace" : "",
                     worn && t.service.replace_s > 0 ? (" (" + std::to_string(int(t.service.replace_s / 60)) + " min)").c_str() : "");
        }
        best.hint = text;
    }
    // Damage: a region with a hole or broken connections where one looks, inside the room.
    for (size_t i = 0; i < d.regions.size(); ++i) {
        const DamageRegion& r = d.regions[i];
        const double t = ray_box(eye, look, r.box);
        if (t < 0 || t > 3) continue;
        bool hole = false, burst = false;
        hole = holed(d, st, r);
        for (int c : r.connections) burst |= st.broken.count(d.connections[size_t(c)].id) > 0;
        if (!hole && !burst) continue;
        best = {Use::Region, int(i), ""};
        snprintf(text, sizeof text, "%s%s%s   R  %s", r.id.c_str(), hole ? ": breach" : "", burst ? ", lines burst" : "", hole ? "patch the breach (15 min)" : "reconnect (10 min)");
        best.hint = text;
        break;
    }
    return best;
}

std::string Vessel::use(const Use& u) {
    Impl& m = *m_;
    const Definition& d = *m.def;
    if (u.kind == Use::Opening || u.kind == Use::Exit) {
        const Opening& o = d.openings[size_t(u.index)];
        const double share = open_share(m.sys->state(), o);
        const std::string why = m.sys->command(o.id, share < 0.5);
        if (why == "EQUALIZE" && o.kind == "airlock_door") {
            // Cycle the lock: shut its other doors, then this one opens through its valve.
            const int lock = o.between[0] != EXTERIOR && d.compartments[size_t(o.between[0])].kind == "airlock" ? o.between[0] : o.between[1];
            std::string shut;
            for (const Opening& other : d.openings)
                if (&other != &o && (other.between[0] == lock || other.between[1] == lock) && open_share(m.sys->state(), other) > 0.02)
                    m.sys->command(other.id, false), shut += (shut.empty() ? "" : ", ") + other.id;
            m.cycling = o.id;
            return o.id + ": cycling the airlock" + (shut.empty() ? "" : " (" + shut + " shutting first)");
        }
        if (why == "EQUALIZE") {
            // Not an airlock: the interlock holds until asked twice; then the room equalises through the opening.
            if (m.confirm == o.id) {
                m.confirm.clear();
                m.sys->command(o.id, true, true);
                return o.id + ": equalising and opening (the interlock overridden)";
            }
            m.confirm = o.id;
            const int room = o.between[0] == EXTERIOR ? o.between[1] : o.between[0];
            const auto& rooms = m.sys->snapshot().rooms;
            const double inside = room >= 0 && size_t(room) < rooms.size() ? rooms[size_t(room)].pressure_pa : 0;
            char t[200];
            snprintf(t, sizeof t, "%s: interlock, %.0f kPa inside against %.0f outside: use again to equalise and open", o.id.c_str(), inside / 1e3, m.env.pressure_pa / 1e3);
            return t;
        }
        m.confirm.clear();
        if (!why.empty()) return o.id + ": " + why;
        return o.id + (share < 0.5 ? " opening" : " shutting");
    }
    if (u.kind == Use::Control && m.panel) return m.panel->operate(*m.sys, m.flight, u.index, u.dir);
    if (u.kind == Use::Part) {
        const Component& k = d.components[size_t(u.index)];
        if (m.panel && m.panel->owner(u.index) >= 0)   // worked from its switch, not by hand at the part
            return k.id + " is switched from the cockpit (" + d.controls[size_t(m.panel->owner(u.index))].id + ")";
        const bool on = m.sys->state().components.at(k.id).on;
        const std::string why = m.sys->set_on(k.id, !on);
        return why.empty() ? k.id + (on ? " switched off" : " switched on") : k.id + ": " + why;
    }
    return "";
}

std::string Vessel::repair(const Use& u, double& worked) {
    Impl& m = *m_;
    const Definition& d = *m.def;
    worked = 0;
    if (u.kind == Use::Part) {
        const Component& k = d.components[size_t(u.index)];
        const auto& p = m.sys->state().components.at(k.id);
        if (p.condition >= 0.999) return k.id + " needs no repair";
        const std::string serial = k.id + "-r" + std::to_string(int(m.sys->state().time_s));
        const std::string why = m.sys->replace(k.id, serial);
        if (!why.empty()) return k.id + ": " + why;
        worked = d.type_of(k).service.replace_s;
        return k.id + " replaced (serial " + serial + ")";
    }
    if (u.kind == Use::Region) {
        const DamageRegion& r = d.regions[size_t(u.index)];
        DamageTuning t;
        if (holed(d, m.sys->state(), r)) {
            const std::string why = patch(*m.sys, r.id, t);
            if (why.empty()) worked = t.patch_s;
            return why.empty() ? r.id + ": breach patched" : r.id + ": " + why;
        }
        int fixed = 0;
        for (int c : r.connections)
            if (reconnect(*m.sys, d.connections[size_t(c)].id).empty()) ++fixed;
        worked = fixed * t.reconnect_s;
        return r.id + ": " + std::to_string(fixed) + " connections restored";
    }
    return "";
}

std::string Vessel::hit(const dvec3& at, double energy) {
    const ImpactReport r = impact(*m_->sys, {"kinetic", at, energy, ""});
    if (!r.code.empty()) return "hit: " + r.code;
    char text[256];
    snprintf(text, sizeof text, "hit %s: %s%s, %zu parts, %zu lines", r.region.c_str(), r.penetrated ? "through the structure" : "absorbed",
             r.hole_m2 > 0 ? (", hole " + std::to_string(r.hole_m2).substr(0, 6) + " m2").c_str() : "", r.parts_hit.size(), r.connections_broken.size());
    return text;
}

double Vessel::sleep(const World& w, double seconds, std::string& why) {
    Impl& m = *m_;
    const auto& route = m.sys->state().route;
    const bool underway = route && (route->phase == "spool" || route->phase == "transit" || route->phase == "cruise");
    // Coasting out of the air with the engines quiet (an orbit, a drift) is safe to sleep through as well.
    const bool coasting = w.air(m.motion().pos) < 1e-9 && contacts_ == 0 && (!piloted || helm.throttle < 0.01);
    if (!parked_ && !underway && !coasting) {
        why = "not while the ship flies under power or in the air without a route or a berth: land, coast or set a jump first";
        return 0;
    }
    why.clear();
    return pass(w, seconds);
}

double Vessel::pass(const World& w, double seconds) {
    Impl& m = *m_;
    double slept = 0;
    Controls idle;
    while (slept < seconds) {
        const bool going = m.sys->state().route && m.sys->state().route->phase != "arrived" && m.sys->state().route->phase != "dropped";
        const double chunk = std::min(going || !parked_ ? 0.25 : 60.0, seconds - slept);
        m.sys->advance(chunk, idle, m.env);
        cycle(*m.sys, *m.def, m.cycling);
        std::string a = going ? travel(*m.sys, chunk) : "";
        if (!parked_) {
            // Free flight goes on while one sleeps: gravity (and drag) on coarse steps; a jump moves the ship itself.
            State::Motion& mo = m.motion();
            m.air.gravity = w.gravity(mo.pos);
            m.air.density = w.air(mo.pos);
            integrate(mo, forces(*m.sys, mo, m.air, idle), chunk, !in_transit(m.sys->state()));
        }
        slept += chunk;
        if (!a.empty()) {
            m.arrival = a;
            break;
        }
    }
    m.was = m.motion();
    return slept;
}

// ---- pictures

std::vector<VesselPiece> Vessel::pieces(const dvec3& eye_world, double fov_y, double screen_h, double between) const {
    const Impl& m = *m_;
    const Definition& d = *m.def;
    const State& st = m.sys->state();
    const ShipFrame fr = frame_between(between);
    const dvec3 eye = fr.to_local(eye_world);
    const View v = visible(d, st, eye, 6);
    const std::vector<Draw> draws = select_lod(d, m.comp, v, eye, fov_y, screen_h);
    std::vector<VesselPiece> out;
    std::set<std::string> sets;
    DrawStats ds;
    ds.exterior = v.exterior;
    ds.eye_room = v.eye_room >= 0 ? d.compartments[size_t(v.eye_room)].id : "outside";
    const bool lamps = m.sys->snapshot().served_w > 0 || m.sys->snapshot().battery_w > 0;
    const float glow = lamps ? 1.0f : 0.06f;   // a dark ship is dark: emergency glow only
    const auto poses = joint_poses(d, st);
    // A piece whose mesh the definition binds to a joint (assets[].joint) turns with it about its own origin.
    auto bound = [&](const std::string& file, dvec3& at, dquat& rot) {
        const auto j = m.joint_of.find(file);
        if (j == m.joint_of.end()) return;
        const Pose& p = poses[size_t(j->second)];
        at = p.apply(at), rot = p.rot * rot;
    };
    auto put = [&](const std::string& file, const std::string& key, const dvec3& local, const dquat& rot0, float g, bool req) {
        if (file.empty()) return;
        const auto o = m.offsets.find(file);
        dquat rot = rot0;
        dvec3 at = o == m.offsets.end() ? local : local + rot * o->second;
        bound(file, at, rot);
        out.push_back({file, key_of(key), fr.to_world(at), fr.rot * rot, g, req});
        sets.insert(file);
        ds.required += req;
    };
    // A shared mesh at an asset's own place (definition assets[].at, rot), posed by its joint: switch levers, needles.
    auto instance = [&](int ai, const std::string& file, float g, bool req, bool held) {
        const AssetRef& a = d.assets[size_t(ai)];
        dvec3 at = a.at;
        dquat rot = a.rot;
        if (a.joint >= 0) at = poses[size_t(a.joint)].apply(at), rot = poses[size_t(a.joint)].rot * rot;
        VesselPiece p{file, key_of("inst:" + a.id), fr.to_world(at), fr.rot * rot, g, req};
        p.hold = held;
        out.push_back(p);
        if (!held) sets.insert(file), ds.required += req;
    };
    auto part = [&](int ci, float g, bool req) {
        const Component& k = d.components[size_t(ci)];
        auto it = m.types.find(d.types[size_t(k.type)].id);
        if (it == m.types.end()) return;
        const Pose p = part_pose(d, poses, ci);
        put(it->second, "part:" + k.id, p.apply(k.at), p.rot * k.rot, g, req);
    };
    std::set<int> proxies;
    for (const Draw& x : draws) if (x.proxy) proxies.insert(x.node);
    ds.proxies = proxies.size();
    if (v.exterior) {
        const bool near = dist(m.comp.lod[0].bounds, eye) < 30;
        if (proxies.count(0)) {
            if (auto it = m.standins.find(m.comp.lod[0].id); it != m.standins.end())
                for (const auto& f : it->second) put(f, "standin:" + f, dvec3(0), dquat(1, 0, 0, 0), 0, false);
        } else {
            for (const auto& f : m.whole) put(f, "whole:" + f, dvec3(0), dquat(1, 0, 0, 0), 0, near);
            for (int n : m.comp.lod[0].children) {
                const LodNode& node = m.comp.lod[size_t(n)];
                if (proxies.count(n)) {
                    if (!m.whole.empty()) continue;
                    if (auto it = m.standins.find(node.id); it != m.standins.end())
                        for (const auto& f : it->second) put(f, "standin:" + f, dvec3(0), dquat(1, 0, 0, 0), 0, false);
                } else if (auto it = m.exterior.find(node.id); it != m.exterior.end() && m.whole.empty()) {
                    for (const auto& f : it->second) put(f, "exterior:" + f, dvec3(0), dquat(1, 0, 0, 0), 0, near && dist(node.bounds, eye) < 30);
                }
            }
        }
        for (const Draw& x : draws)
            if (!x.proxy)   // required by their own distance: on a 400 m hull most of them are far
                for (int ci : m.comp.lod[size_t(x.node)].parts) part(ci, 0, near && glm::length(d.components[size_t(ci)].at - eye) < 30);
    }
    // Rooms the eye sees through open portals, with what is in them and the leaves of their openings.
    std::set<int> rooms(v.rooms.begin(), v.rooms.end());
    // A glazed room (an opening of it is glazed) is lit by the world through its glass; the lighting parts in it
    // (furnishings whose use is "lighting", working) add their lamps. Other rooms keep the cabin-lamp model.
    auto room_glow = [&](int r) {
        bool glazed = false;
        for (const auto& o : d.openings) glazed |= o.glazed && (o.between[0] == r || o.between[1] == r);
        if (!glazed) return glow;
        float lit = 0;
        const auto& sn = m.sys->snapshot();
        for (size_t ci = 0; ci < d.components.size(); ++ci) {
            const auto& t = d.type_of(d.components[ci]);
            if (d.components[ci].compartment == r && t.family == "furnishing" && t.tags.count("use") && t.tags.at("use") == "lighting" &&
                ci < sn.parts.size() && sn.parts[ci].working)
                lit += 0.3f;
        }
        return -std::min(lit, 1.0f) - 1e-4f;   // never 0: 0 would read as outside
    };
    for (int r : v.rooms) {
        const auto& room = d.compartments[size_t(r)];
        const float glow = room_glow(r);
        double dd = 1e30;
        for (const Box& b : room.volumes) dd = std::min(dd, dist(b, eye));
        const bool req = dd <= 30;
        if (auto it = m.rooms.find(room.id); it != m.rooms.end())
            for (const auto& f : it->second) put(f, "room:" + room.id + ":" + f, dvec3(0), dquat(1, 0, 0, 0), glow, req);
        if (auto it = m.instances.find(room.id); it != m.instances.end())
            for (const auto& [ai, f] : it->second) instance(ai, f, glow, req, false);
        for (size_t ci = 0; ci < d.components.size(); ++ci)
            if (d.components[ci].compartment == r) part(int(ci), glow, req);
    }
    ds.rooms = v.rooms.size();
    for (const auto& [oid, leaf] : m.leaves) {
        const int oi = d.find("opening", oid);
        if (oi < 0) continue;
        const Opening& o = d.openings[size_t(oi)];
        const bool seen = rooms.count(o.between[0]) || rooms.count(o.between[1]) ||
                          (v.exterior && !proxies.count(0) && (o.between[0] == EXTERIOR || o.between[1] == EXTERIOR));
        const double share = open_share(st, o);
        if (!seen || share > 0.97) continue;
        // Slides aside along its wider horizontal side as it opens.
        const dvec3 size = leaf.box.size();
        const dvec3 aside = size.x >= size.z ? dvec3(size.x, 0, 0) : dvec3(0, 0, size.z);
        const bool inside = v.eye_room >= 0;
        put(leaf.file, "leaf:" + oid, leaf.box.mid() + aside * share, dquat(1, 0, 0, 0), inside ? glow : 0, dist(leaf.box, eye) < 30);
    }
    ds.pieces = out.size();
    ds.sets = sets.size();
    if (dist(m.comp.lod[0].bounds, eye) < HOLD_M) {
        // Everything else, held: rooms and their parts, plating, stand-ins and leaves (shut), at their places.
        std::set<uint32_t> shown;
        for (const auto& p : out) shown.insert(p.key);
        const size_t first = out.size();
        auto hold = [&](const std::string& file, const std::string& key, const dvec3& local, const dquat& rot0) {
            if (file.empty() || shown.count(key_of(key))) return;
            const auto o = m.offsets.find(file);
            dquat rot = rot0;
            dvec3 at = o == m.offsets.end() ? local : local + rot * o->second;
            bound(file, at, rot);
            VesselPiece p{file, key_of(key), fr.to_world(at), fr.rot * rot, 0, false};
            p.hold = true;
            out.push_back(p);
        };
        for (const auto& room : d.compartments)
            if (auto it = m.rooms.find(room.id); it != m.rooms.end())
                for (const auto& f : it->second) hold(f, "room:" + room.id + ":" + f, dvec3(0), dquat(1, 0, 0, 0));
        for (const auto& [room, list] : m.instances)
            for (const auto& [ai, f] : list)
                if (!shown.count(key_of("inst:" + d.assets[size_t(ai)].id))) instance(ai, f, 0, false, true);
        for (size_t ci = 0; ci < d.components.size(); ++ci) {
            const Component& k = d.components[ci];
            auto it = m.types.find(d.types[size_t(k.type)].id);
            if (it == m.types.end()) continue;
            const Pose p = part_pose(d, poses, int(ci));
            hold(it->second, "part:" + k.id, p.apply(k.at), p.rot * k.rot);
        }
        for (const auto& [node, files] : m.exterior) for (const auto& f : files) hold(f, "exterior:" + f, dvec3(0), dquat(1, 0, 0, 0));
        for (const auto& [node, files] : m.standins) for (const auto& f : files) hold(f, "standin:" + f, dvec3(0), dquat(1, 0, 0, 0));
        for (const auto& f : m.whole) hold(f, "whole:" + f, dvec3(0), dquat(1, 0, 0, 0));
        for (const auto& [oid, leaf] : m.leaves) hold(leaf.file, "leaf:" + oid, leaf.box.mid(), dquat(1, 0, 0, 0));
        ds.held = out.size() - first;
    }
    drawn = ds;
    return out;
}

std::vector<VesselFlame> Vessel::flames(double between) const {
    const Definition& d = *m_->def;
    const Snapshot& sn = m_->sys->snapshot();
    const ShipFrame fr = frame_between(between);
    std::vector<VesselFlame> out;
    const auto poses = joint_poses(d, m_->sys->state());
    for (size_t i = 0; i < d.components.size() && i < sn.parts.size(); ++i) {
        const auto& t = d.type_of(d.components[i]);
        if (t.family != "thruster" || sn.parts[i].force == dvec3(0)) continue;
        const double most = d.components[i].cap(t, "thrust_n", 1);
        const double burn = std::clamp(glm::length(sn.parts[i].force) / most, 0.0, 1.0);
        if (burn < 0.02) continue;
        const dvec3 push = glm::normalize(sn.parts[i].force);
        const Component& k = d.components[i];
        const Pose p = part_pose(d, poses, int(i));
        const double wide = 0.35 * std::min(t.size.x, t.size.y), length = wide * (2 + 7 * burn);
        const dvec3 nozzle = p.apply(k.at + glm::mat3_cast(k.rot) * dvec3(0, 0.5 * t.size.y, 0)) - push * (0.5 * t.size.z);
        out.push_back({fr.to_world(nozzle - push * length * 0.8), fr.rot * dquat(dvec3(0, 0, 1), glm::normalize(-push + dvec3(0, 0, 1e-6))),
                       glm::vec3(float(wide), float(wide), float(length)), burn});
    }
    return out;
}

std::vector<VesselMark> Vessel::marks(double between) const {
    const Definition& d = *m_->def;
    const State& st = m_->sys->state();
    const Snapshot& sn = m_->sys->snapshot();
    const ShipFrame fr = frame_between(between);
    const Box hull = m_->comp.lod[0].bounds;
    std::vector<VesselMark> out;
    for (const RegionView& r : damage_view(*m_->sys)) {
        const auto it = std::find_if(d.regions.begin(), d.regions.end(), [&](const DamageRegion& g) { return g.id == r.id; });
        if (it == d.regions.end()) continue;
        const Box& b = it->box;
        // The face of the region that lies on the hull: the one facing away from its room (or, with no room, the one
        // nearest the ship's outer bounds), pushed out to the outside of the structure there.
        int axis = 0, side = 1;
        if (it->compartment >= 0) {
            // The side where the region reaches furthest out of its room's volume.
            const Box& vol = d.compartments[size_t(it->compartment)].volumes[0];
            double most = -1e30;
            for (int a = 0; a < 3; ++a)
                for (int sd : {-1, 1}) {
                    const double out = sd > 0 ? b.max[a] - vol.max[a] : vol.min[a] - b.min[a];
                    if (out > most) most = out, axis = a, side = sd;
                }
        } else {
            double best = 1e30;
            for (int a = 0; a < 3; ++a)
                for (int sd : {-1, 1}) {
                    const double gap = sd > 0 ? hull.max[a] - b.max[a] : b.min[a] - hull.min[a];
                    if (gap < best) best = gap, axis = a, side = sd;
                }
        }
        dvec3 n(0);
        n[axis] = side;
        dvec3 at = b.mid();
        at[axis] = side > 0 ? b.max[axis] : b.min[axis];
        const double inner = at[axis];
        // The room's own wall on that side, where the marks show from inside (a little into the room).
        double wall = inner;
        if (it->compartment >= 0) {
            const Box& vol = d.compartments[size_t(it->compartment)].volumes[0];
            wall = side > 0 ? vol.max[axis] : vol.min[axis];
        }
        for (const StructureMass& sm : d.structure) {   // the outer skin over the region's middle
            bool over = true;
            for (int a = 0; a < 3; ++a) over &= a == axis || (b.mid()[a] >= sm.box.min[a] && b.mid()[a] <= sm.box.max[a]);
            if (!over) continue;
            const double skin = side > 0 ? sm.box.max[axis] : sm.box.min[axis];
            if ((skin - at[axis]) * side > 0 && std::abs(skin - inner) < 3) at[axis] = skin;
        }
        const dvec3 size = b.size();
        const int u = (axis + 1) % 3, v = (axis + 2) % 3;
        const dquat face = dquat(dvec3(0, 0, 1), n);
        const dquat rot = fr.rot * face;
        const double structure = r.integrity.size() > 1 ? r.integrity[1] : 1;
        auto put = [&](VesselMark::Kind k, double half_w, double half_h, double depth, double off, double strength) {
            out.push_back({k, fr.to_world(at + n * off), rot, glm::vec3(float(half_w), float(half_h), float(depth)), strength});
        };
        const double across = 0.5 * std::min(size[u], size[v]);
        if (r.scorch > 0.05) put(VesselMark::Scorch, std::min(across, 0.5 * size[u]), std::min(across, 0.5 * size[v]) , 0.004, 0.012, r.scorch);
        if (r.hole) {
            const double half = std::clamp(0.5 * std::sqrt(r.hole_m2), 0.05, across);
            put(VesselMark::Hole, half, half, 0.02, 0.02, 1);
            put(VesselMark::Hole, half, half, 0.02, (wall - at[axis]) * side - 0.04, 1);   // and from inside
            const int room = it->compartment;
            if (room >= 0 && size_t(room) < sn.rooms.size() && sn.rooms[size_t(room)].pressure_pa > 500) {
                const double p = std::min(1.0, sn.rooms[size_t(room)].pressure_pa / 101325);
                out.push_back({VesselMark::Vent, fr.to_world(at + n * (0.6 + 1.6 * p)), rot, glm::vec3(float(half), float(half), float(0.6 + 1.6 * p)), p});
            }
        } else if (structure < 0.999 && structure > 0) {
            const double half = std::min(across, 0.6);
            put(VesselMark::Patch, half, half, 0.01, 0.015, 1);
            put(VesselMark::Patch, half, half, 0.01, (wall - at[axis]) * side - 0.035, 1);
        }
    }
    for (size_t i = 0; i < d.components.size() && i < sn.parts.size(); ++i) {
        const auto c = st.components.find(d.components[i].id);
        if (c == st.components.end() || c->second.condition > 0) continue;
        const auto& t = d.type_of(d.components[i]);
        out.push_back({VesselMark::Fault, fr.to_world(d.components[i].at + dvec3(0, t.size.y + 0.08, 0)), fr.rot, glm::vec3(0.06f), 1});
    }
    return out;
}

// ---- saves

std::string Vessel::save() const { return craft::save(m_->sys->state()); }

bool Vessel::restore(const std::string& text, std::string& why) {
    std::vector<Diagnostic> diags;
    auto s = read_state(*m_->def, text, &diags);
    if (!s || !s->motion) {
        why = diags.empty() ? "no motion in the saved state" : diags[0].code + " " + diags[0].message;
        return false;
    }
    m_->sys = std::make_unique<Systems>(*m_->def, std::move(*s));   // its snapshot comes with the next step
    m_->was = m_->motion();
    parked_ = glm::length(m_->motion().vel) < 0.05 && !in_transit(m_->sys->state());
    contacts_ = parked_ ? 4 : 0;
    m_->body->sync(m_->sys->state());
    return true;
}
