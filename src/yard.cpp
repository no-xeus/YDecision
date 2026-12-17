#include "yard.h"
#include <filesystem>
#include <map>
#include "yda_stream.h"

using glm::dquat;
using glm::dvec3;

Yard::Yard(Assets& assets, const std::string& folder) {
    struct Want { const char* name; float density; };
    // Steel crates and empty drums are mostly air: the densities make their weights about what they are.
    for (const Want& w : {Want{"crate_industrial", 110}, Want{"drum_fuel", 60}, Want{"boulder", 0}, Want{"wall_module", 0}}) {
        const std::string path = folder + "/" + w.name + ".yda";
        if (!std::filesystem::exists(path)) {
            missing += std::string(missing.empty() ? "" : "; ") + path + " not built";
            continue;
        }
        std::string why;
        auto proxy = load_proxy(path, &why);
        if (!proxy) {
            missing += std::string(missing.empty() ? "" : "; ") + why;
            continue;
        }
        kinds.push_back({w.name, assets.add(path), proxy, proxy->movable ? w.density : 0});
    }
}

const Yard::Kind* Yard::kind(const std::string& name) const {
    for (const Kind& k : kinds)
        if (k.name == name) return &k;
    return nullptr;
}

namespace {
struct Ground {
    const Body& b;
    dvec3 up, front, right;
    dquat rot;
    dvec3 at(const dvec3& mid, double x, double z, double lift = 0) const {
        const dvec3 p = mid + right * x + front * z;
        const dvec3 d = glm::normalize(p - b.pos);
        return b.pos + d * (b.radius + b.height(d) + lift);
    }
    // The lowest ground under a footprint: a piece set there sinks in a little rather than floats.
    dvec3 low(const dvec3& mid, double x, double z, double half_x, double half_z) const {
        double least = 1e30;
        for (int i = -1; i <= 1; ++i)
            for (int k = -1; k <= 1; ++k) {
                const dvec3 d = glm::normalize(mid + right * (x + i * half_x) + front * (z + k * half_z) - b.pos);
                least = std::min(least, b.height(d));
            }
        const dvec3 d = glm::normalize(mid + right * x + front * z - b.pos);
        return b.pos + d * (b.radius + least - 0.03);
    }
};
Ground ground_before(const World& world, const Camera& c) {
    const Body& b = world.nearest(c.pos);
    const dvec3 up = glm::normalize(c.pos - b.pos);
    dvec3 front = c.forward() - up * glm::dot(c.forward(), up);
    front = glm::length(front) > 1e-3 ? glm::normalize(front) : glm::normalize(glm::cross(up, dvec3(0.3, 1, 0.2)));
    const dvec3 right = glm::cross(front, up);
    // Asset axes: +y up and -z the front, so the front faces the camera.
    return {b, up, front, right, glm::normalize(glm::quat_cast(glm::dmat3(right, up, -front)) * glm::angleAxis(glm::pi<double>(), dvec3(0, 1, 0)))};
}
}  // namespace

void Yard::place(Sim& sim, const World& world, const Camera& c, double ahead) {
    const Ground g = ground_before(world, c);
    const dvec3 mid = c.pos + g.front * ahead;
    fixed.clear();
    fixed_props.clear();
    uint32_t next = 1u << 22;   // ids of what stays put, apart from the simulation's
    auto stay = [&](const Kind& k, double x, double z, double half_x, double half_z, double turn) {
        const dquat rot = g.rot * glm::angleAxis(turn, dvec3(0, 1, 0));
        const dvec3 at = g.low(mid, x, z, half_x, half_z);
        fixed.push_back({k.proxy, at, rot});
        fixed_props.push_back({k.asset, next++, at, rot, 1});
    };
    auto drop = [&](const Kind& k, double x, double z, double lift, double turn) {
        const dquat rot = g.rot * glm::angleAxis(turn, dvec3(0, 1, 0));
        ThingSpec s;
        s.pos = g.at(mid, x, z, 0.02 + lift);
        s.rot = rot;
        s.proxy = k.proxy;
        s.density = k.density;
        s.asset = k.asset + 1;
        s.color = glm::vec3(0.5f);
        sim.add(s);
    };
    if (const Kind* w = kind("wall_module"))   // three kit pieces, socket to socket, behind
        for (int i = -1; i <= 1; ++i) stay(*w, i * 4.0, 7, 2, 0.16, 0);
    if (const Kind* b = kind("boulder")) stay(*b, -4.2, 3.5, 1.2, 1.2, 0.7);
    if (const Kind* k = kind("crate_industrial")) {
        drop(*k, 1.2, 2.2, 0, 0.05);
        drop(*k, 2.4, 2.3, 0, -0.1);
        drop(*k, 1.8, 2.25, 0.58, 0.3);    // stacked on the two
        drop(*k, 0.35, 0.9, 0, 0.6);       // within reach, for a close look
    }
    if (const Kind* d = kind("drum_fuel")) {
        drop(*d, -1.2, 2.0, 0, 0);
        drop(*d, -1.85, 2.4, 0, 1);
        drop(*d, -0.7, 1.1, 0, 2);
    }
    sim.fixed(fixed);
}

