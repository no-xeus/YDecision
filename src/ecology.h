#pragma once
#include "world.h"
#include <array>
#include <iosfwd>
#include <map>
#include <set>

// Sparse nodes on the surface of an integer cube. Adjacent faces share
// boundary nodes, including the eight corners. One archive per planet.
class Ecology {
public:
    using Key = std::array<int,3>;
    struct Soil {
        double water_mm = 0, rain_mm_h = 0, evaporation_mm_h = 0;
        double nutrient_g_m2 = 0, toxin_mg_m2 = 0;
        bool operator==(const Soil&) const = default;
    };
    explicit Ecology(double radius);
    static Key nearest(glm::dvec3 direction);
    Soil sample(glm::dvec3 direction) const;
    void set(Key k, Soil soil);
    // One deterministic hourly step per work item. Backlog survives save/load.
    size_t advance(uint64_t real_us, size_t budget);
    WorldClock clock;
    void save(std::ostream& out) const;
    bool load(std::istream& in);
private:
    struct Node { Soil soil; uint64_t hour; };
    double radius_;
    std::map<Key, Node> nodes_;
    std::set<std::pair<uint64_t,Key>> pending_;
};
