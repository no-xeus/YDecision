#pragma once
// Damage and repair (S8). Impacts land on a ship-local damage region and are absorbed layer by layer from the outside
// (armour, structure, utility, insulation, finish). Getting through the structure (the pressure boundary) opens a hole
// into the region's room (one bounded breach per region, which repeat hits enlarge) and damages the parts the region
// covers; losing the utility layer breaks the region's routed connections (burst pipes, cut cables), which systems treat
// as isolated and report as hazards while they are energised or full. Pictures read damage_view(), which is derived from
// the same state, so what is seen and what works agree. No mesh fracture: damage is per region and layer.
//
// A region with no room (an unpressurised bay, such as a small aircraft's tank or engine bay) has no breach to record:
// its hole is the lost structure layer itself (damage_view reports it, sized by how much of the layer is gone), and a
// patch mends that layer as it would seal a breach.
//
// Repair: manual patching and reconnection here, replacement in systems.h; nanotech (`repair_system` parts) restores
// critical parts and structure gradually inside the systems step. Rates, caps, resources: test presets, configurable.
#include "systems.h"

namespace craft {

struct DamageTuning {                           // test presets, not balance
    // Energy to get through one metre of a layer kind (J/m); a layer's share is this times its thickness.
    double armour_j_m = 4e8, structure_j_m = 2.5e8, utility_j_m = 2e7, insulation_j_m = 5e6, finish_j_m = 5e6;
    double thermal_resistance = 4;              // thermal energy struggles to get through, but scorches what it meets
    double scorch_j = 2e7;                      // thermal energy into the armour that fully scorches the finish
    double hole_m2_per_j = 2e-7, min_hole_m2 = 1e-4, max_hole_share = 0.25;   // of the region's largest face
    double explosive_hole = 3;                  // blast holes are larger for the energy
    double part_j = 2e6;                        // energy through the structure that ruins a covered part
    double utility_break = 0.25;                // utility integrity below this breaks the region's connections
    double patch_integrity = 0.5;               // a manual patch restores the structure layer to this
    double patch_s = 900, reconnect_s = 600;    // manual work, for gameplay estimates
};

struct Impact {
    std::string kind = "kinetic";               // kinetic | thermal | explosive
    dvec3 at{0};                                // ship axes
    double energy_j = 0;
    std::string region;                         // optional; else the region whose box holds `at`
};

struct ImpactReport {
    std::string region, code;                   // code: "" or NO_REGION
    std::vector<double> absorbed_j;             // per layer
    double through_j = 0;                       // energy past the structure
    bool penetrated = false;
    double hole_m2 = 0;                         // the region's breach after the impact
    std::vector<std::string> parts_hit, connections_broken;
};

ImpactReport impact(Systems& s, const Impact& i, const DamageTuning& t = {});
// Manual repairs: "" or NO_REGION / NO_BREACH / NOT_BROKEN.
std::string patch(Systems& s, const std::string& region, const DamageTuning& t = {});
std::string reconnect(Systems& s, const std::string& connection);

struct RegionView {                             // for the renderer and inspection
    std::string id;
    std::vector<double> integrity;              // per layer, outside first
    bool hole = false;
    double hole_m2 = 0, scorch = 0;             // scorch: 1 - finish integrity
    int exposed = -1;                           // deepest layer lost (index), -1 none
};
std::vector<RegionView> damage_view(const Systems& s);

}  // namespace craft