std::vector<Prop> Yard::grid(const World& world, const Camera& c, const std::string& name, size_t count, double spacing, double ahead) const {
    std::vector<Prop> out;
    const Kind* k = kind(name);
    if (!k) return out;
    const Ground g = ground_before(world, c);
    const dvec3 mid = c.pos + g.front * ahead;
    const size_t side = size_t(std::ceil(std::sqrt(double(count))));
    for (size_t i = 0; i < count; ++i) {
        const double x = (double(i % side) - (side - 1) / 2.0) * spacing, z = double(i / side) * spacing;
        out.push_back({k->asset, uint32_t((1u << 23) + i), g.at(mid, x, z, -0.02), g.rot * glm::angleAxis(double(i) * 0.7, dvec3(0, 1, 0)), 1});
    }
    return out;
}

Placed place_assembly(Assets& assets, const std::string& path, const World& world, const Camera& c, double ahead, uint32_t first_id) {
    Placed out;
    const auto a = yda::read_assembly(path, &out.why);
    if (!a) return out;
    const Ground g = ground_before(world, c);
    const dvec3 origin = g.at(c.pos + g.front * ahead, 0, 0);
    out.origin = origin;
    out.frame = g.rot;
    struct Comp { uint32_t asset; std::shared_ptr<const Proxy> proxy; };
    std::map<std::string, Comp> comps;
    for (const yda::Placement& p : a->instances) {
        auto it = comps.find(p.file);
        if (it == comps.end()) {
            if (!std::filesystem::exists(p.file)) {
                out.why = p.file + " (component of " + a->id + ") not found";
                Placed fail;
                fail.why = out.why;
                return fail;
            }
            std::string why;
            it = comps.emplace(p.file, Comp{assets.add(p.file), load_proxy(p.file, &why)}).first;
        }
        // Manifest space is the yard's asset space: +y up, -z the front. Doubles until the prop.
        const dquat rot = g.rot * glm::normalize(dquat(p.rot[3], p.rot[0], p.rot[1], p.rot[2]));
        const dvec3 at = origin + g.rot * dvec3(p.pos[0], p.pos[1], p.pos[2]);
        out.props.push_back({it->second.asset, first_id + uint32_t(out.props.size()), at, rot, float(p.scale)});
        if (it->second.proxy && std::abs(p.scale - 1) < 1e-6) out.fixed.push_back({it->second.proxy, at, rot});
    }
    out.components = comps.size();
    return out;
}

Thing shadow_box(const Assets& assets, const Prop& p) {
    Thing t{Thing::Proxy, p.id, p.pos, p.rot, glm::vec3(0.5f), glm::vec3(0.5f), 0};
    if (const yda::Header* h = assets.header(p.asset)) {
        const glm::dvec3 lo(h->bounds_min[0], h->bounds_min[1], h->bounds_min[2]), hi(h->bounds_max[0], h->bounds_max[1], h->bounds_max[2]);
        t.pos = p.pos + p.rot * ((lo + hi) * 0.5 * double(p.scale));
        t.half = glm::vec3((hi - lo) * 0.5 * double(p.scale));
    }
    return t;
}

void Yard::show(const Assets& assets, std::vector<Thing>& things, std::vector<Prop>& props) const {
    for (Thing& t : things)
        if (t.asset) {
            const Prop p{t.asset - 1, t.id, t.pos, t.rot, 1};
            props.push_back(p);
            const bool hand = t.in_hand;
            t = shadow_box(assets, p);
            t.in_hand = hand;
        }
    for (const Prop& p : fixed_props) {
        props.push_back(p);
        things.push_back(shadow_box(assets, p));
    }
}
