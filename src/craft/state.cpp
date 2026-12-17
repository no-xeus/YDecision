#include "state.h"
#include "joints.h"
#include "panel.h"

#include <algorithm>

namespace craft {

using json::Value;

double State::fill(const Definition& d, int component) const {
    if (component < 0 || size_t(component) >= d.components.size()) return 0;
    auto i = components.find(d.components[size_t(component)].id);
    return i == components.end() ? 0 : i->second.fill;
}

State fresh(const Definition& d, double fill) {
    State s;
    s.ship = d.id;
    s.definition = d.digest;
    s.instance = d.id + "_1";
    for (const auto& c : d.components) {
        State::Part p;
        p.serial = c.id + "_1";
        const ComponentType& t = d.type_of(c);
        p.fill = t.family == "tank" || t.family == "battery" ? fill : 0;
        p.level = t.family == "reactor" ? 1 : 0;   // a reactor delivered running
        s.components[c.id] = p;
    }
    for (const auto& c : d.compartments) {
        if (!c.pressurised) continue;
        // 101.325 kPa, 293.15 K, dry air by mass 23.1 % O2, 75.5 % N2 (rest folded into N2). Ideal gas, M = 0.028965 kg/mol.
        const double rho = 101325 * 0.028965 / (8.314462618 * 293.15), m = rho * c.volume();
        s.compartments[c.id] = {m * 0.2314, m * (1 - 0.2314), m * 0.0006, 0, 293.15};
    }
    for (const auto& j : d.joints) s.joints[j.id] = j.rest;
    // Dependent joints start where their schedule puts them at their leader's start (a gear door open with the gear
    // down), leaders before followers.
    for (size_t pass = 0; pass < d.joints.size(); ++pass)
        for (const auto& j : d.joints)
            if (j.follows >= 0) s.joints[j.id] = scheduled(j, s.joints[d.joints[size_t(j.follows)].id]);
    for (const auto& r : d.regions) s.damage[r.id] = std::vector<double>(r.layers.size(), 1.0);
    s.switches = {{"gravity", true}, {"oxygen_recycling", true}};
    for (const auto& o : d.openings) {
        const double v = o.normally == "open" || o.kind == "stair" || o.kind == "ladder" || o.kind == "lift" || o.kind == "vent" ? 1 : 0;
        s.openings[o.id] = {v, v};
    }
    // Cockpit controls as built: each at its initial position, and the parts and switches they own set by them (a ship
    // with controls is delivered cold and dark when its controls say so).
    for (const auto& c : d.controls) s.controls[c.id] = c.initial;
    apply_controls(d, s);
    for (const auto& c : d.components)
        if (d.type_of(c).family == "reactor" && !s.components[c.id].on) s.components[c.id].level = 0;
    return s;
}

std::string save(const State& s) {
    json::Writer w;
    w.begin_object();
    w.field("format", STATE_FORMAT).field("ship", s.ship).field("definition", s.definition).field("instance", s.instance).field("time_s", s.time_s);
    w.key("components").begin_object();
    for (const auto& [k, p] : s.components) {
        w.key(k).begin_object().field("serial", p.serial).field("condition", p.condition).field("on", p.on).field("fill", p.fill).field("temp_k", p.temp_k);
        if (p.level != 0) w.field("level", p.level);
        w.end_object();
    }
    w.end_object();
    w.key("switches").begin_object();
    for (const auto& [k, v] : s.switches) w.field(k, v);
    w.end_object();
    if (!s.controls.empty()) {
        w.key("controls").begin_object();
        for (const auto& [k, v] : s.controls) w.field(k, double(v));
        w.end_object();
    }
    w.key("compartments").begin_object();
    for (const auto& [k, g] : s.compartments)
        w.key(k).begin_object().field("o2_kg", g.o2_kg).field("n2_kg", g.n2_kg).field("co2_kg", g.co2_kg).field("water_kg", g.water_kg).field("temp_k", g.temp_k).end_object();
    w.end_object();
    w.key("joints").begin_object();
    for (const auto& [k, v] : s.joints) w.field(k, v);
    w.end_object();
    if (!s.joint_targets.empty()) {
        w.key("joint_targets").begin_object();
        for (const auto& [k, v] : s.joint_targets) w.field(k, v);
        w.end_object();
    }
    w.key("damage").begin_object();
    for (const auto& [k, v] : s.damage) {
        w.key(k).begin_array();
        for (double x : v) w.value(x);
        w.end_array();
    }
    w.end_object();
    w.key("cargo").begin_array();
    for (const auto& c : s.cargo)
        w.begin_object().field("id", c.id).key("at").begin_array().value(c.at.x).value(c.at.y).value(c.at.z).end_array().field("mass_kg", c.mass_kg).end_object();
    w.end_array();
    w.key("openings").begin_object();
    for (const auto& [k, o] : s.openings) w.key(k).begin_object().field("pos", o.pos).field("target", o.target).end_object();
    w.end_object();
    w.key("breaches").begin_array();
    for (const auto& b : s.breaches) w.begin_object().field("id", b.id).field("compartment", b.compartment).field("area_m2", b.area_m2).end_object();
    w.end_array();
    w.key("occupants").begin_object();
    for (const auto& [k, n] : s.occupants) w.field(k, double(n));
    w.end_object();
    w.field("hull_temp_k", s.hull_temp_k);
    w.key("ledger").begin_object();
    for (const auto& [k, v] : s.ledger) w.field(k, v);
    w.end_object();
    auto v3 = [&](const char* k, const dvec3& x) { w.key(k).begin_array().value(x.x).value(x.y).value(x.z).end_array(); };
    if (!s.broken.empty()) {
        w.key("broken").begin_array();
        for (const auto& b : s.broken) w.value(b);
        w.end_array();
    }
    if (s.motion) {
        const auto& m = *s.motion;
        w.key("motion").begin_object();
        if (!m.frame.empty()) w.field("frame", m.frame);
        v3("pos", m.pos), v3("vel", m.vel);
        w.key("rot").begin_array().value(m.rot.w).value(m.rot.x).value(m.rot.y).value(m.rot.z).end_array();
        v3("omega", m.omega);
        w.end_object();
    }
    if (s.route) {
        const auto& r = *s.route;
        w.key("route").begin_object().field("kind", r.kind).field("phase", r.phase);
        v3("origin", r.origin), v3("target", r.target);
        w.field("spooled_s", r.spooled_s).field("travelled_m", r.travelled_m).field("speed_m_s", r.speed_m_s).field("reported", r.reported).end_object();
    }
    if (!s.unknown.members.empty()) { w.key("orphans"); w.raw(s.unknown); }
    w.end_object();
    return w.str();
}

std::optional<State> read_state(const Definition& d, const std::string& text, std::vector<Diagnostic>* out, const std::string& file) {
    std::vector<Diagnostic> local;
    std::vector<Diagnostic>& diag = out ? *out : local;
    json::Error e;
    auto v = json::parse(text, &e);
    if (!v) { diag.push_back({"PARSE", "", e.message, file, e.line, e.col, true}); return std::nullopt; }
    // Orphans from an earlier save travel along untouched.
    Value root = *v;
    Value carried{Value::Object};
    if (auto o = root.get("orphans")) {
        carried = *o;
        root.members.erase(std::remove_if(root.members.begin(), root.members.end(), [](auto& m) { return m.first == "orphans"; }), root.members.end());
    }
    Walk w{&diag, file};
    const size_t before = diag.size();
    w.check(root, state_schema(), "");
    if (std::any_of(diag.begin() + long(before), diag.end(), [](auto& x) { return x.error; })) return std::nullopt;

    State s = fresh(d, 0);
    s.unknown = carried;
    auto orphan = [&](const char* section, const std::string& key, const Value& val) {
        w.add("STATE_ORPHAN", std::string(section) + "." + key, std::string(section) + " '" + key + "' is not in " + d.id + "; kept", &val, false);
        Value* sec = nullptr;
        for (auto& m : s.unknown.members) if (m.first == section) sec = &m.second;
        if (!sec) { s.unknown.members.emplace_back(section, Value{Value::Object}); sec = &s.unknown.members.back().second; }
        sec->members.emplace_back(key, val);
    };
    auto num = [](const Value* x, double dflt) { return x && x->is(Value::Number) ? x->n : dflt; };
    s.ship = root.get("ship")->s;
    if (s.ship != d.id) { w.add("STATE_SHIP", "ship", "state is for '" + s.ship + "', not '" + d.id + "'", root.get("ship")); return std::nullopt; }
    if (auto x = root.get("definition")) {
        s.definition = x->s;
        if (x->s != d.digest) w.add("STATE_DEFINITION", "definition", "made for " + x->s + ", definition is now " + d.digest, x, false);
    }
    if (auto x = root.get("instance")) s.instance = x->s;
    s.time_s = num(root.get("time_s"), 0);
    if (auto c = root.get("components"))
        for (const auto& [k, p] : c->members) {
            auto it = s.components.find(k);
            if (it == s.components.end()) { orphan("components", k, p); continue; }
            State::Part& part = it->second;
            if (auto x = p.get("serial")) part.serial = x->s;
            part.condition = num(p.get("condition"), part.condition);
            part.fill = num(p.get("fill"), part.fill);
            part.temp_k = num(p.get("temp_k"), part.temp_k);
            part.level = num(p.get("level"), 0);
            if (auto x = p.get("on")) part.on = x->b;
            const int ci = d.find("component", k);
            const std::string& fam = d.type_of(d.components[size_t(ci)]).family;
            if (part.fill > 0 && fam != "tank" && fam != "battery")
                w.add("STATE_VALUE", "components." + k + ".fill", "'" + k + "' is not a tank or battery", &p);
        }
    if (auto c = root.get("switches"))
        for (const auto& [k, b] : c->members) s.switches[k] = b.b;
    if (auto c = root.get("controls"))
        for (const auto& [k, n] : c->members) s.controls[k] = int(n.n);
    if (auto c = root.get("compartments"))
        for (const auto& [k, g] : c->members) {
            const int ci = d.find("compartment", k);
            if (ci < 0) { orphan("compartments", k, g); continue; }
            State::Gas& gas = s.compartments[k];
            gas.o2_kg = num(g.get("o2_kg"), gas.o2_kg);
            gas.n2_kg = num(g.get("n2_kg"), gas.n2_kg);
            gas.co2_kg = num(g.get("co2_kg"), gas.co2_kg);
            gas.water_kg = num(g.get("water_kg"), gas.water_kg);
            gas.temp_k = num(g.get("temp_k"), gas.temp_k);
        }
    if (auto c = root.get("joints"))
        for (const auto& [k, x] : c->members) {
            const int ji = d.find("joint", k);
            if (ji < 0) { orphan("joints", k, x); continue; }
            const Joint& j = d.joints[size_t(ji)];
            if (x.n < j.lo || x.n > j.hi) { w.add("STATE_VALUE", "joints." + k, "outside the joint's limits", &x); continue; }
            s.joints[k] = x.n;
        }
    if (auto c = root.get("joint_targets"))
        for (const auto& [k, x] : c->members) {
            const int ji = d.find("joint", k);
            if (ji < 0) { orphan("joint_targets", k, x); continue; }
            s.joint_targets[k] = std::clamp(x.n, d.joints[size_t(ji)].lo, d.joints[size_t(ji)].hi);
        }
    if (auto c = root.get("damage"))
        for (const auto& [k, a] : c->members) {
            const int ri = d.find("region", k);
            if (ri < 0) { orphan("damage", k, a); continue; }
            if (a.items.size() != d.regions[size_t(ri)].layers.size()) {
                w.add("STATE_VALUE", "damage." + k, "expected one value per layer (" + std::to_string(d.regions[size_t(ri)].layers.size()) + ")", &a);
                continue;
            }
            std::vector<double> l;
            for (const auto& x : a.items) l.push_back(x.n);
            s.damage[k] = l;
        }
    if (auto c = root.get("cargo"))
        for (const auto& x : c->items) {
            const auto& at = x.get("at")->items;
            s.cargo.push_back({x.get("id")->s, dvec3(at[0].n, at[1].n, at[2].n), x.get("mass_kg")->n});
        }
    if (auto c = root.get("openings"))
        for (const auto& [k, o] : c->members) {
            if (d.find("opening", k) < 0) { orphan("openings", k, o); continue; }
            s.openings[k] = {num(o.get("pos"), 0), num(o.get("target"), num(o.get("pos"), 0))};
        }
    if (auto c = root.get("breaches"))
        for (const auto& b : c->items) {
            const std::string room = b.get("compartment")->s;
            if (d.find("compartment", room) < 0) { orphan("breaches", b.get("id")->s, b); continue; }
            s.breaches.push_back({b.get("id")->s, room, b.get("area_m2")->n});
        }
    if (auto c = root.get("occupants"))
        for (const auto& [k, n] : c->members) {
            if (d.find("compartment", k) < 0) { orphan("occupants", k, n); continue; }
            s.occupants[k] = int(n.n);
        }
    s.hull_temp_k = num(root.get("hull_temp_k"), s.hull_temp_k);
    auto vec = [](const Value* x, dvec3 dflt) { return x && x->items.size() == 3 ? dvec3(x->items[0].n, x->items[1].n, x->items[2].n) : dflt; };
    if (auto c = root.get("broken"))
        for (const auto& b : c->items) {
            if (d.find("connection", b.s) < 0) { orphan("broken", b.s, b); continue; }
            s.broken.insert(b.s);
        }
    if (auto m = root.get("motion")) {
        State::Motion mo;
        if (auto f = m->get("frame")) mo.frame = f->s;
        mo.pos = vec(m->get("pos"), {}), mo.vel = vec(m->get("vel"), {}), mo.omega = vec(m->get("omega"), {});
        if (auto q = m->get("rot")) mo.rot = dquat(q->items[0].n, q->items[1].n, q->items[2].n, q->items[3].n);
        s.motion = mo;
    }
    if (auto r = root.get("route")) {
        State::Route ro;
        ro.kind = r->get("kind")->s, ro.phase = r->get("phase")->s;
        ro.origin = vec(r->get("origin"), {}), ro.target = vec(r->get("target"), {});
        ro.spooled_s = num(r->get("spooled_s"), 0), ro.travelled_m = num(r->get("travelled_m"), 0), ro.speed_m_s = num(r->get("speed_m_s"), 0);
        if (auto x = r->get("reported")) ro.reported = x->b;
        s.route = ro;
    }
    if (auto c = root.get("ledger"))
        for (const auto& [k, x] : c->members) s.ledger[k] = x.n;
    if (std::any_of(diag.begin() + long(before), diag.end(), [](auto& x) { return x.error; })) return std::nullopt;
    return s;
}

}  // namespace craft
