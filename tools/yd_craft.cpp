// yd-craft: the spacecraft SDK's command line for agents and authors. Compact JSON on stdout, stable codes, exit status
// 0 good, 1 checks failed, 2 usage or unreadable input. Commands and fields are proposals (Documentation/SpacecraftSDK.md).
#include "craft/compile.h"
#include "craft/def.h"
#include "craft/flight.h"
#include "craft/plan.h"
#include "craft/runtime.h"
#include "craft/layout.h"
#include "craft/network.h"
#include "craft/state.h"
#include "craft/systems.h"

#include <cmath>
#include <cstdio>
#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <vector>

using namespace craft;

static void usage() {
    std::fputs(
        "yd-craft schema [section]               format discovery (ship, type, families, networks, sizes, codes, ...)\n"
        "yd-craft validate SHIP.json [--text]    every check; JSON report, or one line per diagnostic\n"
        "yd-craft inspect SHIP.json [WHAT] [ID]  summary | mass | components | compartments | connections | ids | reach\n"
        "                                        component ID | room ID | deck ID | route FROM [TO|exterior] [BODY] | isolate ID...\n"
        "yd-craft routes SHIP.json OUT.json      the routed connections as a yd-asset recipe of tubes\n"
        "yd-craft state SHIP.json [--fill F]     a fresh instance state\n"
        "yd-craft state-check SHIP.json STATE    read a state against the definition\n"
        "yd-craft simulate SHIP.json [options]   run the systems (S5) and report rooms, power, alerts and ledger\n"
        "    --state STATE --seconds S (60) --throttle X --env vacuum|sea_level --occupants ROOM:N\n"
        "    --breach ROOM:AREA_M2 --off COMPONENT --condition COMPONENT:C --switch NAME:0|1 --save OUT.json\n"
        "yd-craft compile SHIP.json OUT_DIR      runtime manifest and sector chunks (S9); unchanged files are left alone\n"
        "yd-craft view SHIP.json X,Y,Z [--state STATE] [--sets N] [--fov RAD --height PX]\n"
        "                                        what an eye there sees: rooms, portals, residency, LOD draws\n"
        "yd-craft render SHIP.json OUT.png [--overlay O] [--deck D] [--side] [--width PX] [--state S] [--seconds T]\n"
        "    O: rooms pressure power coolant propellant reactor_fuel data hydraulic collision nav lod damage\n"
        "yd-craft benchmark SHIP.json [--steps N]   load, compile, systems step, advance, save/read timings and sizes\n"
        "yd-craft search SHIP.json [--family F] [--network N] [--text T] [--min CAP=V]   component types it can use\n"
        "yd-craft create ID OUT.json [--environment atmosphere|vacuum|both]   a minimal valid ship to grow from\n",
        stderr);
}

static void diagnostics(json::Writer& w, const std::vector<Diagnostic>& ds) {
    int errors = 0, warnings = 0;
    for (const auto& d : ds) (d.error ? errors : warnings)++;
    w.field("errors", errors).field("warnings", warnings);
    w.key("diagnostics").begin_array();
    for (const auto& d : ds) {
        w.begin_object().field("code", d.code).field("severity", d.error ? "error" : "warning");
        if (!d.path.empty()) w.field("path", d.path);
        w.field("message", d.message);
        if (!d.file.empty()) w.field("file", d.file);
        if (d.line) w.field("line", d.line).field("col", d.col);
        w.end_object();
    }
    w.end_array();
}

static void print_text(const std::vector<Diagnostic>& ds) {
    for (const auto& d : ds)
        std::printf("%s:%d:%d: %s %s %s: %s\n", d.file.c_str(), d.line, d.col, d.error ? "error" : "warning", d.code.c_str(), d.path.c_str(), d.message.c_str());
}

static void vec(json::Writer& w, const char* k, const dvec3& v) { w.key(k).begin_array().value(v.x).value(v.y).value(v.z).end_array(); }

static void summary(json::Writer& w, const Definition& d) {
    const MassProperties dry = mass_properties(d);
    const State full = fresh(d, 1);
    const MassProperties wet = mass_properties(d, &full);
    w.field("id", d.id).field("name", d.name).field("preset", d.preset).field("environment", d.environment).field("digest", d.digest);
    w.field("size_class", size_class_for(d.length));
    w.key("dimensions").begin_array().value(d.length).value(d.width).value(d.height).end_array();
    if (!d.faction.empty()) w.field("faction", d.faction);
    if (!d.manufacturer.empty()) w.field("manufacturer", d.manufacturer);
    w.key("counts").begin_object();
    w.field("types", int64_t(d.types.size())).field("components", int64_t(d.components.size())).field("compartments", int64_t(d.compartments.size()));
    w.field("openings", int64_t(d.openings.size())).field("joints", int64_t(d.joints.size())).field("connections", int64_t(d.connections.size()));
    w.field("damage_regions", int64_t(d.regions.size())).field("sectors", int64_t(d.sectors.size())).field("decks", int64_t(d.decks.size()));
    w.field("assets", int64_t(d.assets.size()));
    w.end_object();
    w.field("dry_mass_kg", dry.mass_kg).field("full_mass_kg", wet.mass_kg);
    std::map<std::string, int> fam;
    for (const auto& c : d.components) fam[d.type_of(c).family]++;
    w.key("families").begin_object();
    for (const auto& [k, n] : fam) w.field(k, n);
    w.end_object();
    double volume = 0;
    for (const auto& c : d.compartments) volume += c.volume();
    w.field("pressurised_volume_m3", volume);
}

