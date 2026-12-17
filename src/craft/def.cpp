#include "def.h"
#include "layout.h"
#include "network.h"
#include "joints.h"
#include "panel.h"
#include "state.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <set>

namespace craft {

namespace fs = std::filesystem;
using json::Value;

uint64_t fnv1a(std::string_view s, uint64_t h) {
    for (unsigned char c : s) { h ^= c; h *= 1099511628211ull; }
    return h;
}
std::string hex64(uint64_t v) {
    char b[17];
    std::snprintf(b, sizeof b, "%016llx", (unsigned long long)v);
    return b;
}
uint64_t handle(const Definition& d, const std::string& kind, const std::string& id) { return fnv1a(d.id + "/" + kind + ":" + id); }

std::string size_class_for(double length) {
    for (const auto& [k, r] : size_bins())
        if (length >= r.first && length < r.second) return k;
    if (length >= size_bins().back().second.second) return "beyond";
    return "below";
}

int ComponentType::port(const std::string& p) const {
    for (size_t i = 0; i < ports.size(); ++i)
        if (ports[i].id == p) return int(i);
    return -1;
}
double Component::cap(const ComponentType& t, const std::string& k, double fallback) const {
    if (auto i = params.find(k); i != params.end()) return i->second;
    if (auto i = t.caps.find(k); i != t.caps.end()) return i->second;
    return fallback;
}
double Compartment::volume() const {
    double v = 0;
    for (size_t i = 0; i < volumes.size(); ++i) {
        v += volumes[i].volume();
        for (size_t j = i + 1; j < volumes.size(); ++j) {
            dvec3 lo = glm::max(volumes[i].min, volumes[j].min), hi = glm::min(volumes[i].max, volumes[j].max);
            dvec3 s = glm::max(hi - lo, dvec3(0));
            v -= s.x * s.y * s.z;
        }
    }
    return v;
}

int Definition::find(const std::string& kind, const std::string& id_) const {
    auto in = [&](const auto& v) {
        for (size_t i = 0; i < v.size(); ++i)
            if (v[i].id == id_) return int(i);
        return -1;
    };
    if (kind == "type") return in(types);
    if (kind == "sector") return in(sectors);
    if (kind == "deck") return in(decks);
    if (kind == "compartment") return in(compartments);
    if (kind == "opening") return in(openings);
    if (kind == "joint") return in(joints);
    if (kind == "component") return in(components);
    if (kind == "connection") return in(connections);
    if (kind == "region") return in(regions);
    if (kind == "structure") return in(structure);
    if (kind == "asset") return in(assets);
    if (kind == "mount") return in(mounts);
    if (kind == "control") return in(controls);
    if (kind == "indicator") return in(indicators);
    if (kind == "display") return in(displays);
    if (kind == "procedure") return in(procedures);
    return -1;
}

// ---- reading validated JSON

namespace {
dvec3 v3(const Value* v, dvec3 d = dvec3(0)) { return v && v->is(Value::Array) && v->items.size() == 3 ? dvec3(v->items[0].n, v->items[1].n, v->items[2].n) : d; }
double num(const Value* v, double d = 0) { return v && v->is(Value::Number) ? v->n : d; }
std::string text(const Value* v, std::string d = "") { return v && v->is(Value::String) ? v->s : d; }
bool flag(const Value* v, bool d) { return v && v->is(Value::Bool) ? v->b : d; }
Box box(const Value* v) { return v ? Box{v3(v->get("min")), v3(v->get("max"))} : Box{}; }
dquat euler(const Value* v) {   // degrees, x then y then z, as yda recipes
    dvec3 r = glm::radians(v3(v));
    return glm::angleAxis(r.z, dvec3(0, 0, 1)) * glm::angleAxis(r.y, dvec3(0, 1, 0)) * glm::angleAxis(r.x, dvec3(1, 0, 0));
}
const std::vector<Value>& items(const Value& o, const char* k) {
    static const std::vector<Value> none;
    const Value* a = o.get(k);
    return a && a->is(Value::Array) ? a->items : none;
}

void canon(json::Writer& w, const Value& v) {   // keys sorted, for a digest that ignores formatting and order of keys
    if (v.type != Value::Object) {
        if (v.type == Value::Array) { w.begin_array(); for (const auto& i : v.items) canon(w, i); w.end_array(); }
        else w.raw(v);
        return;
    }
    std::vector<const json::Member*> m;
    for (const auto& p : v.members) m.push_back(&p);
    std::sort(m.begin(), m.end(), [](auto a, auto b) { return a->first < b->first; });
    w.begin_object();
    for (auto p : m) { w.key(p->first); canon(w, p->second); }
    w.end_object();
}

struct Loader {
    Walk walk;
    Definition d;
    std::vector<Diagnostic>& out;
    std::string digest_input;
    explicit Loader(std::vector<Diagnostic>& o) : out(o) { walk.out = &o; }

    bool errors() const { return std::any_of(out.begin(), out.end(), [](const Diagnostic& x) { return x.error; }); }

