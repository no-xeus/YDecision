#pragma once
// An SDK ship in the playable game (Spacecraft SDK S6b/S9, Documentation/SpacecraftSDK.md), beside the legacy craft in
// sim.cpp and without changing it. A Vessel owns one ship's definition, compiled data, systems, flight, route, joints,
// damage and its Jolt interior (CraftBody), and says which benchmark assets to draw. No Vulkan here: the game turns the
// pieces into props for the asset stream.
//
// Motion is in world coordinates, double precision, integrated on the game's fixed step by craft::forces/integrate with
// the world's gravity and air. The ground is the same terrain function pictures and physics use (Body::altitude): the
// hull's lowest points press on it with a stiff spring and damper, and so do the wheels of landing-gear legs that are
// down and locked, at their posed places, on their own spring, damper and travel (then a hard stop). A leg that is
// moving or not locked down carries nothing, so the structure takes the load. Occupants keep ship-local places; what they feel is
// craft::felt (gravity, the ship's acceleration and turn, and the artificial field of their room).
//
// Geometry is BENCHMARK GEOMETRY from tools/craft_assets.py (the "dressing"): room shells, plated exteriors, merged
// stand-ins, component boxes and door leaves. It shows scale, layout and streaming; it is not production art.
#include "craft/damage.h"
#include "craft/flight.h"
#include "craft/panel.h"
#include "craft/runtime.h"
#include "craft_jolt.h"
#include "vegetation.h"
#include "world.h"

#include <memory>
#include <string>
#include <vector>

struct VesselPiece {                // one asset instance to draw
    std::string file;               // .yda, absolute path
    uint32_t key = 0;               // stable for this piece while it exists (LOD fades)
    glm::dvec3 pos{0};              // pivot, world
    glm::dquat rot{1, 0, 0, 0};
    float glow = 0;                 // > 0: inside, lit by the cabin lamps
    bool required = false;          // visible and near: must be drawn
    bool hold = false;              // not drawn: kept on the card for a sudden view (Prop::hold)
};

// Cockpit panels (craft/panel.h) as the game draws them: a lit lamp, and a screen's corners and what it shows.
struct VesselLamp { glm::dvec3 pos{0}, normal{0, 0, 1}; double size = 0.01; glm::vec3 colour{1}; double lit = 0; int indicator = -1; };
struct VesselScreen {
    int display = -1;
    glm::dvec3 centre{0}, right{0}, up{0};   // world, half extents
    bool powered = false;
};

struct VesselFlame { glm::dvec3 pos{0}; glm::dquat rot{1, 0, 0, 0}; glm::vec3 half{0}; double burn = 0; };
// What damage looks like on the benchmark hull, drawn with the engine's own boxes (no art): a dark hole through the
// plating, scorched finish, a pale patch over a repaired breach, air venting out of a hole, a red lamp on a failed part.
struct VesselMark {
    enum Kind { Hole, Scorch, Patch, Vent, Fault } kind = Hole;
    glm::dvec3 pos{0};
    glm::dquat rot{1, 0, 0, 0};
    glm::vec3 half{0};
    double strength = 1;
};

class Vessel {
public:
    // ship: craft/ships/<id>.ship.json; dressing: the folder tools/craft_assets.py wrote for it (build/assets/craft/<id>).
    static std::unique_ptr<Vessel> open(const std::string& ship, const std::string& dressing, std::string& error);
    ~Vessel();

    const craft::Definition& def() const;
    const craft::Compiled& compiled() const;
    craft::Systems& systems();
    const craft::Systems& systems() const;
    CraftBody& body();

