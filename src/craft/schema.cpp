#include "schema.h"

#include <algorithm>
#include <cmath>
#include <map>

namespace craft {

// ---- small builders, so the tables below read like the format

namespace {
using P = std::shared_ptr<Node>;
P mk(Node::Kind k) { auto n = std::make_shared<Node>(); n->kind = k; return n; }
P str() { return mk(Node::String); }
P id(const char* kind) { auto n = mk(Node::Id); n->ref = kind; return n; }
P ref(const char* kind, std::vector<std::string> extra = {}) { auto n = mk(Node::Ref); n->ref = kind; n->values = std::move(extra); return n; }
P num(const char* unit, double lo = -INFINITY, double hi = INFINITY, bool open = false) {
    auto n = mk(Node::Number); n->unit = unit; n->lo = lo; n->hi = hi; n->lo_open = open; return n;
}
P pos(const char* unit) { return num(unit, 0, INFINITY, true); }      // strictly positive
P nonneg(const char* unit) { return num(unit, 0); }
P share() { return num("", 0, 1); }
P integer(double lo = 0, double hi = 1e9) { auto n = mk(Node::Int); n->lo = lo; n->hi = hi; return n; }
P boolean() { return mk(Node::Bool); }
P vec3(const char* unit = "m") { auto n = mk(Node::Vec3); n->unit = unit; return n; }
P one_of(std::vector<std::string> v) { auto n = mk(Node::Enum); n->values = std::move(v); return n; }
P arr(P item, size_t lo = 0, size_t hi = std::numeric_limits<size_t>::max()) {
    auto n = mk(Node::Array); n->item = std::move(item); n->min_items = lo; n->max_items = hi; return n;
}
P obj(std::vector<Field> f, bool open = false) { auto n = mk(Node::Object); n->fields = std::move(f); n->open = open; return n; }
P map(P value) { auto n = mk(Node::Map); n->item = std::move(value); return n; }
Field req(const char* name, P n, const char* doc = "") { return {name, true, std::move(n), doc}; }
Field opt(const char* name, P n, const char* doc = "") { return {name, false, std::move(n), doc}; }

P box() { return obj({req("min", vec3(), "corner, ship axes"), req("max", vec3(), "opposite corner, each > min")}); }
P rot() { return vec3("deg"); }
}  // namespace

const std::vector<std::string>& networks() {
    static const std::vector<std::string> n = {"power", "data", "coolant", "propellant", "reactor_fuel", "hydraulic", "air", "water"};
    return n;
}

const std::vector<std::pair<std::string, std::pair<double, double>>>& size_bins() {
    // SpacecraftDesign.md, proposed; boundaries provisional. Lower bound inclusive.
    static const std::vector<std::pair<std::string, std::pair<double, double>>> b = {
        {"micro", {2, 8}}, {"small", {8, 25}}, {"medium", {25, 80}}, {"large", {80, 150}},
        {"capital", {150, 350}}, {"flagship", {350, 405}}};
    return b;
}

const std::vector<Family>& families() {
    static const std::vector<Family> f = [] {
        std::vector<Family> v;
        auto fam = [&](const char* id, const char* doc, std::vector<Field> caps, bool open = false) { v.push_back({id, doc, std::move(caps), open}); };
        fam("structure", "Inert framing, decks, bulkheads or ballast: mass only", {});
        fam("thruster", "Reaction engine; same space-rated unit in air and vacuum",
            {req("thrust_n", pos("N"), "vacuum thrust at full throttle"),
             req("exhaust_velocity_m_s", pos("m/s"), "propellant use = thrust / exhaust velocity"),
             opt("sea_level_share", share(), "thrust share at 101.325 kPa ambient (test preset)"),
             opt("throttle_min", share()), opt("gimbal_deg", nonneg("deg")),
             opt("spool_s", nonneg("s"), "time from idle to full"),
             opt("idle_share", share(), "once lit it runs at this level with the throttle closed (an air-breathing idle); 0: off when closed"),
             opt("start_s", nonneg("s"), "with idle_share: from on to idle, drawing full power_w (its starter) meanwhile")});
        fam("tank", "Holds one resource",
            {req("capacity_kg", pos("kg")), req("contents", one_of({"propellant", "reactor_fuel", "coolant", "water", "oxygen", "nitrogen", "hydraulic_fluid", "repair_feedstock"})),
             opt("pressure_pa", pos("Pa"))});
        fam("pump", "Moves fluid along a network", {req("flow_kg_s", pos("kg/s"))});
        fam("reactor", "Electrical source; technology and fuel open",
            {req("output_w", pos("W"), "electrical, at full"), req("efficiency", num("", 0, 1, true), "electrical / thermal; the rest is heat"),
             opt("fuel_kg_per_j", nonneg("kg/J"), "fuel use per joule of heat (test preset)"), opt("start_s", nonneg("s")),
             opt("min_share", share(), "least stable output"),
             opt("driven_by", str(), "a thruster component: a generator on its shaft, at output x its level / idle share, no fuel")});
        fam("battery", "Stores electrical energy", {req("capacity_j", pos("J")), req("max_power_w", pos("W")), opt("efficiency", num("", 0, 1, true))});
        fam("distributor", "Bus, breakers and switching for a power network",
            {req("max_power_w", pos("W")), opt("channels", integer(1, 1024))});
        fam("heat_exchanger", "Moves heat between two loops or a part and a loop", {req("conductance_w_k", pos("W/K"))});
        fam("radiator", "Rejects heat outside: radiation in vacuum, convection and radiation in air",
            {req("area_m2", pos("m2")), req("emissivity", num("", 0, 1, true)), opt("convection_w_m2k", nonneg("W/(m2 K)"), "in air at reference flow (test preset)"),
             opt("deployable", boolean())});
        fam("hydraulic_pump", "Pressure source for hydraulic actuators", {req("pressure_pa", pos("Pa")), req("flow_m3_s", pos("m3/s"))});
        fam("actuator", "Drives a joint", {req("drive", one_of({"hydraulic", "electric", "manual"})), opt("force_n", pos("N")), opt("torque_nm", pos("N m")),
                                          opt("speed", pos(""), "m/s for sliders, deg/s for hinges")});
        fam("valve", "Isolates or throttles a network or an opening", {opt("flow_area_m2", pos("m2")), opt("fail", one_of({"closed", "open", "as_is"}))});
        fam("gravity_generator", "Switchable electrical artificial gravity over listed compartments; does not cancel acceleration",
            {req("field_m_s2", pos("m/s2")), opt("covers", arr(ref("compartment"), 1))});
        fam("oxygen_recycler", "Near-perfect oxygen recovery in normal service",
            {req("o2_kg_s", pos("kg/s"), "most oxygen restored"), req("recovery", num("", 0, 1, true), "share of exhaled oxygen recovered")});
        fam("air_handler", "Moves, filters and conditions cabin air", {req("flow_m3_s", pos("m3/s"))});
        fam("sensor", "Detects or measures", {req("kind", str()), opt("range_m", pos("m"))});
        fam("computer", "Flight, systems or navigation computing", {});
        fam("reaction_wheel", "Attitude control without propellant: electrically spun wheels trade angular momentum with the ship (test preset)",
            {req("torque_nm", pos("N m"), "most torque on each ship axis"), opt("momentum_nms", pos("N m s"), "stored before it saturates (not modelled yet)")});
        fam("seat", "Somewhere to sit; helm or passenger", {opt("helm", boolean()), opt("occupants", integer(1, 64))});
        fam("bed", "Somewhere to sleep", {opt("occupants", integer(1, 8))});
        fam("furnishing", "Galley, mess, lockers, medical or other fittings", {opt("use", str())});
        fam("landing_gear", "Leg with spring and damper",
            {req("load_n", pos("N")), req("travel_m", pos("m")), req("spring_n_m", pos("N/m")), req("damping_n_s_m", pos("N s/m"))});
        fam("aero_surface", "Wing, fin or control surface for the simplified aerodynamic model",
            {req("area_m2", pos("m2")), req("normal", vec3("")), opt("lift_slope_per_rad", pos("1/rad")), opt("set_deg", num("deg", -90, 90)),
             opt("control_deg", nonneg("deg"), "deflection at full control"),
             opt("control", one_of({"pitch", "roll", "yaw", "flap"}), "which control input deflects it; roll deflects port and starboard opposite"),
             opt("cd0", nonneg(""), "zero-lift drag coefficient (test preset)"), opt("stall_deg", pos("deg"), "angle of attack where lift breaks down"),
             opt("aspect_ratio", pos(""), "for induced drag")});
        fam("jump_drive", "Independent jumps between navigation points; theory and limits open",
            {req("range_m", pos("m"), "test preset"), opt("energy_j", pos("J")), opt("spool_s", nonneg("s")), opt("speed_m_s", pos("m/s"), "effective, test preset"),
             opt("min_m", nonneg("m"), "shortest jump (test preset)")});
        fam("repair_system", "Nanotechnology repair: restores critical parts and structure gradually; no microscopic simulation",
            {opt("rate_per_s", pos("1/s"), "condition restored per second on each damaged critical part (test preset)"),
             opt("structure_rate_per_s", nonneg("1/s"), "structure layer integrity restored per second where no hole is open"),
             opt("structure_cap", share(), "how far nanotech restores structure (full restoration needs approval)"),
             opt("revive", boolean(), "also restores parts that have failed outright"),
             opt("feedstock_kg_per_unit", nonneg("kg"), "feedstock per unit of condition, from repair_feedstock tanks; 0 none")});
        fam("cargo_mount", "Where cargo is secured", {req("max_mass_kg", pos("kg")), opt("volume", box())});
        fam("role_system", "Role-specific equipment (weapons, cranes, scanners, medical, hangar systems); free numeric capabilities", {}, true);
        return v;
    }();
    return f;
}

const Family* family(const std::string& id) {
    for (const auto& f : families())
        if (f.id == id) return &f;
    return nullptr;
}

const Node& component_type_schema() {
    static const P n = [] {
        std::vector<std::string> fams;
        for (const auto& f : families()) fams.push_back(f.id);
        return obj({
            req("id", id("type")), req("family", one_of(fams)),
            opt("name", str()),
            req("mass_kg", nonneg("kg"), "dry"),
            req("size", vec3(), "box extents x y z; the box stands on its mounting point (bottom centre, as yda props)"),
            opt("capabilities", map(mk(Node::Any)), "per family; see `yd-craft schema families`"),
            opt("power_w", nonneg("W"), "draw at full use"), opt("idle_w", nonneg("W")),
            opt("heat_w", nonneg("W"), "heat at full use; default: all electrical draw becomes heat"),
            opt("max_temp_k", pos("K")),
            opt("ports", arr(obj({req("id", id("port")), req("network", one_of(networks())), req("dir", one_of({"in", "out", "both"})),
                                  opt("at", vec3(), "relative to the mounting point"), opt("capacity", pos(""), "W, kg/s or m3/s by network")}))),
            opt("service", obj({req("access", one_of({"exposed", "panel", "internal"}), "military: exposed; civilian may hide behind panels"),
                                opt("clearance", box(), "free space needed to service, relative to the mounting point"),
                                opt("removal", vec3(""), "direction it comes out"), opt("replace_s", nonneg("s"))})),
            opt("asset", str(), ".yda or .yds path relative to the catalog"),
            opt("mount", str(), "mount kind it needs, e.g. floor, wall, rack, thruster_hardpoint"),
            opt("needs", arr(one_of(networks())), "networks whose in ports must be connected for it to work; default: power when power_w > 0"),
            opt("critical", boolean(), "kept running by nanotech repair first; military access checks it"),
            opt("provenance", str()),
        });
    }();
    return *n;
}

const Node& catalog_schema() {
    static const P n = obj({req("format", one_of({CATALOG_FORMAT})), opt("preset", one_of({"test", "draft", "approved"})),
                            opt("provenance", str()), req("types", arr(std::make_shared<Node>(component_type_schema()), 1))});
    return *n;
}

const Node& ship_schema() {
    static const P n = [] {
        std::vector<std::string> bins;
        for (const auto& b : size_bins()) bins.push_back(b.first);
        auto comp_kinds = one_of({"cockpit", "bridge", "cabin", "quarters", "galley", "mess", "corridor", "main_deck", "engine_room",
                                  "maintenance", "cargo", "hangar", "airlock", "armoury", "ammunition", "medical", "storage", "utility", "other"});
        return obj({
            req("format", one_of({FORMAT})),
            req("id", id("ship")), opt("name", str()),
            opt("preset", one_of({"test", "draft", "approved"}), "test: numbers are fixtures, not lore"),
            opt("provenance", str(), "who made it from what; licences of sources"),
            opt("profile", obj({opt("faction", str()), opt("manufacturer", str()), opt("style", map(mk(Node::Any)), "free-form design tags"),
                                opt("access", one_of({"exposed", "panel", "mixed"}), "service style: military exposed, civilian behind panels")}, false),
                "faction and manufacturer stay open until decided"),
            opt("role", str()),
            req("environment", one_of({"atmosphere", "vacuum", "both"})),
            req("dimensions", obj({req("length", pos("m")), req("width", pos("m")), req("height", pos("m"))})),
            opt("aero", obj({opt("side_m2", pos("m2")), opt("top_m2", pos("m2")), opt("front_m2", pos("m2")),
                             opt("cd_side", nonneg("")), opt("cd_top", nonneg("")), opt("cd_front", nonneg(""))}),
                "simplified hull drag per ship axis (x side, y top, z front); defaults from the dimensions, test presets"),
            opt("size_class", one_of(bins), "checked against length"),
            opt("crew", obj({opt("min", integer()), opt("max", integer()), opt("passengers", integer())})),
            opt("structure", arr(obj({req("id", id("structure")), req("box", box()), req("mass_kg", nonneg("kg")),
                                      opt("hollow", num("m", 0, INFINITY, true), "wall thickness: a shell, not a solid")})),
                "distributed hull mass not counted in components"),
            opt("declared", obj({opt("mass_kg", pos("kg")), opt("inertia", vec3("kg m2")), opt("com", vec3()), opt("tolerance", num("", 0, 1, true))}),
                "figures to check the derived mass properties against"),
            opt("catalogs", arr(str()), "component catalogs, relative paths"),
            opt("types", arr(std::make_shared<Node>(component_type_schema())), "inline component types"),
            opt("sectors", arr(obj({req("id", id("sector")), req("box", box()), opt("name", str())}))),
            opt("decks", arr(obj({req("id", id("deck")), opt("sector", ref("sector")), req("floor_y", num("m")), req("height", pos("m"))}))),
            opt("compartments", arr(obj({req("id", id("compartment")), req("kind", comp_kinds), opt("deck", ref("deck")),
                                         req("volumes", arr(box(), 1), "boxes whose union is the room"),
                                         opt("pressurised", boolean()), opt("walkable", boolean()),
                                         opt("crawl", boolean(), "maintenance crawlway: people pass on hands and knees"),
                                         opt("cargo_clearance", vec3(), "largest load w h l that must reach this room from outside"),
                                         opt("access", one_of({"public", "crew", "restricted"}), "permission metadata only")}))),
            opt("openings", arr(obj({req("id", id("opening")), req("kind", one_of({"door", "hatch", "airlock_door", "ramp", "vent", "shaft_hatch", "stair", "ladder", "lift"}),
                                         "stair, ladder and lift join decks; vents pass gas, not people"),
                                     req("between", arr(ref("compartment", {"exterior"}), 2, 2)), req("at", vec3()),
                                     req("size", obj({req("width", pos("m")), req("height", pos("m"))})),
                                     opt("passage", one_of({"people", "equipment", "gas"}), "what passes; default people, gas for vents"),
                                     opt("seals", boolean(), "pressure-tight when shut"), opt("glazed", boolean(), "see-through when shut: sight passes it (canopy, window)"), opt("normally", one_of({"open", "shut"})),
                                     opt("fail", one_of({"shut", "open", "as_is"}), "without power"),
                                     opt("joint", ref("joint")), opt("drive", ref("component"))}))),
            opt("joints", arr(obj({req("id", id("joint")), req("kind", one_of({"hinge", "slider", "piston"})),
                                   opt("parent", ref("joint", {"hull"})), req("at", vec3()), req("axis", vec3("")),
                                   req("limits", arr(num(""), 2, 2), "deg for hinges, m otherwise"), opt("rest", num("")),
                                   opt("actuator", ref("component")),
                                   opt("control", one_of({"pitch", "roll", "yaw", "flap"}),
                                       "flight control that commands it: rest + gain x command, through its actuator"),
                                   opt("gain", num(""), "joint units per unit command (deg for hinges), signed"),
                                   opt("input", one_of({"pitch", "roll", "yaw", "flap", "throttle", "gear"}),
                                       "an inceptor showing the pilot's command at once: rest + gain x command (throttle 0..1, gear 0 down 1 up); moves nothing else"),
                                   opt("follows", obj({req("joint", ref("joint"), "the leader"),
                                                       req("schedule", arr(arr(num(""), 2, 2), 2),
                                                           "[leader, own] pairs, leader increasing over its whole range"),
                                                       opt("tolerance", pos(""), "own units; default 2 deg or 0.01 m")}),
                                       "a dependent joint (door, latch): driven from its leader's position, which waits for it"),
                                   opt("shows", str(), "a control (switch lever, knob) or `control.guard`: rest + gain x its position, at once"),
                                   opt("reads", obj({req("value", str(), "an expression (SpacecraftSDK.md, Cockpit panels)"),
                                                     req("scale", arr(arr(num(""), 2, 2), 2), "[value, joint] pairs, values increasing"),
                                                     opt("power", str(), "an expression: without it the needle falls to `off`"),
                                                     opt("off", num(""), "where it rests unpowered; default rest"),
                                                     opt("rate", nonneg(""), "joint units per second; 0 at once")}),
                                       "a gauge needle or drum: the value through its scale")}))),
            opt("controls", arr(obj({req("id", id("control")),
                                     req("kind", one_of({"toggle", "guarded", "rotary", "button", "breaker", "lever"})),
                                     req("at", vec3()), opt("reach", pos("m"), "touch radius; default 0.03"),
                                     opt("compartment", ref("compartment")),
                                     req("positions", arr(str(), 2), "labels, first to last"),
                                     opt("initial", integer(0, 63), "position as built (cold and dark)"),
                                     opt("momentary", boolean(), "springs back to `initial` (buttons)"),
                                     opt("enable", str(), "an expression: operating it is refused while false"),
                                     opt("effects", arr(obj({req("kind", one_of({"part", "switch", "procedure", "command"})), req("name", str()),
                                                             opt("when", arr(integer(0, 63), 1), "positions in which it holds; default all but the first")})),
                                         "part: that component is on only while every control owning it holds; switch: a named systems switch; procedure: a press runs or stops it; command: a pilot input (flap, assist) at position / (positions - 1)")})),
                "cockpit controls a person works (Cockpit panels)"),
            opt("indicators", arr(obj({req("id", id("indicator")), req("at", vec3()), opt("normal", vec3(""), "the way it faces"),
                                       opt("size", pos("m")), opt("colour", vec3(""), "linear RGB at full brightness"),
                                       req("when", str(), "an expression: lit while true"), opt("power", str(), "an expression: dark without it"),
                                       opt("label", str()), opt("compartment", ref("compartment"))})),
                "lamps and lit legends tied to state"),
            opt("displays", arr(obj({req("id", id("display")), req("kind", one_of({"mfd", "hud", "panel"})), req("at", vec3(), "centre"),
                                     req("right", vec3(), "half width, ship axes"), req("up", vec3(), "half height, ship axes"),
                                     opt("pixels", arr(integer(16, 4096), 2, 2)), opt("power", str(), "an expression: blank without it"),
                                     req("pages", arr(str(), 1)), opt("page_control", ref("control"), "its position picks the page"),
                                     opt("compartment", ref("compartment"))})),
                "screens and head-up combiners the game draws on"),
            opt("procedures", arr(obj({req("id", id("procedure")), opt("name", str()),
                                       req("steps", arr(obj({req("text", str()), opt("control", ref("control")), opt("position", integer(0, 63)),
                                                             opt("needs", str(), "an expression: what must hold before operating"),
                                                             req("done", str(), "an expression: the step is complete"),
                                                             opt("wait_s", pos("s"), "longest wait before an assisted run fails; default 10")}), 1))})),
                "checklists the pilot follows, or an assisted run operates"),
            opt("mounts", arr(obj({req("id", id("mount")), req("kind", str(), "what fits: the type's mount kind"), req("at", vec3()), opt("rot", rot()),
                                   opt("compartment", ref("compartment"))})),
                "typed mounting points in the structure; a component on a mount takes its place and turn"),
            opt("components", arr(obj({req("id", id("component")), req("type", ref("type")), opt("at", vec3(), "or mount"), opt("rot", rot()),
                                       opt("mount", ref("mount")),
                                       opt("compartment", ref("compartment")), opt("joint", ref("joint"), "moves with it"),
                                       opt("params", map(num("")), "overrides of the type's capabilities")}))),
            opt("connections", arr(obj({req("id", id("connection")), req("network", one_of(networks())),
                                        req("from", str(), "component.port"), req("to", str(), "component.port"),
                                        opt("route", arr(vec3()), "polyline through the ship"), opt("concealed", boolean()),
                                        opt("isolator", ref("component"), "valve or breaker on this link")}))),
            opt("damage_regions", arr(obj({req("id", id("region")), req("box", box()), opt("compartment", ref("compartment", {"exterior"})),
                                           req("layers", arr(obj({req("kind", one_of({"armour", "structure", "utility", "insulation", "finish"})),
                                                                  req("material", str()), req("thickness_m", pos("m"))}), 1),
                                               "outside first"),
                                           opt("components", arr(ref("component"))), opt("connections", arr(ref("connection")))}))),
            opt("bodies", arr(obj({req("id", id("body")), req("height", pos("m")), req("radius", pos("m"))}), 1),
                "people the layout must admit; default: standard 1.8 m / 0.3 m (src/sim.h) and suited 1.95 m / 0.35 m (test preset)"),
            opt("hull", obj({req("rings", str(), "ydhull/1 from `yd-asset hull RECIPE --rings`, relative path"),
                             opt("clearance", nonneg("m"), "least gap between a room and the inner surface")}),
                "compartments must lie inside the hull's inner surface; exterior openings at its cutouts"),
            opt("assets", arr(obj({req("id", id("asset")), req("file", str()), opt("at", vec3()), opt("rot", rot()),
                                   opt("role", one_of({"exterior", "interior", "component"})), opt("sector", ref("sector")),
                                   opt("joint", ref("joint"), "the mesh moves with this joint (authored at its rest, origin at `at`)")}))),
        });
    }();
    return *n;
}

const Node& state_schema() {
    static const P n = obj({
        req("format", one_of({STATE_FORMAT})), req("ship", str()), opt("definition", str(), "digest of the definition it was made for"),
        opt("instance", str()), opt("time_s", nonneg("s")),
        opt("components", map(obj({opt("serial", str()), opt("condition", share()), opt("on", boolean()), opt("fill", share()),
                                   opt("temp_k", pos("K")), opt("level", share(), "running share: thruster spool, reactor start")}))),
        opt("switches", map(boolean())),
        opt("controls", map(integer(0, 1000)), "cockpit control positions; `id.guard` 1 while a guard is lifted"),
        opt("compartments", map(obj({opt("o2_kg", nonneg("kg")), opt("n2_kg", nonneg("kg")), opt("co2_kg", nonneg("kg")),
                                     opt("water_kg", nonneg("kg")), opt("temp_k", pos("K"))}))),
        opt("joints", map(num(""))),
        opt("joint_targets", map(num("")), "S7: commanded positions of joints not bound to an opening"),
        opt("damage", map(arr(share()))),
        opt("cargo", arr(obj({req("id", str()), req("at", vec3()), req("mass_kg", nonneg("kg"))}))),
        opt("openings", map(obj({opt("pos", share(), "open share"), opt("target", share(), "commanded open share")}))),
        opt("breaches", arr(obj({req("id", str()), req("compartment", str()), req("area_m2", nonneg("m2"))})), "holes to the exterior"),
        opt("occupants", map(integer(0, 100000)), "people per compartment"),
        opt("hull_temp_k", pos("K"), "structure as one thermal node"),
        opt("ledger", map(num("")), "running totals: propellant, fuel, electrical and heat energy, gases (systems.h)"),
        opt("broken", arr(str()), "S8: connections cut or burst"),
        opt("motion", obj({opt("frame", str(), "parent frame, e.g. a body or system id"), req("pos", vec3()), opt("vel", vec3("m/s")),
                           opt("rot", arr(num(""), 4, 4), "quaternion w x y z"), opt("omega", vec3("rad/s"), "ship axes")}), "S6: position of the datum"),
        opt("route", obj({req("kind", one_of({"cruise", "jump", "gate"})), req("phase", one_of({"spool", "transit", "cruise", "arrived", "dropped"})),
                          req("origin", vec3()), req("target", vec3()), opt("spooled_s", nonneg("s")), opt("travelled_m", nonneg("m")),
                          opt("speed_m_s", nonneg("m/s")), opt("reported", boolean())}), "S6: the journey under way"),
    });
    return *n;
}

// ---- codes

const std::vector<Code>& codes() {
    static const std::vector<Code> c = {
        {"PARSE", "Not JSON: see line and column"},
        {"FILE", "File missing or unreadable"},
        {"FORMAT", "Set \"format\" to the version named in the message"},
        {"UNKNOWN_KEY", "Remove or rename the key; the message lists the allowed ones"},
        {"MISSING", "Add the required key"},
        {"TYPE", "Wrong JSON type: see the expected one"},
        {"RANGE", "Number outside its range or not finite"},
        {"ENUM", "Use one of the listed values"},
        {"COUNT", "Too few or too many items"},
        {"ID_FORMAT", "IDs are lowercase snake_case: [a-z][a-z0-9_]*, at most 64 characters"},
        {"DUPLICATE_ID", "Each ID is unique within its kind"},
        {"UNRESOLVED", "A reference names nothing of that kind"},
        {"PORT", "component.port names no port of that component"},
        {"PORT_NETWORK", "Both ends and the link must be the same network"},
        {"PORT_DIRECTION", "Link an out (or both) port to an in (or both) port"},
        {"CAPABILITY", "Capabilities must match the family; see `yd-craft schema families`"},
        {"BOX", "Each max must be greater than min"},
        {"SIZE_CLASS", "Warn: declared size class differs from the length"},
        {"ENVELOPE", "Warn: beyond the ~405 m working upper envelope (not a rigid limit)"},
        {"DIMENSIONS", "Content lies outside the declared dimensions"},
        {"MASS", "Derived mass properties differ from the declared ones beyond the tolerance"},
        {"CATALOG", "A catalog failed to load; its own diagnostics follow"},
        {"HULL_FIT", "A compartment reaches through the hull's inner surface or beyond its ends: move or shrink the room, or reshape the hull"},
        {"HULL_OPENING", "An opening to the exterior is not at a hull cutout: add a cutout or move the opening"},
        {"HULL_FILE", "The hull rings file is missing or malformed: run `yd-asset hull RECIPE --rings FILE`"},
        {"OVERLAP", "Two rooms share space: move or shrink one"},
        {"OPENING_FIT", "An opening is not on the boundary between the rooms it joins: move it to their shared wall"},
        {"NAV_CLEARANCE", "An opening is too small for a body: widen or heighten it (bodies in the message)"},
        {"NAV_HEADROOM", "A walkable room is lower than a standing body; mark it crawl or raise it"},
        {"NAV_UNREACHABLE", "A walkable room cannot be reached from outside through openings"},
        {"NAV_EGRESS", "Warn: every way out of a room needs a lift, which fails without power"},
        {"NAV_BLOCKED", "Equipment blocks the floor between openings of a room: move it or leave a body-wide path"},
        {"DECK_FLOOR", "Warn: a room's floor is not at its deck's floor height"},
        {"COMPONENT_FIT", "A component lies outside the room it is assigned to"},
        {"COMPONENT_OVERLAP", "Two components occupy the same space"},
        {"SERVICE_BLOCKED", "A component's service clearance is outside its room or filled by another component"},
        {"SERVICE_REMOVAL", "A serviceable component cannot leave the ship: some opening on every way out is too small for it"},
        {"CARGO_PATH", "The declared cargo clearance cannot pass the openings to this room"},
        {"MOUNT_KIND", "The component's type needs another kind of mount"},
        {"MOUNT_TAKEN", "Two components on one mount"},
        {"PLACEMENT", "A component needs at or mount"},
        {"ROUTE_ENDS", "A connection's route does not start and end at its ports"},
        {"ROUTE_PATH", "A visible route leaves the rooms, or a concealed one runs through open room space"},
        {"ROUTE_COLLISION", "A route passes through equipment"},
        {"NET_UNCONNECTED", "A port the component needs has no connection"},
        {"NET_SOURCE", "A consumer reaches no source on its network (power, propellant, reactor fuel)"},
        {"NET_LOOP", "A cooled component's coolant reaches no radiator or no pump"},
        {"ACCESS_STYLE", "Warn: an exposed (military) service style with critical equipment sealed internally"},
        {"NO_ROUTES", "yd-craft routes: no connection has a route"},
        {"EQUALIZE", "Systems: a sealing opening refuses to open across a pressure difference; equalise or force it"},
        {"NO_OPENING", "Systems: no opening by that ID"}, {"NO_COMPONENT", "Systems: no component by that ID"},
        {"NO_COMPARTMENT", "Systems: no compartment by that ID"},
        {"BREACH", "Alert: a breached room is not isolated; timer until its air is unbreathable"},
        {"BREACH_ISOLATED", "Alert: a breached room is sealed off; timer for the room itself"},
        {"LIFE_SUPPORT", "Alert: an occupied room is unbreathable, or no recycler serves it (timer from the trend)"},
        {"OVERHEAT", "Alert: a part is derated (timer to its limit) or above its limit and wearing"},
        {"POWER_SHED", "Alert: a part is on but its island cannot power it"},
        {"NO_PROPELLANT", "Alert: a thruster is commanded but no propellant reaches it"},
        {"PANEL_EXPR", "An expression does not parse or names an unknown value (SpacecraftSDK.md, Cockpit panels)"},
        {"PANEL_REF", "An expression, effect, joint or step names a component, room, joint, control or procedure that does not exist"},
        {"PANEL_POSITION", "A position outside the control's positions"},
        {"PANEL_OWNER", "A joint that shows a control or reads a gauge also has an actuator, control, input, leader or opening"},
        {"JOINT_ACTUATOR", "A joint's actuator is not of the actuator family"},
        {"JOINT_SUPPLY", "A hydraulic actuator reaches no hydraulic pump"},
        {"JOINT_SWEEP", "Warn: moving parts pass through a fixed part somewhere in the joint's range"},
        {"GEAR_LOAD", "Warn: landing gear cannot carry the full mass at 1 g"},
        {"CONTROL_GAIN", "A flight-control joint has no gain"},
        {"CONTROL_SURFACE", "Warn: a flight-control joint moves no lifting surface"},
        {"CONTROL_SURFACE_TAG", "A lifting surface on a flight-control joint also has its own control tag"},
        {"CONTROL_SENSE", "A +1 command on a flight-control joint turns the ship the wrong way in forward flight"},
        {"JOINT_BLOCKED", "Alert: a joint or opening stopped: something in the way or a load beyond its actuator"},
        {"JOINT_STUCK", "Alert: a commanded joint has no working drive (NO_ACTUATOR_POWER, NO_HYDRAULICS, ACTUATOR_FAILED)"},
        {"REMOVAL_PATH", "No way out fits the part"}, {"REMOVAL_SHUT", "An opening on the way out is shut (named after the colon)"},
        {"NOT_REMOVED", "Install: the slot still holds a part"}, {"NO_JOINT", "Systems: no joint by that ID"},
        {"HAZARD_ELECTRICAL", "Alert: a cut power connection is live; open its breaker or reconnect it"},
        {"HAZARD_FUEL", "Alert: a burst propellant or reactor-fuel line with contents behind it"},
        {"HAZARD_COOLANT", "Alert: a burst coolant line; its loop no longer circulates"},
        {"HAZARD_HYDRAULIC", "Alert: a burst hydraulic line"},
        {"REPAIR_NO_FEEDSTOCK", "Alert: nanotech repair needs feedstock it cannot draw"},
        {"NO_REGION", "Damage: no damage region holds the point or has that ID"}, {"NO_BREACH", "Patch: the region has no hole"},
        {"NOT_BROKEN", "Reconnect: the connection is whole"},
        {"STATE_SHIP", "State belongs to another ship"},
        {"STATE_ORPHAN", "Warn: state names something the definition no longer has; it is kept, not applied"},
        {"STATE_DEFINITION", "Warn: state was made for a different definition digest"},
        {"STATE_VALUE", "State value does not suit the thing it describes"},
    };
    return c;
}

// ---- the walk

bool valid_id(const std::string& s) {
    if (s.empty() || s.size() > 64 || !(s[0] >= 'a' && s[0] <= 'z')) return false;
    for (char c : s)
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_')) return false;
    return true;
}

void Walk::add(const std::string& code, const std::string& path, const std::string& msg, const json::Value* at, bool error) {
    out->push_back({code, path, msg, file, at ? at->line : 0, at ? at->col : 0, error});
}

static const char* type_name(json::Value::Type t) {
    static const char* n[] = {"null", "boolean", "number", "string", "array", "object"};
    return n[t];
}

void Walk::check(const json::Value& v, const Node& n, const std::string& path) {
    using V = json::Value;
    auto want = [&](V::Type t, const char* what) {
        if (v.type == t) return true;
        add("TYPE", path, std::string("expected ") + what + ", found " + type_name(v.type), &v);
        return false;
    };
    auto range = [&](double x) {
        if (!std::isfinite(x) || x < n.lo || x > n.hi || (n.lo_open && x == n.lo)) {
            char b[160];
            std::snprintf(b, sizeof b, "%g %s outside %s%g, %g]", x, n.unit.c_str(), n.lo_open ? "(" : "[", n.lo, n.hi);
            add("RANGE", path, b, &v);
        }
    };
    switch (n.kind) {
    case Node::Any: return;
    case Node::String: want(V::String, "a string"); return;
    case Node::Bool: want(V::Bool, "true or false"); return;
    case Node::Number: if (want(V::Number, "a number")) range(v.n); return;
    case Node::Int:
        if (!want(V::Number, "an integer")) return;
        if (v.n != std::floor(v.n)) add("TYPE", path, "expected an integer", &v);
        range(v.n);
        return;
    case Node::Vec3:
        if (!want(V::Array, "[x, y, z]")) return;
        if (v.items.size() != 3) { add("COUNT", path, "expected 3 numbers", &v); return; }
        for (size_t i = 0; i < 3; ++i)
            if (!v.items[i].is(V::Number)) add("TYPE", path + "[" + std::to_string(i) + "]", "expected a number", &v.items[i]);
        return;
    case Node::Enum: {
        if (!want(V::String, "a string")) return;
        if (std::find(n.values.begin(), n.values.end(), v.s) != n.values.end()) return;
        std::string all;
        for (const auto& s : n.values) all += (all.empty() ? "" : ", ") + s;
        add(path.ends_with("format") ? "FORMAT" : "ENUM", path, "'" + v.s + "' is not one of: " + all, &v);
        return;
    }
    case Node::Id:
        if (!want(V::String, "an ID")) return;
        if (!valid_id(v.s)) add("ID_FORMAT", path, "'" + v.s + "' is not lowercase snake_case", &v);
        ids.push_back({n.ref, v.s, path, v.line, v.col});
        return;
    case Node::Ref:
        if (!want(V::String, "an ID")) return;
        refs.push_back({n.ref, v.s, path, n.values, v.line, v.col});
        return;
    case Node::Array:
        if (!want(V::Array, "an array")) return;
        if (v.items.size() < n.min_items || v.items.size() > n.max_items)
            add("COUNT", path, std::to_string(v.items.size()) + " items; expected " + std::to_string(n.min_items) +
                (n.max_items == n.min_items ? "" : n.max_items == std::numeric_limits<size_t>::max() ? " or more" : " to " + std::to_string(n.max_items)), &v);
        for (size_t i = 0; i < v.items.size(); ++i) check(v.items[i], *n.item, path + "[" + std::to_string(i) + "]");
        return;
    case Node::Map:
        if (!want(V::Object, "an object")) return;
        for (const auto& [k, m] : v.members) check(m, *n.item, path + "." + k);
        return;
    case Node::Object: {
        if (!want(V::Object, "an object")) return;
        for (const auto& f : n.fields)
            if (f.required && !v.get(f.name)) add("MISSING", path.empty() ? f.name : path + "." + f.name, "required key '" + f.name + "' missing", &v);
        for (const auto& [k, m] : v.members) {
            const Field* f = nullptr;
            for (const auto& x : n.fields)
                if (x.name == k) f = &x;
            const std::string p = path.empty() ? k : path + "." + k;
            if (!f) {
                if (n.open) continue;
                std::string all;
                for (const auto& x : n.fields) all += (all.empty() ? "" : ", ") + x.name;
                add("UNKNOWN_KEY", p, "unknown key '" + k + "'; allowed: " + all, &m);
                continue;
            }
            check(m, *f->node, p);
        }
        return;
    }
    }
}

// ---- discovery

static void describe(json::Writer& w, const Node& n);
static void describe_fields(json::Writer& w, const std::vector<Field>& fs) {
    w.begin_object();
    for (const auto& f : fs) {
        w.key(f.name);
        w.begin_object();
        if (f.required) w.field("required", true);
        if (!f.doc.empty()) w.field("doc", f.doc);
        w.key("type");
        describe(w, *f.node);
        w.end_object();
    }
    w.end_object();
}
static void describe(json::Writer& w, const Node& n) {
    static const char* names[] = {"string", "id", "ref", "number", "integer", "boolean", "vec3", "enum", "array", "object", "map", "any"};
    const bool simple = (n.kind == Node::String || n.kind == Node::Bool || n.kind == Node::Any) ||
                        (n.kind == Node::Vec3 && n.unit == "m");
    if (simple) { w.value(n.kind == Node::Vec3 ? "vec3 m" : names[n.kind]); return; }
    w.begin_object();
    w.field("is", names[n.kind]);
    if (!n.unit.empty()) w.field("unit", n.unit);
    if ((n.kind == Node::Number || n.kind == Node::Int) && std::isfinite(n.lo)) w.field(n.lo_open ? "above" : "min", n.lo);
    if ((n.kind == Node::Number || n.kind == Node::Int) && std::isfinite(n.hi)) w.field("max", n.hi);
    if (n.kind == Node::Id) w.field("declares", n.ref);
    if (n.kind == Node::Ref) w.field("names", n.ref);
    if (!n.values.empty()) {
        w.key(n.kind == Node::Ref ? "also" : "values").begin_array();
        for (const auto& s : n.values) w.value(s);
        w.end_array();
    }
    if (n.kind == Node::Array && n.min_items) w.field("min_items", int64_t(n.min_items));
    if (n.kind == Node::Array && n.max_items != std::numeric_limits<size_t>::max()) w.field("max_items", int64_t(n.max_items));
    if (n.item) { w.key("item"); describe(w, *n.item); }
    if (n.kind == Node::Object) { w.key("fields"); describe_fields(w, n.fields); }
    if (n.open) w.field("open", true);
    w.end_object();
}

std::string schema_json(const std::string& section) {
    json::Writer w;
    w.begin_object();
    w.field("format", FORMAT);
    if (section.empty()) {
        w.key("sections").begin_array();
        for (const char* s : {"ship", "type", "catalog", "state", "families", "networks", "sizes", "codes", "conventions"}) w.value(s);
        w.end_array();
        w.field("usage", "yd-craft schema <section>");
    } else if (section == "ship") { w.key("ship"); describe(w, ship_schema()); }
    else if (section == "type") { w.key("type"); describe(w, component_type_schema()); }
    else if (section == "catalog") { w.key("catalog"); describe(w, catalog_schema()); }
    else if (section == "state") { w.key("state"); describe(w, state_schema()); }
    else if (section == "families") {
        w.key("families").begin_object();
        for (const auto& f : families()) {
            w.key(f.id).begin_object();
            w.field("doc", f.doc);
            w.key("capabilities");
            describe_fields(w, f.capabilities);
            if (f.open) w.field("open", true);
            w.end_object();
        }
        w.end_object();
    } else if (section == "networks") {
        w.key("networks").begin_array();
        for (const auto& s : networks()) w.value(s);
        w.end_array();
    } else if (section == "sizes") {
        w.key("sizes").begin_object();
        for (const auto& [k, r] : size_bins()) w.key(k).begin_array().value(r.first).value(r.second).end_array();
        w.end_object();
        w.field("note", "proposed bins by length in metres, lower bound inclusive; ~405 m working upper envelope");
    } else if (section == "codes") {
        w.key("codes").begin_object();
        for (const auto& c : codes()) w.field(c.code, c.fix);
        w.end_object();
    } else if (section == "conventions") {
        w.field("units", "SI: m, kg, s, N, W, J, K, Pa; authored angles in degrees");
        w.field("axes", "ship-local x right, y up, z back (nose at -z), as src/ship.h and yda recipes");
        w.field("ids", "lowercase snake_case, unique per kind; state is keyed by id, never by order");
        w.field("ports", "connections name ends as component.port");
        w.field("layers", "definition (immutable) / state (persistent, ydship-state/1) / snapshot (per step)");
    } else {
        w.field("error", "unknown section '" + section + "'");
    }
    w.end_object();
    return w.str();
}

}  // namespace craft
