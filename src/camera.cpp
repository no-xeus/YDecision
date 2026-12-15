#include "camera.h"
#include <algorithm>

using glm::dvec3;

static const double EYES = 1.7;   // metres above the ground, the lowest it goes

// At a pole the requested reference axis gives no roll information.
static dvec3 perpendicular(const dvec3& axis) {
    return glm::normalize(glm::cross(axis, std::abs(axis.y) < 0.9 ? dvec3(0, 1, 0) : dvec3(1, 0, 0)));
}

void Camera::look_along(const dvec3& forward, const dvec3& up) {
    if (glm::length(forward) < 1e-12) return;
    const dvec3 b = -glm::normalize(forward), side = glm::cross(up, b);
    const dvec3 r = glm::length(side) < 1e-12 ? perpendicular(b) : glm::normalize(side);
    rot = glm::normalize(glm::quat_cast(glm::dmat3(r, glm::cross(b, r), b)));
}

void Camera::step(const World& world, const Input& in, double dt) {
    rot = glm::normalize(rot * glm::angleAxis(-in.look.x, dvec3(0, 1, 0)) * glm::angleAxis(-in.look.y, dvec3(1, 0, 0)) *
                         glm::angleAxis(-in.roll * 1.2 * dt, dvec3(0, 0, 1)));

    const Body* b = &world.nearest(pos);
    double alt = std::max(b->altitude(pos), 0.0);

    // Near the ground the horizon slowly comes level, unless one rolls or looks nearly straight up or down.
    if (in.roll == 0 && alt < 50e3) {
        const dvec3 up = glm::normalize(pos - b->pos), f = forward();
        const double flat = 1 - std::abs(glm::dot(up, f));
        const dvec3 want = glm::cross(f, up);
        if (flat > 0.02) {
            const dvec3 right = rot * dvec3(1, 0, 0), w = glm::normalize(want);
            const double angle = std::atan2(glm::dot(glm::cross(right, w), f), glm::dot(right, w));
            const double k = (1 - std::exp(-4 * dt)) * std::min(flat * 5, 1.0) * (1 - alt / 50e3);
            rot = glm::normalize(glm::angleAxis(angle * k, f) * rot);
        }
    }

    // As fast as the view needs: a brisk run at the ground, the height itself each second in space.
    const double speed = std::clamp(alt * 0.8, 8.0, 2.0e7) * speed_scale * (in.fast ? 4 : 1);
    dvec3 wish = rot * in.move;
    if (glm::length(wish) > 1) wish = glm::normalize(wish);
    vel += (wish * speed - vel) * (1 - std::exp(-8 * dt));

    // Never further in one step than half the way to the nearest surface, so no speed goes through a planet.
    dvec3 move = vel * dt;
    const double far = std::max(alt * 0.5, 5.0);
    if (glm::length(move) > far) move *= far / glm::length(move);
    pos += move;

    b = &world.nearest(pos);
    alt = b->altitude(pos);
    if (alt < EYES) {
        const dvec3 up = glm::normalize(pos - b->pos);
        pos += up * (EYES - alt);
        vel -= up * std::min(glm::dot(vel, up), 0.0);
    }
}

Camera camera_at(const Body& b, const dvec3& dir, double above, const dvec3& towards, double down) {
    Camera c;
    const dvec3 up = glm::normalize(dir);
    c.pos = b.pos + up * (b.radius + b.height(up) + above);
    const dvec3 tangent = towards - up * glm::dot(towards, up);
    const dvec3 ahead = glm::length(tangent) < 1e-12 ? perpendicular(up) : glm::normalize(tangent);
    c.look_along(ahead * std::cos(down) - up * std::sin(down), up);
    return c;
}