static void component(json::Writer& w, const Definition& d, const Component& c) {
    const ComponentType& t = d.type_of(c);
    w.begin_object().field("id", c.id).field("type", t.id).field("family", t.family);
    vec(w, "at", c.at);
    if (c.compartment >= 0) w.field("compartment", d.compartments[size_t(c.compartment)].id);
    if (c.joint >= 0) w.field("joint", d.joints[size_t(c.joint)].id);
    w.field("mass_kg", t.mass_kg);
    w.key("ports").begin_array();
    for (const auto& p : t.ports) w.value(p.id + ":" + p.network);
    w.end_array();
    w.end_object();
}

static int inspect(const Definition& d, const std::string& what, const std::string& id, const std::vector<std::string>& extra) {
    json::Writer w;
    w.begin_object();
    if (what == "summary") summary(w, d);
    else if (what == "mass") {
        const MassProperties dry = mass_properties(d);
        const State full = fresh(d, 1);
        const MassProperties wet = mass_properties(d, &full);
        for (auto [k, m] : {std::pair{"dry", dry}, std::pair{"full", wet}}) {
            w.key(k).begin_object().field("mass_kg", m.mass_kg);
            vec(w, "com", m.com);
            vec(w, "inertia", m.inertia);
            vec(w, "products", m.products);
            w.end_object();
        }
    } else if (what == "components") {
        w.key("components").begin_array();
        for (const auto& c : d.components) component(w, d, c);
        w.end_array();
    } else if (what == "compartments") {
        w.key("compartments").begin_array();
        for (const auto& c : d.compartments) {
            w.begin_object().field("id", c.id).field("kind", c.kind).field("volume_m3", c.volume()).field("pressurised", c.pressurised);
            if (c.deck >= 0) w.field("deck", d.decks[size_t(c.deck)].id);
            w.key("openings").begin_array();
            for (const auto& o : d.openings)
                for (int k = 0; k < 2; ++k)
                    if (o.between[k] == d.find("compartment", c.id)) {
                        const int other = o.between[1 - k];
                        w.value(o.id + ">" + (other == EXTERIOR ? std::string("exterior") : other >= 0 ? d.compartments[size_t(other)].id : "?"));
                    }
            w.end_array();
            w.end_object();
        }
        w.end_array();
    } else if (what == "connections") {
        w.key("connections").begin_array();
        for (const auto& c : d.connections) {
            auto end = [&](int comp, int port) { return comp < 0 || port < 0 ? std::string("?") : d.components[size_t(comp)].id + "." + d.type_of(d.components[size_t(comp)]).ports[size_t(port)].id; };
            w.begin_object().field("id", c.id).field("network", c.network).field("from", end(c.from, c.from_port)).field("to", end(c.to, c.to_port));
            if (c.isolator >= 0) w.field("isolator", d.components[size_t(c.isolator)].id);
            w.end_object();
        }
        w.end_array();
    } else if (what == "ids") {
        auto list = [&](const char* k, const auto& v) {
            w.key(k).begin_array();
            for (const auto& x : v) w.value(x.id);
            w.end_array();
        };
        list("types", d.types), list("sectors", d.sectors), list("decks", d.decks), list("compartments", d.compartments);
        list("openings", d.openings), list("joints", d.joints), list("components", d.components), list("connections", d.connections);
        list("damage_regions", d.regions), list("assets", d.assets), list("structure", d.structure);
    } else if (what == "route" && !id.empty()) {
        auto room = [&](const std::string& n) { return n == "exterior" ? EXTERIOR : d.find("compartment", n); };
        const int a = room(id), b = room(extra.size() > 0 ? extra[0] : "exterior");
        const BodySize* body = &d.bodies[0];
        for (const auto& x : d.bodies) if (extra.size() > 1 && x.id == extra[1]) body = &x;
        if ((a < 0 && a != EXTERIOR) || (b < 0 && b != EXTERIOR)) { std::fprintf(stderr, "route: unknown room\n"); return 2; }
        auto r = route(d, a, b, body);
        w.field("from", id).field("to", extra.size() > 0 ? extra[0] : "exterior").field("body", body->id).field("found", r.has_value());
        if (r) {
            w.field("length_m", r->length);
            w.key("rooms").begin_array();
            for (int x : r->rooms) w.value(x == EXTERIOR ? std::string("exterior") : d.compartments[size_t(x)].id);
            w.end_array().key("openings").begin_array();
            for (int x : r->openings) w.value(d.openings[size_t(x)].id + ":" + d.openings[size_t(x)].kind);
            w.end_array();
        }
    } else if (what == "isolate" && !id.empty()) {
        Cut cut;
        std::vector<std::string> names{id};
        names.insert(names.end(), extra.begin(), extra.end());
        for (const auto& n : names) {
            if (int k = d.find("connection", n); k >= 0) cut.connections.insert(k);
            else if (int c = d.find("component", n); c >= 0) cut.components.insert(c);
            else { std::fprintf(stderr, "isolate: no connection or component '%s'\n", n.c_str()); return 2; }
        }
        w.key("cut").begin_array();
        for (const auto& n : names) w.value(n);
        w.end_array().key("starved").begin_array();
        for (const auto& [i, net] : starved(d, cut)) w.begin_object().field("component", d.components[size_t(i)].id).field("network", net).end_object();
        w.end_array();
    } else if (what == "reach") {
        w.key("rooms").begin_array();
        for (size_t i = 0; i < d.compartments.size(); ++i) {
            const Compartment& c = d.compartments[i];
            w.begin_object().field("id", c.id).field("walkable", c.walkable);
            w.key("exit_m").begin_object();
            for (const auto& b : d.bodies) {
                auto r = route(d, int(i), EXTERIOR, &b);
                if (r) w.field(b.id, r->length); else w.key(b.id).null();
            }
            w.end_object();
            w.field("lift_only", lift_only_exit(d, int(i), d.bodies[0]));
            w.end_object();
        }
        w.end_array();
    } else if ((what == "deck" || what == "room") && !id.empty()) {
        const int deck = what == "deck" ? d.find("deck", id) : -1, only = what == "room" ? d.find("compartment", id) : -1;
        if (deck < 0 && only < 0) { std::fprintf(stderr, "no %s '%s'\n", what.c_str(), id.c_str()); return 2; }
        w.key("rooms").begin_array();
        for (size_t i = 0; i < d.compartments.size(); ++i) {
            const Compartment& c = d.compartments[i];
            if (deck >= 0 ? c.deck != deck : int(i) != only) continue;
            w.begin_object().field("id", c.id).field("kind", c.kind).field("volume_m3", c.volume()).field("crawl", c.crawl);
            w.key("boxes").begin_array();
            for (const Box& b : c.volumes) w.begin_array().value(b.min.x).value(b.min.y).value(b.min.z).value(b.max.x).value(b.max.y).value(b.max.z).end_array();
            w.end_array().key("openings").begin_array();
            for (const auto& o : d.openings)
                for (int k = 0; k < 2; ++k)
                    if (o.between[k] == int(i)) {
                        const int other = o.between[1 - k];
                        w.begin_object().field("id", o.id).field("kind", o.kind).field("passage", o.passage)
                            .field("to", other == EXTERIOR ? std::string("exterior") : d.compartments[size_t(other)].id);
                        w.key("size").begin_array().value(o.width).value(o.height).end_array().end_object();
                    }
            w.end_array().key("components").begin_array();
            for (const auto& k : d.components)
                if (k.compartment == int(i)) {
                    const Aabb a = aabb(d, k);
                    w.begin_object().field("id", k.id).field("family", d.type_of(k).family);
                    w.key("box").begin_array().value(a.min.x).value(a.min.y).value(a.min.z).value(a.max.x).value(a.max.y).value(a.max.z).end_array().end_object();
                }
            w.end_array().end_object();
        }
        w.end_array();
    } else if (what == "component" && !id.empty()) {
        const int i = d.find("component", id);
        if (i < 0) { std::fprintf(stderr, "no component '%s'\n", id.c_str()); return 2; }
        w.key("component");
        component(w, d, d.components[size_t(i)]);
        w.field("handle", hex64(handle(d, "component", id)));
    } else {
        std::fprintf(stderr, "inspect: unknown '%s'\n", what.c_str());
        return 2;
    }
    w.end_object();
    std::puts(w.str().c_str());
    return 0;
}

