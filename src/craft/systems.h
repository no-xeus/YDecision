#pragma once
// Ship systems on a fixed CPU step (S5): propellant feed, reactors and batteries on power islands with priority
// shedding, heat in every part, coolant loops to radiators (air and vacuum), the structure as one thermal node,
// compartment gas by species through openings and breaches, breathing and near-perfect oxygen recycling, automatic
// breach isolation and state-derived emergency timers. No Vulkan, no Jolt: the game reads the snapshot.
//
// Everything persistent lives in craft::State, so save, read and step again gives the same numbers as never saving.
// The model is simplified and every coefficient in Tuning is a labelled test preset, not engineering or lore.
#include "def.h"
#include "state.h"

#include <optional>
#include <array>
#include <limits>

namespace craft {

struct Tuning {                                 // test presets (Documentation/SpacecraftSDK.md, S5)
    double dt = 1.0 / 120;                      // the game's fixed step
    double coarse_dt = 1.0;                     // advance() step while nothing fast is happening
    double part_cp = 500;                       // J/(kg K), parts and structure (steel-like)
    double coolant_delta_k = 60;                // a cooled part sheds its rated heat at this difference to the loop
    double air_h = 6;                           // W/(m2 K) part surface to room air at 1 atm
    double wall_u = 0.8;                        // W/(m2 K) room air to the structure through insulation
    double jacket_share = 0.1;                  // loop-cooled parts are jacketed: this share of air_h reaches room air
    double room_setpoint_k = 293.15, thermostat_band_k = 3;   // heat exchangers: setpoint_k capability overrides
    double door_mixing_w_m2k = 30;              // air exchange through an open doorway, per m2 of opening
    double hull_emissivity = 0.3, hull_convection = 12, hull_area_share = 0.7;   // of the dimension box's area
    double sky_k = 3, derate_from = 0.92;       // derate starts at this share of max_temp_k, nil at max
    double overheat_wear_per_s = 0.002;         // condition lost per second per 10 K above max_temp_k
    double discharge = 0.62;                    // orifice coefficient for openings and holes
    double unsealed_leak = 0.02;                // share of a shut non-sealing opening that still passes gas
    double interlock_pa = 5000;                 // a sealing opening refuses to open across this difference
    double manual_s = 1.5;                      // a door without drive, by hand
    double fail_close_s = 2.0;                  // a fail-shut door when power goes
    double isolation_drop = 0.97;               // breach alarm once a room falls below this share of 101.325 kPa
    // Per person: O2 0.84 kg/day, CO2 1.0 kg/day, 100 W.
    double o2_per_person = 0.84 / 86400, co2_per_person = 1.0 / 86400, heat_per_person = 100;
    // Breathability: separate from pressure.
    double min_pp_o2 = 16000, max_pp_o2 = 60000, max_pp_co2 = 3000, min_pressure = 6300, min_temp = 268, max_temp = 323;
};

struct Environment {                            // outside the hull, at the ship
    double pressure_pa = 0, temp_k = 3;         // vacuum by default (temp is the radiative sink)
    double o2_share = 0.2314;                   // by mass, of the outside air when pressure_pa > 0
    double air_temp_k = 288;                    // convective sink when pressure_pa > 0
    dvec3 load_g{0, -9.80665, 0};               // what moving parts weigh, ship axes (flight.h felt()); for actuator loads
    static Environment vacuum() { return {}; }
    static Environment sea_level() { return {101325, 288, 0.2314, 288}; }
};

struct Controls {
    double throttle = 0;                        // every thruster, 0..1
    std::map<std::string, double> thruster;     // per component, overrides throttle
    double pitch = 0, roll = 0, yaw = 0, flap = 0;   // control surfaces, -1..1 (flight.h)
    bool gimbal_trim = true;                    // assist: gimballed engines aim their thrust through the centre of mass
    dvec3 attitude{0};                          // reaction wheels: pitch (nose up), yaw (nose right), roll (right), -1..1
    // The pilot's hand on stick and pedals before any augmentation (pitch, yaw, roll): what inceptor joints show.
    // Unset, they show the surface commands above.
    std::optional<dvec3> hand;
};

enum class Air { Ok, Vacuum, Hypoxic, Hyperoxic, Carbon_dioxide, Cold, Hot };
const char* name(Air a);

struct Alert {
    std::string code, subject;                  // BREACH, BREACH_ISOLATED, LIFE_SUPPORT, OVERHEAT, POWER_SHED, NO_PROPELLANT
    double timer_s = std::numeric_limits<double>::infinity();   // until the subject stops being breathable / working
    std::string detail;
};

struct Snapshot {                               // read-only, rebuilt every step
    struct Part {
        bool powered = false, working = false;  // working: on, condition > 0, fed, below max temperature
        bool repairing = false;                 // nanotech at work: the visual cue
        double draw_w = 0, output = 0;          // output: W for sources, N for thrusters, kg/s for pumps
        double generated_w = 0;                 // electrical output (reactors, batteries discharging, engine generators)
        double derate = 1, heat_w = 0;
        dvec3 force{0};                         // thrusters, ship axes, at the component
    };
    std::vector<Part> parts;                    // by component index
    struct Room {
        double pressure_pa = 0, pp_o2 = 0, pp_co2 = 0, temp_k = 0, gravity_m_s2 = 0;
        Air air = Air::Vacuum;
        bool breached = false, isolated = true;
    };
    std::vector<Room> rooms;                    // by compartment index
    double generated_w = 0, demand_w = 0, served_w = 0, battery_w = 0;   // battery_w > 0 discharging
    std::vector<Alert> alerts;
    dvec3 thrust{0}, torque{0};                 // about the definition's datum
    double propellant_kg_s = 0;
    double max_dp_pa = 0;                       // largest pressure difference across an open link
};

class Systems {
public:
    Systems(const Definition& d, State s, Tuning t = {});
    Systems(const Systems&) = delete;
    Systems& operator=(const Systems&) = delete;