    // Standing on the ground at `ground` (world), nose along `forward`; every switch as built, gravity generator off.
    void set_down(const World& w, const glm::dvec3& ground, const glm::dvec3& forward);
    // Free in space: in a circular orbit `height` above the nearest body's ground, gravity generator on.
    // In the air `height` over the ground at `ground`, sinking at `sink` m/s, level: the last moments of a landing.
    void set_above(const World& w, const glm::dvec3& ground, const glm::dvec3& forward, double height, double sink);
    void put_in_orbit(const World& w, const glm::dvec3& over, const glm::dvec3& forward, double height);
    craft::ShipFrame frame() const;                 // after the last step
    craft::ShipFrame frame_between(double t) const; // between the last two steps, 0..1

    struct Helm {
        double throttle = 0;                        // held, 0..1
        glm::dvec3 stick{0};                        // pitch (nose up), yaw (nose right), roll (right), -1..1
        double flap = 0;
        bool assist = true;                         // rate damping through wheels and surfaces; gimbal trim
    } helm;
    bool piloted = false;                           // someone sits at the helm: the helm's inputs are heard

    void step(const World& w, double dt);           // the game's fixed step
    // Trees (src/vegetation.h): when set, trunks near the ground push on the hull, and one pushed harder than it holds is
    // felled (the ecology remembers it). Leaves and shrubs give way. Null: no trees (the moon, tests without ecology).
    Vegetation* vegetation = nullptr;
    struct TreeContacts { int touching = 0; size_t felled = 0, near = 0; double force_n = 0; std::string last; } trees;
    // Trees inside the hull's outline where it stands now (spawning on a clear spot).
    std::vector<Tree> trees_inside(Vegetation& veg) const;
    std::string take_arrival();                     // ARRIVED or DROPPED, once
    glm::dvec3 felt(const glm::dvec3& local) const; // m/s2, ship axes, at a ship-local place
    bool landed() const { return contacts_ > 2; }
    bool parked() const { return parked_; }

    // Truthful readings for the instruments, from the state and the last step.
    struct Readings {
        double speed = 0, vertical = 0, clearance = 0, airspeed = 0, aoa = 0, q = 0, mass = 0;
        double thrust_n = 0, propellant_kg = 0, propellant_share = 0, generated_w = 0, demand_w = 0, battery_w = 0;
        double felt_g = 0;                          // at the helm, in g
        std::string body, envelope;                 // nearest body; envelope alerts, comma separated
        std::vector<craft::Alert> alerts;
        std::optional<craft::RouteView> route;
        bool gravity = false, wheels = false, surfaces = false;
        struct Leg {                                // landing gear, from the joint state and the last step's contact
            std::string id;
            double down = 1;                        // 1 down, 0 up (share of its joint's travel from stowed)
            bool locked = true, moving = false, stuck = false;   // stuck: its drive failed, or a door it waits for did
            double compression_m = 0, travel_m = 0, load_n = 0;
            double doors = 1;                       // least open share of the dependent joints that follow it (1: none)
            std::string why;                        // JOINT_STUCK / JOINT_WAIT detail
        };
        std::vector<Leg> gear;
        bool weight_on_wheels = false;
    };
    Readings readings(const World& w) const;

    // Landing gear: every leg's joint to its rest (down) or to its far limit (up), through the legs' actuators.
    // Refused with weight on the wheels: "WEIGHT_ON_WHEELS". "" when commanded (it may still stick: JOINT_STUCK alerts).
    std::string gear(bool down);
    bool gear_down() const;                         // what was last commanded (as built: down)

    // Jumps: to `target` (world). "" or the library's refusal code.
    std::string jump(const glm::dvec3& target);