// A minimal valid ship: cockpit and airlock on one deck, helm, flight computer, battery and bus. Grow it from there.
static int create(const std::vector<std::string>& a) {
    if (a.size() < 3) { usage(); return 2; }
    std::string env = "vacuum";
    for (size_t i = 3; i + 1 < a.size(); i += 2) if (a[i] == "--environment") env = a[i + 1];
    namespace fs = std::filesystem;
    const fs::path out = fs::absolute(a[2]);
    const std::string cat = fs::path(std::string(YD_CRAFT) + "/catalog/test_parts.json").lexically_relative(out.parent_path()).generic_string();
    char buf[4096];
    std::snprintf(buf, sizeof buf, R"J({
 "format": "ydship/1",
 "id": "%s",
 "name": "%s (new)",
 "preset": "draft",
 "provenance": "yd-craft create; replace with the ship's own sources",
 "environment": "%s",
 "size_class": "micro",
 "dimensions": {"length": 7, "width": 4, "height": 3.2},
 "crew": {"min": 1, "max": 1},
 "catalogs": ["%s"],
 "structure": [{"id": "hull", "box": {"min": [-1.8, -0.3, -3.4], "max": [1.8, 2.6, 3.4]}, "mass_kg": 3000, "hollow": 0.1}],
 "decks": [{"id": "main", "floor_y": 0, "height": 2.2}],
 "compartments": [
  {"id": "cockpit", "kind": "cockpit", "deck": "main", "volumes": [{"min": [-1.3, 0, -3], "max": [1.3, 2.2, 0.5]}]},
  {"id": "airlock", "kind": "airlock", "deck": "main", "volumes": [{"min": [-1.0, 0, 0.5], "max": [1.0, 2.2, 2.3]}]}
 ],
 "openings": [
  {"id": "lock_inner", "kind": "airlock_door", "between": ["cockpit", "airlock"], "at": [0, 1, 0.5], "size": {"width": 0.9, "height": 2.0}, "seals": true},
  {"id": "lock_outer", "kind": "airlock_door", "between": ["airlock", "exterior"], "at": [0, 1, 2.3], "size": {"width": 0.9, "height": 2.0}, "seals": true}
 ],
 "components": [
  {"id": "helm", "type": "test_helm", "at": [0, 0, -2.2], "compartment": "cockpit"},
  {"id": "flight_computer", "type": "test_flight_computer", "at": [0.9, 0.6, -2.6], "compartment": "cockpit"},
  {"id": "battery", "type": "test_battery", "at": [-0.8, 0, -0.1], "compartment": "cockpit"},
  {"id": "bus", "type": "test_bus", "at": [0.9, 0, 0.3], "compartment": "cockpit"}
 ],
 "connections": [
  {"id": "battery_bus", "network": "power", "from": "battery.io", "to": "bus.in"},
  {"id": "bus_computer", "network": "power", "from": "bus.out", "to": "flight_computer.power"},
  {"id": "computer_bus", "network": "data", "from": "flight_computer.data", "to": "bus.data"}
 ]
}
)J", a[1].c_str(), a[1].c_str(), env.c_str(), cat.c_str());
    if (fs::exists(out)) { std::fprintf(stderr, "%s exists; not overwritten\n", a[2].c_str()); return 2; }
    std::ofstream(out) << buf;
    Loaded l = load(out.string());
    json::Writer w;
    w.begin_object().field("ok", l.ok()).field("file", a[2]);
    diagnostics(w, l.diagnostics);
    w.end_object();
    std::puts(w.str().c_str());
    return l.ok() ? 0 : 1;
}