    void types_from(const Value& arr, const std::string& base, const std::string& source) {
        for (size_t i = 0; i < arr.items.size(); ++i) {
            const Value& t = arr.items[i];
            const std::string path = (source.empty() ? "types[" : source + ":types[") + std::to_string(i) + "]";
            ComponentType c;
            c.id = text(t.get("id"));
            c.family = text(t.get("family"));
            c.name = text(t.get("name"));
            c.source = source;
            c.mass_kg = num(t.get("mass_kg"));
            c.size = v3(t.get("size"));
            c.power_w = num(t.get("power_w"));
            c.idle_w = num(t.get("idle_w"));
            c.heat_w = num(t.get("heat_w"), -1);
            c.max_temp_k = num(t.get("max_temp_k"));
            c.provenance = text(t.get("provenance"));
            c.mount = text(t.get("mount"));
            c.critical = flag(t.get("critical"), false);
            for (const auto& n : items(t, "needs")) c.needs.push_back(n.s);
            c.needs_set = t.get("needs") != nullptr;
            if (auto a = t.get("asset")) c.asset = (fs::path(base) / a->s).lexically_normal().string();
            for (const auto& p : items(t, "ports")) {
                Port port{text(p.get("id")), text(p.get("network"))};
                const std::string dir = text(p.get("dir"));
                port.dir = dir == "in" ? Dir::In : dir == "out" ? Dir::Out : Dir::Both;
                port.at = v3(p.get("at"));
                port.capacity = num(p.get("capacity"));
                c.ports.push_back(port);
            }
            std::set<std::string> seen;
            for (size_t k = 0; k < c.ports.size(); ++k)
                if (!seen.insert(c.ports[k].id).second)
                    walk.add("DUPLICATE_ID", path + ".ports[" + std::to_string(k) + "].id", "port '" + c.ports[k].id + "' repeated in type '" + c.id + "'", &items(t, "ports")[k]);
            if (auto s = t.get("service")) {
                c.service.access = text(s->get("access"), "internal");
                if (auto cl = s->get("clearance")) c.service.clearance = box(cl);
                c.service.removal = v3(s->get("removal"));
                c.service.replace_s = num(s->get("replace_s"));
            }
            check_caps(c, t.get("capabilities"), path);
            if (c.service.clearance) check_box(*c.service.clearance, path + ".service.clearance", t.get("service")->get("clearance"));
            d.types.push_back(std::move(c));
        }
    }

    void check_caps(ComponentType& c, const Value* caps, const std::string& path) {
        const Family* f = family(c.family);
        if (!f) return;   // ENUM already reported
        static const Value empty{Value::Object};
        const Value& v = caps ? *caps : empty;
        const std::string p = path + ".capabilities";
        for (const auto& field : f->capabilities)
            if (field.required && !v.get(field.name))
                walk.add("CAPABILITY", p + "." + field.name, "family '" + c.family + "' needs capability '" + field.name + "'" +
                         (field.node->unit.empty() ? "" : " (" + field.node->unit + ")"), caps ? caps : nullptr);
        for (const auto& [k, m] : v.members) {
            const Field* field = nullptr;
            for (const auto& x : f->capabilities)
                if (x.name == k) field = &x;
            if (!field) {
                if (f->open && m.is(Value::Number)) { walk.check(m, Node{Node::Number}, p + "." + k); c.caps[k] = m.n; continue; }
                std::string all;
                for (const auto& x : f->capabilities) all += (all.empty() ? "" : ", ") + x.name;
                walk.add("CAPABILITY", p + "." + k, "family '" + c.family + "' has no capability '" + k + "'; allowed: " + (all.empty() ? "none" : all), &m);
                continue;
            }
            walk.check(m, *field->node, p + "." + k);
            if (m.is(Value::Number)) c.caps[k] = m.n;
            else if (m.is(Value::String)) c.tags[k] = m.s;
            else if (m.is(Value::Bool)) c.caps[k] = m.b ? 1 : 0;
            else if (m.is(Value::Array) && field->node->kind == Node::Vec3) {
                dvec3 x = v3(&m);
                c.caps[k + ".x"] = x.x, c.caps[k + ".y"] = x.y, c.caps[k + ".z"] = x.z;
            } else if (m.is(Value::Array))
                for (const auto& s : m.items) if (s.is(Value::String)) c.covers.push_back(s.s);
        }
    }

    void check_box(const Box& b, const std::string& path, const Value* at) {
        if (!(b.max.x > b.min.x && b.max.y > b.min.y && b.max.z > b.min.z))
            walk.add("BOX", path, "max must exceed min on every axis", at);
    }

    void catalog(const std::string& file, const std::string& base, const Value* at, const std::string& path) {
        const std::string full = (fs::path(base) / file).lexically_normal().string();
        auto txt = json::read_file(full);
        if (!txt) { walk.add("FILE", path, "cannot read catalog " + full, at); return; }
        json::Error e;
        auto v = json::parse(*txt, &e);
        if (!v) { out.push_back({"PARSE", "", e.message, full, e.line, e.col, true}); walk.add("CATALOG", path, full + " is not JSON", at); return; }
        Walk w{&out, full};
        const size_t before = out.size();
        w.check(*v, catalog_schema(), "");
        for (const auto& x : w.ids) walk.ids.push_back(x);
        for (const auto& r : w.refs) walk.refs.push_back(r);
        const std::string keep = walk.file;
        walk.file = full;
        if (auto t = v->get("types"); t && t->is(Value::Array)) types_from(*t, fs::path(full).parent_path().string(), full);
        walk.file = keep;
        if (out.size() > before && std::any_of(out.begin() + long(before), out.end(), [](auto& x) { return x.error; }))
            walk.add("CATALOG", path, full + " has errors", at);
        json::Writer cw;
        canon(cw, *v);
        digest_input += "\ncatalog " + file + "\n" + cw.str();
    }

