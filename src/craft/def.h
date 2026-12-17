#pragma once
// A ship definition as the runtime holds it: immutable after loading, every reference resolved to an index.
// Load with `load`; it validates against craft::ship_schema() and the semantic rules, and returns nothing on any error.
#include "schema.h"

#include <cstdint>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace craft {

using glm::dquat;
using glm::dvec3;

struct Box {
    dvec3 min{0}, max{0};
    dvec3 size() const { return max - min; }
    dvec3 mid() const { return (min + max) * 0.5; }
    double volume() const { auto s = size(); return s.x * s.y * s.z; }
    bool contains(const dvec3& p, double slack = 0) const {
        return glm::all(glm::greaterThanEqual(p, min - slack)) && glm::all(glm::lessThanEqual(p, max + slack));
    }
    bool overlaps(const Box& o, double slack = 0) const {
        return glm::all(glm::lessThan(min + slack, o.max)) && glm::all(glm::lessThan(o.min + slack, max));
    }
};

enum class Dir { In, Out, Both };

struct Port {
    std::string id, network;
    Dir dir = Dir::Both;
    dvec3 at{0};
    double capacity = 0;                 // 0: unlimited here
};

struct ComponentType {
    std::string id, family, name, asset, provenance, source;   // source: the catalog file, or "" inline
    double mass_kg = 0;
    dvec3 size{0};
    std::map<std::string, double> caps;          // numeric capabilities
    std::map<std::string, std::string> tags;     // string capabilities (tank contents, sensor kind)
    std::vector<std::string> covers;             // gravity generator compartments (by id)
    double power_w = 0, idle_w = 0, heat_w = -1, max_temp_k = 0;
    std::vector<Port> ports;
    std::string mount;                           // kind it needs, "" any
    std::vector<std::string> needs;              // networks that must be connected, when needs_set
    bool needs_set = false;
    bool critical = false;
    struct Service {
        std::string access = "internal";
        std::optional<Box> clearance;
        dvec3 removal{0};
        double replace_s = 0;
    } service;
    int port(const std::string& id) const;
};

struct Component {
    std::string id;
    int type = -1;
    dvec3 at{0};
    dquat rot{1, 0, 0, 0};
    int compartment = -1, joint = -1, mount = -1;
    std::map<std::string, double> params;
    double cap(const ComponentType& t, const std::string& k, double fallback = 0) const;   // params override caps
};

struct Sector { std::string id, name; Box box; };
struct Mount { std::string id, kind; dvec3 at{0}; dquat rot{1, 0, 0, 0}; int compartment = -1; };
struct Deck { std::string id; int sector = -1; double floor_y = 0, height = 0; };
struct Compartment {
    std::string id, kind, access = "crew";
    int deck = -1;
    std::vector<Box> volumes;
    bool pressurised = true, walkable = true, crawl = false;
    std::optional<dvec3> cargo;              // clearance w h l
    double volume() const;               // m3, sum of boxes less pairwise overlaps (boxes should not overlap)
};
constexpr int EXTERIOR = -2;             // in Opening::between and DamageRegion::compartment
struct Opening {
    std::string id, kind, normally = "shut", fail = "as_is", passage = "people";
    int between[2] = {-1, -1};           // compartment index or EXTERIOR
    dvec3 at{0};
    double width = 0, height = 0;
    bool seals = true;
    bool glazed = false;                 // see-through when shut (canopy, window): sight passes, air and people do not
    int joint = -1, drive = -1;
};
struct Joint {
    std::string id, kind;
    int parent = -1;                     // -1 hull
    dvec3 at{0}, axis{0, 1, 0};
    double lo = 0, hi = 0, rest = 0;
    int actuator = -1;
    std::string control;                 // "" or pitch, roll, yaw, flap: the flight control commands it
    double gain = 0;                     // joint units per unit command
    // An inceptor (stick, pedals, throttle, gear selector): shows the pilot's command, moved by hand at once, and
    // moves nothing else. "" or pitch, roll, yaw, flap (-1..1), throttle (0..1), gear (0 down, 1 up). rest + gain x it.
    std::string input;
    // A dependent joint (gear door, canopy latch): its target is `schedule` read at its leader's position, and the
    // leader waits until it stands within `tolerance` of the schedule at the leader's next step (Systems, joints.h).
    int follows = -1;                    // leader joint index
    std::vector<glm::dvec2> schedule;    // (leader value, own value), leader values increasing
    double tolerance = 0;                // own units; 0: 2 deg for hinges, 0.01 m otherwise
    // A switch, knob or guard (panel.h): its position is `rest + gain x` the control's position, at once.
    int shows = -1;                      // control index
    bool shows_guard = false;            // the control's guard (0 shut, 1 lifted) instead of its position
    // A gauge needle or drum (panel.h): `reads` (an expression) through `scale` (value, joint) pairs, moving at most
    // `rate` per second; without `power` (an expression, "" always) it falls to `off`.
    std::string reads, power;
    std::vector<glm::dvec2> scale;
    double rate = 0, off = 0;            // rate 0: at once
};