    // What a person at `eye` looking along `look` (both ship axes) can use.
    struct Use {
        enum Kind { None, Seat, Bed, Opening, Exit, Part, Region, Control } kind = None;
        int index = -1;                             // component, opening, damage region or cockpit control
        std::string hint;                           // what E (and R) would do, for the screen
        int dir = 1;                                // a control: +1 forward (E), -1 back
    };
    Use reach(const glm::dvec3& eye, const glm::dvec3& look, bool outside = false) const;
    // E on it: open or shut, switch on or off. Returns what happened, for the screen.
    std::string use(const Use& u);
    // R on it: replace a worn or failed part, patch a breach, reconnect what burst. Work takes its time: the ship's time
    // goes on by that much (`worked_s`), as sleep does.
    std::string repair(const Use& u, double& worked_s);
    // A test hit at a ship-local point (K): kinetic energy into the region there.
    std::string hit(const glm::dvec3& at, double energy_j);
    // Sleep up to `seconds`: refused while flying by hand. Stops early at an arrival. Returns the seconds slept.
    double sleep(const World& w, double seconds, std::string& why);
    // The ship's time goes on by `seconds` as in sleep (systems on coarse steps, the route, free flight), without asking.
    // Stops early at an arrival. Returns the seconds passed.
    double pass(const World& w, double seconds);

    // Seats and beds: where a person sits (feet, eyes, ship axes) and where they stand up.
    struct Seat { glm::dvec3 feet{0}, eyes{0}, exit{0}; bool helm = false; };
    Seat seat(int component) const;
    // Through an exterior opening: a place just inside (ship axes), and one just outside (ship axes, at floor height).
    glm::dvec3 inside_of(int opening) const;
    glm::dvec3 outside_of(int opening) const;
    int nearest_exterior(const glm::dvec3& local, double reach) const;   // open or not; -1 none

    // This frame's pieces from the camera's eye (world). `set_cap` is the stream's texture-set cap.
    // `between`: the moment drawn, 0..1 between the last two steps (Sim::blend), so the ship and the person agree.
    std::vector<VesselPiece> pieces(const glm::dvec3& eye, double fov_y, double screen_h, double between = 1) const;
    std::vector<VesselFlame> flames(double between = 1) const;
    std::vector<VesselLamp> lamps(double between = 1) const;      // every indicator, lit or not
    std::vector<VesselScreen> screens(double between = 1) const;  // every display surface

    // Cockpit panels (craft/panel.h): controls, gauges, lamps, screens and procedures. Null when the ship has none.
    const craft::Panel* panel() const;
    craft::Panel* panel();
    const craft::Flight& flight() const;            // what the panel read at the last step
    // A pilot input a control commands (Effect kind "command": flap 0..1, assist 0 or 1), if one does.
    std::optional<double> commanded(const std::string& input) const;
    // Runs a procedure by id (assisted start-up and shut-down). "" started, or why not.
    std::string run_procedure(const std::string& id);
    // Brings the ship up through its own "startup" procedure (assisted), stepping itself, at most `most_s` ship seconds:
    // for spawning a ship ready to fly and for benches. "" when it finished (or there is none), else why it stopped.
    std::string ready(const World& w, double most_s = 600);
    std::vector<craft::Panel::Event> events;        // what the panel did, gathered over steps (sound, the screen); the game takes them
    std::vector<VesselMark> marks(double between = 1) const;
    // Held: every other piece of the ship, while the eye is within HOLD_M of its hull, kept on the card (not drawn), so
    // a sudden view (a cut, a turn, a jump of the camera) finds what it requires drawable at once.
    static constexpr double HOLD_M = 1500;
    struct DrawStats { size_t pieces = 0, required = 0, rooms = 0, proxies = 0, sets = 0, held = 0; bool exterior = false; std::string eye_room; };
    mutable DrawStats drawn;

    std::string save() const;                       // ydship-state/1
    bool restore(const std::string& text, std::string& why);
    double step_ms = 0;                             // the last step, CPU

private:
    struct Impl;
    std::unique_ptr<Impl> m_;
    void trees_step(Impl& m, craft::State::Motion& mo, const craft::Forces& f, const glm::dmat3& R, const Body& b, double dt,
                    glm::dvec3& F, glm::dvec3& T, glm::dvec3& knock);
    int contacts_ = 0;
    bool parked_ = false;
};
