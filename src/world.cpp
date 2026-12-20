#include "world.h"
#include "terrain_bake.h"
#include <cmath>
#include <utility>
#include "noise.h"
#include "rivers.h"
#include <algorithm>
#include <numbers>
#include <stdexcept>

using glm::dvec3;

// shaders/relief.comp repeats both families for shadows: the planet is in planet.cpp.

// One bowl with a rim in about half the cells of a grid. The influence stays within 3/4 of a cell, so 8 cells are enough.
static double craters(const dvec3& p, double cell, uint32_t seed) {
    const dvec3 q = p / cell, base = glm::floor(q - 0.5);
    double sum = 0;
    for (int i = 0; i < 8; ++i) {
        const dvec3 c = base + dvec3(i & 1, i >> 1 & 1, i >> 2 & 1);
        const uint32_t h = hash3(int64_t(c.x), int64_t(c.y), int64_t(c.z), seed);
        if (h & 1) continue;
        const dvec3 at = c + 0.25 + 0.5 * dvec3(h >> 1 & 255, h >> 9 & 255, h >> 17 & 255) / 255.0;
        const double size = 0.16 + 0.24 * (h >> 25) / 127.0;   // radius of the rim
        const double d = glm::length(q - at) / size;
        if (d >= 1.8) continue;
        const double bowl = d < 1 ? -0.2 * (1 - d * d) * (1.1 - 0.1 * d) : 0;
        const double out = glm::clamp((1.8 - d) / 0.8, 0.0, 1.0);
        const double rim = d < 1 ? 0.045 * d * d * d * d : 0.045 * out * out * out;
        sum += (bowl + rim) * size * cell;
    }
    return sum;
}

static double moon_height(const dvec3& p) {
    const double km = 1000;
    double h = 2600 * fbm(p / (190 * km), 6, 100) + 350 * fbm(p / (9 * km), 6, 110) + 5 * fbm(p / 90.0, 7, 120);
    uint32_t seed = 200;
    for (double cell : {110 * km, 41 * km, 13 * km, 4.3 * km, 1.4 * km, 460.0, 150.0, 47.0, 14.0})
        h += craters(p, cell, seed++);
    return h;
}

Body Body::with_benchmark_ground(std::shared_ptr<const yd::terrain::Bake> bake) const {
    if (!bake || kind != Kind::Planet || !std::isfinite(radius) ||
        std::abs(bake->circumference_m() / (2 * std::numbers::pi) - radius) > 1e-4)
        throw std::invalid_argument("incompatible benchmark terrain");
    Body copy = *this;
    auto [min_h, max_h] = bake->bounds_m();
    copy.low = min_h;
    copy.high = max_h;
    copy.sea = 0;
    copy.rivers = std::make_shared<Rivers>(bake);
    copy.scars.reset();
    copy.benchmark_ground = std::move(bake);
    return copy;
}

double Body::height(const dvec3& dir) const {
    const dvec3 p = dir * radius;
    if (kind != Kind::Planet) return moon_height(p);
    double h = benchmark_ground ? benchmark_ground->height_m(dir.x, dir.y, dir.z) : planet::height(p);
    return h - (scars ? scars->sample(p).depth : 0);
}

planet::Base Body::climate_base(const dvec3& dir) const {
    if(!benchmark_ground) return planet::base(dir,radius);
    auto c=benchmark_ground->climate(dir.x,dir.y,dir.z);
    // Provisional conversion from precipitation / potential evaporation to the engine moisture range.
    const double moisture=std::clamp(c.aridity,0.,1.);
    double h=benchmark_ground->height_m(dir.x,dir.y,dir.z);
    return {c.sea_temperature,moisture,std::clamp(h/4000.,-1.,1.),
            std::clamp(h/3000.,0.,1.),1.-moisture};
}

Climate Body::climate(const dvec3& dir) const {
    if (kind != Kind::Planet) {
        Climate c;
        c.temperature = -20, c.moisture = 0, c.height = height(dir), c.coast = 1;
        return c;
    }
    const double h = height(dir);
    return planet::finish(climate_base(dir), h - sea, rivers ? rivers->distance(dir) : 1e9);
}

Biomes Body::biomes(const dvec3& dir) const {
    if (kind != Kind::Planet) return {Biome::Stony, Biome::Stony, 0};
    return planet::classify(climate(dir), benchmark_ground ? climate_base(dir).dry : planet::coarse(dir * radius).dry);
}

double Body::altitude(const dvec3& world) const {
    const dvec3 d = world - pos;
    const double r = glm::length(d);
    return r - radius - height(r > 0 ? d / r : dvec3(0, 1, 0));
}

PlanetProfile PlanetProfile::trial(double circumference_m) {
    if (!(circumference_m >= 30e6 && circumference_m <= 35e6))
        throw std::invalid_argument("planet circumference outside design range");
    return {.radius = circumference_m / (2 * std::numbers::pi)};
}

void WorldClock::advance(uint64_t real_us) {
    if (acceleration && real_us > (UINT64_MAX - elapsed_us) / acceleration)
        throw std::overflow_error("planetary clock overflow");
    elapsed_us += real_us * acceleration;
}

dvec3 WorldClock::local_sun(dvec3 star, dvec3 axis) const {
    if (!(glm::length(star) > 0 && glm::length(axis) > 0))
        throw std::invalid_argument("missing astronomical direction");
    const double a = -2 * std::numbers::pi * double(elapsed_us % rotation_us) / rotation_us;
    axis = glm::normalize(axis);
    star = glm::normalize(star);
    return star * cos(a) + glm::cross(axis, star) * sin(a) + axis * glm::dot(axis, star) * (1 - cos(a));
}

World::World(PlanetProfile profile) {
    // A tenth of real distances and radii smaller still, so the sun keeps the size it has in our sky.
    const dvec3 planet(1.5e10, 0, 0);
    const dvec3 moon = planet + 4.0e7 * glm::normalize(dvec3(-0.55, 0.12, 0.8));
    sun_radius = 7.0e7;
    bodies = {{"Planet", Kind::Planet, planet, profile.radius, profile.gravity, profile.atmosphere, -4600, 9000, 0, nullptr},
              {"Moon", Kind::Moon, moon, 2.5e5, 1.62, {}, -14000, 6000, 0, nullptr}};
    bodies[0].rivers = std::make_shared<Rivers>(bodies[0].radius);
}

dvec3 World::gravity(const dvec3& world) const {
    dvec3 sum(0);
    for (const Body& b : bodies) {
        const dvec3 d = b.pos - world;
        const double r = glm::length(d);
        // GM / r2, and falling to nothing towards the centre.
        sum += d * (b.pull * b.radius * b.radius / std::pow(std::max(r, b.radius * 0.5), 3));
    }
    return sum;
}

double World::air(const dvec3& world) const {
    const Body& b = nearest(world);
    const double high = glm::length(world - b.pos) - b.radius;
    return b.air.density <= 0 || high > b.air.top ? 0 : b.air.density * std::exp(-high / b.air.thins);
}

const Body& World::nearest(const dvec3& world) const {
    const Body* best = &bodies[0];
    for (const Body& b : bodies)
        if (glm::length(world - b.pos) - b.radius < glm::length(world - best->pos) - best->radius) best = &b;
    return *best;
}
