#pragma once
// What exists and where. Everything is in metres and doubles, with the sun at the origin.
#include "planet.h"
#include <glm/glm.hpp>
#include <memory>
#include <vector>

class Rivers;

enum class Kind { Planet, Moon };

// What the air of a body does to bodies and to light. The defaults are the Earth's.
struct Air {
    double density = 0;                         // at the radius, kg/m3; 0 for none
    double thins = 7000;                        // metres of height in which it falls to a third
    double top = 100e3;                         // space begins
    glm::dvec3 blue{5.8e-6, 13.5e-6, 33.1e-6};  // scattered by the gas per metre at the radius: red, green, blue
    glm::dvec3 haze{6e-6};                      // scattered by dust and mist
    double haze_thins = 2500;
    glm::dvec3 ozone{0.65e-6, 1.88e-6, 0.085e-6};   // swallowed around 25 km up
    double cloudy = 0;                          // share of the sky with clouds, 0..1
    double cloud_low = 6800, cloud_high = 9800; // above the radius
};

struct Body {
    const char* name;
    Kind kind;
    glm::dvec3 pos;
    double radius;
    double pull;        // gravity at the radius, m/s2
    Air air;
    double low, high;   // bounds of height(), safe for hiding what is below the horizon
    double sea = 0;     // where the sea's surface will be, above the radius. Only a level for now: no water is drawn
    std::shared_ptr<const Rivers> rivers;   // planets only

    // Ground above the radius, in metres. The only source of terrain: pictures, camera and later physics all ask it.
    double height(const glm::dvec3& dir) const;
    double altitude(const glm::dvec3& world) const;   // above the ground
    // The weather of a place on average, and what grows there. A moon has neither: cold, dry, stony.
    Climate climate(const glm::dvec3& dir) const;
    Biomes biomes(const glm::dvec3& dir) const;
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
