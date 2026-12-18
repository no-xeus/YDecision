#pragma once
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

// Immutable rock footprint in metres, relative to the body centre.
// Clip roots rather than changing biome bits or writing P3 removal events.
struct Clearing {
    static constexpr unsigned limit=32;
    glm::dvec3 centre, across, along;
    glm::dvec2 half;

    static Clearing vault(glm::dvec3 centre, glm::dquat rot, bool arch, bool crossing) {
        return {centre,rot*glm::dvec3(1,0,0),rot*glm::dvec3(0,0,-1),
                {crossing ? 8.5 : 6.,arch ? 3. : 12.5}};
    }
    bool contains(glm::dvec3 p) const {
        auto q=p-centre;
        return glm::dot(q,q)<64*64 && std::abs(glm::dot(q,across))<=half.x
                                   && std::abs(glm::dot(q,along))<=half.y;
    }
    struct Projected { glm::vec4 centre, across, along; };
    Projected project(glm::dvec3 eye) const {
        return {{centre-eye,0},{across,half.x},{along,half.y}};
    }
};
static_assert(sizeof(Clearing::Projected)==48);
