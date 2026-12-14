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
    double pull;        // gravity at the radius, m/s2
    double air;         // density at the radius, kg/m3; 0 for none
    double low, high;   // bounds of height(), safe for hiding what is below the horizon

    // Ground above the radius, in metres. The only source of terrain: pictures, camera and later physics all ask it.
    double height(const glm::dvec3& dir) const;
    double altitude(const glm::dvec3& world) const;   // above the ground
};

struct World {
    std::vector<Body> bodies;
    double sun_radius;
    World();
    // Newton's pull of all bodies at a place, m/s2. The sun's is left out: planet and moon do not fall around it here,
    // so with it everything would drift away from them.
    glm::dvec3 gravity(const glm::dvec3& world) const;
    double air(const glm::dvec3& world) const;   // density, kg/m3
    const Body& nearest(const glm::dvec3& world) const;   // by distance to the surface
};
