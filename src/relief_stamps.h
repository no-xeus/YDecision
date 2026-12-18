#pragma once
#include "geology.h"
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>

// The immutable samples are uploaded once. Each shadow map gets only the
// transforms of grids it can resolve. See shaders/stamps.glsl (scalar layout).
namespace relief {
constexpr size_t gridBytes = sizeof(float)*(Geology::N+1)*(Geology::N+1);
inline void pack(void* dest, const Geology& field) {
    auto out = static_cast<std::byte*>(dest);
    for (const auto& t : field.layers()) {
        std::memcpy(out, t.grid.data(), gridBytes);
        out += gridBytes;
    }
}

struct Projection {
    glm::vec3 right, forward, up;
    float radius;
    uint64_t grid;
};
struct Batch {
    Projection items[Geology::limit];
    uint32_t count, padding;
};
static_assert(sizeof(Projection)==48 && offsetof(Projection,grid)==40);
static_assert(offsetof(Batch,count)==3072 && sizeof(Batch)==3080);

inline void project(Batch& batch, const Geology& field, uint64_t address, double radius,
                    glm::dvec3 mid, glm::dvec3 east, glm::dvec3 north,
                    double halfWidth, unsigned resolution) {
    batch.count = 0;
    const double texel = 2*halfWidth*radius/resolution;
    const double diagonal = std::atan(std::sqrt(2.)*halfWidth);
    // Transform unit map coordinates into metres relative to the stamp.
    // Avoid subtracting planet-sized floats on the GPU.
    mid = glm::normalize(mid);
    auto axis = [&](glm::dvec3 v) {
        return glm::vec3(glm::dot(mid,v),glm::dot(east,v),glm::dot(north,v));
    };
    for (const auto& t : field.layers()) {
        const auto grid = address;
        address += gridBytes;
        if (texel > t.radius) continue;
        const auto up = t.origin/radius;
        const double support = std::asin(1.05*t.radius/radius);
        if (glm::dot(mid,up) < std::cos(diagonal+support+1e-6)) continue;
        batch.items[batch.count++] = {axis(t.right*radius),axis(t.forward*radius),
                                      axis(up),float(t.radius),grid};
    }
}
}
