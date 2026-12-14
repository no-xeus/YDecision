#pragma once
// What exists and where. Everything is in metres and doubles, with the sun at the origin.
#include <glm/glm.hpp>
#include <vector>

enum class Kind { Planet, Moon };

struct Body {
    const char* name;
    Kind kind;
    glm::dvec3 pos;
    double radius;
    double low, high;   // bounds of height(), safe for hiding what is below the horizon

    // Ground above the radius, in metres. The only source of terrain: pictures, camera and later physics all ask it.
    double height(const glm::dvec3& dir) const;
    double altitude(const glm::dvec3& world) const;   // above the ground
};

struct World {
    std::vector<Body> bodies;
    double sun_radius;
    World();
    const Body& nearest(const glm::dvec3& world) const;   // by distance to the surface
};
