#pragma once
#include "travel.h"

// One set of world-space boxes supplies the collision shapes and the picture.
struct Site {
    enum class Surface { Yard = 1, Lunar, Rail, Transit };
    const char* name;
    glm::dvec3 centre;
    std::vector<Thing> parts;
    Surface surface;
    glm::dvec3 right, forward;
    glm::dvec2 local(const glm::dvec3& point) const {
        const auto d = point - centre;
        return {glm::dot(d, right), glm::dot(d, forward)};
    }
    // Leave the landing approach and workshop floors clear, blending into the rubble.
    double stone_scale(const glm::dvec3& point) const {
        const auto p = glm::abs(local(point) - glm::dvec2(0, 6));
        return glm::smoothstep(0.0, 3.0, std::max(p.x - 10.5, p.y - 10.0));
    }
};

std::vector<Site> build_sites(const World& world, const std::vector<Place>& places);
const Site* local_site(const std::vector<Site>& sites, const glm::dvec3& eye);
