#pragma once
// Things that fall, roll and are pushed, and the person who walks among them. Jolt does the collisions.
//
// Jolt counts from an origin that stays within a few kilometres of the person and moves along with them. The ground it
// feels is the finest level of the same patches one sees, made around whatever moves near it.
#include "world.h"
#include <cstdint>
#include <glm/gtc/quaternion.hpp>
#include <memory>
#include <vector>

struct Thing {
    enum Kind : uint32_t { Box, Ball } kind;
    uint32_t id;
    glm::dvec3 pos;        // world
    glm::dquat rot;
    glm::vec3 half;        // half the size
    glm::vec3 color;
    float mass;
    bool asleep;
};

struct ThingSpec {
    Thing::Kind kind = Thing::Box;
    glm::dvec3 pos{0}, vel{0};
    glm::dquat rot{1, 0, 0, 0};
    glm::vec3 half{0.5f};
    glm::vec3 color{0.6f};
    float density = 300;   // kg/m3
};

struct Walk {                  // what the person wants
    glm::dvec2 move{0};        // right, ahead; each -1..1
    glm::dvec2 look{0};        // radians, right and down positive
    bool run = false, jump = false;
};

struct Person {
    glm::dvec3 feet{0}, eyes{0};   // world
    glm::dvec3 vel{0};
    glm::dquat rot{1, 0, 0, 0};    // of the eyes
    glm::dvec3 up{0, 1, 0};
    bool on_ground = false;
};

class Sim {
public:
    static constexpr double STEP = 1 / 120.0;
    static constexpr double TALL = 1.8, WIDE = 0.3, EYES = 1.68;   // the person, metres; WIDE is a radius
    static constexpr size_t MOST = 512;                            // things; the oldest make room

    explicit Sim(const World& world);
    ~Sim();

    void advance(double seconds);      // any time; steps of STEP inside
    void step();

    uint32_t add(const ThingSpec& spec);
    void clear();
    std::vector<Thing> things() const;   // where they are between the last two steps
    Thing thing(uint32_t id) const;      // exactly, after the last step

    void enter(const glm::dvec3& feet, const glm::dvec3& forward, const glm::dvec3& vel = glm::dvec3(0));
    void leave();
    bool present() const;
    void want(const Walk& w);            // looking adds up, the rest holds until the next call
    Person person() const;               // between the last two steps
    Person person_now() const;           // exactly, after the last step

    struct Stats {
        size_t things = 0, awake = 0, tiles = 0;
        int waited = 0;                  // times a step had to wait for ground, ever
        int rescued = 0;                 // things found below the ground and put back, ever
        double ms = 0;                   // a recent step
    } stats;

private:
    struct Impl;
    std::unique_ptr<Impl> in_;
};