    void read(const Value& root, const std::string& path) {
        walk.file = path;
        walk.check(root, ship_schema(), "");
        d.file = path;
        const std::string base = fs::path(path).parent_path().string();
        d.id = text(root.get("id"));
        d.name = text(root.get("name"), d.id);
        d.preset = text(root.get("preset"), "draft");
        d.provenance = text(root.get("provenance"));
        d.role = text(root.get("role"));
        d.environment = text(root.get("environment"));
        if (auto p = root.get("profile")) {
            d.faction = text(p->get("faction"));
            d.manufacturer = text(p->get("manufacturer"));
            d.access_style = text(p->get("access"));
            if (auto s = p->get("style"); s && s->is(Value::Object))
                for (const auto& [k, v] : s->members) {
                    json::Writer w;
                    w.raw(v);
                    d.style[k] = v.is(Value::String) ? v.s : w.str();
                }
        }
        if (auto m = root.get("dimensions")) d.length = num(m->get("length")), d.width = num(m->get("width")), d.height = num(m->get("height"));
        if (auto m = root.get("aero")) {
            d.aero_area = {num(m->get("side_m2")), num(m->get("top_m2")), num(m->get("front_m2"))};
            d.aero_cd = {num(m->get("cd_side"), -1), num(m->get("cd_top"), -1), num(m->get("cd_front"), -1)};
        }
        d.size_class = text(root.get("size_class"));
        if (auto c = root.get("crew")) d.crew_min = int(num(c->get("min"))), d.crew_max = int(num(c->get("max"))), d.passengers = int(num(c->get("passengers")));
        if (auto m = root.get("declared")) {
            if (auto x = m->get("mass_kg")) d.declared_mass = x->n;
            if (auto x = m->get("inertia")) d.declared_inertia = v3(x);
            if (auto x = m->get("com")) d.declared_com = v3(x);
            d.tolerance = num(m->get("tolerance"), 0.01);
        }
        for (size_t i = 0; i < items(root, "catalogs").size(); ++i) {
            const Value& c = items(root, "catalogs")[i];
            if (c.is(Value::String)) catalog(c.s, base, &c, "catalogs[" + std::to_string(i) + "]");
        }
        if (auto t = root.get("types"); t && t->is(Value::Array)) types_from(*t, base, "");

        for (const auto& b : items(root, "bodies")) d.bodies.push_back({text(b.get("id")), num(b.get("height")), num(b.get("radius"))});
        if (d.bodies.empty()) d.bodies = {{"standard", 1.8, 0.3}, {"suited", 1.95, 0.35}};
        for (const auto& s : items(root, "structure")) d.structure.push_back({text(s.get("id")), box(s.get("box")), num(s.get("mass_kg")), num(s.get("hollow"))});
        for (const auto& s : items(root, "sectors")) d.sectors.push_back({text(s.get("id")), text(s.get("name")), box(s.get("box"))});
        for (const auto& s : items(root, "decks")) d.decks.push_back({text(s.get("id")), -1, num(s.get("floor_y")), num(s.get("height"))});
        for (const auto& s : items(root, "compartments")) {
            Compartment c{text(s.get("id")), text(s.get("kind")), text(s.get("access"), "crew")};
            for (const auto& b : items(s, "volumes")) c.volumes.push_back(box(&b));
            c.pressurised = flag(s.get("pressurised"), true);
            c.walkable = flag(s.get("walkable"), true);
            c.crawl = flag(s.get("crawl"), false);
            if (auto g = s.get("cargo_clearance")) c.cargo = v3(g);
            d.compartments.push_back(c);
        }
        for (const auto& s : items(root, "openings")) {
            Opening o{text(s.get("id")), text(s.get("kind")), text(s.get("normally"), "shut"), text(s.get("fail"), "as_is")};
            o.at = v3(s.get("at"));
            if (auto z = s.get("size")) o.width = num(z->get("width")), o.height = num(z->get("height"));
            o.seals = flag(s.get("seals"), o.kind != "vent");
            o.glazed = flag(s.get("glazed"), false);
            o.passage = text(s.get("passage"), o.kind == "vent" ? "gas" : "people");
            d.openings.push_back(o);
        }
        for (const auto& s : items(root, "joints")) {
            Joint j{text(s.get("id")), text(s.get("kind"))};
            j.at = v3(s.get("at"));
            j.axis = v3(s.get("axis"), dvec3(0, 1, 0));
            if (glm::length(j.axis) > 0) j.axis = glm::normalize(j.axis);
            const auto& l = items(s, "limits");
            if (l.size() == 2) j.lo = l[0].n, j.hi = l[1].n;
            j.rest = num(s.get("rest"), j.lo);
            j.control = text(s.get("control"));
            j.gain = num(s.get("gain"), 0);
            j.input = text(s.get("input"));
            if (auto f = s.get("follows")) {
                for (const auto& q : items(*f, "schedule")) {
                    const auto& pair = q.items;
                    if (pair.size() == 2) j.schedule.push_back({pair[0].n, pair[1].n});
                }
                j.tolerance = num(f->get("tolerance"), 0);
            }
            if (auto r = s.get("reads")) {
                j.reads = text(r->get("value"));
                j.power = text(r->get("power"));
                for (const auto& q : items(*r, "scale"))
                    if (q.items.size() == 2) j.scale.push_back({q.items[0].n, q.items[1].n});
                j.off = num(r->get("off"), j.rest);
                j.rate = num(r->get("rate"), 0);
            }
            d.joints.push_back(j);
        }
        for (const auto& s : items(root, "mounts")) d.mounts.push_back({text(s.get("id")), text(s.get("kind")), v3(s.get("at")), euler(s.get("rot"))});
        for (const auto& s : items(root, "components")) {
            Component c{text(s.get("id"))};
            c.at = v3(s.get("at"));
            c.rot = euler(s.get("rot"));
            if (auto p = s.get("params"); p && p->is(Value::Object))
                for (const auto& [k, v] : p->members) if (v.is(Value::Number)) c.params[k] = v.n;
            d.components.push_back(c);
        }
        for (const auto& s : items(root, "connections")) {
            Connection c{text(s.get("id")), text(s.get("network"))};
            for (const auto& p : items(s, "route")) c.route.push_back(v3(&p));
            c.concealed = flag(s.get("concealed"), false);
            d.connections.push_back(c);
        }
        for (const auto& s : items(root, "damage_regions")) {
            DamageRegion r{text(s.get("id")), box(s.get("box"))};
            for (const auto& l : items(s, "layers")) r.layers.push_back({text(l.get("kind")), text(l.get("material")), num(l.get("thickness_m"))});
            d.regions.push_back(r);
        }
        for (const auto& s : items(root, "controls")) {
            Control c{text(s.get("id")), text(s.get("kind"))};
            c.at = v3(s.get("at"));
            c.reach = num(s.get("reach"), 0.03);
            for (const auto& p : items(s, "positions")) c.positions.push_back(p.s);
            c.initial = int(num(s.get("initial"), 0));
            c.momentary = flag(s.get("momentary"), c.kind == "button");
            c.enable = text(s.get("enable"));
            for (const auto& e : items(s, "effects")) {
                Effect f{text(e.get("kind")), text(e.get("name"))};
                for (const auto& w : items(e, "when")) f.when.push_back(int(w.n));
                if (f.when.empty()) for (int k = 1; k < int(c.positions.size()); ++k) f.when.push_back(k);
                c.effects.push_back(f);
            }
            d.controls.push_back(c);
        }
        for (const auto& s : items(root, "indicators")) {
            Indicator x{text(s.get("id")), text(s.get("label"))};
            x.at = v3(s.get("at"));
            x.normal = v3(s.get("normal"), dvec3(0, 0, 1));
            if (glm::length(x.normal) > 0) x.normal = glm::normalize(x.normal);
            x.size = num(s.get("size"), 0.01);
            x.colour = v3(s.get("colour"), dvec3(1, 0.6, 0.1));
            x.when = text(s.get("when"));
            x.power = text(s.get("power"));
            d.indicators.push_back(x);
        }
        for (const auto& s : items(root, "displays")) {
            Display x{text(s.get("id")), text(s.get("kind"))};
            x.at = v3(s.get("at")), x.right = v3(s.get("right")), x.up = v3(s.get("up"));
            const auto& px = items(s, "pixels");
            if (px.size() == 2) x.pixels_w = int(px[0].n), x.pixels_h = int(px[1].n);
            x.power = text(s.get("power"));
            for (const auto& p : items(s, "pages")) x.pages.push_back(p.s);
            d.displays.push_back(x);
        }
        for (const auto& s : items(root, "procedures")) {
            Procedure p{text(s.get("id")), text(s.get("name"))};
            for (const auto& t : items(s, "steps")) {
                ProcedureStep st{text(t.get("text"))};
                st.position = int(num(t.get("position"), 1));
                st.needs = text(t.get("needs"));
                st.done = text(t.get("done"));
                st.wait_s = num(t.get("wait_s"), 10);
                p.steps.push_back(st);
            }
            d.procedures.push_back(p);
        }
        for (const auto& s : items(root, "assets")) {
            AssetRef a{text(s.get("id")), (fs::path(base) / text(s.get("file"))).lexically_normal().string(), text(s.get("role"), "exterior")};
            a.at = v3(s.get("at"));
            a.rot = euler(s.get("rot"));
            d.assets.push_back(a);
        }

        duplicates();
        resolve(root);
        semantic(root);
        if (auto h = root.get("hull"); h && h->is(Value::Object) && h->get("rings")) hull(*h, base);

        json::Writer cw;
        canon(cw, root);
        d.digest = hex64(fnv1a(cw.str() + digest_input));
    }

