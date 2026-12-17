#include "flight.h"
#include "joints.h"

#include <algorithm>
#include <cmath>

namespace craft {

namespace {

constexpr double ATM = 101325, DEG = 3.14159265358979323846 / 180;

glm::dmat3 tensor(const MassProperties& m) {
    // Products are sums of m x y about the centre; the tensor holds their negatives off the diagonal.
    const dvec3 i = m.inertia, p = m.products;
    return glm::dmat3(dvec3(i.x, -p.x, -p.y), dvec3(-p.x, i.y, -p.z), dvec3(-p.y, -p.z, i.z));
}

double sign(double x) { return x < 0 ? -1 : 1; }

}  // namespace

Forces forces(const Systems& s, const State::Motion& m, const Medium& air, const Controls& c, const FlightTuning& t) {
    const Definition& d = s.definition();
    const Snapshot& sn = s.snapshot();
    Forces f;
    f.mass = mass_properties(d, &s.state());
    const dvec3 com = f.mass.com;
    const glm::dmat3 R = glm::mat3_cast(m.rot), Rt = glm::transpose(R);
    const auto poses = joint_poses(d, s.state());
    dvec3 F_local{0}, tau{0};
    // Thrust along each engine's axis through its middle; gimballed engines may aim through the centre of mass.
    for (size_t i = 0; i < d.components.size(); ++i) {
        if (sn.parts.size() <= i || sn.parts[i].force == dvec3(0)) continue;
        const Component& k = d.components[i];
        const ComponentType& ty = d.type_of(k);
        const dvec3 mid = part_pose(d, poses, int(i)).apply(k.at + glm::mat3_cast(k.rot) * dvec3(0, 0.5 * ty.size.y, 0));
        dvec3 F = sn.parts[i].force;
        const double gimbal = k.cap(ty, "gimbal_deg", 0) * DEG;
        if (c.gimbal_trim && gimbal > 0) {
            const double mag = glm::length(F);
            const dvec3 axis = F / mag, want = glm::normalize(com - mid);
            const double angle = std::acos(std::clamp(glm::dot(axis, want), -1.0, 1.0));
            if (angle <= gimbal) F = want * mag;
            else if (angle > 1e-12) {
                const dvec3 perp = glm::normalize(want - glm::dot(want, axis) * axis);
                F = (axis * std::cos(gimbal) + perp * std::sin(gimbal)) * mag;
            }
        }
        F_local += F;
        tau += glm::cross(mid - com, F);
        f.thrust += R * F;
    }
    // Reaction wheels: torque about the centre of mass while powered and working; nothing moves the centre itself.
    // Ship axes x right, y up, z back: nose up is +x, nose right -y, roll right -z.
    if (c.attitude != dvec3(0))
        for (size_t i = 0; i < d.components.size(); ++i) {
            const Component& k = d.components[i];
            const ComponentType& ty = d.type_of(k);
            if (ty.family != "reaction_wheel" || sn.parts.size() <= i || !sn.parts[i].working) continue;
            const double most = k.cap(ty, "torque_nm") * s.state().components.at(k.id).condition * sn.parts[i].derate;
            const dvec3 cmd = glm::clamp(c.attitude, dvec3(-1), dvec3(1));
            tau += most * dvec3(cmd.x, -cmd.y, -cmd.z);
        }
    // Air relative to the ship, ship axes: what the ship feels as wind.
    const dvec3 u_com = -(Rt * (m.vel - air.wind));
    f.airspeed = glm::length(u_com);
    f.q_pa = 0.5 * air.density * f.airspeed * f.airspeed;
    f.heat_w_m2 = 1.7415e-4 * std::sqrt(air.density / 1.0) * std::pow(f.airspeed, 3);
    if (f.airspeed > 1e-6) f.aoa_deg = std::atan2(u_com.y, u_com.z) / DEG;
    if (air.density > 0) {
        // Lifting surfaces.
        for (size_t i = 0; i < d.components.size(); ++i) {
            const Component& k = d.components[i];
            const ComponentType& ty = d.type_of(k);
            if (ty.family != "aero_surface" || s.state().components.at(k.id).condition <= 0) continue;
            const Pose pose = part_pose(d, poses, int(i));   // flaps and swinging surfaces turn with their joint
            const dvec3 r = pose.apply(k.at) - com;
            const dvec3 u = u_com - glm::cross(m.omega, r);       // air past this surface
            const double speed = glm::length(u);
            if (speed < 1e-6) continue;
            const dvec3 uh = u / speed;
            dvec3 n = glm::mat3_cast(pose.rot * k.rot) * dvec3(k.cap(ty, "normal.x"), k.cap(ty, "normal.y"), k.cap(ty, "normal.z"));
            if (glm::length(n) < 1e-9) continue;
            n = glm::normalize(n);
            double delta = 0;
            const double full = k.cap(ty, "control_deg", 0) * DEG;
            // On a flight-control joint the deflection is already in the pose (what is drawn is what flies).
            const std::string axis = ty.tags.count("control") && !controlled(d, int(i)) ? ty.tags.at("control") : "";
            if (axis == "pitch") delta = full * c.pitch * (r.z > 0 ? -1 : 1);                 // tail down-force raises the nose
            else if (axis == "roll") delta = full * c.roll * (k.at.x < 0 ? 1 : -1);          // port up-force rolls right
            else if (axis == "yaw") delta = -full * c.yaw * sign(r.z) * sign(n.x);             // tail to port turns the nose to starboard
            else if (axis == "flap") delta = full * c.flap;
            const double alpha = std::asin(std::clamp(glm::dot(uh, n), -1.0, 1.0)) + k.cap(ty, "set_deg", 0) * DEG + delta;
            const double a = k.cap(ty, "lift_slope_per_rad", t.lift_slope), stall = k.cap(ty, "stall_deg", t.stall_deg) * DEG;
            const double ar = k.cap(ty, "aspect_ratio", t.aspect_ratio), cd0 = k.cap(ty, "cd0", t.cd0);
            double cl, cd;
            if (std::abs(alpha) <= stall) cl = a * alpha, cd = cd0 + cl * cl / (3.14159265358979 * t.oswald * ar);
            else cl = std::sin(2 * alpha), cd = cd0 + 2 * std::sin(alpha) * std::sin(alpha), f.stalled = true;   // flat plate past stall
            dvec3 l = n - glm::dot(n, uh) * uh;
            if (glm::length(l) > 1e-9) l = glm::normalize(l);
            const double qa = 0.5 * air.density * speed * speed * k.cap(ty, "area_m2");
            const dvec3 L = qa * cl * l, D = qa * cd * uh;
            F_local += L + D;
            tau += glm::cross(r, L + D);
            f.lift += R * L, f.drag += R * D;
        }
        // Hull drag per ship axis, at the centre of mass.
        const dvec3 area = d.aero_area.x > 0 || d.aero_area.y > 0 || d.aero_area.z > 0
                         ? d.aero_area : t.area_share * dvec3(d.length * d.height, d.length * d.width, d.width * d.height);
        const dvec3 cd(d.aero_cd.x >= 0 ? d.aero_cd.x : t.cd.x, d.aero_cd.y >= 0 ? d.aero_cd.y : t.cd.y, d.aero_cd.z >= 0 ? d.aero_cd.z : t.cd.z);
        const dvec3 D = 0.5 * air.density * u_com * glm::abs(u_com) * cd * area;
        F_local += D;
        f.drag += R * D;
    }
    const glm::dmat3 I = tensor(f.mass);
    if (t.angular_damping > 0) tau -= t.angular_damping * (I * m.omega);
    f.torque = tau;
    f.force = R * F_local + f.mass.mass_kg * air.gravity;
    f.accel = f.force / f.mass.mass_kg;
    f.alpha = glm::inverse(I) * (tau - glm::cross(m.omega, I * m.omega));
    return f;
}

void integrate(State::Motion& m, const Forces& f, double dt, bool translate) {
    if (translate) {
        m.vel += f.accel * dt;
        m.pos += m.vel * dt;
    }
    m.omega += f.alpha * dt;
    const double w = glm::length(m.omega);
    if (w > 0) m.rot = glm::normalize(m.rot * glm::angleAxis(w * dt, m.omega / w));
}

dvec3 felt(const Forces& f, const State::Motion& m, const Medium& air, const dvec3& at, double artificial) {
    const dvec3 r = at - f.mass.com;
    const dvec3 a_point = glm::cross(f.alpha, r) + glm::cross(m.omega, glm::cross(m.omega, r));
    return glm::transpose(glm::mat3_cast(m.rot)) * (air.gravity - f.accel) - a_point + dvec3(0, -artificial, 0);
}

std::vector<Alert> envelope(const Systems& s, const Forces& f, const Medium& air, const FlightTuning& t) {
    const Definition& d = s.definition();
    std::vector<Alert> out;
    if (d.environment == "vacuum" && air.pressure_pa > t.atmosphere_pa)
        out.push_back({"ENVELOPE_ENVIRONMENT", d.id, 0, "vacuum-only ship in atmosphere"});
    if (d.environment == "atmosphere" && air.pressure_pa < t.atmosphere_pa)
        out.push_back({"ENVELOPE_ENVIRONMENT", d.id, 0, "atmosphere-only craft outside the atmosphere"});
    if (f.q_pa > t.max_q_pa) out.push_back({"ENVELOPE_Q", d.id, 0, "dynamic pressure above the structural limit"});
    if (f.heat_w_m2 > t.max_heat_w_m2) out.push_back({"ENVELOPE_HEATING", d.id, 0, "stagnation heating above the limit"});
    if (f.stalled && f.airspeed > 1) out.push_back({"ENVELOPE_STALL", d.id, 0, "a lifting surface is stalled"});
    const double g = glm::length(air.gravity);
    if (g > 0) {
        double thrust = 0;
        for (size_t i = 0; i < d.components.size(); ++i) {
            const auto& ty = d.type_of(d.components[i]);
            if (ty.family != "thruster" || !s.snapshot().parts[i].working) continue;
            thrust += d.components[i].cap(ty, "thrust_n") * s.state().components.at(d.components[i].id).condition
                    * (1 - (1 - d.components[i].cap(ty, "sea_level_share", 1)) * std::min(1.0, air.pressure_pa / ATM));
        }
        if (thrust + glm::length(f.lift) < f.mass.mass_kg * g)
            out.push_back({"ENVELOPE_LIFT", d.id, 0, "thrust and lift here are less than its weight"});
    }
    return out;
}

// ---- Travel.

namespace {

int jump_drive(const Systems& s) {
    const Definition& d = s.definition();
    int best = -1;
    for (size_t i = 0; i < d.components.size(); ++i)
        if (d.type_of(d.components[i]).family == "jump_drive" && (best < 0 || s.state().components.at(d.components[i].id).condition > 0)) best = int(i);
    return best;
}

bool busy(const State& s) { return s.route && (s.route->phase == "spool" || s.route->phase == "transit" || s.route->phase == "cruise"); }

}  // namespace

bool in_transit(const State& s) { return s.route && s.route->phase == "transit"; }

std::string plan_cruise(Systems& s, const dvec3& target) {
    State& st = s.state_for_flight();
    if (!st.motion) return "NO_MOTION";
    if (busy(st)) return "ROUTE_BUSY";
    st.route = State::Route{"cruise", "cruise", st.motion->pos, target};
    return "";
}

std::string plan_jump(Systems& s, const dvec3& target) {
    State& st = s.state_for_flight();
    if (!st.motion) return "NO_MOTION";
    if (busy(st)) return "ROUTE_BUSY";
    const int k = jump_drive(s);
    if (k < 0) return "NO_JUMP_DRIVE";
    const Definition& d = s.definition();
    const Component& c = d.components[size_t(k)];
    const double dist = glm::length(target - st.motion->pos);
    if (dist > c.cap(d.type_of(c), "range_m")) return "JUMP_RANGE";
    if (dist < c.cap(d.type_of(c), "min_m", 0)) return "JUMP_SHORT";
    st.route = State::Route{"jump", "spool", st.motion->pos, target, 0, 0, c.cap(d.type_of(c), "speed_m_s", 1e7)};
    return "";
}

std::string plan_gate(Systems& s, const Gate& g) {
    State& st = s.state_for_flight();
    if (!st.motion) return "NO_MOTION";
    if (busy(st)) return "ROUTE_BUSY";
    if (glm::length(st.motion->pos - g.from) > g.capture_m) return "GATE_FAR";
    st.route = State::Route{"gate", "transit", st.motion->pos, g.to, 0, 0, g.speed_m_s};
    return "";
}

void cancel_route(Systems& s) { s.state_for_flight().route.reset(); }

std::optional<RouteView> route_view(const Systems& s) {
    const State& st = s.state();
    if (!st.route || !st.motion) return std::nullopt;
    const auto& r = *st.route;
    RouteView v{r.kind, r.phase};
    const double length = glm::length(r.target - r.origin);
    if (r.phase == "arrived" || r.phase == "dropped") { v.remaining_m = glm::length(r.target - st.motion->pos); return v; }
    if (r.kind == "cruise") {
        const dvec3 to = r.target - st.motion->pos;
        v.remaining_m = glm::length(to);
        const double closing = v.remaining_m > 0 ? glm::dot(st.motion->vel, to / v.remaining_m) : 0;
        if (closing > 0) v.eta_s = v.remaining_m / closing;
        return v;
    }
    v.remaining_m = length - r.travelled_m;
    if (r.phase == "spool") {
        const int k = jump_drive(s);
        const Definition& d = s.definition();
        v.spool_left_s = k < 0 ? 0 : std::max(0.0, d.components[size_t(k)].cap(d.type_of(d.components[size_t(k)]), "spool_s", 0) - r.spooled_s);
    }
    if (r.speed_m_s > 0) v.eta_s = v.spool_left_s + v.remaining_m / r.speed_m_s;
    return v;
}

std::string travel(Systems& s, double dt, const FlightTuning& t) {
    State& st = s.state_for_flight();
    if (!st.route || !st.motion) return "";
    auto& r = *st.route;
    const Definition& d = s.definition();
    const int k = jump_drive(s);
    const bool drive_ok = k >= 0 && s.snapshot().parts[size_t(k)].working && s.snapshot().parts[size_t(k)].powered;
    if (r.kind == "jump" && r.phase == "spool") {
        const double need = d.components[size_t(k)].cap(d.type_of(d.components[size_t(k)]), "spool_s", 0);
        r.spooled_s = drive_ok ? r.spooled_s + dt : 0;        // an interrupted spool starts again
        if (r.spooled_s >= need) r.phase = "transit";
    } else if (r.phase == "transit") {
        if (r.kind == "jump" && !drive_ok) {
            r.phase = "dropped";                               // out of the jump where it is
        } else {
            const double length = glm::length(r.target - r.origin);
            r.travelled_m += r.speed_m_s * dt;
            if (r.travelled_m >= length) {
                r.travelled_m = length;
                st.motion->pos = r.target;                     // exactly there
                r.phase = "arrived";
            } else st.motion->pos = r.origin + (r.target - r.origin) * (r.travelled_m / length);
        }
    } else if (r.phase == "cruise" && glm::length(st.motion->pos - r.target) < t.arrive_m) r.phase = "arrived";
    if ((r.phase == "arrived" || r.phase == "dropped") && !r.reported) {
        r.reported = true;
        return r.phase == "arrived" ? "ARRIVED" : "DROPPED";
    }
    return "";
}

}  // namespace craft
