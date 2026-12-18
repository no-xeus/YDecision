#pragma once
// Things that fall, roll and are pushed, and the person who walks among them. Jolt does the collisions.
//
// Jolt counts from an origin that stays within a few kilometres of the person and moves along with them. The ground it
// feels is the finest level of the same patches one sees, made around whatever moves near it.
//
// The inside of the ship is a second, separate world in which the ship stands still and gravity points to its floor. What
// passes the ramp changes from one world to the other with its place and speed. So one walks in a rolling ship as in a
// house, and crates on its floor lie as still as on the ground.
#include "proxy.h"
#include "ship.h"
#include "world.h"
#include <cstdint>
#include <glm/gtc/quaternion.hpp>
#include <memory>
#include <optional>
#include <vector>

class Vessel;

struct Thing {
    // Only the first two fall about. Proxy: an asset's shadow box (src/assets.h), not drawn itself.
    enum Kind : uint32_t { Box, Ball, Shade, Plain, Lamp, Crop, Flame = 6, Proxy = 7 } kind;
    uint32_t id;
    glm::dvec3 pos;        // world
    glm::dquat rot;
    glm::vec3 half;        // half the size
    glm::vec3 color;
    float mass;
    bool asleep = false, aboard = false;
    bool in_hand = false;  // of the person whose eyes one sees with: drawn before all else, so it goes into no wall
    uint32_t asset = 0;    // with a proxy: the asset drawn for it (src/assets.h), pos its pivot; 0 none
};

struct ThingSpec {
    Thing::Kind kind = Thing::Box;
    glm::dvec3 pos{0}, vel{0};
    glm::dquat rot{1, 0, 0, 0};
    glm::vec3 half{0.5f};
    glm::vec3 color{0.6f};
    float density = 300;   // kg/m3
    // An asset's own collision instead of a box or ball: pos is its pivot, mass is density times the proxy's volume.
    std::shared_ptr<const Proxy> proxy;
    uint32_t asset = 0;    // handed back in Thing::asset
};

struct Fixed {             // an asset that stays where it is put: walls, rocks, kit pieces
    std::shared_ptr<const Proxy> proxy;
    glm::dvec3 pos{0};     // its pivot, world
    glm::dquat rot{1, 0, 0, 0};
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
    glm::dvec3 going{0}, wish{0};  // speed over what the person stands on, and the one they want; world axes
    double grip = 0;               // how fast that can change on their feet, m/s2
    double air = 0;                // kg/m3 round them, outside the ship
    bool on_ground = false, aboard = false, seated = false;
};

// What the person holds things with. The hands and the gun differ only in reach and strength.
struct Grip {
    double reach;                  // metres from the eyes at which it can take hold
    double least, most;            // how far from the eyes the thing is held
    double force;                  // newtons; what weighs more stays down
    double throw_speed, throw_push;   // m/s at most, and N s at most
    double gap, low;               // between body and thing at least, and how far below the line of sight it is held, metres
};
inline constexpr Grip HANDS{2.3, 0.5, 0.8, 700, 7, 250, 0.02, 0.28};
inline constexpr Grip GUN{30, 1.6, 12, 6000, 25, 3000, 0.25, 0};

struct Target {                    // what one looks at; id 0 when it cannot be taken
    uint32_t id = 0;
    double distance = 0, mass = 0, weight = 0;   // weight in newtons, where it is
    glm::dvec3 point{0};           // world
};
struct Held {
    uint32_t id = 0;               // 0: nothing
    glm::dvec3 pos{0};             // its middle, world, between the last two steps
    double mass = 0, weight = 0, strain = 0;   // weight in newtons, where it is; strain: share of the force in use
};

