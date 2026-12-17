#pragma once
// Articulation (S7): one joint state for pictures and physics. Joints (hinge, slider, piston) carry the parts whose
// `joint` names them, through parent chains; geometry is authored at each joint's `rest` value. Openings bound to a joint
// map their open share onto it (0 at rest, 1 at the limit farther from rest). Actuators move joints when their supply
// works (electric: powered; hydraulic: a working, powered hydraulic pump on its hydraulic network; manual: by hand),
// within their force or torque, and stop where a moving part or a doorway would hit something.
#include "layout.h"
#include "state.h"

namespace craft {

struct Snapshot;

struct Pose {                                   // child point p (ship axes, as authored) -> origin + rot * p
    dvec3 origin{0};
    dquat rot{1, 0, 0, 0};
    dvec3 apply(const dvec3& p) const { return origin + rot * p; }
};
std::vector<Pose> joint_poses(const Definition& d, const State& s);         // by joint index
Pose part_pose(const Definition& d, const std::vector<Pose>& poses, int component);   // identity when not jointed
Aabb posed_box(const Definition& d, const std::vector<Pose>& poses, int component);
bool moves_with(const Definition& d, int component, int joint);            // on this joint or a child joint
// Flight-control joints (Joint::control): the joint the command drives, and whether a component's deflection comes from
// its pose (it sits on such a joint or under one), so flight must not add the command's deflection again.
double control_target(const Joint& j, double command);                      // rest + gain x command, within the limits
bool controlled(const Definition& d, int component);

// Dependent joints (Joint::follows): the follower's position for its leader at `leader` (piecewise linear in the
// schedule, clamped at its ends), and how near it must be before the leader takes a step.
double scheduled(const Joint& follower, double leader);
double follow_tolerance(const Joint& j);   // fresh() starts every follower at its schedule; `rest` stays the authored pose
double joint_value(const Joint& j, double open_share);                      // opening share -> joint position
double open_share(const Joint& j, double value);

struct Drive {
    bool ok = false;
    double rate = 0;                            // joint units (deg or m) per second
    double capacity = 0;                        // N m for hinges, N otherwise; 0 unlimited (manual: hand strength)
    std::string why;                            // NO_ACTUATOR_POWER, NO_HYDRAULICS, ACTUATOR_FAILED, MANUAL
};
// What can move joint `j` now. `manual_ok`: someone is there to work it by hand.
Drive drive(const Definition& d, const State& s, const Snapshot& sn, int j, bool manual_ok = true);
// Torque or force the actuator must hold against gravity `g` (m/s2, ship axes) at value v: moving mass times lever.
double load(const Definition& d, const State& s, int j, double v, const dvec3& g);
// Potential energy of the parts joint j moves, at v (J, relative): a move that gains it needs the actuator's strength.
double potential(const Definition& d, const State& s, int j, double v, const dvec3& g);

struct Obstacle { std::string id; Aabb box; };
// What a move of joint j to v would hit (moving parts against fixed parts, cargo and obstacles), or "".
std::string obstruction(const Definition& d, const State& s, int j, double v, const std::vector<Obstacle>& extra);
// What stands in a doorway (blocks it from shutting), or "".
std::string in_doorway(const Definition& d, const State& s, int opening, const std::vector<Obstacle>& extra);

struct Removal {
    bool ok = false;
    std::vector<std::string> openings;          // the way out
    std::string blocked_by, code;               // code: REMOVAL_PATH (no way fits), REMOVAL_SHUT (an opening is shut)
};
Removal removal(const Definition& d, const State& s, int component);

// JOINT_SWEEP (warn: a moving part hits a fixed one somewhere in its range), JOINT_SUPPLY (hydraulic actuator without
// a hydraulic pump, electric without power port), JOINT_ACTUATOR (actuator is not an actuator), GEAR_LOAD (warn: gear
// cannot carry the full mass), JOINT_REST (rest outside limits). Control joints: CONTROL_GAIN (no gain), CONTROL_SURFACE
// (warn: moves no lifting surface), CONTROL_SENSE (a +1 command turns the ship the wrong way in forward flight: pitch
// must raise the nose, roll roll right, yaw turn the nose right, flap add lift), CONTROL_SURFACE_TAG (a surface on a
// control joint also carries its own control tag: say it once). Dependent joints: FOLLOW_SCHEDULE (fewer than two
// points, leader values not increasing, not spanning the leader's limits, own values outside its own limits), FOLLOW_CYCLE (it leads itself through a chain), FOLLOW_DRIVEN (it
// also has a flight control or an opening: one source of its target).
void check_joints(const Definition& d, std::vector<Diagnostic>& out);

}  // namespace craft
