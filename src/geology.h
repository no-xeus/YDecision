#pragma once
#include "clearing.h"
#include <glm/glm.hpp>
#include <vector>
#include <span>
#include <cstdint>

struct Body;

// Immutable once published to a Body. Metres in a local tangent plane. The
// support test uses chord distance first to reject the opposite hemisphere.
class Geology {
public:
    float density=1;
    unsigned woody_bank=0; // minimum packed distance from the channel, zero disables
    std::vector<Clearing> clearings;
    enum class Profile { Sculpt, Glacial, Gorge, Dune, Shelf, Drift, Soil, Cut, Strata, Watershed };
    struct Stamp {
        glm::dvec3 centre, along;
        double radius, height;
        Profile profile;
        uint32_t seed;
        unsigned erosion=0;
    };
    void add(const Body& base, Stamp stamp);
    double offset(glm::dvec3 p) const;
    size_t count() const { return tiles.size(); }
    static constexpr int N=256, limit=64;
    struct Tile {
        glm::dvec3 origin, right, forward;
        double radius;
        std::vector<float> grid;
    };
    std::span<const Tile> layers() const { return tiles; }
private:
    std::vector<Tile> tiles;
};