    void step(const Controls& c, const Environment& e);                  // one fixed step of tuning.dt
    // Advances `seconds`, using coarse steps whenever nothing fast is going on. Returns steps taken.
    int advance(double seconds, const Controls& c, const Environment& e, int max_steps = 1 << 20);

    // Commands. Returns "" or a stable refusal code.
    std::string set_on(const std::string& component, bool on);
    void set_switch(const std::string& name, bool on);                  // gravity, oxygen_recycling
    std::string command(const std::string& opening, bool open, bool force = false);   // EQUALIZE, NO_OPENING
    std::string breach(const std::string& id, const std::string& compartment, double area_m2);
    void seal(const std::string& breach_id);
    std::string set_condition(const std::string& component, double condition);
    std::string set_fill(const std::string& component, double fill);   // a tank's or battery's share held (refuel, tests); NOT_A_STORE
    std::string replace(const std::string& component, const std::string& serial);   // new part in the same slot
    void set_occupants(const std::string& compartment, int n);
    // S7. Joints not bound to an opening (gear, vectored thrusters, cranes) move to a commanded position.
    std::string command_joint(const std::string& joint, double value);   // NO_JOINT
    void set_obstacle(const std::string& id, const dvec3& min, const dvec3& max);   // a person or thing in the way
    void clear_obstacle(const std::string& id);
    // Out through the ship's openings (they must be open) and back in. REMOVAL_PATH, REMOVAL_SHUT, NOT_REMOVED.
    std::string remove(const std::string& component);
    std::string install(const std::string& component, const std::string& serial);

    const State& state() const { return s_; }
    State& state_for_flight() { return s_; }      // motion and route only (flight.h); systems keep the rest
    State& edit_state() { return s_; }            // damage.h and tests: impacts, patches, reconnections
    const Snapshot& snapshot() const { return snap_; }
    const Definition& definition() const { return d_; }
    double stored_heat_j() const;               // sum of C*T over parts, structure and room air (for the ledger)
    double gas_kg() const;
    bool quiet(const Controls& c) const;        // nothing that needs fine steps

private:
    void integrate(const Controls& c, const Environment& e, double dt);
    const Definition& d_;
    State s_;
    Tuning t_;
    Snapshot snap_;
    std::vector<State::Part*> part_;            // by component index into s_
    std::vector<State::Gas*> gas_;              // by compartment index, nullptr when unpressurised
    std::vector<double> volume_;
    double structure_c_ = 0, hull_area_ = 0, last_outside_ = 0;
    std::vector<std::pair<std::string, std::pair<dvec3, dvec3>>> obstacles_;   // runtime input, like the environment
};

}  // namespace craft
