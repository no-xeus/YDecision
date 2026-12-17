#pragma once
// A yard of the benchmark assets (asset/recipes/, built by `cmake --build build --target assets`) on the ground before
// someone: kit walls and a boulder that stay put, crates and drums that fall, roll and can be carried. Each asset is
// drawn by src/assets.h and collides through its own proxy (src/proxy.h), both from the same file and the same pivot.
#include "assets.h"
#include "sim.h"

struct Yard {
    struct Kind {
        std::string name;
        uint32_t asset = 0;                   // in Assets
        std::shared_ptr<const Proxy> proxy;
        float density = 0;                    // kg/m3 of its proxy; 0: it stays put
    };
    std::vector<Kind> kinds;                  // crate_industrial, drum_fuel, boulder, wall_module, as far as found
    std::string missing;                      // what could not be loaded, and why

    Yard(Assets& assets, const std::string& folder);
    bool complete() const { return missing.empty() && kinds.size() == 4; }
    const Kind* kind(const std::string& name) const;

    // Lays it out on the ground `ahead` metres before the camera, level with the ground where it looks.
    void place(Sim& sim, const World& world, const Camera& c, double ahead);
    // A grid of `count` props of one kind for benchmarks, `spacing` metres apart, drawn only (no bodies).
    std::vector<Prop> grid(const World& world, const Camera& c, const std::string& name, size_t count, double spacing, double ahead) const;
    // This frame's props from what stays put and what the simulation moves; asset things become shadow boxes.
    void show(const Assets& assets, std::vector<Thing>& things, std::vector<Prop>& props) const;

    std::vector<Fixed> fixed;
    std::vector<Prop> fixed_props;
};
// An assembly (asset/yda/assembly.py writes .yds manifests) laid out on the ground `ahead` metres before the camera,
// its +z away from the camera as the yard's is. Each component file is added to Assets once. Instances keep the
// manifest's stable keys as their ids' order; those at scale 1 whose file has a proxy also stay put in the simulation.
struct Placed {
    std::vector<Prop> props;
    std::vector<Fixed> fixed;
    size_t components = 0;
    std::string why;              // empty when it loaded
    glm::dvec3 origin{0};         // where manifest (0, 0, 0) landed
    glm::dquat frame{1, 0, 0, 0}; // manifest axes (+y up, -z front) in the world
};
Placed place_assembly(Assets& assets, const std::string& path, const World& world, const Camera& c, double ahead, uint32_t first_id = 1u << 24);
// The shadow box of a prop: its drawn bounds, as a thing that is not drawn itself.
Thing shadow_box(const Assets& assets, const Prop& p);