int main(int argc, char** argv) {
    std::vector<std::string> a(argv + 1, argv + argc);
    if (a.empty() || a[0] == "-h" || a[0] == "--help") { usage(); return a.empty() ? 2 : 0; }
    const std::string cmd = a[0];
    if (cmd == "schema") {
        std::puts(schema_json(a.size() > 1 ? a[1] : "").c_str());
        return 0;
    }
    if (a.size() < 2) { usage(); return 2; }
    if (cmd == "create") return create(a);
    Loaded l = load(a[1]);
    if (cmd == "validate") {
        const bool text = a.size() > 2 && a[2] == "--text";
        if (text) print_text(l.diagnostics);
        else {
            json::Writer w;
            w.begin_object().field("ok", l.ok()).field("file", a[1]);
            if (l.ok()) w.field("id", l.def->id).field("digest", l.def->digest);
            diagnostics(w, l.diagnostics);
            w.end_object();
            std::puts(w.str().c_str());
        }
        return l.ok() ? 0 : 1;
    }
    if (!l.ok()) {
        print_text(l.diagnostics);
        return 1;
    }
    const Definition& d = *l.def;
    if (cmd == "inspect") return inspect(d, a.size() > 2 ? a[2] : "summary", a.size() > 3 ? a[3] : "", std::vector<std::string>(a.begin() + std::min<long>(4, long(a.size())), a.end()));
    if (cmd == "routes" && a.size() > 2) {
        // Radii and finishes per network are test presets for pictures, not engineering sizes.
        static const std::map<std::string, std::pair<double, const char*>> look = {
            {"power", {0.018, "rubber"}}, {"data", {0.008, "rubber"}}, {"coolant", {0.03, "galvanized"}}, {"propellant", {0.04, "painted_steel_orange"}},
            {"reactor_fuel", {0.025, "hazard_yellow"}}, {"hydraulic", {0.014, "bare_steel"}}, {"air", {0.07, "galvanized"}}, {"water", {0.02, "painted_steel_blue"}}};
        json::Writer w;
        w.begin_object().field("id", d.id + "_routes").field("class", "hull")
            .field("description", "Service runs of " + d.id + " from its connections (yd-craft routes); radii and finishes are test presets.");
        w.key("provenance").begin_object().field("source", "procedural").field("author", "yd-craft routes").field("licence", "project").end_object();
        std::set<std::string> nets;
        for (const auto& c : d.connections) if (!c.route.empty()) nets.insert(c.network);
        if (nets.empty()) {
            std::printf("{\"recipe\":null,\"parts\":0,\"code\":\"NO_ROUTES\",\"message\":\"no connection has a route\"}\n");
            return 1;
        }
        w.key("materials").begin_object();
        for (const auto& n : nets) w.field(n, look.at(n).second);
        w.end_object();
        w.key("parts").begin_array();
        int parts = 0;
        for (const auto& c : d.connections) {
            if (c.route.empty() || c.from < 0 || c.to < 0) continue;
            ++parts;
            w.begin_object().field("name", c.id + (c.concealed ? "_concealed" : "")).field("shape", "tube").field("material", c.network)
                .field("radius", look.at(c.network).first).field("seg", 10).key("path").begin_array();
            std::vector<dvec3> raw{port_position(d, c.from, c.from_port)};
            raw.insert(raw.end(), c.route.begin(), c.route.end());
            raw.push_back(port_position(d, c.to, c.to_port));
            // Bends of four tube radii (or less where the legs are short), so the swept tube never folds over itself.
            std::vector<dvec3> p{raw[0]};
            const double bend = 4 * look.at(c.network).first;
            for (size_t k = 1; k + 1 < raw.size(); ++k) {
                const dvec3 a = raw[k - 1], b = raw[k], e = raw[k + 1];
                const double la = glm::length(b - a), lb = glm::length(e - b);
                if (la < 1e-6 || lb < 1e-6) continue;
                const double r = std::min({bend, 0.45 * la, 0.45 * lb});
                const dvec3 p0 = b + (a - b) / la * r, p1 = b + (e - b) / lb * r;
                for (int t = 0; t <= 6; ++t) {
                    const double u = t / 6.0;
                    p.push_back((1 - u) * (1 - u) * p0 + 2 * u * (1 - u) * b + u * u * p1);
                }
            }
            p.push_back(raw.back());
            for (const auto& q : p) w.begin_array().value(q.x).value(q.y).value(q.z).end_array();
            w.end_array().end_object();
        }
        w.end_array();
        w.key("texture").begin_object().field("mode", "atlas").field("density", 256).field("max_size", 1024).end_object();
        w.key("collision").begin_object().field("mode", "none").end_object();
        w.field("pivot", "origin");
        w.end_object();
        FILE* f = std::fopen(a[2].c_str(), "w");
        if (!f) { std::fprintf(stderr, "cannot write %s\n", a[2].c_str()); return 2; }
        std::fputs(w.str().c_str(), f);
        std::fclose(f);
        std::printf("{\"recipe\":%s,\"parts\":%d}\n", json::quote(a[2]).c_str(), parts);
        return 0;
    }
    if (cmd == "compile" && a.size() > 2) {
        const auto t0 = std::chrono::steady_clock::now();
        const Compiled c = compile(d);
        const WriteReport r = write(d, c, a[2]);
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        json::Writer w;
        w.begin_object().field("ok", true).field("manifest", d.id + ".manifest.json").key("written").begin_array();
        for (const auto& f : r.written) w.value(f);
        w.end_array().key("unchanged").begin_array();
        for (const auto& f : r.unchanged) w.value(f);
        w.end_array().field("collision_shapes", int(c.collision.size())).field("lod_nodes", int(c.lod.size()))
            .field("texture_sets", int(c.budget.sets_total)).field("worst_view", c.budget.worst_view)
            .field("worst_view_sets", int(c.budget.sets_worst_view)).field("ms", std::round(ms * 10) / 10);
        diagnostics(w, c.diagnostics);
        w.end_object();
        std::puts(w.str().c_str());
        return 0;
    }
    if (cmd == "view" && a.size() > 2) {
        dvec3 eye(0);
        if (std::sscanf(a[2].c_str(), "%lf,%lf,%lf", &eye.x, &eye.y, &eye.z) != 3) { usage(); return 2; }
        State st = fresh(d, 1);
        uint32_t sets = 256;
        double fov = 1.0, height = 1080;
        for (size_t i = 3; i + 1 < a.size(); i += 2) {
            if (a[i] == "--state") {
                auto txt = json::read_file(a[i + 1]);
                std::vector<Diagnostic> ds;
                auto s = txt ? read_state(d, *txt, &ds, a[i + 1]) : std::nullopt;
                if (!s) { print_text(ds); return 2; }
                st = *s;
            } else if (a[i] == "--sets") sets = uint32_t(std::atoi(a[i + 1].c_str()));
            else if (a[i] == "--fov") fov = std::atof(a[i + 1].c_str());
            else if (a[i] == "--height") height = std::atof(a[i + 1].c_str());
            else { usage(); return 2; }
        }
        const Compiled c = compile(d);
        const View v = visible(d, st, eye);
        const Residency r = plan_residency(d, c, v, eye, sets);
        auto room = [&](int i) { return i == EXTERIOR ? std::string("exterior") : d.compartments[size_t(i)].id; };
        json::Writer w;
        w.begin_object().field("eye_room", room(v.eye_room)).field("exterior", v.exterior).key("rooms").begin_array();
        for (int i : v.rooms) w.value(room(i));
        w.end_array().key("portals").begin_array();
        for (int i : v.portals) w.value(d.openings[size_t(i)].id);
        w.end_array().key("residency").begin_object().field("required", int(r.required)).field("over", r.over).field("code", r.code).key("keep").begin_array();
        for (const auto& s : r.keep) w.value(s);
        w.end_array().key("drop").begin_array();
        for (const auto& s : r.drop) w.value(s);
        w.end_array().end_object().key("draw").begin_array();
        for (const auto& x : select_lod(d, c, v, eye, fov, height))
            w.begin_object().field("node", c.lod[size_t(x.node)].id).field("level", c.lod[size_t(x.node)].level).field("proxy", x.proxy).end_object();
        w.end_array().end_object();
        std::puts(w.str().c_str());
        return r.over ? 1 : 0;
    }
    if (cmd == "render" && a.size() > 2) {
        PlanOptions o;
        std::optional<State> st;
        double seconds = 0;
        for (size_t i = 3; i < a.size(); ++i) {
            if (a[i] == "--side") { o.side = true; continue; }
            if (i + 1 >= a.size()) { usage(); return 2; }
            const std::string& v = a[++i];
            if (a[i - 1] == "--overlay") o.overlay = v;
            else if (a[i - 1] == "--deck") o.deck = v;
            else if (a[i - 1] == "--width") o.width = std::atoi(v.c_str());
            else if (a[i - 1] == "--seconds") seconds = std::atof(v.c_str());
            else if (a[i - 1] == "--state") {
                auto txt = json::read_file(v);
                std::vector<Diagnostic> ds;
                st = txt ? read_state(d, *txt, &ds, v) : std::nullopt;
                if (!st) { print_text(ds); return 2; }
            } else { usage(); return 2; }
        }
        const Compiled c = compile(d);
        Systems sys(d, st ? *st : fresh(d, 1));
        for (int i = 0; i < std::max(1, int(seconds * 120)); ++i) sys.step({}, Environment::vacuum());
        PlanLegend lg;
        const Image im = plan(d, c, &sys.state(), &sys.snapshot(), o, &lg);
        if (!write_png(im, a[2])) { std::fprintf(stderr, "cannot write %s\n", a[2].c_str()); return 2; }
        json::Writer w;
        w.begin_object().field("ok", true).field("file", a[2]).field("overlay", lg.overlay).field("view", lg.view)
            .field("deck", o.deck).field("width", im.w).field("height", im.h).field("metres_per_px", lg.metres_per_px).key("notes").begin_array();
        for (const auto& n : lg.notes) w.value(n);
        w.end_array().end_object();
        std::puts(w.str().c_str());
        return 0;
    }
    if (cmd == "benchmark") {
        int steps = 1200;
        if (a.size() > 3 && a[2] == "--steps") steps = std::max(1, std::atoi(a[3].c_str()));
        using clk = std::chrono::steady_clock;
        auto ms = [](clk::time_point t0) { return std::round(std::chrono::duration<double, std::milli>(clk::now() - t0).count() * 100) / 100; };
        auto t0 = clk::now();
        Loaded again = load(a[1]);
        const double load_ms = ms(t0);
        t0 = clk::now();
        const Compiled c = compile(d);
        const double compile_ms = ms(t0);
        size_t chunk_bytes = 0;
        for (const auto& [id, txt] : sector_json(d, c)) chunk_bytes += txt.size();
        const size_t manifest_bytes = manifest_json(d, c).size();
        t0 = clk::now();
        Systems sys(d, fresh(d, 1));
        const double make_ms = ms(t0);
        for (const auto& r : d.compartments) if (r.walkable && r.pressurised) sys.set_occupants(r.id, 1);
        t0 = clk::now();
        for (int i = 0; i < steps; ++i) sys.step({}, Environment::vacuum());
        const double step_us = std::round(std::chrono::duration<double, std::micro>(clk::now() - t0).count() / steps * 10) / 10;
        t0 = clk::now();
        const int coarse = sys.advance(3600, {}, Environment::vacuum());
        const double advance_ms = ms(t0);
        State::Motion m;
        t0 = clk::now();
        for (int i = 0; i < 100; ++i) (void)forces(sys, m, Medium{}, {});
        const double forces_us = std::round(std::chrono::duration<double, std::micro>(clk::now() - t0).count() / 100 * 10) / 10;
        t0 = clk::now();
        const std::string saved = save(sys.state());
        const double save_ms = ms(t0);
        t0 = clk::now();
        std::vector<Diagnostic> ds;
        auto back = read_state(d, saved, &ds);
        const double read_ms = ms(t0);
        size_t worst_rooms = 0;
        std::string worst;
        State open = sys.state();
        for (auto& [id, o] : open.openings) o.pos = 1;
        t0 = clk::now();
        for (size_t ri = 0; ri < d.compartments.size(); ++ri) {
            const auto& r = d.compartments[ri];
            const View v = visible(d, open, r.volumes[0].mid());
            if (v.rooms.size() > worst_rooms) worst_rooms = v.rooms.size(), worst = r.id;
        }
        const double vis_us = std::round(std::chrono::duration<double, std::micro>(clk::now() - t0).count() / std::max<size_t>(1, d.compartments.size()) * 10) / 10;
        json::Writer w;
        w.begin_object().field("ship", d.id).field("length_m", d.length).field("rooms", int(d.compartments.size()))
            .field("openings", int(d.openings.size())).field("components", int(d.components.size())).field("connections", int(d.connections.size()))
            .field("load_validate_ms", load_ms).field("compile_ms", compile_ms).field("manifest_bytes", int64_t(manifest_bytes))
            .field("sector_bytes", int64_t(chunk_bytes)).field("collision_shapes", int(c.collision.size())).field("lod_nodes", int(c.lod.size()))
            .field("texture_sets", int(c.budget.sets_total)).field("systems_make_ms", make_ms).field("step_us", step_us).field("steps", steps)
            .field("advance_1h_ms", advance_ms).field("advance_1h_steps", coarse).field("flight_forces_us", forces_us)
            .field("state_bytes", int64_t(saved.size())).field("save_ms", save_ms).field("read_ms", read_ms).field("reload_ok", back.has_value())
            .field("visibility_us_per_room", vis_us).field("widest_view_rooms", int(worst_rooms)).field("widest_view_from", worst)
            .field("note", "CPU only, this machine, one thread; no GPU figures").end_object();
        std::puts(w.str().c_str());
        return 0;
    }
    if (cmd == "search") {
        std::string fam, net, text, mincap;
        double minv = 0;
        for (size_t i = 2; i + 1 < a.size(); i += 2) {
            if (a[i] == "--family") fam = a[i + 1];
            else if (a[i] == "--network") net = a[i + 1];
            else if (a[i] == "--text") text = a[i + 1];
            else if (a[i] == "--min") {
                const auto eq = a[i + 1].find('=');
                if (eq == std::string::npos) { usage(); return 2; }
                mincap = a[i + 1].substr(0, eq), minv = std::atof(a[i + 1].c_str() + eq + 1);
            } else { usage(); return 2; }
        }
        json::Writer w;
        w.begin_object().key("types").begin_array();
        int n = 0;
        for (const auto& ty : d.types) {
            if (!fam.empty() && ty.family != fam) continue;
            if (!net.empty() && std::none_of(ty.ports.begin(), ty.ports.end(), [&](const Port& p) { return p.network == net; })) continue;
            if (!text.empty() && (ty.id + " " + ty.name + " " + ty.family).find(text) == std::string::npos) continue;
            if (!mincap.empty() && (!ty.caps.count(mincap) || ty.caps.at(mincap) < minv)) continue;
            int used = 0;
            for (const auto& cc : d.components) used += &d.type_of(cc) == &ty;
            w.begin_object().field("id", ty.id).field("family", ty.family).field("mass_kg", ty.mass_kg).key("size").begin_array()
                .value(ty.size.x).value(ty.size.y).value(ty.size.z).end_array().field("power_w", ty.power_w).field("used", used)
                .field("source", ty.source.empty() ? std::string("inline") : std::filesystem::path(ty.source).filename().string()).key("caps").begin_object();
            for (const auto& [k, v] : ty.caps) w.field(k, v);
            for (const auto& [k, v] : ty.tags) w.field(k, v);
            w.end_object().key("ports").begin_array();
            for (const auto& p : ty.ports) w.value(p.id + ":" + p.network);
            w.end_array().end_object();
            ++n;
        }
        w.end_array().field("count", n).end_object();
        std::puts(w.str().c_str());
        return 0;
    }
    if (cmd == "state") {
        double fill = 1;
        if (a.size() > 3 && a[2] == "--fill") fill = std::atof(a[3].c_str());
        std::puts(save(fresh(d, fill)).c_str());
        return 0;
    }
    if (cmd == "state-check" && a.size() > 2) {
        auto txt = json::read_file(a[2]);
        if (!txt) { std::fprintf(stderr, "cannot read %s\n", a[2].c_str()); return 2; }
        std::vector<Diagnostic> ds;
        auto s = read_state(d, *txt, &ds, a[2]);
        json::Writer w;
        w.begin_object().field("ok", s.has_value());
        diagnostics(w, ds);
        w.end_object();
        std::puts(w.str().c_str());
        return s ? 0 : 1;
    }
    if (cmd == "simulate") {
        State st = fresh(d, 1);
        double seconds = 60;
        Controls ctl;
        Environment env;
        std::string out;
        std::vector<std::pair<std::string, std::string>> later;   // applied once the systems exist
        for (size_t i = 2; i + 1 < a.size(); i += 2) {
            const std::string& k = a[i], &v = a[i + 1];
            if (k == "--state") {
                auto txt = json::read_file(v);
                std::vector<Diagnostic> ds;
                auto s = txt ? read_state(d, *txt, &ds, v) : std::nullopt;
                if (!s) { std::fprintf(stderr, "cannot read state %s\n", v.c_str()); return 2; }
                st = *s;
            } else if (k == "--seconds") seconds = std::atof(v.c_str());
            else if (k == "--throttle") ctl.throttle = std::atof(v.c_str());
            else if (k == "--env") env = v == "sea_level" ? Environment::sea_level() : Environment::vacuum();
            else if (k == "--save") out = v;
            else later.push_back({k, v});
        }
        Systems sys(d, st);
        for (const auto& [k, v] : later) {
            const auto colon = v.find(':');
            const std::string x = v.substr(0, colon), y = colon == std::string::npos ? "" : v.substr(colon + 1);
            std::string err;
            if (k == "--occupants") sys.set_occupants(x, std::atoi(y.c_str()));
            else if (k == "--breach") err = sys.breach("cli_" + x, x, std::atof(y.c_str()));
            else if (k == "--off") err = sys.set_on(x, false);
            else if (k == "--condition") err = sys.set_condition(x, std::atof(y.c_str()));
            else if (k == "--switch") sys.set_switch(x, y == "1");
            else { usage(); return 2; }
            if (!err.empty()) { std::fprintf(stderr, "%s %s: %s\n", k.c_str(), v.c_str(), err.c_str()); return 2; }
        }
        const int steps = sys.advance(seconds, ctl, env);
        const Snapshot& sn = sys.snapshot();
        json::Writer w;
        w.begin_object().field("ship", d.id).field("time_s", sys.state().time_s).field("steps", double(steps));
        w.key("power").begin_object().field("generated_w", sn.generated_w).field("demand_w", sn.demand_w).field("served_w", sn.served_w)
            .field("battery_w", sn.battery_w).end_object();
        w.key("thrust_n").begin_array().value(sn.thrust.x).value(sn.thrust.y).value(sn.thrust.z).end_array();
        w.key("rooms").begin_array();
        for (size_t r = 0; r < d.compartments.size(); ++r) {
            const auto& o = sn.rooms[r];
            if (!d.compartments[r].pressurised) continue;
            w.begin_object().field("id", d.compartments[r].id).field("pressure_pa", std::round(o.pressure_pa)).field("pp_o2", std::round(o.pp_o2))
                .field("pp_co2", std::round(o.pp_co2)).field("temp_k", std::round(o.temp_k * 10) / 10).field("air", name(o.air))
                .field("gravity", o.gravity_m_s2);
            if (o.breached) w.field("breached", true).field("isolated", o.isolated);
            w.end_object();
        }
        w.end_array().key("hot").begin_array();
        for (size_t i = 0; i < d.components.size(); ++i)
            if (sn.parts[i].derate < 1) w.begin_object().field("id", d.components[i].id).field("temp_k", std::round(sys.state().components.at(d.components[i].id).temp_k)).field("derate", sn.parts[i].derate).end_object();
        w.end_array().key("alerts").begin_array();
        for (const auto& x : sn.alerts) {
            w.begin_object().field("code", x.code).field("subject", x.subject).field("detail", x.detail);
            if (std::isfinite(x.timer_s)) w.field("timer_s", std::round(x.timer_s));
            w.end_object();
        }
        w.end_array().key("ledger").begin_object();
        for (const auto& [k, v] : sys.state().ledger) w.field(k, v);
        w.end_object().end_object();
        std::puts(w.str().c_str());
        if (!out.empty()) {
            FILE* f = std::fopen(out.c_str(), "w");
            if (!f) { std::fprintf(stderr, "cannot write %s\n", out.c_str()); return 2; }
            std::fputs(save(sys.state()).c_str(), f);
            std::fclose(f);
        }
        return 0;
    }
    usage();
    return 2;
}
