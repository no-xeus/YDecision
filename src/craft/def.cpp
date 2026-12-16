#include "def.h"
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
            if (auto s = p->get("style"); s && s->is(Value::Object))
                for (const auto& [k, v] : s->members) {
                    json::Writer w;
                    w.raw(v);
                    d.style[k] = v.is(Value::String) ? v.s : w.str();
                }
        }
        if (auto m = root.get("dimensions")) d.length = num(m->get("length")), d.width = num(m->get("width")), d.height = num(m->get("height"));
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

        for (const auto& s : items(root, "structure")) d.structure.push_back({text(s.get("id")), box(s.get("box")), num(s.get("mass_kg")), num(s.get("hollow"))});
        for (const auto& s : items(root, "sectors")) d.sectors.push_back({text(s.get("id")), text(s.get("name")), box(s.get("box"))});
        for (const auto& s : items(root, "decks")) d.decks.push_back({text(s.get("id")), -1, num(s.get("floor_y")), num(s.get("height"))});
        for (const auto& s : items(root, "compartments")) {
            Compartment c{text(s.get("id")), text(s.get("kind")), text(s.get("access"), "crew")};
            for (const auto& b : items(s, "volumes")) c.volumes.push_back(box(&b));
            c.pressurised = flag(s.get("pressurised"), true);
            c.walkable = flag(s.get("walkable"), true);
            d.compartments.push_back(c);
        }
        for (const auto& s : items(root, "openings")) {
            Opening o{text(s.get("id")), text(s.get("kind")), text(s.get("normally"), "shut"), text(s.get("fail"), "as_is")};
            o.at = v3(s.get("at"));
            if (auto z = s.get("size")) o.width = num(z->get("width")), o.height = num(z->get("height"));
            o.seals = flag(s.get("seals"), o.kind != "vent");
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
            d.joints.push_back(j);
        }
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
        for (const auto& s : items(root, "assets")) {
            AssetRef a{text(s.get("id")), (fs::path(base) / text(s.get("file"))).lexically_normal().string(), text(s.get("role"), "exterior")};
            a.at = v3(s.get("at"));
            a.rot = euler(s.get("rot"));
            d.assets.push_back(a);
        }

        duplicates();
        resolve(root);
        semantic(root);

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
        }
        const auto& cs = items(root, "components");
        for (size_t i = 0; i < cs.size() && i < d.components.size(); ++i) {
            d.components[i].type = idx(cs[i].get("type"), "type");
            d.components[i].compartment = idx(cs[i].get("compartment"), "compartment");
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
        for (size_t i = 0; i < as.size() && i < d.assets.size(); ++i) d.assets[i].sector = idx(as[i].get("sector"), "sector");
        for (const auto& t : d.types)
            for (const auto& c : t.covers)
                if (lookup("compartment", c) < 0) out.push_back({"UNRESOLVED", "types." + t.id + ".capabilities.covers", "no compartment '" + c + "'", walk.file, 0, 0, true});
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

// ---- mass

MassProperties mass_properties(const Definition& d, const State* s) {
    struct Piece { double m; dvec3 at, size; double hollow; };
    std::vector<Piece> ps;
    for (const auto& x : d.structure) ps.push_back({x.mass_kg, x.box.mid(), x.box.size(), x.hollow});
    for (size_t i = 0; i < d.components.size(); ++i) {
        const Component& c = d.components[i];
        if (c.type < 0) continue;
        const ComponentType& t = d.type_of(c);
        double m = t.mass_kg;
        if (t.family == "tank") m += c.cap(t, "capacity_kg") * (s ? s->fill(d, int(i)) : 0.0);
        dvec3 size = glm::abs(glm::mat3_cast(c.rot) * t.size);
        ps.push_back({m, c.at, size, 0});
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