    void duplicates() {
        std::map<std::pair<std::string, std::string>, const Declared*> seen;
        for (const auto& x : walk.ids) {
            if (x.kind == "port") continue;   // per type, checked there
            auto [it, fresh] = seen.emplace(std::make_pair(x.kind, x.id), &x);
            if (!fresh)
                out.push_back({"DUPLICATE_ID", x.path, x.kind + " '" + x.id + "' already declared at " + it->second->path, walk.file, x.line, x.col, true});
        }
    }

    int lookup(const std::string& kind, const std::string& id) const { return d.find(kind, id); }

    // Every Ref collected by the walk, then the typed links.
    void resolve(const Value& root) {
        for (const auto& r : walk.refs) {
            if (std::find(r.extra.begin(), r.extra.end(), r.id) != r.extra.end()) continue;
            if (lookup(r.kind, r.id) < 0)
                out.push_back({"UNRESOLVED", r.path, "no " + r.kind + " '" + r.id + "'", r.path.find(':') != std::string::npos ? "" : walk.file, r.line, r.col, true});
        }
        auto idx = [&](const Value* v, const char* kind) { return v && v->is(Value::String) ? lookup(kind, v->s) : -1; };
        auto between = [&](const Value& v) { return v.is(Value::String) && v.s == "exterior" ? EXTERIOR : lookup("compartment", v.s); };
        const auto& decks = items(root, "decks");
        for (size_t i = 0; i < decks.size() && i < d.decks.size(); ++i) d.decks[i].sector = idx(decks[i].get("sector"), "sector");
        const auto& comps = items(root, "compartments");
        for (size_t i = 0; i < comps.size() && i < d.compartments.size(); ++i) d.compartments[i].deck = idx(comps[i].get("deck"), "deck");
        const auto& ops = items(root, "openings");
        for (size_t i = 0; i < ops.size() && i < d.openings.size(); ++i) {
            const auto& b = items(ops[i], "between");
            for (size_t k = 0; k < 2 && k < b.size(); ++k) d.openings[i].between[k] = between(b[k]);
            d.openings[i].joint = idx(ops[i].get("joint"), "joint");
            d.openings[i].drive = idx(ops[i].get("drive"), "component");
        }
        const auto& js = items(root, "joints");
        for (size_t i = 0; i < js.size() && i < d.joints.size(); ++i) {
            d.joints[i].parent = idx(js[i].get("parent"), "joint");
            d.joints[i].actuator = idx(js[i].get("actuator"), "component");
            if (auto f = js[i].get("follows")) d.joints[i].follows = idx(f->get("joint"), "joint");
            if (const std::string sh = text(js[i].get("shows")); !sh.empty()) {
                const bool guard = sh.ends_with(".guard");
                const std::string cid = guard ? sh.substr(0, sh.size() - 6) : sh;
                d.joints[i].shows = lookup("control", cid);
                d.joints[i].shows_guard = guard;
                if (d.joints[i].shows < 0)
                    walk.add("PANEL_REF", "joints[" + std::to_string(i) + "].shows", "no control '" + cid + "'", js[i].get("shows"));
            }
        }
        const auto& ctl = items(root, "controls");
        for (size_t i = 0; i < ctl.size() && i < d.controls.size(); ++i) {
            Control& c = d.controls[i];
            c.compartment = idx(ctl[i].get("compartment"), "compartment");
            const std::string path = "controls[" + std::to_string(i) + "]";
            if (c.initial >= int(c.positions.size())) walk.add("PANEL_POSITION", path + ".initial", "position " + std::to_string(c.initial) + " of " + std::to_string(c.positions.size()), ctl[i].get("initial"));
            for (size_t k = 0; k < c.effects.size(); ++k) {
                Effect& f = c.effects[k];
                const std::string ep = path + ".effects[" + std::to_string(k) + "]";
                if (f.kind == "part") f.target = lookup("component", f.name);
                if (f.kind == "procedure") f.target = lookup("procedure", f.name);
                if (f.kind == "command" && f.name != "flap" && f.name != "assist")
                    walk.add("PANEL_REF", ep + ".name", "no pilot input '" + f.name + "' (flap, assist)", nullptr);
                if ((f.kind == "part" || f.kind == "procedure") && f.target < 0) walk.add("PANEL_REF", ep + ".name", "no " + std::string(f.kind == "part" ? "component" : "procedure") + " '" + f.name + "'", nullptr);
                for (int w : f.when)
                    if (w < 0 || w >= int(c.positions.size())) walk.add("PANEL_POSITION", ep + ".when", "position " + std::to_string(w) + " of " + std::to_string(c.positions.size()), nullptr);
            }
        }
        const auto& ind = items(root, "indicators");
        for (size_t i = 0; i < ind.size() && i < d.indicators.size(); ++i) d.indicators[i].compartment = idx(ind[i].get("compartment"), "compartment");
        const auto& dsp = items(root, "displays");
        for (size_t i = 0; i < dsp.size() && i < d.displays.size(); ++i) {
            d.displays[i].compartment = idx(dsp[i].get("compartment"), "compartment");
            d.displays[i].page_control = idx(dsp[i].get("page_control"), "control");
        }
        const auto& prc = items(root, "procedures");
        for (size_t i = 0; i < prc.size() && i < d.procedures.size(); ++i) {
            const auto& st = items(prc[i], "steps");
            for (size_t k = 0; k < st.size() && k < d.procedures[i].steps.size(); ++k) {
                ProcedureStep& s = d.procedures[i].steps[k];
                s.control = idx(st[k].get("control"), "control");
                if (s.control >= 0 && s.position >= int(d.controls[size_t(s.control)].positions.size()))
                    walk.add("PANEL_POSITION", "procedures[" + std::to_string(i) + "].steps[" + std::to_string(k) + "].position",
                             "position " + std::to_string(s.position) + " of control '" + d.controls[size_t(s.control)].id + "'", st[k].get("position"));
            }
        }
        const auto& ms = items(root, "mounts");
        for (size_t i = 0; i < ms.size() && i < d.mounts.size(); ++i) d.mounts[i].compartment = idx(ms[i].get("compartment"), "compartment");
        const auto& cs = items(root, "components");
        std::map<int, std::string> taken;
        for (size_t i = 0; i < cs.size() && i < d.components.size(); ++i) {
            Component& k = d.components[i];
            k.type = idx(cs[i].get("type"), "type");
            k.mount = idx(cs[i].get("mount"), "mount");
            const std::string path = "components[" + std::to_string(i) + "]";
            if (k.mount >= 0) {
                const Mount& m = d.mounts[size_t(k.mount)];
                if (!cs[i].get("at")) k.at = m.at;
                if (!cs[i].get("rot")) k.rot = m.rot;
                if (!cs[i].get("compartment") && m.compartment >= 0) k.compartment = m.compartment;
                if (k.type >= 0 && !d.types[size_t(k.type)].mount.empty() && d.types[size_t(k.type)].mount != m.kind)
                    walk.add("MOUNT_KIND", path + ".mount", "'" + k.id + "' needs a " + d.types[size_t(k.type)].mount + " mount; '" + m.id + "' is " + m.kind, &cs[i]);
                if (auto [it, fresh] = taken.emplace(k.mount, k.id); !fresh)
                    walk.add("MOUNT_TAKEN", path + ".mount", "'" + m.id + "' already holds '" + it->second + "'", &cs[i]);
            } else if (!cs[i].get("at"))
                walk.add("PLACEMENT", path, "'" + k.id + "' needs at or mount", &cs[i]);
        }
        for (size_t i = 0; i < cs.size() && i < d.components.size(); ++i) {
            if (cs[i].get("compartment")) d.components[i].compartment = idx(cs[i].get("compartment"), "compartment");
            d.components[i].joint = idx(cs[i].get("joint"), "joint");
        }
        const auto& ns = items(root, "connections");
        for (size_t i = 0; i < ns.size() && i < d.connections.size(); ++i) {
            Connection& c = d.connections[i];
            c.isolator = idx(ns[i].get("isolator"), "component");
            auto end = [&](const char* key, int& comp, int& port) {
                const Value* v = ns[i].get(key);
                if (!v || !v->is(Value::String)) return;
                const std::string path = "connections[" + std::to_string(i) + "]." + key;
                auto dot = v->s.find('.');
                if (dot == std::string::npos) { walk.add("PORT", path, "'" + v->s + "' is not component.port", v); return; }
                comp = lookup("component", v->s.substr(0, dot));
                if (comp < 0) { walk.add("UNRESOLVED", path, "no component '" + v->s.substr(0, dot) + "'", v); return; }
                const Component& k = d.components[size_t(comp)];
                if (k.type < 0) return;
                port = d.type_of(k).port(v->s.substr(dot + 1));
                if (port < 0) {
                    std::string all;
                    for (const auto& p : d.type_of(k).ports) all += (all.empty() ? "" : ", ") + p.id;
                    walk.add("PORT", path, "type '" + d.type_of(k).id + "' has no port '" + v->s.substr(dot + 1) + "'; ports: " + (all.empty() ? "none" : all), v);
                }
            };
            end("from", c.from, c.from_port);
            end("to", c.to, c.to_port);
            if (c.from >= 0 && c.from_port >= 0 && c.to >= 0 && c.to_port >= 0) {
                const Port& a = d.type_of(d.components[size_t(c.from)]).ports[size_t(c.from_port)];
                const Port& b = d.type_of(d.components[size_t(c.to)]).ports[size_t(c.to_port)];
                const std::string path = "connections[" + std::to_string(i) + "]";
                if (a.network != c.network || b.network != c.network)
                    walk.add("PORT_NETWORK", path, "link is " + c.network + " but ports are " + a.network + " and " + b.network, &ns[i]);
                if (a.dir == Dir::In || b.dir == Dir::Out)
                    walk.add("PORT_DIRECTION", path, "from must be out or both, to must be in or both", &ns[i]);
            }
        }
        const auto& rs = items(root, "damage_regions");
        for (size_t i = 0; i < rs.size() && i < d.regions.size(); ++i) {
            const Value* c = rs[i].get("compartment");
            d.regions[i].compartment = c && c->is(Value::String) ? between(*c) : -1;
            for (const auto& x : items(rs[i], "components")) d.regions[i].components.push_back(lookup("component", x.s));
            for (const auto& x : items(rs[i], "connections")) d.regions[i].connections.push_back(lookup("connection", x.s));
        }
        const auto& as = items(root, "assets");
        for (size_t i = 0; i < as.size() && i < d.assets.size(); ++i) {
            d.assets[i].sector = idx(as[i].get("sector"), "sector");
            d.assets[i].joint = idx(as[i].get("joint"), "joint");
        }
        for (const auto& t : d.types)
            if (auto dv = t.tags.find("driven_by"); dv != t.tags.end()) {
                const int e = lookup("component", dv->second);
                if (e < 0) out.push_back({"UNRESOLVED", "types." + t.id + ".capabilities.driven_by", "no component '" + dv->second + "'", walk.file, 0, 0, true});
                else if (d.components[size_t(e)].type >= 0 && d.type_of(d.components[size_t(e)]).family != "thruster")
                    out.push_back({"UNRESOLVED", "types." + t.id + ".capabilities.driven_by", "'" + dv->second + "' is not a thruster", walk.file, 0, 0, true});
            }
        for (const auto& t : d.types)
            for (const auto& c : t.covers)
                if (lookup("compartment", c) < 0) out.push_back({"UNRESOLVED", "types." + t.id + ".capabilities.covers", "no compartment '" + c + "'", walk.file, 0, 0, true});
    }