// Cockpit panels (SpacecraftSDK.md "Cockpit panels"; panel.h runs them). Expressions are text, checked at load.
struct Effect {                          // what a control's position does, while it is in `when`
    std::string kind;                    // part (on), switch (on), procedure (a press starts or stops it)
    std::string name;                    // the part, the switch or the procedure
    int target = -1;                     // part or procedure index
    std::vector<int> when;               // positions in which it holds; default every position but the first
};
struct Control {
    std::string id, kind;                // toggle, guarded, rotary, button, breaker, lever
    dvec3 at{0};
    double reach = 0.03;                 // touch radius, m
    int compartment = -1;
    std::vector<std::string> positions;  // labels, first to last
    int initial = 0;                     // as built (cold and dark)
    bool momentary = false;              // springs back to `initial` (buttons)
    std::string enable;                  // an expression: refused while false ("" always)
    std::vector<Effect> effects;
};
struct Indicator {                       // a lamp or lit legend
    std::string id, label;
    dvec3 at{0}, normal{0, 0, 1};
    double size = 0.01;                  // m, across
    dvec3 colour{1, 0.6, 0.1};           // linear, at full brightness
    std::string when, power;             // lit while `when` and `power` (power "" always)
    int compartment = -1;
};
struct Display {                         // a physical screen or head-up combiner: content is drawn on it by the game
    std::string id, kind;                // mfd, hud, panel
    dvec3 at{0}, right{0}, up{0};        // centre and half extents, ship axes
    int pixels_w = 256, pixels_h = 256;
    std::string power;
    std::vector<std::string> pages;      // what it can show; the page control's position picks one
    int page_control = -1;
    int compartment = -1;
};
struct ProcedureStep {
    std::string text;
    int control = -1, position = 0;      // what the assisted run operates (-1: nothing, it only waits)
    std::string needs, done;             // before operating; when the step is complete
    double wait_s = 10;                  // longest wait for `needs` or `done` before the assisted run fails
};
struct Procedure { std::string id, name; std::vector<ProcedureStep> steps; };
struct Connection {
    std::string id, network;
    int from = -1, from_port = -1, to = -1, to_port = -1;
    std::vector<dvec3> route;
    bool concealed = false;
    int isolator = -1;
};
struct Layer { std::string kind, material; double thickness_m = 0; };
struct DamageRegion {
    std::string id;
    Box box;
    int compartment = -1;
    std::vector<Layer> layers;
    std::vector<int> components, connections;
};
struct StructureMass { std::string id; Box box; double mass_kg = 0, hollow = 0; };
struct AssetRef { std::string id, file, role = "exterior"; dvec3 at{0}; dquat rot{1, 0, 0, 0}; int sector = -1, joint = -1; };

// The inside of a layered hull, from `yd-asset hull --rings` (ydhull/1): rings of the innermost surface along z, and the
// hull's cutouts. Theta is measured about each ring's centre: 0 up (+y), 90 starboard (+x).
struct HullRings {
    std::string file;
    std::vector<double> z;
    std::vector<glm::dvec2> centre;
    std::vector<std::vector<glm::dvec2>> points;
    struct Cut { std::string name; double z0 = 0, z1 = 0, t0 = 0, t1 = 0; };
    std::vector<Cut> cutouts;
    double clearance = 0;
    // How far p lies inside the inner surface (negative: outside), metres in the section plane; nullopt beyond the ends.
    std::optional<double> inside(const dvec3& p) const;
    double theta(const dvec3& p) const;      // degrees about the interpolated centre
    const Cut* cutout_at(const dvec3& p, double slack) const;
};

struct BodySize { std::string id; double height = 1.8, radius = 0.3; };

struct Definition {
    std::string id, name, preset = "draft", provenance, role, environment, size_class, file;
    std::string faction, manufacturer, access_style;
    std::map<std::string, std::string> style;    // free-form, flattened
    double length = 0, width = 0, height = 0;
    dvec3 aero_area{0}, aero_cd{-1};             // per axis (x side, y top, z front); 0 / -1: defaults
    int crew_min = 0, crew_max = 0, passengers = 0;
    std::optional<double> declared_mass;
    std::optional<dvec3> declared_inertia, declared_com;
    double tolerance = 0.01;
    std::vector<StructureMass> structure;
    std::vector<ComponentType> types;
    std::vector<Sector> sectors;
    std::vector<Deck> decks;
    std::vector<Compartment> compartments;
    std::vector<Opening> openings;
    std::vector<Joint> joints;
    std::vector<Mount> mounts;
    std::vector<Component> components;
    std::vector<Connection> connections;
    std::vector<DamageRegion> regions;
    std::vector<AssetRef> assets;
    std::vector<Control> controls;
    std::vector<Indicator> indicators;
    std::vector<Display> displays;
    std::vector<Procedure> procedures;
    std::optional<HullRings> hull;
    std::vector<BodySize> bodies;
    std::string digest;                          // of the canonical definition and every catalog, hex

    int find(const std::string& kind, const std::string& id) const;   // index or -1
    const ComponentType& type_of(const Component& c) const { return types[size_t(c.type)]; }
};

struct Loaded {
    std::optional<Definition> def;
    std::vector<Diagnostic> diagnostics;
    bool ok() const { return def.has_value(); }
};
Loaded load(const std::string& path);
Loaded load_text(const std::string& text, const std::string& path = "<memory>");

// Mass, centre of mass and inertia about it (principal axes of the ship assumed; products of inertia are reported).
struct MassProperties {
    double mass_kg = 0;
    dvec3 com{0}, inertia{0}, products{0};       // products: Ixy, Ixz, Iyz about com
};
struct State;
MassProperties mass_properties(const Definition& d, const State* s = nullptr);

std::string size_class_for(double length);
std::string hex64(uint64_t v);
uint64_t fnv1a(std::string_view s, uint64_t h = 1469598103934665603ull);
uint64_t handle(const Definition& d, const std::string& kind, const std::string& id);   // stable runtime handle

}  // namespace craft
