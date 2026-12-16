#pragma once
// Runtime use of a compiled ship (S9), still without Vulkan or Jolt: the ship's moving frame and origin rebasing, which
// rooms an eye can see through open portals, which assets must stay resident (required nearby geometry is never
// dropped for the budget: the plan reports the overflow instead), the collision the current state implies (shut leaves
// solid, jointed parts posed), and which LOD nodes to draw. The game binds these to Jolt bodies and the asset stream.
#include "compile.h"
#include "state.h"

namespace craft {

// Ship-local to world: world = pos + rot * local. Occupants and loose things keep ship-local positions, so moving the
// ship or rebasing the world origin never disturbs them; world positions are derived in doubles.
struct ShipFrame {
    dvec3 pos{0}, vel{0}, omega{0};             // world; omega in world axes
    dquat rot{1, 0, 0, 0};
    dvec3 to_world(const dvec3& local) const { return pos + rot * local; }
    dvec3 to_local(const dvec3& world) const { return glm::inverse(rot) * (world - pos); }
    dvec3 dir_to_world(const dvec3& d) const { return rot * d; }
    // World velocity of a point moving at `local_vel` (ship axes) at `local`.
    dvec3 velocity_at(const dvec3& local, const dvec3& local_vel = dvec3(0)) const {
        return vel + glm::cross(omega, rot * local) + rot * local_vel;
    }
    void rebase(const dvec3& shift) { pos -= shift; }   // the world origin moved by `shift`
};
ShipFrame frame_of(const State::Motion& m);   // motion.omega is in ship axes (flight.h); converted here

int room_at(const Definition& d, const dvec3& local, double slack = 0.05);   // compartment index or EXTERIOR

struct View {
    int eye_room = EXTERIOR;
    std::vector<int> rooms;                     // visible, the eye's first
    std::vector<int> portals;                   // openings looked through
    bool exterior = false;                      // the outside (and the hull) is in view
};
// Rooms visible from `eye` through openings at least `min_open` open (stairs, ladders and lifts always pass).
View visible(const Definition& d, const State& s, const dvec3& eye, int max_depth = 8, double min_open = 0.01);

struct Residency {
    std::vector<std::string> keep, drop;        // texture sets, keep sorted by priority
    uint32_t required = 0;                      // sets the view cannot do without
    bool over = false;                          // required alone exceeds the cap: raise it, merge sets, or split rooms
    std::string code;                           // "" or BUDGET_REQUIRED
};
// Required: sets of parts in visible rooms within `near_m` of the eye, and exterior assets while the outside shows.
// The rest by distance until `max_sets`.
Residency plan_residency(const Definition& d, const Compiled& c, const View& v, const dvec3& eye, uint32_t max_sets, double near_m = 30);

// Collision as the state has it: walls, structure and fixed parts as compiled; opening leaves only while the opening is
// less than `open_at` open; jointed parts at their posed boxes.
std::vector<Shape> active_collision(const Definition& d, const Compiled& c, const State& s, double open_at = 0.9);

struct Draw { int node = 0; bool proxy = false; };   // proxy: draw the node's merged stand-in, not its parts
// From outside: descend the LOD tree while a node covers more than `pixels` on screen. From inside: the visible rooms
// at full detail, and the ship's exterior (by the same rule) when the view reaches outside.
std::vector<Draw> select_lod(const Definition& d, const Compiled& c, const View& v, const dvec3& eye, double fov_y, double screen_h, double pixels = 96);

}  // namespace craft
