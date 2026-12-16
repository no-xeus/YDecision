#include "compile.h"

#include "joints.h"
#include "layout.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <functional>
#include <set>
#include <sstream>

namespace craft {
namespace fs = std::filesystem;

namespace {

struct Rect { double u0, v0, u1, v1; };
bool empty(const Rect& r) { return r.u1 - r.u0 < 1e-6 || r.v1 - r.v0 < 1e-6; }

// r minus c: up to four rectangles.
void subtract(std::vector<Rect>& rs, const Rect& c) {
    std::vector<Rect> out;
    for (const Rect& r : rs) {
        const Rect i{std::max(r.u0, c.u0), std::max(r.v0, c.v0), std::min(r.u1, c.u1), std::min(r.v1, c.v1)};
        if (empty(i)) { out.push_back(r); continue; }
        for (const Rect& p : {Rect{r.u0, r.v0, i.u0, r.v1}, Rect{i.u1, r.v0, r.u1, r.v1}, Rect{i.u0, r.v0, i.u1, i.v0}, Rect{i.u0, i.v1, i.u1, r.v1}})
            if (!empty(p)) out.push_back(p);
    }
    rs.swap(out);
}

// Face axes: the face's normal axis a, and the two in-plane axes u, v.
void axes(int a, int& u, int& v) { u = a == 0 ? 2 : 0; v = a == 1 ? 2 : 1; }

Rect face_rect(const Box& b, int a) {
    int u, v;
    axes(a, u, v);
    return {b.min[u], b.min[v], b.max[u], b.max[v]};
}

Rect aperture(const Opening& o, int a) {
    int u, v;
    axes(a, u, v);
    if (a == 1) return {o.at.x - o.width / 2, o.at.z - o.height / 2, o.at.x + o.width / 2, o.at.z + o.height / 2};
    return {o.at[u] - o.width / 2, o.at.y - o.height / 2, o.at[u] + o.width / 2, o.at.y + o.height / 2};
}

Box slab(const Rect& r, int a, double plane, double t) {
    int u, v;
    axes(a, u, v);
    Box b;
    b.min[a] = plane - t / 2, b.max[a] = plane + t / 2;
    b.min[u] = r.u0, b.max[u] = r.u1, b.min[v] = r.v0, b.max[v] = r.v1;
    return b;
}

Box unite(const Box& a, const Box& b) { return {glm::min(a.min, b.min), glm::max(a.max, b.max)}; }

// The room face an opening sits in: the nearest plane of one of its rooms' boxes (within `reach`, the hull's thickness
// for an outer hatch) whose face the opening's centre projects into. {-1, 0} when none.
std::pair<int, double> opening_face(const Definition& d, const Opening& o, double reach) {
    std::pair<int, double> best{-1, 0};
    double bd = reach;
    for (int side : o.between) {
        if (side < 0) continue;
        for (const Box& b : d.compartments[size_t(side)].volumes)
            for (int a = 0; a < 3; ++a)
                for (double plane : {b.min[a], b.max[a]}) {
                    int u, v;
                    axes(a, u, v);
                    const double dist = std::abs(o.at[a] - plane);
                    if (dist > bd || o.at[u] < b.min[u] - 1e-6 || o.at[u] > b.max[u] + 1e-6 || o.at[v] < b.min[v] - 1e-6 || o.at[v] > b.max[v] + 1e-6) continue;
                    bd = dist, best = {a, plane};
                }
    }
    return best;
}

std::string rel(const Definition& d, const std::string& path) {
    if (path.empty()) return "";
    const fs::path base = fs::path(d.file).parent_path();
    const fs::path r = fs::path(path).lexically_relative(base);
    return (r.empty() ? fs::path(path) : r).generic_string();
}

std::string file_digest(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return "";
    std::stringstream ss;
    ss << f.rdbuf();
    return hex64(fnv1a(ss.str()));
}

json::Writer& vec(json::Writer& w, const dvec3& p) { return w.begin_array().value(p.x).value(p.y).value(p.z).end_array(); }
json::Writer& box(json::Writer& w, const Box& b) {
    w.begin_object().key("min");
    vec(w, b.min).key("max");
    return vec(w, b.max).end_object();
}
json::Writer& quat(json::Writer& w, const dquat& q) { return w.begin_array().value(q.w).value(q.x).value(q.y).value(q.z).end_array(); }
const char* side_name(const Definition& d, int i) { return i == EXTERIOR ? "exterior" : i >= 0 ? d.compartments[size_t(i)].id.c_str() : ""; }

Box room_bounds(const Compartment& c) {
    Box b = c.volumes.empty() ? Box{} : c.volumes[0];
    for (const Box& v : c.volumes) b = unite(b, v);
    return b;
}

}  // namespace

std::string texture_set(const std::string& asset) { return fs::path(asset).stem().generic_string(); }

Compiled compile(const Definition& d, const CompileOptions& o) {
    Compiled c;
    c.ship = d.id;
    c.definition = d.digest;
    auto diag = [&](const char* code, const std::string& path, const std::string& msg) { c.diagnostics.push_back({code, path, msg, d.file, 0, 0, false}); };
    auto sector_at = [&](const dvec3& p) -> std::string {
        std::string best;
        for (const auto& s : d.sectors) if (s.box.contains(p) && (best.empty() || s.id < best)) best = s.id;
        return best;
    };

    // Sectors of rooms and parts.
    for (const auto& r : d.compartments) {
        std::string s = r.deck >= 0 && d.decks[size_t(r.deck)].sector >= 0 ? d.sectors[size_t(d.decks[size_t(r.deck)].sector)].id : "";
        if (s.empty() && !r.volumes.empty()) s = sector_at(r.volumes[0].mid());
        if (s.empty() && !d.sectors.empty()) diag("SECTOR_NONE", "compartments." + r.id, "'" + r.id + "' lies in no sector: streamed with the ship");
        c.sector_of_room.push_back(s);
    }
    for (const auto& p : d.components) {
        std::string s = p.compartment >= 0 ? c.sector_of_room[size_t(p.compartment)] : "";
        if (s.empty()) s = sector_at(p.at);
        if (s.empty() && !d.sectors.empty()) diag("SECTOR_NONE", "components." + p.id, "'" + p.id + "' lies in no sector: streamed with the ship");
        c.sector_of_part.push_back(s);
    }

    // Collision: room faces less shared faces (same room, or a lower-indexed room already walls it) and apertures.
    std::vector<std::pair<int, double>> face(d.openings.size());
    for (size_t i = 0; i < d.openings.size(); ++i) face[i] = opening_face(d, d.openings[i], o.portal_reach_m);
    for (size_t ri = 0; ri < d.compartments.size(); ++ri) {
        const Compartment& r = d.compartments[ri];
        int wall = 0;
        for (size_t bi = 0; bi < r.volumes.size(); ++bi) {
            const Box& b = r.volumes[bi];
            for (int a = 0; a < 3; ++a)
                for (int hi = 0; hi < 2; ++hi) {
                    const double plane = hi ? b.max[a] : b.min[a];
                    std::vector<Rect> rs{face_rect(b, a)};
                    for (size_t rj = 0; rj <= ri; ++rj)
                        for (size_t bj = 0; bj < d.compartments[rj].volumes.size(); ++bj) {
                            if (rj == ri && bj == bi) continue;
                            const Box& q = d.compartments[rj].volumes[bj];
                            const double other = hi ? q.min[a] : q.max[a];   // the facing side of a neighbour
                            if (std::abs(other - plane) < 1e-6) subtract(rs, face_rect(q, a));
                        }
                    for (size_t oi = 0; oi < d.openings.size(); ++oi) {
                        const Opening& op = d.openings[oi];
                        if (face[oi].first != a || std::abs(face[oi].second - plane) > 1e-6) continue;
                        if (op.between[0] != int(ri) && op.between[1] != int(ri)) continue;
                        subtract(rs, aperture(op, a));
                    }
                    // Shared with a later room: centred on the face. Bordering no room: outside, keeping the room's
                    // floor, ceiling and walls where they were authored.
                    std::vector<Rect> shared, outer = rs;
                    for (size_t rj = ri + 1; rj < d.compartments.size(); ++rj)
                        for (const Box& q : d.compartments[rj].volumes) {
                            const double other = hi ? q.min[a] : q.max[a];
                            if (std::abs(other - plane) >= 1e-6) continue;
                            const Rect f = face_rect(q, a);
                            for (const Rect& x : outer) {
                                const Rect i{std::max(x.u0, f.u0), std::max(x.v0, f.v0), std::min(x.u1, f.u1), std::min(x.v1, f.v1)};
                                if (!empty(i)) shared.push_back(i);
                            }
                            subtract(outer, f);
                        }
                    const double out = hi ? o.wall_m / 2 : -o.wall_m / 2;
                    for (const Rect& x : shared)
                        c.collision.push_back({r.id + ".wall" + std::to_string(wall++), "wall", slab(x, a, plane, o.wall_m), r.id, -1});
                    for (const Rect& x : outer)
                        c.collision.push_back({r.id + ".wall" + std::to_string(wall++), "wall", slab(x, a, plane + out, o.wall_m), r.id, -1});
                }
        }
    }
    for (size_t oi = 0; oi < d.openings.size(); ++oi) {
        const Opening& op = d.openings[oi];
        if (op.kind == "stair" || op.kind == "ladder" || op.kind == "lift") continue;
        if (face[oi].first < 0) { diag("PORTAL_FACE", "openings." + op.id, "'" + op.id + "' lies on no face of its rooms: no aperture cut"); continue; }
        c.collision.push_back({op.id + ".leaf", "leaf", slab(aperture(op, face[oi].first), face[oi].first, face[oi].second, o.wall_m), op.id, op.joint});
    }
    for (size_t pi = 0; pi < d.components.size(); ++pi) {
        const Component& p = d.components[pi];
        const Aabb a = aabb(d, p);
        c.collision.push_back({p.id + ".box", p.joint >= 0 ? "joint_part" : "part", {a.min, a.max}, p.id, p.joint});
    }
    for (const auto& s : d.structure) c.collision.push_back({s.id + ".structure", "structure", s.box, s.id, -1});

    // Navigation: each opening joins its two sides; length from the room's floor middle.
    for (size_t oi = 0; oi < d.openings.size(); ++oi)
        for (int side : d.openings[oi].between) {
            double len = 0;
            if (side >= 0) {
                const Box b = room_bounds(d.compartments[size_t(side)]);
                dvec3 m = b.mid();
                m.y = b.min.y;
                len = glm::length(d.openings[oi].at - m);
            }
            c.nav.push_back({side, int(oi), len});
        }

    // LOD tree: ship, sectors (sorted, then the unsectored), rooms, parts; bounds folded from the leaves up.
    c.lod.push_back({d.id, "ship", {}, {}, {}});
    std::map<std::string, int> sector_node;
    std::vector<std::string> sids;
    for (const auto& s : d.sectors) sids.push_back(s.id);
    std::sort(sids.begin(), sids.end());
    sids.push_back("");
    for (const auto& s : sids) {
        sector_node[s] = int(c.lod.size());
        c.lod.push_back({s.empty() ? std::string("unsectored") : s, "sector", {}, {}, {}});
        c.lod[0].children.push_back(sector_node[s]);
    }
    std::vector<int> room_node(d.compartments.size());
    for (size_t ri = 0; ri < d.compartments.size(); ++ri) {
        room_node[ri] = int(c.lod.size());
        c.lod.push_back({d.compartments[ri].id, "room", room_bounds(d.compartments[ri]), {}, {}});
        c.lod[size_t(sector_node[c.sector_of_room[ri]])].children.push_back(room_node[ri]);
    }
    for (size_t pi = 0; pi < d.components.size(); ++pi) {
        const Component& p = d.components[pi];
        c.lod[size_t(p.compartment >= 0 ? room_node[size_t(p.compartment)] : sector_node[c.sector_of_part[pi]])].parts.push_back(int(pi));
    }
    std::function<bool(int)> fold = [&](int n) {   // false: nothing inside
        LodNode& x = c.lod[size_t(n)];
        bool has = x.level == "room";
        auto add = [&](const Box& b) { x.bounds = has ? unite(x.bounds, b) : b; has = true; };
        for (int p : x.parts) { const Aabb a = aabb(d, d.components[size_t(p)]); add({a.min, a.max}); }
        for (int ch : std::vector<int>(x.children)) if (fold(ch)) add(c.lod[size_t(ch)].bounds);
        if (n == 0) for (const auto& s : d.structure) add(s.box);
        return has;
    };
    fold(0);

    // Budget: texture sets resident for one view, a room plus what `view_depth` portals reach (every opening open).
    std::set<std::string> all;
    std::vector<std::string> part_set(d.components.size());
    for (size_t pi = 0; pi < d.components.size(); ++pi) {
        const std::string& a = d.type_of(d.components[pi]).asset;
        if (!a.empty()) all.insert(part_set[pi] = texture_set(a));
    }
    std::set<std::string> exterior;
    for (const auto& a : d.assets) {
        all.insert(texture_set(a.file));
        if (a.role == "exterior") exterior.insert(texture_set(a.file));
        if (!fs::exists(a.file)) diag("ASSET_MISSING", "assets." + a.id, a.file + " does not exist");
    }
    for (const auto& t : d.types) if (!t.asset.empty() && !fs::exists(t.asset)) diag("ASSET_MISSING", "types." + t.id, t.asset + " does not exist");
    c.budget.sets_total = uint32_t(all.size());
    for (size_t ri = 0; ri < d.compartments.size(); ++ri) {
        std::set<int> seen{int(ri)};
        std::vector<int> front{int(ri)};
        for (int depth = 0; depth < o.view_depth && !front.empty(); ++depth) {
            std::vector<int> next;
            for (int r : front) {
                if (r == EXTERIOR) continue;
                for (const auto& op : d.openings) {
                    if (op.between[0] != r && op.between[1] != r) continue;
                    const int other = op.between[0] == r ? op.between[1] : op.between[0];
                    if (seen.insert(other).second) next.push_back(other);
                }
            }
            front.swap(next);
        }
        std::set<std::string> sets;
        uint32_t parts = 0;
        if (seen.count(EXTERIOR)) sets.insert(exterior.begin(), exterior.end());
        for (size_t pi = 0; pi < d.components.size(); ++pi)
            if (seen.count(d.components[pi].compartment)) { ++parts; if (!part_set[pi].empty()) sets.insert(part_set[pi]); }
        if (sets.size() > c.budget.sets_worst_view || (sets.size() == c.budget.sets_worst_view && parts > c.budget.parts_worst_view))
            c.budget.sets_worst_view = uint32_t(sets.size()), c.budget.parts_worst_view = parts, c.budget.worst_view = d.compartments[ri].id;
    }
    if (c.budget.sets_worst_view > o.texture_sets)
        diag("BUDGET_VIEW", "compartments." + c.budget.worst_view,
             "a view from '" + c.budget.worst_view + "' needs " + std::to_string(c.budget.sets_worst_view) + " texture sets, over the stream's " + std::to_string(o.texture_sets));

    // Sector digests from their chunks.
    for (const auto& [id, text] : sector_json(d, c)) c.sector_digest[id] = hex64(fnv1a(text));
    return c;
}

std::map<std::string, std::string> sector_json(const Definition& d, const Compiled& c) {
    std::map<std::string, std::string> out;
    std::vector<std::string> sids;
    for (const auto& s : d.sectors) sids.push_back(s.id);
    std::sort(sids.begin(), sids.end());
    sids.push_back("");
    for (const auto& sid : sids) {
        json::Writer w;
        w.begin_object().field("format", "ydship-sector/1").field("ship", d.id).field("sector", sid.empty() ? "unsectored" : sid);
        for (const auto& s : d.sectors) if (s.id == sid) { w.key("box"); box(w, s.box); }
        std::set<std::string> rooms, parts;
        w.key("rooms").begin_array();
        for (size_t ri = 0; ri < d.compartments.size(); ++ri) {
            if (c.sector_of_room[ri] != sid) continue;
            const auto& r = d.compartments[ri];
            rooms.insert(r.id);
            w.begin_object().field("id", r.id).field("kind", r.kind).field("deck", r.deck >= 0 ? d.decks[size_t(r.deck)].id : "")
                .field("pressurised", r.pressurised).field("walkable", r.walkable).key("volumes").begin_array();
            for (const Box& b : r.volumes) box(w, b);
            w.end_array().end_object();
        }
        w.end_array().key("parts").begin_array();
        for (size_t pi = 0; pi < d.components.size(); ++pi) {
            if (c.sector_of_part[pi] != sid) continue;
            const auto& p = d.components[pi];
            parts.insert(p.id);
            const Aabb a = aabb(d, p);
            w.begin_object().field("id", p.id).field("handle", hex64(handle(d, "component", p.id))).field("type", d.type_of(p).id)
                .field("asset", rel(d, d.type_of(p).asset)).key("at");
            vec(w, p.at).key("rot");
            quat(w, p.rot).key("box");
            box(w, {a.min, a.max}).field("room", p.compartment >= 0 ? d.compartments[size_t(p.compartment)].id : "")
                .field("joint", p.joint >= 0 ? d.joints[size_t(p.joint)].id : "").end_object();
        }
        w.end_array().key("assets").begin_array();
        for (const auto& a : d.assets) {
            const std::string as = a.sector >= 0 ? d.sectors[size_t(a.sector)].id : "";
            if (as != sid) continue;
            w.begin_object().field("id", a.id).field("file", rel(d, a.file)).field("role", a.role).field("digest", file_digest(a.file)).key("at");
            vec(w, a.at).key("rot");
            quat(w, a.rot).end_object();
        }
        w.end_array().key("collision").begin_array();
        for (const auto& s : c.collision) {
            bool mine = (s.kind == "wall" && rooms.count(s.owner)) || ((s.kind == "part" || s.kind == "joint_part") && parts.count(s.owner)) ||
                        (s.kind == "structure" && sid.empty());
            if (s.kind == "leaf") {   // with the sector of its first room side
                const Opening& op = d.openings[size_t(d.find("opening", s.owner))];
                const int side = op.between[0] >= 0 ? op.between[0] : op.between[1];
                mine = side >= 0 && c.sector_of_room[size_t(side)] == sid;
            }
            if (!mine) continue;
            w.begin_object().field("id", s.id).field("kind", s.kind).key("box");
            box(w, s.box).field("joint", s.joint >= 0 ? d.joints[size_t(s.joint)].id : "").end_object();
        }
        w.end_array().key("connections").begin_array();
        for (const auto& k : d.connections) {
            if (k.from < 0 || !parts.count(d.components[size_t(k.from)].id)) continue;
            w.begin_object().field("id", k.id).field("network", k.network).field("concealed", k.concealed).key("route").begin_array();
            for (const auto& p : k.route) vec(w, p);
            w.end_array().end_object();
        }
        w.end_array().key("damage").begin_array();
        for (const auto& r : d.regions) {
            const std::string rs = r.compartment >= 0 ? c.sector_of_room[size_t(r.compartment)] : "";
            if (rs != sid) continue;
            w.begin_object().field("id", r.id).field("room", r.compartment >= 0 ? d.compartments[size_t(r.compartment)].id : "").key("box");
            box(w, r.box).key("layers").begin_array();
            for (const auto& l : r.layers) w.begin_object().field("kind", l.kind).field("material", l.material).field("thickness_m", l.thickness_m).end_object();
            w.end_array().key("parts").begin_array();
            for (int i : r.components) w.value(d.components[size_t(i)].id);
            w.end_array().key("connections").begin_array();
            for (int i : r.connections) w.value(d.connections[size_t(i)].id);
            w.end_array().end_object();
        }
        w.end_array().end_object();
        out[sid.empty() ? "unsectored" : sid] = w.str() + "\n";
    }
    return out;
}

std::string manifest_json(const Definition& d, const Compiled& c) {
    json::Writer w;
    w.begin_object().field("format", "ydship-manifest/1").field("compiler", "yd-craft compile 1").field("ship", d.id)
        .field("definition", d.digest).field("source", fs::path(d.file).filename().generic_string()).key("bounds");
    box(w, c.lod[0].bounds).key("sectors").begin_array();
    for (const auto& [id, dg] : c.sector_digest)
        w.begin_object().field("id", id).field("digest", dg).field("file", d.id + ".sector." + id + ".json").end_object();
    w.end_array().key("portals").begin_array();
    for (const auto& o : d.openings) {
        w.begin_object().field("id", o.id).field("kind", o.kind).key("between").begin_array().value(side_name(d, o.between[0])).value(side_name(d, o.between[1]))
            .end_array().key("at");
        vec(w, o.at).field("width", o.width).field("height", o.height).field("seals", o.seals)
            .field("joint", o.joint >= 0 ? d.joints[size_t(o.joint)].id : "").end_object();
    }
    w.end_array().key("nav").begin_array();
    for (const auto& e : c.nav)
        w.begin_object().field("room", side_name(d, e.room)).field("opening", d.openings[size_t(e.opening)].id).field("length_m", e.length).end_object();
    w.end_array().key("joints").begin_array();
    for (const auto& j : d.joints) {
        w.begin_object().field("id", j.id).field("kind", j.kind).field("parent", j.parent >= 0 ? d.joints[size_t(j.parent)].id : "").key("at");
        vec(w, j.at).key("axis");
        vec(w, j.axis).field("lo", j.lo).field("hi", j.hi).field("rest", j.rest).key("parts").begin_array();
        for (size_t pi = 0; pi < d.components.size(); ++pi) if (d.components[pi].joint == int(&j - d.joints.data())) w.value(d.components[pi].id);
        w.end_array().end_object();
    }
    w.end_array().key("lod").begin_array();
    for (const auto& n : c.lod) {
        w.begin_object().field("id", n.id).field("level", n.level).key("bounds");
        box(w, n.bounds).key("children").begin_array();
        for (int ch : n.children) w.value(ch);
        w.end_array().key("parts").begin_array();
        for (int p : n.parts) w.value(d.components[size_t(p)].id);
        w.end_array().end_object();
    }
    w.end_array().key("budget").begin_object().field("texture_sets", int(c.budget.sets_total)).field("worst_view", c.budget.worst_view)
        .field("worst_view_sets", int(c.budget.sets_worst_view)).field("worst_view_parts", int(c.budget.parts_worst_view))
        .field("collision_shapes", int(c.collision.size())).end_object();
    w.key("diagnostics").begin_array();
    for (const auto& x : c.diagnostics) w.begin_object().field("code", x.code).field("path", x.path).field("message", x.message).end_object();
    w.end_array().end_object();
    return w.str() + "\n";
}

WriteReport write(const Definition& d, const Compiled& c, const std::string& dir) {
    WriteReport r;
    fs::create_directories(dir);
    auto put = [&](const std::string& name, const std::string& text) {
        const fs::path p = fs::path(dir) / name;
        if (auto old = json::read_file(p.string()); old && *old == text) { r.unchanged.push_back(name); return; }
        std::ofstream(p, std::ios::binary) << text;
        r.written.push_back(name);
    };
    for (const auto& [id, text] : sector_json(d, c)) put(d.id + ".sector." + id + ".json", text);
    put(d.id + ".manifest.json", manifest_json(d, c));
    return r;
}

}  // namespace craft
