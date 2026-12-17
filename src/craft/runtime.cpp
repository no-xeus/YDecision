#include "runtime.h"

#include "joints.h"

#include <algorithm>
#include <cmath>
#include <set>

namespace craft {

ShipFrame frame_of(const State::Motion& m) {
    ShipFrame f;
    f.pos = m.pos, f.vel = m.vel, f.rot = m.rot, f.omega = m.rot * m.omega;
    return f;
}

int room_at(const Definition& d, const dvec3& p, double slack) {
    for (size_t i = 0; i < d.compartments.size(); ++i)
        for (const Box& b : d.compartments[i].volumes) if (b.contains(p, slack)) return int(i);
    return EXTERIOR;
}

static double open_of(const State& s, const Opening& o) {
    if (o.kind == "stair" || o.kind == "ladder" || o.kind == "lift") return 1;
    auto it = s.openings.find(o.id);
    return it == s.openings.end() ? 0 : it->second.pos;
}

View visible(const Definition& d, const State& s, const dvec3& eye, int max_depth, double min_open) {
    View v;
    v.eye_room = room_at(d, eye);
    std::set<int> seen{v.eye_room};
    std::vector<int> front{v.eye_room};
    if (v.eye_room == EXTERIOR) v.exterior = true; else v.rooms.push_back(v.eye_room);
    for (int depth = 0; depth < max_depth && !front.empty(); ++depth) {
        std::vector<int> next;
        for (int r : front)
            for (size_t oi = 0; oi < d.openings.size(); ++oi) {
                const Opening& o = d.openings[oi];
                // Shut glazing (a canopy, a window) still lets the eye through.
                if ((o.between[0] != r && o.between[1] != r) || (open_of(s, o) < min_open && !o.glazed)) continue;
                const int other = o.between[0] == r ? o.between[1] : o.between[0];
                if (other == -1 || !seen.insert(other).second) continue;
                v.portals.push_back(int(oi));
                if (other == EXTERIOR) v.exterior = true; else { v.rooms.push_back(other); next.push_back(other); }
            }
        front.swap(next);
    }
    return v;
}

static double distance(const Box& b, const dvec3& p) { return glm::length(glm::max(glm::max(b.min - p, p - b.max), dvec3(0))); }

Residency plan_residency(const Definition& d, const Compiled& c, const View& v, const dvec3& eye, uint32_t max_sets, double near_m) {
    std::map<std::string, std::pair<bool, double>> want;   // set -> required, nearest
    auto add = [&](const std::string& set, bool req, double dist) {
        if (set.empty()) return;
        auto [it, fresh] = want.try_emplace(set, req, dist);
        if (!fresh) it->second.first |= req, it->second.second = std::min(it->second.second, dist);
    };
    const std::set<int> rooms(v.rooms.begin(), v.rooms.end());
    for (size_t pi = 0; pi < d.components.size(); ++pi) {
        const Component& p = d.components[pi];
        const Aabb a = aabb(d, p);
        const double dist = distance({a.min, a.max}, eye);
        const bool seen = rooms.count(p.compartment) > 0 || (p.compartment < 0 && v.exterior);
        add(d.type_of(p).asset.empty() ? "" : texture_set(d.type_of(p).asset), seen && dist <= near_m, seen ? dist : dist + 1e6);
    }
    for (const auto& a : d.assets) {
        const bool ext = a.role == "exterior";
        add(texture_set(a.file), ext && v.exterior, distance(c.lod[0].bounds, eye) + (ext && v.exterior ? 0 : 1e6));
    }
    std::vector<std::tuple<bool, double, std::string>> order;
    for (const auto& [set, w] : want) order.emplace_back(!w.first, w.second, set);
    std::sort(order.begin(), order.end());
    Residency r;
    for (const auto& [optional, dist, set] : order) {
        (void)dist;
        if (!optional) ++r.required;
        if (!optional || r.keep.size() < max_sets) r.keep.push_back(set); else r.drop.push_back(set);
    }
    if (r.required > max_sets) r.over = true, r.code = "BUDGET_REQUIRED";
    return r;
}

std::vector<Shape> active_collision(const Definition& d, const Compiled& c, const State& s, double open_at) {
    std::vector<Shape> out;
    const auto poses = joint_poses(d, s);
    for (const auto& x : c.collision) {
        if (x.kind == "leaf") {
            const int oi = d.find("opening", x.owner);
            if (oi >= 0 && open_of(s, d.openings[size_t(oi)]) >= open_at) continue;
        }
        Shape y = x;
        if (x.kind == "joint_part") {
            const Aabb a = posed_box(d, poses, d.find("component", x.owner));
            y.box = {a.min, a.max};
        }
        out.push_back(y);
    }
    return out;
}

std::vector<Draw> select_lod(const Definition& d, const Compiled& c, const View& v, const dvec3& eye, double fov_y, double screen_h, double pixels) {
    (void)d;
    std::vector<Draw> out;
    const double k = screen_h / (2 * std::tan(fov_y / 2));
    auto covers = [&](const LodNode& n) {
        const double r = glm::length(n.bounds.size()) / 2, dist = std::max(distance(n.bounds, eye), 1e-3);
        return 2 * r * k / dist;
    };
    if (v.exterior) {
        std::vector<int> stack{0};
        while (!stack.empty()) {
            const int n = stack.back();
            stack.pop_back();
            const LodNode& x = c.lod[size_t(n)];
            if (x.level == "room") continue;               // interiors come through portals, not the exterior walk
            if (covers(x) <= pixels) { out.push_back({n, true}); continue; }   // small on screen: its merged stand-in
            if (!x.parts.empty()) out.push_back({n, false});   // parts outside rooms (hull-mounted) at full detail
            for (auto it = x.children.rbegin(); it != x.children.rend(); ++it) stack.push_back(*it);
        }
    }
    for (int r : v.rooms)
        for (size_t n = 0; n < c.lod.size(); ++n)
            if (c.lod[n].level == "room" && c.lod[n].id == d.compartments[size_t(r)].id) out.push_back({int(n), false});
    return out;
}

}  // namespace craft