    void hull(const Value& h, const std::string& base) {
        HullRings r;
        r.file = (fs::path(base) / h.get("rings")->s).lexically_normal().string();
        r.clearance = num(h.get("clearance"), 0);
        auto bad = [&](const std::string& m) { walk.add("HULL_FILE", "hull.rings", r.file + ": " + m, h.get("rings")); };
        auto txt = json::read_file(r.file);
        if (!txt) return bad("cannot read");
        json::Error e;
        auto v = json::parse(*txt, &e);
        if (!v || !v->get("format") || v->get("format")->s != "ydhull/1") return bad(v ? "not ydhull/1" : e.message);
        const Value* rings = v->get("rings");
        if (!rings || !rings->is(Value::Array) || rings->items.size() < 2) return bad("needs two rings or more");
        for (const auto& ring : rings->items) {
            const Value* p = ring.get("points");
            const Value* c = ring.get("centre");
            if (!ring.get("z") || !p || !c || !p->is(Value::Array) || p->items.size() < 3 || c->items.size() != 2) return bad("ring without z, centre or points");
            if (!r.z.empty() && ring.get("z")->n <= r.z.back()) return bad("rings must go aft (z increasing)");
            if (!r.points.empty() && p->items.size() != r.points[0].size()) return bad("rings differ in point count");
            r.z.push_back(ring.get("z")->n);
            r.centre.push_back({c->items[0].n, c->items[1].n});
            std::vector<glm::dvec2> pts;
            for (const auto& q : p->items) pts.push_back({q.items.at(0).n, q.items.at(1).n});
            r.points.push_back(std::move(pts));
        }
        if (auto cs = v->get("cutouts"))
            for (const auto& c : cs->items)
                r.cutouts.push_back({text(c.get("name")), c.get("z")->items[0].n, c.get("z")->items[1].n, c.get("theta")->items[0].n, c.get("theta")->items[1].n});
        digest_input += "\nhull\n" + *txt;
        d.hull = std::move(r);
        const HullRings& H = *d.hull;
        // Every room inside the inner surface: the corners of each volume box, and its edges every 0.25 m.
        for (size_t i = 0; i < d.compartments.size(); ++i) {
            const Compartment& c = d.compartments[i];
            if (!c.pressurised && !c.walkable) continue;
            for (size_t k = 0; k < c.volumes.size(); ++k) {
                const Box& b = c.volumes[k];
                double worst = 1e9;
                dvec3 at(0);
                bool beyond = false;
                const int nz = std::max(2, int(std::ceil((b.max.z - b.min.z) / 0.25)) + 1);
                for (int iz = 0; iz < nz; ++iz)
                    for (double x : {b.min.x, b.max.x})
                        for (double y : {b.min.y, b.max.y}) {
                            const dvec3 p(x, y, b.min.z + (b.max.z - b.min.z) * iz / (nz - 1));
                            auto in = H.inside(p);
                            if (!in) { beyond = true; at = p; continue; }
                            if (*in < worst) worst = *in, at = p;
                        }
                const std::string path = "compartments[" + std::to_string(i) + "].volumes[" + std::to_string(k) + "]";
                char m[220];
                if (beyond) {
                    std::snprintf(m, sizeof m, "'%s' reaches z %.2f, beyond the hull (%.2f to %.2f)", c.id.c_str(), at.z, H.z.front(), H.z.back());
                    walk.add("HULL_FIT", path, m, nullptr);
                } else if (worst < H.clearance) {
                    std::snprintf(m, sizeof m, "'%s' corner %.2f %.2f %.2f is %.3f m %s the inner surface (clearance %.3f m)", c.id.c_str(), at.x, at.y, at.z,
                                  std::abs(worst), worst < 0 ? "outside" : "inside", H.clearance);
                    walk.add("HULL_FIT", path, m, nullptr);
                }
            }
        }
        for (size_t i = 0; i < d.openings.size(); ++i) {
            const Opening& o = d.openings[i];
            if (o.between[0] != EXTERIOR && o.between[1] != EXTERIOR) continue;
            if (!H.cutout_at(o.at, 0.35))
                walk.add("HULL_OPENING", "openings[" + std::to_string(i) + "]", "'" + o.id + "' at the exterior has no hull cutout there", nullptr);
        }
    }

