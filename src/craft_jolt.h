#pragma once
// A compiled SDK ship in Jolt (S9 part 2), beside the legacy craft in sim.cpp and without changing it. The interior is
// its own physics space in ship axes, as Sim's room is for the legacy craft, so occupants and loose things keep their
// ship-local positions through flight and origin rebasing. Walls, floors and fixed parts form one static compound;
// opening leaves and jointed parts are kinematic bodies that follow craft::State (shut leaves solid, ramps and gear
// posed). There is no uniform room gravity: every dynamic body gets what it feels at its own place (craft::felt via the
// callback), so switching artificial gravity off and the ship's acceleration both act on what is aboard.
// The exterior compound (structure and hull-mounted parts) is for a body in the world space.
#include "craft/runtime.h"

#include <Jolt/Jolt.h>
#include <Jolt/Physics/Collision/Shape/Shape.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <functional>
#include <memory>

class CraftBody {
public:
    CraftBody(const craft::Definition& d, const craft::Compiled& c);
    ~CraftBody();
    CraftBody(const CraftBody&) = delete;
    CraftBody& operator=(const CraftBody&) = delete;

    void sync(const craft::State& s);                       // leaves in or out, jointed parts to their poses
    // One step of the interior: `felt(at)` is what a body at `at` (ship axes) feels, m/s2 ship axes.
    void step(double dt, const std::function<glm::dvec3(const glm::dvec3&)>& felt);

    JPH::PhysicsSystem& room();                             // ship axes; add occupants and loose things here
    JPH::BodyID add_loose(const glm::dvec3& at, const glm::dvec3& half, double mass_kg, const glm::dvec3& vel = glm::dvec3(0));
    glm::dvec3 position(JPH::BodyID id) const;
    double ray(const glm::dvec3& from, const glm::dvec3& to) const;   // share of the way to the first hit, 1 none
    JPH::ShapeRefC exterior() const;                        // for a world-space body

    struct Counts { size_t static_shapes = 0, leaves = 0, jointed = 0, exterior_shapes = 0; };
    Counts counts() const;

private:
    struct Impl;
    std::unique_ptr<Impl> m_;
};
