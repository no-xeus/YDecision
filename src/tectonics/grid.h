#pragma once
// A cube-sphere of cells for the offline terrain generator (Documentation/TerrainFormation.md). Each face is warped by
// tan so cells are nearly equal in area. Directions are unit vectors in the body's own frame; nothing here knows
// about the renderer or Jolt.
#include <glm/glm.hpp>
#include <cstdint>
#include <vector>

namespace tectonics {

struct Grid {
    explicit Grid(int n);
    int n;                                   // cells along each side of a face
    size_t size() const { return dir.size(); }
    std::vector<glm::dvec3> dir;             // centre of each cell
    std::vector<double> area;                // share of the sphere, sums to 1
    std::vector<int32_t> next;               // eight neighbours per cell, -1 where a corner has fewer
    double spacing;                          // radians between neighbouring centres, about

    int cell(const glm::dvec3& d) const;     // the cell holding a direction, need not be unit length
    const int32_t* neighbours(int c) const { return &next[size_t(c) * 8]; }
};

// Rodrigues: `v` turned by `angle` radians about the unit `axis`.
glm::dvec3 turn(const glm::dvec3& v, const glm::dvec3& axis, double angle);
// Angle between two unit vectors, safe near 0 and pi.
double angle(const glm::dvec3& a, const glm::dvec3& b);

}  // namespace tectonics