    void semantic(const Value& root) {
        auto at = [&](const char* arr, size_t i) -> const Value* { const auto& a = items(root, arr); return i < a.size() ? &a[i] : nullptr; };
        for (size_t i = 0; i < d.structure.size(); ++i) check_box(d.structure[i].box, "structure[" + std::to_string(i) + "].box", at("structure", i));
        for (size_t i = 0; i < d.sectors.size(); ++i) check_box(d.sectors[i].box, "sectors[" + std::to_string(i) + "].box", at("sectors", i));
        for (size_t i = 0; i < d.regions.size(); ++i) check_box(d.regions[i].box, "damage_regions[" + std::to_string(i) + "].box", at("damage_regions", i));
        for (size_t i = 0; i < d.compartments.size(); ++i)
            for (size_t k = 0; k < d.compartments[i].volumes.size(); ++k)
                check_box(d.compartments[i].volumes[k], "compartments[" + std::to_string(i) + "].volumes[" + std::to_string(k) + "]", at("compartments", i));
        for (size_t i = 0; i < d.joints.size(); ++i) {
            const Joint& j = d.joints[i];
            if (!(j.hi >= j.lo)) walk.add("RANGE", "joints[" + std::to_string(i) + "].limits", "upper limit below lower", at("joints", i));
            if (j.rest < j.lo || j.rest > j.hi) walk.add("RANGE", "joints[" + std::to_string(i) + "].rest", "rest outside the limits", at("joints", i));
        }
        for (size_t i = 0; i < d.openings.size(); ++i)
            if (d.openings[i].between[0] >= 0 && d.openings[i].between[0] == d.openings[i].between[1])
                walk.add("RANGE", "openings[" + std::to_string(i) + "].between", "an opening joins two different spaces", at("openings", i));
        if (d.length > 0) {
            const std::string cls = size_class_for(d.length);
            if (!d.size_class.empty() && d.size_class != cls)
                walk.add("SIZE_CLASS", "size_class", "declared " + d.size_class + " but " + std::to_string(d.length) + " m is " + cls, root.get("size_class"), false);
            if (d.length > 405 * 1.0001)
                walk.add("ENVELOPE", "dimensions.length", std::to_string(d.length) + " m exceeds the ~405 m working envelope", root.get("dimensions"), false);
        }
        // Content within the declared envelope: the hull's bounding box centred on its own extent, with slack.
        if (d.length > 0 && !d.components.empty()) {
            dvec3 lo(1e300), hi(-1e300);
            for (const auto& c : d.components) lo = glm::min(lo, c.at), hi = glm::max(hi, c.at);
            for (const auto& s : d.structure) lo = glm::min(lo, s.box.min), hi = glm::max(hi, s.box.max);
            const dvec3 ext = hi - lo, decl(d.width, d.height, d.length);
            for (int k = 0; k < 3; ++k)
                if (ext[k] > decl[k] * 1.02 + 0.05)
                    walk.add("DIMENSIONS", "dimensions", std::string("content spans ") + std::to_string(ext[k]) + " m along " + "xyz"[k] +
                             ", more than the declared " + std::to_string(decl[k]) + " m", root.get("dimensions"));
        }
    }
};
}  // namespace

Loaded load_text(const std::string& text, const std::string& path) {
    Loaded r;
    json::Error e;
    auto v = json::parse(text, &e);
    if (!v) { r.diagnostics.push_back({"PARSE", "", e.message, path, e.line, e.col, true}); return r; }
    Loader l(r.diagnostics);
    l.read(*v, path);
    if (!l.errors()) {
        // Declared mass properties, once everything resolves.
        const MassProperties m = mass_properties(l.d);
        auto off = [&](double a, double b) { return std::abs(a - b) > l.d.tolerance * std::max(std::abs(b), 1.0); };
        char b[200];
        if (l.d.declared_mass && off(m.mass_kg, *l.d.declared_mass)) {
            std::snprintf(b, sizeof b, "derived %.1f kg, declared %.1f kg", m.mass_kg, *l.d.declared_mass);
            l.walk.add("MASS", "declared.mass_kg", b, v->get("declared"));
        }
        if (l.d.declared_inertia)
            for (int k = 0; k < 3; ++k)
                if (off(m.inertia[k], (*l.d.declared_inertia)[k])) {
                    std::snprintf(b, sizeof b, "derived I%c %.4g kg m2, declared %.4g", "xyz"[k], m.inertia[k], (*l.d.declared_inertia)[k]);
                    l.walk.add("MASS", "declared.inertia", b, v->get("declared"));
                }
        if (l.d.declared_com && glm::length(m.com - *l.d.declared_com) > 0.05 + l.d.tolerance * l.d.length) {
            std::snprintf(b, sizeof b, "derived com %.2f %.2f %.2f m", m.com.x, m.com.y, m.com.z);
            l.walk.add("MASS", "declared.com", b, v->get("declared"));
        }
    }
    if (!l.errors()) check_layout(l.d, r.diagnostics);
    if (!l.errors()) check_networks(l.d, r.diagnostics);
    if (!l.errors()) check_joints(l.d, r.diagnostics);
    if (!l.errors()) check_panel(l.d, r.diagnostics);
    if (!l.errors()) r.def = std::move(l.d);
    return r;
}

Loaded load(const std::string& path) {
    auto txt = json::read_file(path);
    if (!txt) {
        Loaded r;
        r.diagnostics.push_back({"FILE", "", "cannot read " + path, path, 0, 0, true});
        return r;
    }
    return load_text(*txt, path);
}

// ---- hull

static double ray(const std::vector<glm::dvec2>& P, const glm::dvec2& c, const glm::dvec2& d) {
    double best = -1;
    for (size_t i = 0; i < P.size(); ++i) {
        const glm::dvec2 a = P[i], e = P[(i + 1) % P.size()] - a, w = a - c;
        const double den = d.x * e.y - d.y * e.x;
        if (std::abs(den) < 1e-12) continue;
        const double s = (w.x * e.y - w.y * e.x) / den, u = (w.x * d.y - w.y * d.x) / den;
        if (s > 0 && u >= -1e-9 && u <= 1 + 1e-9 && (best < 0 || s < best)) best = s;
    }
    return best;
}

static void ring_at(const HullRings& h, double z, std::vector<glm::dvec2>& out, glm::dvec2& c) {
    size_t k = size_t(std::upper_bound(h.z.begin(), h.z.end(), z) - h.z.begin());
    k = std::clamp<size_t>(k, 1, h.z.size() - 1);
    const double t = std::clamp((z - h.z[k - 1]) / (h.z[k] - h.z[k - 1]), 0.0, 1.0);
    out.resize(h.points[k].size());
    for (size_t i = 0; i < out.size(); ++i) out[i] = glm::mix(h.points[k - 1][i], h.points[k][i], t);
    c = glm::mix(h.centre[k - 1], h.centre[k], t);
}

std::optional<double> HullRings::inside(const dvec3& p) const {
    if (p.z < z.front() - 1e-9 || p.z > z.back() + 1e-9) return std::nullopt;
    std::vector<glm::dvec2> r;
    glm::dvec2 c;
    ring_at(*this, p.z, r, c);
    const glm::dvec2 q(p.x, p.y), v = q - c;
    const double l = glm::length(v);
    if (l < 1e-9) return ray(r, c, {0, 1});
    const double reach = ray(r, c, v / l);
    return reach < 0 ? -l : reach - l;
}

double HullRings::theta(const dvec3& p) const {
    std::vector<glm::dvec2> r;
    glm::dvec2 c;
    ring_at(*this, std::clamp(p.z, z.front(), z.back()), r, c);
    const double t = glm::degrees(std::atan2(p.x - c.x, p.y - c.y));
    return t < 0 ? t + 360 : t;
}

const HullRings::Cut* HullRings::cutout_at(const dvec3& p, double slack) const {
    const double t = theta(p);
    for (const auto& c : cutouts) {
        if (p.z < c.z0 - slack || p.z > c.z1 + slack) continue;
        const double a0 = std::fmod(c.t0 + 360, 360), span = c.t1 - c.t0, rel = std::fmod(t - a0 + 720, 360);
        // A few degrees of slack, as the opening sits at the reveal's middle.
        if (rel <= span + 5 || rel >= 355) return &c;
    }
    return nullptr;
}

// ---- mass

MassProperties mass_properties(const Definition& d, const State* s) {
    struct Piece { double m; dvec3 at, size; double hollow; };
    std::vector<Piece> ps;
    for (const auto& x : d.structure) ps.push_back({x.mass_kg, x.box.mid(), x.box.size(), x.hollow});
    for (size_t i = 0; i < d.components.size(); ++i) {
        const Component& c = d.components[i];
        if (s) { auto it = s->components.find(c.id); if (it != s->components.end() && it->second.serial.empty()) continue; }   // removed
        if (c.type < 0) continue;
        const ComponentType& t = d.type_of(c);
        double m = t.mass_kg;
        if (t.family == "tank") m += c.cap(t, "capacity_kg") * (s ? s->fill(d, int(i)) : 0.0);
        const glm::dmat3 R = glm::mat3_cast(c.rot);
        dvec3 size(0);
        for (int a = 0; a < 3; ++a)
            for (int k = 0; k < 3; ++k) size[a] += std::abs(R[k][a]) * t.size[k];
        ps.push_back({m, c.at + R * dvec3(0, t.size.y / 2, 0), size, 0});   // the box stands on its mounting point
    }
    if (s)
        for (const auto& c : s->cargo) ps.push_back({c.mass_kg, c.at, dvec3(0), 0});
    MassProperties r;
    for (const auto& p : ps) r.mass_kg += p.m, r.com += p.m * p.at;
    if (r.mass_kg <= 0) return r;
    r.com /= r.mass_kg;
    for (const auto& p : ps) {
        const dvec3 a = p.size;
        dvec3 own;
        if (p.hollow > 0 && glm::all(glm::greaterThan(a, dvec3(2 * p.hollow)))) {
            // A thin shell: the solid box less its inside, at the same areal density.
            const dvec3 b = a - 2 * p.hollow;
            const double vo = a.x * a.y * a.z, vi = b.x * b.y * b.z, rho = p.m / (vo - vi);
            auto I = [&](const dvec3& e, double v) { return dvec3(e.y * e.y + e.z * e.z, e.x * e.x + e.z * e.z, e.x * e.x + e.y * e.y) * (rho * v / 12); };
            own = I(a, vo) - I(b, vi);
        } else
            own = dvec3(a.y * a.y + a.z * a.z, a.x * a.x + a.z * a.z, a.x * a.x + a.y * a.y) * (p.m / 12);
        const dvec3 r_ = p.at - r.com;
        r.inertia += own + p.m * dvec3(r_.y * r_.y + r_.z * r_.z, r_.x * r_.x + r_.z * r_.z, r_.x * r_.x + r_.y * r_.y);
        r.products += -p.m * dvec3(r_.x * r_.y, r_.x * r_.z, r_.y * r_.z);
    }
    return r;
}

}  // namespace craft
