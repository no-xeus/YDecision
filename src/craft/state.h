#pragma once
// Persistent per-instance state, kept apart from the immutable definition. Keyed by stable IDs, never by order, so a
// definition may gain, lose or reorder things without corrupting saves: unknown keys are kept and reported, not applied.
#include "def.h"

#include <set>

namespace craft {

struct State {
    std::string ship, definition, instance;     // definition: digest it was made for
    double time_s = 0;
    struct Part {
        std::string serial;                     // a replaced part gets a new serial in the same slot
        double condition = 1, fill = 0, temp_k = 293.15;
        double level = 0;                       // S5: running share (thruster spool, reactor start), 0..1
        bool on = true;
    };
    std::map<std::string, Part> components;
    std::map<std::string, bool> switches;       // e.g. gravity, oxygen_recycling
    std::map<std::string, int> controls;        // cockpit control positions; "<id>.guard" 1 while its guard is lifted
    struct Gas { double o2_kg = 0, n2_kg = 0, co2_kg = 0, water_kg = 0, temp_k = 293.15; };
    std::map<std::string, Gas> compartments;
    std::map<std::string, double> joints;       // position within limits
    std::map<std::string, double> joint_targets;   // S7: commanded positions of joints not bound to an opening
    std::map<std::string, std::vector<double>> damage;   // region: integrity per layer, 0..1
    struct Cargo { std::string id; dvec3 at{0}; double mass_kg = 0; };
    std::vector<Cargo> cargo;
    // S5 additions (optional in ydship-state/1; older states read with their defaults).
    struct Door { double pos = 0, target = 0; };            // open share now and commanded
    std::map<std::string, Door> openings;
    struct Breach { std::string id, compartment; double area_m2 = 0; };
    std::vector<Breach> breaches;
    std::map<std::string, int> occupants;       // people per compartment
    double hull_temp_k = 293.15;                // the structure as one thermal node
    std::map<std::string, double> ledger;       // running totals of conserved quantities (see systems.h)
    // S6: where the ship is and the journey under way.
    struct Motion { std::string frame; dvec3 pos{0}, vel{0}; dquat rot{1, 0, 0, 0}; dvec3 omega{0}; };
    std::optional<Motion> motion;
    struct Route {
        std::string kind, phase;                // cruise | jump | gate; spool, transit, cruise, arrived, dropped
        dvec3 origin{0}, target{0};
        double spooled_s = 0, travelled_m = 0, speed_m_s = 0;
        bool reported = false;                  // the arrival has been announced (exactly once)
    };
    std::optional<Route> route;
    std::set<std::string> broken;               // S8: connections cut or burst (pass nothing until reconnected)
    json::Value unknown{json::Value::Object};   // orphans kept for a later definition

    double fill(const Definition& d, int component) const;
};

// A ship as built: every part new, tanks at `fill`, compartments at sea-level air at 293 K.
State fresh(const Definition& d, double fill = 1.0);
std::string save(const State& s);
// Reads state for `d`; orphans and digest mismatch are warnings, values that cannot apply are errors.
std::optional<State> read_state(const Definition& d, const std::string& text, std::vector<Diagnostic>* out, const std::string& file = "<state>");

}  // namespace craft
