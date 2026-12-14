#pragma once
// The ship as a machine: its shape, what the air does to it, its thrusters, and the computer that fires them.
// Knows nothing about collisions or pictures. In the ship's own axes: x right, y up, z back; the floor inside is y = 0.
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <vector>

namespace ship {

struct Part {
    enum Look : uint32_t { Hull, Lamp, Glass } look;
    glm::vec3 at, half;
    glm::quat rot{1, 0, 0, 0};
    glm::vec3 color;
    float weight;          // per volume, only to find the middle of the mass
    bool solid;
};
const std::vector<Part>& hull();   // all that does not move

constexpr double MASS = 24000;                                  // kg, empty
inline const glm::dvec3 INERTIA{255e3, 320e3, 105e3};           // kg m2 round x, y, z
inline const glm::dvec3 ROOM_LOW{-2, -0.1, -5}, ROOM_HIGH{2, 2.4, 5};   // where the ship's own gravity holds
constexpr double ROOM_GRAVITY = 9.81;

// The ramp is also the rear door: hinged at the end of the floor, upright when shut.
constexpr double RAMP_LONG = 2.5, RAMP_WIDE = 3.2, RAMP_THICK = 0.12, RAMP_SHUT = 1.5707963, RAMP_LOWEST = -0.65;
constexpr double DOOR_SLIDES = 1.25;
Part ramp(double angle);
Part door(double open);            // 0..1, between cockpit and hold

inline const glm::dvec3 SEAT{0, 0, -3.3}, SEAT_EYES{0, 1.28, -3.42}, SEAT_EXIT{0, 0.03, -2.45};

constexpr int LEGS = 4;
constexpr double LEG_LONG = 1.15, LEG_TRAVEL = 0.5, LEG_SPRING = 290e3, LEG_DAMPING = 52e3;
extern const glm::dvec3 LEG_AT[LEGS];   // where a leg leaves the hull; it points down

struct Wrench {
    glm::dvec3 force{0}, torque{0};     // torque round the middle of the mass
};

struct Pilot {
    glm::dvec3 move{0};                 // right, up, back; each -1..1
    glm::dvec3 turn{0};                 // nose up, nose right, roll right; each -1..1
};

// Push of the air on hull, wings, fins and flaps. All in the ship's axes; `vel` is of the middle of the mass.
Wrench air_push(const glm::dvec3& com, const glm::dvec3& vel, const glm::dvec3& spin, double density, const glm::dvec3& turn);

struct Thruster {
    glm::dvec3 at, push;                // push is the way it drives the ship
    double most;                        // newtons
    double works = 1;                   // 0 when broken
};
std::vector<Thruster> thrusters(const glm::dvec3& com);

struct State {                          // in the world's axes unless said otherwise
    glm::dquat rot{1, 0, 0, 0};
    glm::dvec3 pos{0}, vel{0}, spin{0}, gravity{0}, up{0, 1, 0};
    double mass = MASS;                 // with all aboard
    double clearance = 1e9;             // feet above ground
    int legs = 0;                       // that touch
    Wrench air;                         // ship's axes
    glm::dvec3 load{0};                 // torque from what is aboard, ship's axes
};

class Computer {
public:
    bool engines = true, assist = true, gear_down = true;
    double limit = 120;                 // m/s the pilot's full push asks for
    std::vector<Thruster> jets;
    std::vector<double> fire;           // 0..1 of each, as it burns now
    bool resting = false;               // stands on its legs with the engines idle

    // What the thrusters do during the next `dt`, in the ship's axes. Without a pilot it keeps course and attitude.
    Wrench step(const glm::dvec3& com, const State& s, const Pilot* pilot, double dt);
    void forget() { holding_ = steady_ = parked_ = false; }   // after a jump: the old place and course mean nothing
    double most_up() const;             // newtons all working lift thrusters have together

private:
    double burn_for(const glm::dvec3& com, const Wrench& want);
    void share_out(const glm::dvec3& com, const Wrench& want);
    std::vector<double> ask_;
    bool holding_ = false, steady_ = false, parked_ = false;   // speed, attitude, place
    glm::dvec3 spot_{0};
    glm::dvec3 hold_vel_{0}, hold_up_{0, 1, 0};
    glm::dquat hold_rot_{1, 0, 0, 0};
};

}   // namespace ship
