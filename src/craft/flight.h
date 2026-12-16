#pragma once
// Flight and travel (S6), CPU only. Forces on the ship from its thrusters (systems.h), a SIMPLIFIED aerodynamic model
// (flat lifting surfaces with linear lift to stall, induced and parasitic drag, per-axis hull drag) and gravity
// supplied by the caller; rigid-body integration in double precision; what occupants feel in the moving ship frame;
// flight-envelope alerts; routes (conventional cruise, independent jumps, gates) in real time with arrival exactly
// once. Positions are in the caller's frame (Motion::frame); the game rebases its render origin, not this state.
//
// The aerodynamics validate a flight envelope for games; they do not certify real aircraft. No lift without airflow:
// nothing here holds a ship up except thrust, wings in moving air and the ground the caller provides.
#include "systems.h"

namespace craft {

struct Medium {                                 // at the ship, in the motion frame
    double density = 0, pressure_pa = 0, temp_k = 3;
    dvec3 gravity{0};                           // m/s2
    dvec3 wind{0};                              // m/s, air velocity
    static Medium vacuum(dvec3 g = dvec3(0)) { return {0, 0, 3, g, dvec3(0)}; }
    static Medium sea_level(dvec3 g = dvec3(0, -9.80665, 0)) { return {1.225, 101325, 288.15, g, dvec3(0)}; }
};

struct FlightTuning {                           // test presets
    double area_share = 0.7;                    // hull areas from the dimension box
    dvec3 cd{1.0, 1.1, 0.3};                    // hull drag per ship axis when the definition gives none
    double lift_slope = 5.5, stall_deg = 15, cd0 = 0.02, oswald = 0.8, aspect_ratio = 6;
    double max_q_pa = 60000;                    // structural dynamic pressure (ENVELOPE_Q)
    double max_heat_w_m2 = 1.5e5;               // stagnation heating, Sutton-Graves with a 1 m nose (ENVELOPE_HEATING)
    double atmosphere_pa = 1000;                // above this ambient pressure a vacuum-only ship is out of its envelope
    double arrive_m = 50;                       // cruise arrival radius
    double angular_damping = 0;                 // optional N m s/rad per kg m2, off by default
};

struct Forces {
    MassProperties mass;
    dvec3 force{0};                             // frame axes, all forces including gravity
    dvec3 torque{0};                            // ship axes, about the centre of mass
    dvec3 accel{0}, alpha{0};                   // frame axes / ship axes
    dvec3 lift{0}, drag{0}, thrust{0};          // frame axes
    double q_pa = 0, heat_w_m2 = 0, airspeed = 0, aoa_deg = 0;
    bool stalled = false;
};

// Forces on the ship as it is: thrust from the last systems step, aerodynamics from its motion in the medium.
Forces forces(const Systems& s, const State::Motion& m, const Medium& air, const Controls& c, const FlightTuning& t = {});
// One step: semi-implicit Euler in double precision; `translate` false holds position (a jump moves it instead).
void integrate(State::Motion& m, const Forces& f, double dt, bool translate = true);
// What a body at `at` (ship axes, metres from the datum) feels, ship axes, m/s2: gravity minus the frame's acceleration,
// rotation terms, plus the artificial field (down, -y) of its room. Artificial gravity adds; it never cancels thrust.
dvec3 felt(const Forces& f, const State::Motion& m, const Medium& air, const dvec3& at, double artificial_m_s2);
// ENVELOPE_ENVIRONMENT, ENVELOPE_Q, ENVELOPE_HEATING, ENVELOPE_STALL, ENVELOPE_LIFT (cannot hold itself up here).
std::vector<Alert> envelope(const Systems& s, const Forces& f, const Medium& air, const FlightTuning& t = {});

// ---- Travel. Routes live in State::route, so a journey survives save and reload.
struct Gate { dvec3 from{0}, to{0}; double speed_m_s = 0, capture_m = 5000; };
// "" or a refusal: NO_MOTION, NO_JUMP_DRIVE, JUMP_RANGE, JUMP_SHORT, GATE_FAR, ROUTE_BUSY.
std::string plan_cruise(Systems& s, const dvec3& target);
std::string plan_jump(Systems& s, const dvec3& target);
std::string plan_gate(Systems& s, const Gate& g);
void cancel_route(Systems& s);
struct RouteView {                              // truthful instrument values, from the state
    std::string kind, phase;
    double remaining_m = 0, eta_s = std::numeric_limits<double>::infinity(), spool_left_s = 0;
};
std::optional<RouteView> route_view(const Systems& s);
bool in_transit(const State& s);
// Advances the route by dt after the systems step: spools the drive (it draws full power while the route is spooling),
// moves the ship during a jump or gate transit, detects cruise arrival. Returns ARRIVED or DROPPED once, else "".
std::string travel(Systems& s, double dt, const FlightTuning& t = {});

}  // namespace craft
