#pragma once
#include "world.h"
#include <glm/gtc/quaternion.hpp>

// Flies freely. Looks along its own -Z with +Y up.
struct Camera {
    glm::dvec3 pos{0};
    glm::dquat rot{1, 0, 0, 0};
    double fov = glm::radians(60.0);   // vertical
    double speed_scale = 1;            // mouse wheel
    glm::dvec3 vel{0};

    struct Input {
        glm::dvec3 move{0};   // right, up, back; each -1..1
        glm::dvec2 look{0};   // radians, right and down positive
        double roll = 0;      // -1..1
        bool fast = false;
    };
    // A ray returns a fraction of the boom. Never push the camera past a close hit.
    static double boom_fraction(double hit) { return hit < 1 ? glm::max(0.0, hit - 0.06) : 1.0; }
    void step(const World& world, const Input& in, double dt);
    void look_along(const glm::dvec3& forward, const glm::dvec3& up);
    glm::dvec3 forward() const { return rot * glm::dvec3(0, 0, -1); }
};

// Stands on a body at a direction from its centre, looking at the horizon and `down` radians below it.
Camera camera_at(const Body& b, const glm::dvec3& dir, double above_ground, const glm::dvec3& towards, double down);