struct ShipState {
    glm::dvec3 pos{0}, vel{0}, spin{0};   // world; pos is the middle of the floor, vel that of the middle of the mass
    glm::dquat rot{1, 0, 0, 0};
    glm::dvec3 com{0};                    // ship's axes
    double mass = 0, height = 0;          // all aboard; feet above ground
    double air_lift = 0, jet_lift = 0;    // newtons against gravity
    double ramp = 0, door = 0, gear = 1;  // 0 shut or in, 1 open or out
    int legs = 0;                         // that touch
    double ramp_angle = 0, burn = 0;      // as ship::ramp takes it; of the main engines, 0..1
    double leg[ship::LEGS] = {};          // how far each is out, metres
    bool engines = false, assist = false;  // flight computer switches for cabin displays
    bool ramp_wanted = false, door_wanted = false;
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
    // Static site structures and nearby resident capsules, all in world coordinates.
    void surroundings(const std::vector<Thing>& structures, const std::vector<Person>& residents);
    // Assets that stay put, with their own collision. Bodies are made again only when the list changes.
    void fixed(const std::vector<Fixed>& assets);
    std::vector<Thing> things() const;   // where they are between the last two steps
    Thing thing(uint32_t id) const;      // exactly, after the last step

    void enter(const glm::dvec3& feet, const glm::dvec3& forward, const glm::dvec3& vel = glm::dvec3(0));
    void leave();
    bool present() const;
    void want(const Walk& w);            // looking adds up, the rest holds until the next call
    Person person() const;               // between the last two steps
    Person person_now() const;           // exactly, after the last step

    // The ship, one so far.
    void put_ship(const glm::dvec3& ground, const glm::dvec3& forward, double above = 0);   // above ground
    // The same ship with all that is in it, set down somewhere else. Whoever is aboard comes along.
    void move_ship(const glm::dvec3& ground, const glm::dvec3& forward, double above = 0, const glm::dvec3& vel = glm::dvec3(0));
    void board();                                 // straight into the pilot's seat
    bool has_ship() const;
    // Hard planetary landing observed on a fixed physics step, in world metres.
    std::optional<glm::dvec3> take_crash();
    ShipState ship() const;                       // between the last two steps
    ShipState ship_now() const;                   // exactly, after the last step
    std::vector<Thing> flames() const;            // of its thrusters, for pictures
    ship::Computer& computer();
    void fly(const ship::Pilot& p);               // heard only while someone sits
    void toggle_ramp();
    void toggle_door();
    void sit();
    void stand_up();
    enum class Use { Nothing, Seat, Door, Ramp };
    Use in_reach() const;                         // what the person could use where they stand and look
    void use();

    // An SDK ship (src/vessel.h, Spacecraft SDK S6b), one at a time beside the legacy craft. Sim steps it on the same
    // fixed step, carries its exterior as a moving body in the world and the person in its rooms (their own Jolt space).
    void put_craft(std::unique_ptr<Vessel> v);    // replaces any; whoever is aboard steps out first; nullptr removes
    Vessel* craft();
    const Vessel* craft() const;
    bool in_craft() const;                        // the person is in its rooms
    void board_craft(int opening);                // through an exterior opening into the room inside it
    void leave_craft(int opening);                // out through it: onto the ground below, or into space beside the hull
    void sit_craft(int component);                // a seat, bed or the helm (the helm takes the controls)
    void stand_in_craft(const glm::dvec3& feet, const glm::dvec3& facing);   // ship axes: put back where one stood (resume, tests)
    glm::dvec3 craft_eyes() const;                // ship axes, while in it
    glm::dvec3 craft_look() const;
    double blend() const;                         // 0..1 between the last two steps, as person() and frame_between draw them

    // How far one gets from one place to another, 0..1, before something is in the way; in the space the person is in.
    double ray(const glm::dvec3& from, const glm::dvec3& to) const;

    // Lifting, carrying and throwing. The thing is pushed with a limited force, so weight, walls and speed stay real; in
    // free fall the person is pushed back as hard.
    Target aim(const Grip& g) const;
    bool grab(const Grip& g);
    void let_go();
    void fling(const Grip& g);                    // what is held, or a push to what one looks at
    void reach_out(double metres);                // nearer or further
    void turn_held(const glm::dvec2& by);         // radians, right and down positive
    Held held() const;

    struct Stats {
        size_t things = 0, awake = 0, tiles = 0;
        size_t built=0;
        double collision_ms=0; // cumulative terrain build and Jolt cooking for installed tiles
        int waited = 0;                  // times a step had to wait for ground, ever
        int rescued = 0;                 // things found below the ground and put back, ever
        double ms = 0;                   // a recent step
    } stats;

private:
    struct Impl;
    std::unique_ptr<Impl> in_;
};
