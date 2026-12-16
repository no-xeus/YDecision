// yd-craft: the spacecraft SDK's command line for agents and authors. Compact JSON on stdout, stable codes, exit status
// 0 good, 1 checks failed, 2 usage or unreadable input. Commands and fields are proposals (Documentation/SpacecraftSDK.md).
#include "craft/def.h"
#include "craft/state.h"

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using namespace craft;

static void usage() {
    std::fputs(
        "yd-craft schema [section]               format discovery (ship, type, families, networks, sizes, codes, ...)\n"
        "yd-craft validate SHIP.json [--text]    every check; JSON report, or one line per diagnostic\n"
        "yd-craft inspect SHIP.json [WHAT] [ID]  summary | mass | components | compartments | connections | ids | <kind> <id>\n"
        "yd-craft state SHIP.json [--fill F]     a fresh instance state\n"
        "yd-craft state-check SHIP.json STATE    read a state against the definition\n",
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

static int inspect(const Definition& d, const std::string& what, const std::string& id) {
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

int main(int argc, char** argv) {
    std::vector<std::string> a(argv + 1, argv + argc);
    if (a.empty() || a[0] == "-h" || a[0] == "--help") { usage(); return a.empty() ? 2 : 0; }
    const std::string cmd = a[0];
    if (cmd == "schema") {
        std::puts(schema_json(a.size() > 1 ? a[1] : "").c_str());
        return 0;
    }
    if (a.size() < 2) { usage(); return 2; }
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
    if (cmd == "inspect") return inspect(d, a.size() > 2 ? a[2] : "summary", a.size() > 3 ? a[3] : "");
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
    usage();
    return 2;
}
