#include "layout.h"

#include <algorithm>
#include <cmath>
#include <queue>

namespace craft {

static const double GRID = 0.1;   // metres, floor raster for traversal

Aabb aabb(const Definition& d, const Component& c) {
    const glm::dmat3 R = glm::mat3_cast(c.rot);
    const dvec3 s = d.type_of(c).size, h = s * 0.5, mid = c.at + R * dvec3(0, h.y, 0);   // stands on its mounting point
    dvec3 e(0);
    for (int i = 0; i < 3; ++i)
        for (int k = 0; k < 3; ++k) e[i] += std::abs(R[k][i]) * h[k];
    return {mid - e, mid + e};
}

std::optional<Aabb> service_box(const Definition& d, const Component& c) {
    const auto& cl = d.type_of(c).service.clearance;
    if (!cl) return std::nullopt;
    const glm::dmat3 R = glm::mat3_cast(c.rot);
    dvec3 lo(1e300), hi(-1e300);
    for (int k = 0; k < 8; ++k) {
        const dvec3 p(k & 1 ? cl->max.x : cl->min.x, k & 2 ? cl->max.y : cl->min.y, k & 4 ? cl->max.z : cl->min.z);
        const dvec3 q = c.at + R * p;
        lo = glm::min(lo, q), hi = glm::max(hi, q);
    }
    return Aabb{lo, hi};
}

static bool people(const Opening& o) { return o.passage == "people"; }
static bool standing(const Opening& o) { return o.kind == "door" || o.kind == "airlock_door" || o.kind == "ramp" || o.kind == "stair" || o.kind == "lift"; }

bool admits(const Opening& o, const BodySize* body, const glm::dvec2* load) {
    if (o.passage == "gas" || (body && !people(o))) return false;
    if (body) {
        // Standing openings take the body upright; hatches and ladders take it lengthwise, shoulders first.
        const double w = 2 * body->radius + 0.04, h = standing(o) ? body->height + 0.02 : 2 * body->radius + 0.08;
        if (o.width < w || o.height < h) return false;
    }
    if (load) {
        const double a = std::min(load->x, load->y), b = std::max(load->x, load->y);
        const double p = std::min(o.width, o.height), q = std::max(o.width, o.height);
        if (a > p + 1e-9 || b > q + 1e-9) return false;
    }
    return true;
}

static dvec3 middle(const Definition& d, int room) {
    if (room == EXTERIOR) return dvec3(0);
    dvec3 s(0);
    double v = 0;
    for (const Box& b : d.compartments[size_t(room)].volumes) s += b.mid() * b.volume(), v += b.volume();
    return v > 0 ? s / v : dvec3(0);
}

std::optional<Route> route(const Definition& d, int from, int to, const BodySize* body, const glm::dvec2* load, bool lifts) {
    // Dijkstra over openings; nodes are (room, arrival opening) collapsed to rooms with positions at the opening used.
    const int n = int(d.compartments.size()) + 1;
    auto node = [&](int room) { return room == EXTERIOR ? n - 1 : room; };
    std::vector<double> dist(size_t(n), 1e300);
    std::vector<int> via(size_t(n), -1), prev(size_t(n), -1);
    std::vector<dvec3> at(static_cast<size_t>(n));
    using Q = std::pair<double, int>;
    std::priority_queue<Q, std::vector<Q>, std::greater<>> q;
    dist[size_t(node(from))] = 0;
    at[size_t(node(from))] = middle(d, from);
    q.push({0, node(from)});
    while (!q.empty()) {
        auto [dd, u] = q.top();
        q.pop();
        if (dd > dist[size_t(u)]) continue;
        const int room = u == n - 1 ? EXTERIOR : u;
        for (size_t k = 0; k < d.openings.size(); ++k) {
            const Opening& o = d.openings[k];
            int other;
            if (o.between[0] == room) other = o.between[1];
            else if (o.between[1] == room) other = o.between[0];
            else continue;
            if (other == -1 || !admits(o, body, load) || (!lifts && o.kind == "lift")) continue;
            const int v = node(other);
            const double nd = dd + (room == EXTERIOR ? 0 : glm::length(o.at - at[size_t(u)]));
            if (nd < dist[size_t(v)]) {
                dist[size_t(v)] = nd, via[size_t(v)] = int(k), prev[size_t(v)] = u, at[size_t(v)] = o.at;
                q.push({nd, v});
            }
        }
    }
    const int t = node(to);
    if (dist[size_t(t)] >= 1e300) return std::nullopt;
    Route r;
    r.length = dist[size_t(t)] + (to == EXTERIOR ? 0 : glm::length(middle(d, to) - at[size_t(t)]));
    for (int u = t; u != -1; u = prev[size_t(u)]) {
        r.rooms.push_back(u == n - 1 ? EXTERIOR : u);
        if (via[size_t(u)] >= 0) r.openings.push_back(via[size_t(u)]);
    }
    std::reverse(r.rooms.begin(), r.rooms.end());
    std::reverse(r.openings.begin(), r.openings.end());
    return r;
}

bool lift_only_exit(const Definition& d, int room, const BodySize& body) {
    return route(d, room, EXTERIOR, &body) && !route(d, room, EXTERIOR, &body, nullptr, false);   // lifts stopped
}

namespace {
struct Ctx {
    const Definition& d;
    std::vector<Diagnostic>& out;
    void add(const std::string& code, const std::string& path, const std::string& m, bool error = true) {
        out.push_back({code, path, m, d.file, 0, 0, error});
    }
};

bool in_room(const Compartment& c, const dvec3& p, double slack) {
    for (const Box& b : c.volumes)
        if (b.contains(p, slack)) return true;
    return false;
}
bool box_in_room(const Compartment& c, const Aabb& a, double slack) {
    for (int k = 0; k < 8; ++k)
        if (!in_room(c, {k & 1 ? a.max.x : a.min.x, k & 2 ? a.max.y : a.min.y, k & 4 ? a.max.z : a.min.z}, slack)) return false;
    return true;
}
bool overlap(const Aabb& a, const Aabb& b, double slack) {
    return glm::all(glm::lessThan(a.min + slack, b.max)) && glm::all(glm::lessThan(b.min + slack, a.max));
}
double floor_of(const Compartment& c) {
    double y = 1e300;
    for (const Box& b : c.volumes) y = std::min(y, b.min.y);
    return y;
}
std::string fmt(const char* f, double a, double b = 0, double c = 0) {
    char s[160];
    std::snprintf(s, sizeof s, f, a, b, c);
    return s;
}

// Floor of one room as a raster: free where a body of radius r stands clear of walls and equipment.
struct Floor {
    dvec3 lo;
    int nx = 0, nz = 0;
    std::vector<int8_t> free;   // 1 free
    int at(int x, int z) const { return free[size_t(z * nx + x)]; }
};
Floor raster(const Definition& d, int room, const BodySize& body) {
    const Compartment& c = d.compartments[size_t(room)];
    const double y0 = floor_of(c);
    Floor f;
    dvec3 lo(1e300), hi(-1e300);
    for (const Box& b : c.volumes) lo = glm::min(lo, b.min), hi = glm::max(hi, b.max);
    f.lo = lo;
    f.nx = std::max(1, int(std::ceil((hi.x - lo.x) / GRID)));
    f.nz = std::max(1, int(std::ceil((hi.z - lo.z) / GRID)));
    f.free.assign(size_t(f.nx * f.nz), 0);
    std::vector<Aabb> things;
    const double top = y0 + (c.crawl ? 2 * body.radius + 0.08 : body.height);
    for (const auto& k : d.components) {
        if (k.compartment != room) continue;
        Aabb a = aabb(d, k);
        if (a.max.y <= y0 + 0.05 || a.min.y >= top) continue;   // under foot (flush with the floor) or overhead
        things.push_back(a);
    }
    const double r = body.radius - 0.05;   // a little give: shoulders turn
    for (int z = 0; z < f.nz; ++z)
        for (int x = 0; x < f.nx; ++x) {
            const dvec3 p(lo.x + (x + 0.5) * GRID, y0 + 0.5, lo.z + (z + 0.5) * GRID);
            bool ok = false;
            for (const Box& b : c.volumes)   // standing on a floor that is this room's, clear of its walls
                if (std::abs(b.min.y - y0) < 0.05 && p.x >= b.min.x + r && p.x <= b.max.x - r && p.z >= b.min.z + r && p.z <= b.max.z - r) ok = true;
            if (!ok) {
                // Where two boxes of the room touch, the wall between them is not a wall.
                int inside = 0;
                for (const Box& b : c.volumes)
                    if (std::abs(b.min.y - y0) < 0.05 && p.x >= b.min.x - 1e-9 && p.x <= b.max.x + 1e-9 && p.z >= b.min.z - 1e-9 && p.z <= b.max.z + 1e-9) ++inside;
                bool clear = inside > 0;
                for (double dx : {-r, r})
                    for (double dz : {-r, r})
                        clear = clear && in_room(c, {p.x + dx, y0 + 0.01, p.z + dz}, 1e-9);
                ok = clear;
            }
            for (const Aabb& a : things)
                if (p.x > a.min.x - r && p.x < a.max.x + r && p.z > a.min.z - r && p.z < a.max.z + r) ok = false;
            f.free[size_t(z * f.nx + x)] = ok;
        }
    return f;
}

// Connected areas of free floor, labelled; -1 blocked.
std::vector<int> areas(const Floor& f) {
    std::vector<int> lab(f.free.size(), -1);
    int next = 0;
    for (int s = 0; s < int(f.free.size()); ++s) {
        if (!f.free[size_t(s)] || lab[size_t(s)] >= 0) continue;
        std::vector<int> stack{s};
        lab[size_t(s)] = next;
        while (!stack.empty()) {
            int u = stack.back();
            stack.pop_back();
            int x = u % f.nx, z = u / f.nx;
            for (auto [dx, dz] : {std::pair{1, 0}, {-1, 0}, {0, 1}, {0, -1}}) {
                int a = x + dx, b = z + dz;
                if (a < 0 || b < 0 || a >= f.nx || b >= f.nz) continue;
                int v = b * f.nx + a;
                if (f.free[size_t(v)] && lab[size_t(v)] < 0) lab[size_t(v)] = next, stack.push_back(v);
            }
        }
        ++next;
    }
    return lab;
}

// The free cell nearest an opening, inside the room, within reach; -1 if none.
int cell_for(const Floor& f, const dvec3& p, double reach) {
    int best = -1;
    double bd = reach * reach;
    for (int z = 0; z < f.nz; ++z)
        for (int x = 0; x < f.nx; ++x) {
            if (!f.at(x, z)) continue;
            const double dx = f.lo.x + (x + 0.5) * GRID - p.x, dz = f.lo.z + (z + 0.5) * GRID - p.z, dd = dx * dx + dz * dz;
            if (dd <= bd) bd = dd, best = z * f.nx + x;
        }
    return best;
}
}  // namespace

void check_layout(const Definition& d, std::vector<Diagnostic>& out) {
    Ctx x{d, out};
    const BodySize* tallest = &d.bodies[0];
    for (const auto& b : d.bodies)
        if (b.height > tallest->height) tallest = &b;
    const auto& C = d.compartments;

    // Rooms do not share space.
    for (size_t i = 0; i < C.size(); ++i)
        for (size_t j = i + 1; j < C.size(); ++j)
            for (const Box& a : C[i].volumes)
                for (const Box& b : C[j].volumes)
                    if (a.overlaps(b, 1e-3)) {
                        const dvec3 s = glm::max(glm::min(a.max, b.max) - glm::max(a.min, b.min), dvec3(0));
                        x.add("OVERLAP", "compartments." + C[i].id, "'" + C[i].id + "' and '" + C[j].id + "' share " + fmt("%.3f m3", s.x * s.y * s.z));
                    }
    // Headroom, deck floors.
    for (size_t i = 0; i < C.size(); ++i) {
        const Compartment& c = C[i];
        if (!c.walkable) continue;
        double h = 0;
        for (const Box& b : c.volumes) h = std::max(h, b.max.y - b.min.y);
        for (const auto& b : d.bodies) {
            const double need = c.crawl ? 2 * b.radius + 0.08 : b.height + 0.02;
            if (h < need) x.add("NAV_HEADROOM", "compartments." + c.id, "'" + c.id + "' is " + fmt("%.2f m high; body '", h) + b.id + fmt("' needs %.2f m", need));
        }
        if (c.deck >= 0 && std::abs(floor_of(c) - d.decks[size_t(c.deck)].floor_y) > 0.05)
            x.add("DECK_FLOOR", "compartments." + c.id, "'" + c.id + fmt("' floor at %.2f m, deck at %.2f m", floor_of(c), d.decks[size_t(c.deck)].floor_y), false);
    }
    // Openings on the boundary of what they join, and big enough for every body.
    for (size_t k = 0; k < d.openings.size(); ++k) {
        const Opening& o = d.openings[k];
        for (int s = 0; s < 2; ++s) {
            const int r = o.between[s];
            if (r < 0) continue;
            const double slack = (o.between[1 - s] == EXTERIOR ? 0.45 : 0.2) + (o.kind == "stair" || o.kind == "ladder" || o.kind == "lift" ? 0.6 : 0);
            if (!in_room(C[size_t(r)], o.at, slack))
                x.add("OPENING_FIT", "openings." + o.id, "'" + o.id + "' at " + fmt("%.2f %.2f %.2f", o.at.x, o.at.y, o.at.z) + " is not at the boundary of '" + C[size_t(r)].id + "'");
        }
        if (!people(o)) continue;
        for (const auto& b : d.bodies)
            if (!admits(o, &b))
                x.add("NAV_CLEARANCE", "openings." + o.id, "'" + o.id + fmt("' %.2f x %.2f m does not admit body '", o.width, o.height) + b.id + fmt("' (%.2f m, radius %.2f m)", b.height, b.radius));
    }
    // Every walkable room reachable from outside by every body; warn where only a lift leads out.
    for (size_t i = 0; i < C.size(); ++i) {
        if (!C[i].walkable) continue;
        for (const auto& b : d.bodies)
            if (!route(d, int(i), EXTERIOR, &b)) {
                x.add("NAV_UNREACHABLE", "compartments." + C[i].id, "'" + C[i].id + "' cannot be reached from outside by body '" + b.id + "'");
                break;
            }
        if (lift_only_exit(d, int(i), *tallest)) x.add("NAV_EGRESS", "compartments." + C[i].id, "every way out of '" + C[i].id + "' uses a lift", false);
        if (C[i].cargo) {
            const glm::dvec2 load(C[i].cargo->x, C[i].cargo->y);
            if (!route(d, int(i), EXTERIOR, nullptr, &load))
                x.add("CARGO_PATH", "compartments." + C[i].id, "a " + fmt("%.2f x %.2f m load cannot reach '", load.x, load.y) + C[i].id + "' from outside");
        }
    }
    // Equipment: inside its room, not inside other equipment, service space free, a way out for replacement.
    std::vector<Aabb> box(d.components.size());
    for (size_t i = 0; i < d.components.size(); ++i) box[i] = aabb(d, d.components[i]);
    for (size_t i = 0; i < d.components.size(); ++i) {
        const Component& c = d.components[i];
        const ComponentType& t = d.type_of(c);
        if (c.compartment >= 0 && !box_in_room(C[size_t(c.compartment)], box[i], 0.02))
            x.add("COMPONENT_FIT", "components." + c.id, "'" + c.id + "' reaches outside '" + C[size_t(c.compartment)].id + "'");
        for (size_t j = i + 1; j < d.components.size(); ++j)
            if (overlap(box[i], box[j], 0.005)) x.add("COMPONENT_OVERLAP", "components." + c.id, "'" + c.id + "' and '" + d.components[j].id + "' occupy the same space");
        if (auto s = service_box(d, c)) {
            if (c.compartment >= 0 && !box_in_room(C[size_t(c.compartment)], *s, 0.02))
                x.add("SERVICE_BLOCKED", "components." + c.id, "service space of '" + c.id + "' leaves '" + C[size_t(c.compartment)].id + "'");
            for (size_t j = 0; j < d.components.size(); ++j)
                if (j != i && overlap(*s, box[j], 0.005))
                    x.add("SERVICE_BLOCKED", "components." + c.id, "service space of '" + c.id + "' is taken by '" + d.components[j].id + "'");
        }
        if (c.compartment >= 0 && t.service.access != "internal" && t.service.replace_s > 0) {
            dvec3 s = t.size;
            std::sort(&s[0], &s[0] + 3);
            const glm::dvec2 load(s[0], s[1]);
            if (!route(d, c.compartment, EXTERIOR, nullptr, &load))
                x.add("SERVICE_REMOVAL", "components." + c.id, "'" + c.id + fmt("' (%.2f x %.2f m section) cannot be carried out", s[0], s[1]));
        }
    }
    // Walking inside each room: the openings people use share one free floor area, for every body.
    for (size_t i = 0; i < C.size(); ++i) {
        if (!C[i].walkable) continue;
        std::vector<size_t> doors;
        for (size_t k = 0; k < d.openings.size(); ++k)
            if (people(d.openings[k]) && (d.openings[k].between[0] == int(i) || d.openings[k].between[1] == int(i))) doors.push_back(k);
        if (doors.empty()) continue;
        for (const auto& b : d.bodies) {
            const Floor f = raster(d, int(i), b);
            const auto lab = areas(f);
            int area = -2;
            bool reported = false;
            for (size_t k : doors) {
                const Opening& o = d.openings[k];
                const bool vertical = o.kind == "ladder" || o.kind == "lift" || o.kind == "stair";
                const int cell = cell_for(f, o.at, (vertical ? 1.2 : 0.7) + b.radius);
                if (cell < 0) {
                    x.add("NAV_BLOCKED", "compartments." + C[i].id, "no room for body '" + b.id + "' to stand at '" + o.id + "' inside '" + C[i].id + "'");
                    reported = true;
                    break;
                }
                if (area == -2) area = lab[size_t(cell)];
                else if (lab[size_t(cell)] != area) {
                    x.add("NAV_BLOCKED", "compartments." + C[i].id, "in '" + C[i].id + "' equipment cuts '" + o.id + "' off from '" + d.openings[doors[0]].id + "' for body '" + b.id + "'");
                    reported = true;
                    break;
                }
            }
            if (reported) break;
        }
    }
}

}  // namespace craft
