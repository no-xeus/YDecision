#include "joints.h"
#include "network.h"
#include "systems.h"

#include <algorithm>
#include <cmath>

namespace craft {

namespace {
constexpr double DEG = 3.14159265358979323846 / 180;
// Test presets for work by hand.
constexpr double HAND_DEG_S = 45, HAND_M_S = 0.4, HAND_NM = 150, HAND_N = 250;

bool hinge(const Joint& j) { return j.kind == "hinge"; }
double far_limit(const Joint& j) { return std::abs(j.hi - j.rest) >= std::abs(j.lo - j.rest) ? j.hi : j.lo; }
Aabb transform(const Aabb& b, const Pose& p) {
    Aabb o{dvec3(1e300), dvec3(-1e300)};
    for (int i = 0; i < 8; ++i) {
        const dvec3 c((i & 1) ? b.max.x : b.min.x, (i & 2) ? b.max.y : b.min.y, (i & 4) ? b.max.z : b.min.z);
        const dvec3 q = p.apply(c);
        o.min = glm::min(o.min, q), o.max = glm::max(o.max, q);
    }
    return o;
}
bool overlap(const Aabb& a, const Aabb& b, double slack = 0.01) {
    return glm::all(glm::lessThan(a.min + slack, b.max)) && glm::all(glm::lessThan(b.min + slack, a.max));
}
Aabb cargo_box(const State::Cargo& c) { return {c.at - dvec3(0.3, 0, 0.3), c.at + dvec3(0.3, 0.6, 0.3)}; }   // test preset: 0.6 m crate
}  // namespace

double scheduled(const Joint& f, double x) {
    const auto& t = f.schedule;
    if (t.empty()) return f.rest;
    if (x <= t.front().x) return t.front().y;
    for (size_t i = 1; i < t.size(); ++i)
        if (x <= t[i].x) {
            const double w = t[i].x - t[i - 1].x;
            return w > 0 ? t[i - 1].y + (t[i].y - t[i - 1].y) * (x - t[i - 1].x) / w : t[i].y;
        }
    return t.back().y;
}
double follow_tolerance(const Joint& j) { return j.tolerance > 0 ? j.tolerance : hinge(j) ? 2.0 : 0.01; }

double joint_value(const Joint& j, double share) { return j.rest + (far_limit(j) - j.rest) * std::clamp(share, 0.0, 1.0); }
double open_share(const Joint& j, double v) {
    const double span = far_limit(j) - j.rest;
    return std::abs(span) < 1e-12 ? 0 : std::clamp((v - j.rest) / span, 0.0, 1.0);
}

std::vector<Pose> joint_poses(const Definition& d, const State& s) {
    std::vector<Pose> p(d.joints.size());
    std::vector<char> done(d.joints.size(), 0);
    // Parents first; definitions validate references, a cycle would just stop at the depth bound.
    for (int pass = 0; pass < int(d.joints.size()) + 1; ++pass)
        for (size_t i = 0; i < d.joints.size(); ++i) {
            const Joint& j = d.joints[i];
            if (done[i] || (j.parent >= 0 && !done[size_t(j.parent)])) continue;
            const auto it = s.joints.find(j.id);
            const double v = (it == s.joints.end() ? j.rest : it->second) - j.rest;
            const dvec3 axis = glm::length(j.axis) > 0 ? glm::normalize(j.axis) : dvec3(0, 1, 0);
            Pose local;
            if (hinge(j)) local.rot = glm::angleAxis(v * DEG, axis), local.origin = j.at - local.rot * j.at;
            else local.origin = axis * v;
            const Pose parent = j.parent >= 0 ? p[size_t(j.parent)] : Pose{};
            p[i] = {parent.apply(local.origin), parent.rot * local.rot};
            done[i] = 1;
        }
    return p;
}

Pose part_pose(const Definition& d, const std::vector<Pose>& poses, int c) {
    const int j = d.components[size_t(c)].joint;
    return j >= 0 ? poses[size_t(j)] : Pose{};
}
Aabb posed_box(const Definition& d, const std::vector<Pose>& poses, int c) { return transform(aabb(d, d.components[size_t(c)]), part_pose(d, poses, c)); }

bool moves_with(const Definition& d, int c, int j) {
    for (int k = d.components[size_t(c)].joint; k >= 0; k = d.joints[size_t(k)].parent)
        if (k == j) return true;
    return false;
}

Drive drive(const Definition& d, const State& s, const Snapshot& sn, int j, bool manual_ok) {
    const Joint& jt = d.joints[size_t(j)];
    int k = jt.actuator;
    if (k < 0)
        for (const auto& o : d.openings) if (o.joint == j && o.drive >= 0) k = o.drive;
    Drive r;
    if (k < 0) {
        r.ok = manual_ok, r.why = "MANUAL";
        r.rate = hinge(jt) ? HAND_DEG_S : HAND_M_S, r.capacity = hinge(jt) ? HAND_NM : HAND_N;
        return r;
    }
    const Component& a = d.components[size_t(k)];
    const ComponentType& t = d.type_of(a);
    const double cond = s.components.at(a.id).condition;
    if (t.family != "actuator") { r.why = "JOINT_ACTUATOR"; return r; }
    if (cond <= 0 || !s.components.at(a.id).on) { r.why = "ACTUATOR_FAILED"; return r; }
    const std::string kind = t.tags.count("drive") ? t.tags.at("drive") : "electric";
    if (kind == "electric" && (sn.parts.size() <= size_t(k) || !sn.parts[size_t(k)].powered)) { r.why = "NO_ACTUATOR_POWER"; return r; }
    if (kind == "hydraulic") {
        Cut cut;
        for (size_t i = 0; i < d.components.size(); ++i)
            if (s.components.at(d.components[i].id).condition <= 0 || !s.components.at(d.components[i].id).on) cut.components.insert(int(i));
        for (const auto& b : s.broken) cut.connections.insert(d.find("connection", b));
        bool fed = false;
        for (int p : reach(d, k, "hydraulic", cut))
            fed |= d.type_of(d.components[size_t(p)]).family == "hydraulic_pump" && sn.parts.size() > size_t(p) && sn.parts[size_t(p)].working;
        if (!fed) { r.why = "NO_HYDRAULICS"; return r; }
    }
    if (kind == "manual" && !manual_ok) { r.why = "MANUAL"; return r; }
    r.ok = true;
    r.rate = a.cap(t, "speed", hinge(jt) ? 30 : 0.3) * cond;
    r.capacity = a.cap(t, hinge(jt) ? "torque_nm" : "force_n", 0) * cond;
    return r;
}

double load(const Definition& d, const State& s, int j, double v, const dvec3& g) {
    State at = s;
    at.joints[d.joints[size_t(j)].id] = v;
    const auto poses = joint_poses(d, at);
    const Joint& jt = d.joints[size_t(j)];
    const Pose& pj = poses[size_t(j)];
    const dvec3 axis = glm::normalize(pj.rot * jt.axis), pivot = jt.parent >= 0 ? poses[size_t(jt.parent)].apply(jt.at) : jt.at;
    double x = 0;
    for (size_t c = 0; c < d.components.size(); ++c) {
        if (!moves_with(d, int(c), j) || s.components.at(d.components[c].id).serial.empty()) continue;
        const Aabb b = posed_box(d, poses, int(c));
        const dvec3 F = d.type_of(d.components[c]).mass_kg * g, mid = 0.5 * (b.min + b.max);
        x += hinge(jt) ? glm::dot(glm::cross(mid - pivot, F), axis) : glm::dot(F, axis);
    }
    return std::abs(x);
}

double potential(const Definition& d, const State& s, int j, double v, const dvec3& g) {
    State at = s;
    at.joints[d.joints[size_t(j)].id] = v;
    const auto poses = joint_poses(d, at);
    double e = 0;
    for (size_t c = 0; c < d.components.size(); ++c) {
        if (!moves_with(d, int(c), j) || s.components.at(d.components[c].id).serial.empty()) continue;
        const Aabb b = posed_box(d, poses, int(c));
        e -= d.type_of(d.components[c]).mass_kg * glm::dot(g, 0.5 * (b.min + b.max));
    }
    return e;
}

std::string obstruction(const Definition& d, const State& s, int j, double v, const std::vector<Obstacle>& extra) {
    State at = s;
    at.joints[d.joints[size_t(j)].id] = v;
    const auto poses = joint_poses(d, at);
    std::vector<int> moving, fixed;
    for (size_t c = 0; c < d.components.size(); ++c) {
        if (s.components.at(d.components[c].id).serial.empty()) continue;   // removed
        (moves_with(d, int(c), j) ? moving : fixed).push_back(int(c));
    }
    for (int m : moving) {
        const Aabb b = posed_box(d, poses, m);
        for (int f : fixed) if (overlap(b, posed_box(d, poses, f))) return d.components[size_t(f)].id;
        for (const auto& c : s.cargo) if (overlap(b, cargo_box(c))) return c.id;
        for (const auto& o : extra) if (overlap(b, o.box)) return o.id;
    }
    return "";
}

std::string in_doorway(const Definition& d, const State& s, int k, const std::vector<Obstacle>& extra) {
    const Opening& o = d.openings[size_t(k)];
    // The aperture as a box of the opening's width on both horizontal axes (orientation-free, conservative).
    const Aabb a{o.at - dvec3(0.5 * o.width, 0.5 * o.height, 0.5 * o.width), o.at + dvec3(0.5 * o.width, 0.5 * o.height, 0.5 * o.width)};
    for (const auto& c : s.cargo) if (overlap(a, cargo_box(c))) return c.id;
    for (const auto& x : extra) if (overlap(a, x.box)) return x.id;
    return "";
}

Removal removal(const Definition& d, const State& s, int c) {
    Removal r;
    const Component& k = d.components[size_t(c)];
    if (k.compartment < 0) { r.ok = true; return r; }   // outside: reached from outside
    dvec3 sz = d.type_of(k).size;
    std::sort(&sz.x, &sz.x + 3);
    const glm::dvec2 section(sz.x, sz.y);                 // carried lengthwise
    auto way = route(d, k.compartment, EXTERIOR, nullptr, &section);
    if (!way) { r.code = "REMOVAL_PATH"; return r; }
    for (int o : way->openings) {
        r.openings.push_back(d.openings[size_t(o)].id);
        auto it = s.openings.find(d.openings[size_t(o)].id);
        if (r.blocked_by.empty() && it != s.openings.end() && it->second.pos < 0.99) r.blocked_by = d.openings[size_t(o)].id;
    }
    if (!r.blocked_by.empty()) { r.code = "REMOVAL_SHUT"; return r; }
    r.ok = true;
    return r;
}

double control_target(const Joint& j, double command) {
    return std::clamp(j.rest + j.gain * std::clamp(command, -1.0, 1.0), j.lo, j.hi);
}

bool controlled(const Definition& d, int component) {
    for (int j = d.components[size_t(component)].joint; j >= 0; j = d.joints[size_t(j)].parent)
        if (!d.joints[size_t(j)].control.empty()) return true;
    return false;
}

namespace {
// Torque (ship axes, about the centre of mass) and lift change from moving joint j from rest to `to`, all else at rest,
// in level forward flight (air from ahead): flat lifting surfaces, lift change along each surface's normal.
void control_effect(const Definition& d, int j, double to, dvec3& torque, double& lift) {
    State s;
    for (const auto& c : d.components) s.components[c.id].serial = c.id;
    const auto rest = joint_poses(d, s);
    s.joints[d.joints[size_t(j)].id] = to;
    const auto moved = joint_poses(d, s);
    const dvec3 com = mass_properties(d).com, uh(0, 0, 1);
    torque = dvec3(0), lift = 0;
    for (size_t i = 0; i < d.components.size(); ++i) {
        const Component& k = d.components[i];
        const ComponentType& ty = d.type_of(k);
        if (ty.family != "aero_surface" || !moves_with(d, int(i), j)) continue;
        const dvec3 n(k.cap(ty, "normal.x"), k.cap(ty, "normal.y"), k.cap(ty, "normal.z"));
        if (glm::length(n) < 1e-9) continue;
        const Pose a = part_pose(d, rest, int(i)), b = part_pose(d, moved, int(i));
        const dvec3 n0 = glm::normalize(glm::mat3_cast(a.rot * k.rot) * n), n1 = glm::normalize(glm::mat3_cast(b.rot * k.rot) * n);
        const double da = std::asin(std::clamp(glm::dot(uh, n1), -1.0, 1.0)) - std::asin(std::clamp(glm::dot(uh, n0), -1.0, 1.0));
        const dvec3 dl = da * k.cap(ty, "area_m2", 1) * n0;
        torque += glm::cross(a.apply(k.at) - com, dl);
        lift += dl.y;
    }
}
}  // namespace

void check_joints(const Definition& d, std::vector<Diagnostic>& out) {
    auto add = [&](const std::string& code, const std::string& path, const std::string& m, bool error) { out.push_back({code, path, m, d.file, 0, 0, error}); };
    for (size_t j = 0; j < d.joints.size(); ++j) {
        const Joint& jt = d.joints[j];
        const std::string path = "joints." + jt.id;
        if (jt.actuator >= 0) {
            const Component& a = d.components[size_t(jt.actuator)];
            const ComponentType& t = d.type_of(a);
            if (t.family != "actuator") add("JOINT_ACTUATOR", path, "'" + a.id + "' is a " + t.family + ", not an actuator", true);
            else if (t.tags.count("drive") && t.tags.at("drive") == "hydraulic") {
                bool pump = false;
                for (int p : reach(d, jt.actuator, "hydraulic")) pump |= d.type_of(d.components[size_t(p)]).family == "hydraulic_pump";
                if (!pump) add("JOINT_SUPPLY", path, "hydraulic actuator '" + a.id + "' reaches no hydraulic pump", true);
            }
        }
        if (jt.follows >= 0) {
            const Joint& lead = d.joints[size_t(jt.follows)];
            const auto& t = jt.schedule;
            bool ok = t.size() >= 2;
            for (size_t i = 1; ok && i < t.size(); ++i) ok = t[i].x > t[i - 1].x;
            const double slack = 1e-6;
            if (ok) ok = t.front().x <= lead.lo + slack && t.back().x >= lead.hi - slack;
            for (const auto& p : t) ok = ok && p.y >= jt.lo - slack && p.y <= jt.hi + slack;
            if (!ok) add("FOLLOW_SCHEDULE", path, "schedule needs 2+ points, leader values increasing over '" + lead.id + "' limits, own values within its own", true);
            int k = jt.follows;
            for (size_t n = 0; k >= 0 && n <= d.joints.size(); ++n) {
                if (k == int(j)) { add("FOLLOW_CYCLE", path, "leads itself", true); break; }
                k = d.joints[size_t(k)].follows;
            }
            bool opened = false;
            for (const auto& o : d.openings) opened |= o.joint == int(j);
            if (!jt.control.empty() || opened) add("FOLLOW_DRIVEN", path, "a dependent joint takes no control or opening", true);
        }
        if (!jt.input.empty()) {
            bool opened = false;
            for (const auto& o : d.openings) opened |= o.joint == int(j);
            if (!jt.control.empty() || jt.follows >= 0 || jt.actuator >= 0 || opened)
                add("INPUT_DRIVEN", path, "an inceptor is moved by hand: no control, leader, actuator or opening", true);
            if (jt.gain == 0) add("INPUT_GAIN", path, "input '" + jt.input + "' with no gain", true);
            for (size_t i = 0; i < d.components.size(); ++i)
                if (moves_with(d, int(i), int(j)) && d.type_of(d.components[i]).family == "aero_surface")
                    add("INPUT_SURFACE", path, "an inceptor moves '" + d.components[i].id + "': surfaces take a control", true);
        }
        if (!jt.control.empty()) {
            if (jt.gain == 0) add("CONTROL_GAIN", path, "control '" + jt.control + "' with no gain", true);
            bool surface = false;
            for (size_t i = 0; i < d.components.size(); ++i) {
                const ComponentType& ty = d.type_of(d.components[i]);
                if (ty.family != "aero_surface" || !moves_with(d, int(i), int(j))) continue;
                surface = true;
                if (ty.tags.count("control"))
                    add("CONTROL_SURFACE_TAG", path, "'" + d.components[i].id + "' also has its own control tag", true);
            }
            if (!surface) add("CONTROL_SURFACE", path, "moves no lifting surface", false);
            else if (jt.gain != 0) {
                dvec3 tq;
                double lift;
                control_effect(d, int(j), control_target(jt, 1), tq, lift);
                const double want = jt.control == "pitch" ? tq.x : jt.control == "roll" ? -tq.z : jt.control == "yaw" ? -tq.y : lift;
                if (!(want > 0)) {
                    char m[200];
                    std::snprintf(m, sizeof m, "+1 %s moves the ship the wrong way (torque %.3g %.3g %.3g, lift %.3g per unit q)",
                                  jt.control.c_str(), tq.x, tq.y, tq.z, lift);
                    add("CONTROL_SENSE", path, m, true);
                }
            }
        }
        // Sweep the range: a moving part must not pass through a fixed one.
        State s;
        for (const auto& c : d.components) s.components[c.id].serial = c.id;
        for (int k = 0; k <= 8; ++k) {
            const double v = jt.lo + (jt.hi - jt.lo) * k / 8.0;
            const std::string hit = obstruction(d, s, int(j), v, {});
            if (!hit.empty()) {
                char m[160];
                std::snprintf(m, sizeof m, "moving parts hit '%s' at %.3g %s", hit.c_str(), v, hinge(jt) ? "deg" : "m");
                add("JOINT_SWEEP", path, m, false);
                break;
            }
        }
    }
    double carry = 0;
    bool gear = false;
    for (const auto& c : d.components)
        if (d.type_of(c).family == "landing_gear") gear = true, carry += c.cap(d.type_of(c), "load_n");
    if (gear) {
        State s = fresh(d, 1.0);
        const double weight = mass_properties(d, &s).mass_kg * 9.80665;
        if (carry < weight) {
            char m[160];
            std::snprintf(m, sizeof m, "gear carries %.0f kN of %.0f kN full weight at 1 g", carry / 1000, weight / 1000);
            add("GEAR_LOAD", "components", m, false);
        }
    }
}

}  // namespace craft
