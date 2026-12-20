#pragma once
// What exists and where. Everything is in metres and doubles, with the sun at the origin.
#include "planet.h"
#include "scars.h"
#include <glm/glm.hpp>
#include <memory>
#include <vector>

class Rivers;
namespace yd::terrain { class Bake; }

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
    double sea = 0;     // where the sea's surface will be, above the radius. Weather adds tides and waves
    std::shared_ptr<const Rivers> rivers;   // planets only

    std::shared_ptr<const Scars> scars{};
    std::shared_ptr<const yd::terrain::Bake> benchmark_ground{};
    // Offline CPU benchmark only. Preserve the live body and detach old world data.
    Body with_benchmark_ground(std::shared_ptr<const yd::terrain::Bake> bake) const;

    // Ground above the radius, in metres. The only source of terrain: pictures, camera and later physics all ask it.
    double height(const glm::dvec3& dir) const;
    double altitude(const glm::dvec3& world) const;   // above the ground
    // The weather of a place on average, and what grows there. A moon has neither: cold, dry, stony.
    planet::Base climate_base(const glm::dvec3& dir) const;
    Climate climate(const glm::dvec3& dir) const;
    Biomes biomes(const glm::dvec3& dir) const;
};

// The default catalogue retains the original geography and bookmark coordinates.
struct PlanetProfile {
    static constexpr double legacy_radius = 1e6;
    double radius = legacy_radius;
    double gravity = 9.81;
    Air atmosphere{.density = 1.225, .cloudy = .45};
    static PlanetProfile trial(double circumference_m);
};

// Absolute planetary microseconds, independent of render cadence. The caller
// supplies the spin axis and inertial star direction; no assumed tilt or year.
struct WorldClock {
    static constexpr uint64_t rotation_us = 72000ULL * 1000000;
    uint64_t elapsed_us = 0;
    uint32_t acceleration = 1;
    void advance(uint64_t real_us);
    glm::dvec3 local_sun(glm::dvec3 star, glm::dvec3 axis) const;
};

struct World {
    std::vector<Body> bodies;
    double sun_radius;
    explicit World(PlanetProfile profile = {});
    // Newton's pull of all bodies at a place, m/s2. The sun's is left out: planet and moon do not fall around it here,
    // so with it everything would drift away from them.
    glm::dvec3 gravity(const glm::dvec3& world) const;
    double air(const glm::dvec3& world) const;   // density, kg/m3
    const Body& nearest(const glm::dvec3& world) const;   // by distance to the surface
};
