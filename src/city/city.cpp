// C1 of Documentation/CityBenchmark.md. See city.h.
#include "city/city.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <functional>
#include <map>
#include <numeric>
#include <queue>
#include <utility>

namespace city {
using glm::vec2;
using glm::dvec2;

const char* era_name(int e) {
    static const char* names[] = {"before the city", "river crossing and harbour village", "walled merchant town", "baroque age",
                                  "industrial age", "war", "mass housing and heavy industry", "decline", "upper city"};
    return names[std::clamp(e, 0, ERAS)];
}
const char* street_name(Street s) {
    static const char* names[] = {"none", "lane", "street", "main street", "quay", "boulevard", "avenue", "railway", "bridge"};
    return names[int(s)];
}
const char* style_name(Style s) {
    static const char* names[] = {"none", "timber", "merchant gable", "warehouse", "baroque", "tenement", "panel block", "infill", "industrial"};
    return names[int(s)];
}
double street_width(Street s) {
    static const double w[] = {0, 4, 8, 12, 16, 30, 24, 18, 12};
    return w[int(s)];
}

double Region::at(const std::vector<float>& f, double x, double y) const {
    const double u = std::clamp(x / cell - 0.5, 0.0, n - 1.001), v = std::clamp(y / cell - 0.5, 0.0, n - 1.001);
    const int i = int(u), j = int(v);
    const double a = u - i, b = v - j;
    auto F = [&](int ii, int jj) { return double(f[size_t(jj) * n + ii]); };
    return glm::mix(glm::mix(F(i, j), F(i + 1, j), a), glm::mix(F(i, j + 1), F(i + 1, j + 1), a), b);
}

bool load_region(const std::string& path, Region& r, std::string& error) {
    std::ifstream f(path,std::ios::binary|std::ios::ate);
    auto fail=[&](const char* what){error=what;return false;};
    if(!f) return fail("cannot open region");
    const auto end=f.tellg();
    f.seekg(0);
    auto get=[&](void* dst,size_t bytes){
        return bool(f.read(static_cast<char*>(dst),std::streamsize(bytes)));
    };
    Region next;
    uint32_t magic,version,n,count;
    double frame[10];
    if (!get(&magic,4) || magic!=0x00524459 || !get(&version,4) || version!=1 ||
        !get(&n,4) || n<2 || n>4096 || !get(&next.cell,8) || !(next.cell>=5 && next.cell<=1000) ||
        !get(frame,80) || !get(&next.mouth,8) || !get(&next.head,8) || !get(&count,4) ||
        (count!=8 && count!=9)) return fail("invalid YDR v1 header");
    for (auto q:{next.mouth,next.head}) if(!std::isfinite(q.x) || !std::isfinite(q.y) ||
        q.x<0 || q.y<0 || q.x>next.cell*n || q.y>next.cell*n) return fail("invalid estuary coordinates");
    next.n=int(n);
    const size_t cells=size_t(n)*n;
    std::map<std::string,uint32_t> schema{{"ground",1},{"base",1},{"discharge",1},{"sediment",1},
                                         {"eroded",1},{"receiver",4},{"water",2},{"rock",2}};
    if(count==9) schema.emplace("parent_height",2);
    for(uint32_t i=0;i<count;++i){
        char raw[16];
        uint32_t type;
        uint64_t entries;
        if(!get(raw,16)|| !get(&type,4)|| !get(&entries,8)) return fail("truncated region");
        const char* nul=std::find(raw,raw+16,0);
        if(nul==raw+16 || !std::all_of(nul,static_cast<const char*>(raw+16),[](char v){return !v;}))
            return fail("invalid field name");
        std::string name(raw,size_t(nul-raw));
        auto it=schema.find(name);
        if(it==schema.end() || type!=it->second || entries!=(name=="parent_height"?8:cells))
            return fail("invalid field descriptor");
        schema.erase(it);
        const size_t bytes=size_t(entries)*(type==2?1:4);
        if(end-f.tellg()<std::streamoff(bytes)) return fail("truncated field");
        auto load=[&](auto& data){data.resize(cells);return get(data.data(),bytes);};
        bool ok=true;
        if(name=="ground") ok=load(next.ground);
        else if(name=="discharge") ok=load(next.discharge);
        else if(name=="water") ok=load(next.water);
        else if(name=="receiver") ok=load(next.receiver);
        else f.seekg(std::streamoff(bytes),std::ios::cur);
        if(!ok || !f) return fail("failed region read");
    }
    if(f.tellg()!=end) return fail("trailing region bytes");
    for(size_t k=0;k<cells;++k) {
        if(!std::isfinite(next.ground[k]) || !std::isfinite(next.discharge[k]) || next.discharge[k]<0 ||
           next.water[k]>5 || next.receiver[k]<-1 || next.receiver[k]>=int(cells)) return fail("invalid region sample");
    }
    r=std::move(next);
    error.clear();
    return true;
}

namespace {

uint64_t mix(uint64_t a, uint64_t b) {
    uint64_t z = a * 0x9E3779B97F4A7C15ull + b + 0x632BE59BD9B4E019ull;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    return z ^ (z >> 31);
}
double unit(uint64_t h) { return double(h >> 11) * 0x1.0p-53; }
double value_noise(double x, double y, uint64_t seed) {
    const int i = int(std::floor(x)), j = int(std::floor(y));
    const double a = x - i, b = y - j, u = a * a * (3 - 2 * a), v = b * b * (3 - 2 * b);
    auto h = [&](int ii, int jj) { return unit(mix(seed, (uint64_t(uint32_t(ii)) << 32) | uint32_t(jj))) * 2 - 1; };
    return glm::mix(glm::mix(h(i, j), h(i + 1, j), u), glm::mix(h(i, j + 1), h(i + 1, j + 1), u), v);
}

constexpr int COARSE = 4;   // path-finding cells are this many raster cells

struct Builder {
    const Region& reg;
    City& c;
    const Params& p;
    int n, m;                 // raster and path-finding cells along a side
    double cell, coarse;
    std::vector<float> slope; // on the coarse grid
    std::vector<uint8_t> blocked;   // coarse: water that streets cannot cross
    std::vector<float> to_street;   // raster: metres to the nearest street cell
    std::vector<vec2> gates[4];     // per direction, the gate of each era
    vec2 axis{}, across{};          // along the river downstream, and across it
    std::vector<vec2> wall;
    vec2 avoid{-1e9f};               // a street end a second search must not stop at
    double reach[ERAS + 1] = {0, 260, 520, 780, 1150, 1150, 1550, 1550, 1550};

    Builder(const Region& r, City& cc, const Params& pp) : reg(r), c(cc), p(pp) {}

    size_t at(int x, int y) const { return size_t(y) * n + x; }
    bool inside(int x, int y) const { return x >= 0 && y >= 0 && x < n && y < n; }
    vec2 pos(size_t i) const { return vec2((i % n + 0.5) * cell, (i / n + 0.5) * cell); }
    int cx(double x) const { return std::clamp(int(x / cell), 0, n - 1); }
    double rnd(uint64_t a, uint64_t b) const { return unit(mix(mix(p.seed, a), b)); }

    // --- the ground and the water ---
    void setup() {
        // Twice: first centred on the estuary's tidal head to find the founding, then centred on the founding.
        c.origin = reg.head - vec2(float(p.size / 2));
        sample();
        c.origin += c.founding - vec2(float(p.size / 2));
        sample();
    }
    void sample() {
        n = int(std::lround(p.size / p.cell));
        cell = p.cell;
        m = n / COARSE;
        coarse = cell * COARSE;
        c.n = n;
        c.params = p;
        const size_t N = size_t(n) * n;
        c.natural.resize(N);
        c.water.assign(N, 0);
        std::vector<float> wet(size_t(reg.n) * reg.n);
        for (size_t i = 0; i < wet.size(); ++i) wet[i] = reg.water[i] == 1 || reg.water[i] == 2 ? 1.f : 0.f;
        for (int y = 0; y < n; ++y)
            for (int x = 0; x < n; ++x) {
                const double rx = c.origin.x + (x + 0.5) * cell, ry = c.origin.y + (y + 0.5) * cell;
                const size_t i = at(x, y);
                // Fine bumps on the region's 50 m ground: terraces, banks and hollows at street scale.
                c.natural[i] = float(reg.at(reg.ground, rx, ry) + 1.2 * value_noise(rx / 60, ry / 60, p.seed + 1) +
                                     0.5 * value_noise(rx / 17, ry / 17, p.seed + 2));
                if (reg.at(wet, rx, ry) > 0.5) c.water[i] = 1;
            }
        // Rivers: each region river cell to the cell it drains to, as wide as its discharge makes it (hydraulic
        // geometry, 4.5 √Q m), with a little meander so 50 m cells do not show.
        if (reg.receiver.size() == reg.ground.size()) {
            const double margin = 200;
            for (int y = 0; y < reg.n; ++y)
                for (int x = 0; x < reg.n; ++x) {
                    const size_t k = size_t(y) * reg.n + x;
                    if (reg.water[k] != 5 || reg.discharge[k] < 20 || reg.receiver[k] < 0) continue;
                    const vec2 a = vec2((x + 0.5f) * float(reg.cell), (y + 0.5f) * float(reg.cell)) - c.origin;
                    const int r = reg.receiver[k];
                    const vec2 b = vec2((r % reg.n + 0.5f) * float(reg.cell), (r / reg.n + 0.5f) * float(reg.cell)) - c.origin;
                    if (std::min(a.x, b.x) < -margin || std::min(a.y, b.y) < -margin || std::max(a.x, b.x) > p.size + margin || std::max(a.y, b.y) > p.size + margin) continue;
                    const double half = std::clamp(2.25 * std::sqrt(double(reg.discharge[k])), 3.0, 160.0);
                    const int rr = int(std::ceil(half / cell)) + 1;
                    for (double t = 0; t <= 1; t += cell / glm::length(b - a + vec2(1e-3f)) * 0.5) {
                        const vec2 q = glm::mix(a, b, float(t));
                        const int qx = int(q.x / cell), qy = int(q.y / cell);
                        for (int yy = qy - rr; yy <= qy + rr; ++yy)
                            for (int xx = qx - rr; xx <= qx + rr; ++xx)
                                if (inside(xx, yy) && glm::length(pos(at(xx, yy)) - q) <= half && !c.water[at(xx, yy)]) c.water[at(xx, yy)] = 2;
                    }
                }
        }
        c.ground = c.natural;
        c.plot.assign(N, -1);
        c.street.assign(N, 0);
        c.street_era.assign(N, 0);
        c.deck.assign(N, 0);
        c.indoor.assign(N, 0);
        c.sunken.assign(N, 0);
        c.built_era.assign(N, 0);
        blocked.assign(size_t(m) * m, 0);
        slope.assign(size_t(m) * m, 0);
        for (int y = 0; y < m; ++y)
            for (int x = 0; x < m; ++x) {
                int wet_cells = 0;
                for (int j = 0; j < COARSE; ++j)
                    for (int i = 0; i < COARSE; ++i) wet_cells += c.water[at(x * COARSE + i, y * COARSE + j)] != 0;
                blocked[size_t(y) * m + x] = wet_cells * 2 > COARSE * COARSE;
                auto g = [&](int xx, int yy) { return c.natural[at(std::clamp(xx, 0, n - 1), std::clamp(yy, 0, n - 1))]; };
                const int X = x * COARSE + COARSE / 2, Y = y * COARSE + COARSE / 2;
                const double gx = (g(X + COARSE, Y) - g(X - COARSE, Y)) / (2 * coarse), gy = (g(X, Y + COARSE) - g(X, Y - COARSE)) / (2 * coarse);
                slope[size_t(y) * m + x] = float(std::hypot(gx, gy));
            }
        // The founding: dry ground on the bank by the tidal head, a few metres above the water, with land around
        // it to grow on and the river close by for the first bridge.
        const vec2 head = reg.head - c.origin;
        vec2 down = reg.mouth - reg.head;
        axis = glm::length(down) > 1 ? glm::normalize(down) : vec2(1, 0);
        across = vec2(-axis.y, axis.x);
        double best = -1e18;
        c.founding = head;
        for (int k = 0; k < 6000; ++k) {
            const double a = k * 2.39996, d = std::sqrt(double(k)) * 20;
            const vec2 q = head + vec2(float(std::cos(a) * d), float(std::sin(a) * d));
            if (q.x < 300 || q.y < 300 || q.x > p.size - 300 || q.y > p.size - 300) continue;
            const size_t i = at(cx(q.x), cx(q.y));
            if (c.water[i] || c.natural[i] < 2.5) continue;
            double dry = 0, river = 1e9;
            for (int r = 0; r < 24; ++r) {
                const vec2 s2 = q + vec2(std::cos(r * 0.2618), std::sin(r * 0.2618)) * 400.f;
                const size_t j = at(cx(s2.x), cx(s2.y));
                dry += !c.water[j] && c.natural[j] > 2;
            }
            for (int r = 1; r <= 40 && river > 1e8; ++r)
                for (int a2 = 0; a2 < 16 && river > 1e8; ++a2) {
                    const vec2 s2 = q + vec2(std::cos(a2 * 0.3927), std::sin(a2 * 0.3927)) * float(r * 10.0);
                    if (c.water[at(cx(s2.x), cx(s2.y))] == 2) river = r * 10.0;
                }
            const double score = dry / 24 * 3 - std::min(river, 400.0) / 100 - d / 800 + (c.natural[i] < 15 ? 0.5 : 0);
            if (score > best) best = score, c.founding = q;
        }
        // The harbour: the sheltered water nearest the founding, downstream.
        c.harbour = c.founding;
        for (int k = 0; k < 12000; ++k) {
            const double a = k * 2.39996, d = std::sqrt(double(k)) * 15;
            const vec2 q = c.founding + vec2(float(std::cos(a) * d), float(std::sin(a) * d));
            if (q.x < 0 || q.y < 0 || q.x >= p.size || q.y >= p.size) continue;
            if (c.water[at(cx(q.x), cx(q.y))] == 1) { c.harbour = q; break; }
        }
    }

    // --- streets ---
    bool bridging = false;            // searches may cross water, at a bridge's price
    float cost(int x, int y) const {
        const size_t i = size_t(y) * m + x;
        if (blocked[i]) return bridging ? 40.f : -1.f;
        const int X = x * COARSE + COARSE / 2, Y = y * COARSE + COARSE / 2;
        double k = 1 + 400 * slope[i] * slope[i] + (c.natural[at(X, Y)] < 1.5 ? 3 : 0);
        if (c.street[at(X, Y)]) k *= 0.3;   // reuse what is there
        if (c.deck[at(X, Y)] == 2) return -1;
        return float(k);
    }
    // Cheapest path on the coarse grid from a point to the goal, or to any street when `to_any_street`.
    std::vector<vec2> path(vec2 from, vec2 goal, bool to_any_street, double limit) {
        const int sx = std::clamp(int(from.x / coarse), 0, m - 1), sy = std::clamp(int(from.y / coarse), 0, m - 1);
        const int gx = std::clamp(int(goal.x / coarse), 0, m - 1), gy = std::clamp(int(goal.y / coarse), 0, m - 1);
        if (blocked[size_t(sy) * m + sx] && !bridging) return {};
        Table best(m);
        using Item = std::pair<float, int>;
        std::priority_queue<Item, std::vector<Item>, std::greater<Item>> open;
        best.set(sy * m + sx, 0, -1);
        open.push({0, sy * m + sx});
        int end = -1;
        while (!open.empty()) {
            const auto [d, at_] = open.top();
            open.pop();
            if (d > best.cost(at_) + 1e-6) continue;
            const int x = at_ % m, y = at_ / m;
            if (d > limit) break;
            const vec2 here((x + 0.5f) * float(coarse), (y + 0.5f) * float(coarse));
            const bool street_here = d > 0 && c.street[this->at(x * COARSE + COARSE / 2, y * COARSE + COARSE / 2)] && glm::length(here - avoid) > 40 &&
                                     glm::length(here - from) > 24;
            if (to_any_street ? street_here : (x == gx && y == gy)) { end = at_; break; }
            for (int k = 0; k < 8; ++k) {
                static const int dx[8] = {1, -1, 0, 0, 1, 1, -1, -1}, dy[8] = {0, 0, 1, -1, 1, -1, 1, -1};
                const int nx = x + dx[k], ny = y + dy[k];
                if (nx < 0 || ny < 0 || nx >= m || ny >= m) continue;
                const float w = cost(nx, ny);
                if (w < 0) continue;
                const float nd = d + w * (k < 4 ? 1.f : 1.4142f);
                if (nd < best.cost(ny * m + nx)) best.set(ny * m + nx, nd, at_), open.push({nd, ny * m + nx});
            }
        }
        if (end < 0) return {};
        std::vector<vec2> out;
        for (int at_ = end; at_ >= 0; at_ = best.from(at_)) out.push_back(vec2((at_ % m + 0.5) * coarse, (at_ / m + 0.5) * coarse));
        std::reverse(out.begin(), out.end());
        // Pull the grid's zigzags straight where the straight way is as cheap, then round the corners off as a street
        // worn in by use.
        auto clear = [&](vec2 a, vec2 b) {
            const int steps = int(glm::length(b - a) / (coarse * 0.5)) + 1;
            double worst = 0;
            for (int s = 0; s <= steps; ++s) {
                const vec2 q = glm::mix(a, b, float(s) / steps);
                const int x = std::clamp(int(q.x / coarse), 0, m - 1), y = std::clamp(int(q.y / coarse), 0, m - 1);
                const float w = cost(x, y);
                if (w < 0) return false;
                worst = std::max(worst, double(w));
            }
            return worst < 6;
        };
        {
            std::vector<vec2> pulled{out.front()};
            size_t i = 0;
            while (i + 1 < out.size()) {
                size_t j = std::min(out.size() - 1, i + 14);
                while (j > i + 1 && !clear(out[i], out[j])) --j;
                pulled.push_back(out[j]);
                i = j;
            }
            out.swap(pulled);
        }
        for (int pass = 0; pass < 3 && out.size() > 2; ++pass) {
            std::vector<vec2> s{out.front()};
            for (size_t i = 0; i + 1 < out.size(); ++i) s.push_back(glm::mix(out[i], out[i + 1], 0.25f)), s.push_back(glm::mix(out[i], out[i + 1], 0.75f));
            s.push_back(out.back());
            out.swap(s);
        }
        return out;
    }
    // Cost table for one search.
    struct Table {
        std::vector<float> c;
        std::vector<int> f;
        explicit Table(int m) : c(size_t(m) * m, 1e30f), f(size_t(m) * m, -1) {}
        float cost(int i) const { return c[i]; }
        int from(int i) const { return f[i]; }
        void set(int i, float v, int from_) { c[i] = v, f[i] = from_; }
    };

    // Stamp a street along a polyline: cells within half its width become street, unless a wider one is there.
    // Plots it runs through lose those cells.
    void stamp(const std::vector<vec2>& line, Street kind, int era) {
        const double half = street_width(kind) / 2;
        const int r = int(std::ceil(half / cell));
        for (size_t i = 0; i + 1 < line.size(); ++i) {
            const vec2 a = line[i], b = line[i + 1];
            const double len = glm::length(b - a);
            for (double t = 0; t <= len; t += cell * 0.5) {
                const vec2 q = len > 0 ? a + (b - a) * float(t / len) : a;
                const int x0 = cx(q.x), y0 = cx(q.y);
                for (int y = y0 - r; y <= y0 + r; ++y)
                    for (int x = x0 - r; x <= x0 + r; ++x) {
                        if (!inside(x, y) || glm::length(pos(at(x, y)) - q) > half) continue;
                        const size_t k = at(x, y);
                        const bool over_water = c.water[k] != 0;
                        if (over_water && kind != Street::Bridge && !bridging) continue;
                        if (c.street[k] && street_width(Street(c.street[k])) >= street_width(kind) && kind != Street::Bridge) continue;
                        c.street[k] = uint8_t(over_water ? Street::Bridge : kind);
                        c.street_era[k] = uint8_t(era);
                        c.plot[k] = -1;
                        c.built_era[k] = 0;
                    }
            }
        }
    }

    vec2 land_near(vec2 q) {
        for (int k = 0; k < 400; ++k) {
            const double a = k * 2.39996, d = std::sqrt(double(k)) * 20;
            const vec2 s = q + vec2(std::cos(a), std::sin(a)) * float(d);
            if (inside(cx(s.x), cx(s.y)) && !c.water[at(cx(s.x), cx(s.y))] && s.x > 20 && s.y > 20 && s.x < p.size - 20 && s.y < p.size - 20) return s;
        }
        return q;
    }

    void roads(int era) {
        // Primary roads out of town: up the valley, down the shore, inland on this bank, and over the bridge.
        const vec2 dirs[4] = {-axis, axis, glm::dot(c.founding - vec2(float(p.size / 2)), across) >= 0 ? across : -across, vec2(0)};
        const Street rank = era <= 2 ? Street::Street : Street::Main;
        for (int k = 0; k < 3; ++k) {
            const double bend = (rnd(era * 10 + k, 1) - 0.5) * 0.5;
            const vec2 d = glm::normalize(dirs[k] * float(std::cos(bend)) + vec2(-dirs[k].y, dirs[k].x) * float(std::sin(bend)));
            const vec2 gate = land_near(c.founding + d * float(reach[era]));
            const vec2 from = gates[k].empty() ? c.founding : gates[k].back();
            auto line = path(from, gate, false, 1e9);
            if (!line.empty()) stamp(line, rank, era);
            gates[k].push_back(gate);
        }
        if (era == 1) {
            // The first bridge: across the narrowest water near the founding.
            const vec2 side = glm::dot(c.founding - vec2(float(p.size / 2)), across) >= 0 ? -across : across;
            vec2 best_a = c.founding, best_b = c.founding;
            double shortest = 1e18;
            for (int s = -20; s <= 20; ++s) {
                const vec2 a = c.founding + axis * float(s * 15.0);
                if (c.water[at(cx(a.x), cx(a.y))]) continue;
                // Walk over to the water, across it, and stop on the far bank.
                double start = -1;
                for (int k = 1; k < 400; ++k) {
                    const vec2 b = a + side * float(k * 5.0);
                    if (!inside(cx(b.x), cx(b.y))) break;
                    const bool wet = c.water[at(cx(b.x), cx(b.y))] != 0;
                    if (wet && start < 0) start = k * 5.0;
                    if (!wet && start >= 0) {
                        if (k * 5.0 - start < shortest) shortest = k * 5.0 - start, best_a = a + side * float(start - 5), best_b = b;
                        break;
                    }
                }
            }
            stamp({best_a, best_b}, Street::Bridge, era);
            const vec2 gate = land_near(best_b + side * float(reach[era]));
            auto line = path(best_b, gate, false, 1e9);
            if (!line.empty()) stamp(line, rank, era);
            gates[3].push_back(gate);
            auto join = path(c.founding, best_a, false, 1e9);
            if (!join.empty()) stamp(join, rank, era);
        } else if (!gates[3].empty()) {
            const vec2 d = glm::normalize(gates[3].back() - c.founding);
            const vec2 gate = land_near(c.founding + d * float(reach[era]));
            auto line = path(gates[3].back(), gate, false, 1e9);
            if (!line.empty()) stamp(line, rank, era);
            gates[3].push_back(gate);
        }
    }

    // Lanes and streets filling the new ring: points scattered over it, each joined to the nearest street.
    void infill_streets(int era, double spacing, Street kind) {
        const double inner = era > 1 ? reach[era - 1] * 0.85 : 0, outer = reach[era];
        const int k = int(std::ceil(outer * 2 / spacing));
        for (int j = 0; j < k; ++j)
            for (int i = 0; i < k; ++i) {
                const vec2 q = c.founding + vec2(float((i - k / 2 + rnd(era, j * k + i)) * spacing), float((j - k / 2 + rnd(era + 99, j * k + i)) * spacing));
                const double d = glm::length(q - c.founding) * (1 + 0.18 * value_noise(q.x / 300, q.y / 300, p.seed + 5));
                if (d < inner || d > outer || !inside(cx(q.x), cx(q.y)) || c.water[at(cx(q.x), cx(q.y))] || c.street[at(cx(q.x), cx(q.y))]) continue;
                auto line = path(q, q, true, spacing * 4);
                if (line.size() < 2) continue;
                stamp(line, kind, era);
                // Old towns are a web, not a tree: most new streets join a second street the other way.
                if (rnd(era * 13, j * k + i) < 0.7) {
                    avoid = line.back();
                    auto other = path(q, q, true, spacing * 3);
                    avoid = vec2(-1e9f);
                    if (other.size() >= 2) stamp(other, kind, era);
                }
            }
    }

    // Distance from every raster cell to the nearest street, for plot depth and building footprints.
    void measure_streets() {
        const size_t N = size_t(n) * n;
        to_street.assign(N, 1e9f);
        std::queue<size_t> q;
        for (size_t i = 0; i < N; ++i)
            if (c.street[i]) to_street[i] = 0, q.push(i);
        while (!q.empty()) {
            const size_t i = q.front();
            q.pop();
            const int x = int(i % n), y = int(i / n);
            for (int k = 0; k < 4; ++k) {
                static const int dx[4] = {1, -1, 0, 0}, dy[4] = {0, 0, 1, -1};
                const int nx = x + dx[k], ny = y + dy[k];
                if (!inside(nx, ny)) continue;
                const size_t j = at(nx, ny);
                if (to_street[j] <= to_street[i] + float(cell)) continue;
                to_street[j] = to_street[i] + float(cell);
                if (to_street[j] < 120) q.push(j);
            }
        }
    }

    double value_at(vec2 q, int era) const {
        return std::clamp(1 - glm::length(q - c.founding) / reach[std::max(era, 4)], 0.0, 1.0);
    }

    // Plots: seeds along the street fronts of unplotted land in the ring, a plot wide; each grows back from its
    // front until it meets its neighbours or the depth a plot can have. Narrow and deep near the centre.
    void plots(int era, Style style, double narrow, double wide, double depth) {
        measure_streets();
        const size_t N = size_t(n) * n;
        auto open = [&](size_t i) {
            if (c.water[i] || c.street[i] || c.plot[i] >= 0 || c.deck[i] == 2) return false;
            const vec2 q = pos(i);
            const double d = glm::length(q - c.founding) * (1 + 0.18 * value_noise(q.x / 300, q.y / 300, p.seed + 5));
            return d <= reach[era] && q.x > 4 && q.y > 4 && q.x < p.size - 4 && q.y < p.size - 4;
        };
        std::vector<size_t> front;
        for (size_t i = 0; i < N; ++i)
            if (open(i) && to_street[i] <= float(cell) + 0.01f) front.push_back(i);
        std::sort(front.begin(), front.end(), [&](size_t a, size_t b) { return mix(p.seed + era, a) < mix(p.seed + era, b); });
        // Seeds at least a plot's width apart, through a coarse hash of taken places.
        std::map<std::pair<int, int>, std::vector<vec2>> taken;
        std::vector<size_t> seeds;
        std::vector<double> widths;
        for (size_t i : front) {
            const vec2 q = pos(i);
            const double w = glm::mix(narrow, wide, 1 - value_at(q, era)) * (0.8 + 0.4 * rnd(era * 7, i));
            const int gx = int(q.x / 32), gy = int(q.y / 32);
            bool clear = true;
            for (int y = gy - 1; y <= gy + 1 && clear; ++y)
                for (int x = gx - 1; x <= gx + 1 && clear; ++x) {
                    auto it = taken.find({x, y});
                    if (it == taken.end()) continue;
                    for (const vec2& s : it->second) clear &= glm::length(s - q) >= w * 0.9;
                }
            if (!clear) continue;
            taken[{gx, gy}].push_back(q);
            seeds.push_back(i);
            widths.push_back(w);
        }
        std::queue<size_t> q;
        const int first = int(c.plots.size());
        for (size_t s = 0; s < seeds.size(); ++s) {
            Plot pl;
            pl.id = first + int(s);
            pl.era = era;
            pl.style = style;
            c.plots.push_back(pl);
            c.plot[seeds[s]] = pl.id;
            q.push(seeds[s]);
        }
        while (!q.empty()) {
            const size_t i = q.front();
            q.pop();
            const int x = int(i % n), y = int(i / n);
            for (int k = 0; k < 4; ++k) {
                static const int dx[4] = {1, -1, 0, 0}, dy[4] = {0, 0, 1, -1};
                const int nx = x + dx[k], ny = y + dy[k];
                if (!inside(nx, ny)) continue;
                const size_t j = at(nx, ny);
                if (!open(j) || to_street[j] > depth) continue;
                c.plot[j] = c.plot[i];
                q.push(j);
            }
        }
        for (int id = first; id < int(c.plots.size()); ++id) c.era_plots[era] += 1;
    }

    // What stands on each plot: the front part up to a building's depth, the back a yard; rebuilt plots keep their
    // place but take the era's depth and style.
    void build_on(int era) {
        measure_streets();
        const size_t N = size_t(n) * n;
        for (size_t i = 0; i < N; ++i) {
            const int id = c.plot[i];
            if (id < 0) continue;
            Plot& pl = c.plots[id];
            if (pl.destroyed && pl.ruined) { c.built_era[i] = 0; continue; }
            const double deep = pl.style == Style::Panel ? 1e9 : pl.style == Style::Tenement ? 18 : pl.style == Style::Warehouse ? 30 : 13;
            const int last = pl.rebuilt.empty() ? pl.era : pl.rebuilt.back().first;
            if (pl.style == Style::Panel) {
                // A slab set back from its lot's edges.
                c.built_era[i] = to_street[i] > 10 && to_street[i] < 26 ? uint8_t(last) : 0;
            } else {
                c.built_era[i] = to_street[i] <= deep ? uint8_t(last) : 0;
            }
            (void)era;
        }
    }

    // A street cut through a plot leaves pieces: the largest stays the plot, the others become plots of their own if
    // big enough to build on, else open ground.
    void split_plots() {
        const size_t N = size_t(n) * n;
        std::vector<char> seen(N, 0);
        std::vector<size_t> biggest(c.plots.size(), 0);
        std::vector<std::vector<size_t>> pieces;
        std::vector<int> owner;
        for (size_t s = 0; s < N; ++s) {
            if (seen[s] || c.plot[s] < 0) continue;
            const int id = c.plot[s];
            std::vector<size_t> part{s}, todo{s};
            seen[s] = 1;
            while (!todo.empty()) {
                const size_t i = todo.back();
                todo.pop_back();
                const int x = int(i % n), y = int(i / n);
                for (int d = 0; d < 4; ++d) {
                    static const int dx[4] = {1, -1, 0, 0}, dy[4] = {0, 0, 1, -1};
                    const int nx = x + dx[d], ny = y + dy[d];
                    if (!inside(nx, ny)) continue;
                    const size_t j = at(nx, ny);
                    if (!seen[j] && c.plot[j] == id) seen[j] = 1, todo.push_back(j), part.push_back(j);
                }
            }
            biggest[id] = std::max(biggest[id], part.size());
            pieces.push_back(std::move(part));
            owner.push_back(id);
        }
        std::vector<char> kept(c.plots.size(), 0);
        const size_t smallest = size_t(40 / (cell * cell));
        for (size_t k = 0; k < pieces.size(); ++k) {
            const int id = owner[k];
            if (pieces[k].size() == biggest[id] && !kept[id]) { kept[id] = 1; continue; }
            if (pieces[k].size() < smallest) {
                for (size_t i : pieces[k]) c.plot[i] = -1, c.built_era[i] = 0;
                continue;
            }
            Plot piece = c.plots[id];
            piece.id = int(c.plots.size());
            for (size_t i : pieces[k]) c.plot[i] = piece.id;
            c.plots.push_back(piece);
            kept.push_back(1);
        }
    }

    // Back land cut off from every street by later streets and pylons is joined to the plot in front of it.
    void join_landlocked() {
        const size_t N = size_t(n) * n;
        std::vector<char> access(c.plots.size(), 0);
        for (size_t i = 0; i < N; ++i) {
            const int id = c.plot[i];
            if (id < 0) continue;
            const int x = int(i % n), y = int(i / n);
            for (int d = 0; d < 4; ++d) {
                static const int dx[4] = {1, -1, 0, 0}, dy[4] = {0, 0, 1, -1};
                if (inside(x + dx[d], y + dy[d]) && c.street[at(x + dx[d], y + dy[d])]) access[id] = 1;
            }
        }
        for (int round = 0; round < 400; ++round) {
            bool changed = false;
            for (size_t i = 0; i < N; ++i) {
                const int id = c.plot[i];
                if (id < 0 || access[id]) continue;
                const int x = int(i % n), y = int(i / n);
                for (int d = 0; d < 4; ++d) {
                    static const int dx[4] = {1, -1, 0, 0}, dy[4] = {0, 0, 1, -1};
                    if (!inside(x + dx[d], y + dy[d])) continue;
                    const int other = c.plot[at(x + dx[d], y + dy[d])];
                    if (other >= 0 && access[other]) { c.plot[i] = other; changed = true; break; }
                }
            }
            if (!changed) break;
        }
        for (size_t i = 0; i < N; ++i)
            if (c.plot[i] >= 0 && !access[c.plot[i]]) c.plot[i] = -1, c.built_era[i] = 0;
    }

    void summarise() {
        split_plots();
        join_landlocked();
        measure_streets();
        const size_t N = size_t(n) * n;
        std::vector<double> fx(c.plots.size(), 0), fy(c.plots.size(), 0), fk(c.plots.size(), 0), area(c.plots.size(), 0);
        std::vector<uint8_t> faces(c.plots.size(), 0);
        for (size_t i = 0; i < N; ++i) {
            const int id = c.plot[i];
            if (id < 0) continue;
            area[id] += cell * cell;
            const int x = int(i % n), y = int(i / n);
            for (int k = 0; k < 4; ++k) {
                static const int dx[4] = {1, -1, 0, 0}, dy[4] = {0, 0, 1, -1};
                const int nx = x + dx[k], ny = y + dy[k];
                if (!inside(nx, ny)) continue;
                const uint8_t s = c.street[at(nx, ny)];
                if (!s) continue;
                fx[id] += (i % n + 0.5) * cell, fy[id] += (i / n + 0.5) * cell, fk[id] += 1;
                if (street_width(Street(s)) > street_width(Street(faces[id]))) faces[id] = s;
                break;
            }
        }
        for (Plot& pl : c.plots) {
            pl.area = float(area[pl.id]);
            pl.frontage = float(fk[pl.id] * cell);
            pl.faces = Street(faces[pl.id]);
            if (fk[pl.id] > 0) pl.front = vec2(float(fx[pl.id] / fk[pl.id]), float(fy[pl.id] / fk[pl.id]));
            const size_t f = at(cx(pl.front.x), cx(pl.front.y));
            pl.ground_now = c.ground[f];
        }
    }

    // --- the ground rises ---
    void flood_silt(int era) {
        const size_t N = size_t(n) * n;
        for (size_t i = 0; i < N; ++i)
            if (!c.water[i] && c.natural[i] < 5 && c.built_era[i] == 0) c.ground[i] += 0.25f;
        (void)era;
    }
    // After the great flood the town raises its low streets and builds on the new level; some old lanes are left
    // where they were, and become sunken lanes reached by stairs.
    void raise_low_town(int era) {
        const size_t N = size_t(n) * n;
        std::vector<char> spared(N, 0);
        for (size_t i = 0; i < N; ++i) {
            if (c.natural[i] > 4.5 || c.water[i]) continue;
            const vec2 q = pos(i);
            if (glm::length(q - c.founding) > reach[era]) continue;
            const bool old_lane = c.street[i] == uint8_t(Street::Lane) && c.street_era[i] <= 2;
            if (old_lane && value_noise(q.x / 90, q.y / 90, p.seed + 31) > 0.25) { spared[i] = 1; continue; }
            c.ground[i] += 2.6f;
        }
        for (size_t i = 0; i < N; ++i) c.sunken[i] = spared[i];
    }
    void rubble(const std::vector<char>& hit) {
        for (size_t i = 0; i < hit.size(); ++i)
            if (hit[i] && !c.sunken[i]) c.ground[i] += c.street[i] ? 1.1f : 2.6f;
    }

    // --- war ---
    void war(int era) {
        // Bombardment falls on what matters: the bridge, the harbour, the station, the centre, and wide around.
        const int blasts = 9 + int(rnd(era, 1) * 6);
        std::vector<vec2> targets = {c.founding, c.harbour};
        if (!gates[0].empty()) targets.push_back(gates[0][std::min<size_t>(2, gates[0].size() - 1)]);
        for (int b = 0; b < blasts; ++b) {
            const vec2 base = targets[size_t(b) % targets.size()];
            const double a = rnd(era * 3, b) * 6.2832, d = (b < 3 ? 0.15 : 0.6) * reach[4] * std::sqrt(rnd(era * 5, b));
            c.blasts.push_back(base + vec2(std::cos(a), std::sin(a)) * float(d));
        }
        const size_t N = size_t(n) * n;
        std::vector<char> hit(N, 0);
        std::vector<double> radius(c.blasts.size());
        for (size_t b = 0; b < c.blasts.size(); ++b) radius[b] = 60 + 140 * rnd(era * 11, b);
        for (Plot& pl : c.plots) {
            double worst = 0;
            for (size_t b = 0; b < c.blasts.size(); ++b) worst = std::max(worst, 1 - glm::length(pl.front - c.blasts[b]) / radius[b]);
            if (worst > 0.4 || (worst > 0 && rnd(pl.id, 77) < worst * 1.4)) pl.destroyed = true, pl.ruined = true;
        }
        for (size_t i = 0; i < N; ++i) {
            const int id = c.plot[i];
            const vec2 q = pos(i);
            bool near = false;
            for (size_t b = 0; b < c.blasts.size() && !near; ++b) near = glm::length(q - c.blasts[b]) < radius[b] * 0.8;
            hit[i] = (id >= 0 && c.plots[id].destroyed) || (near && c.street[i]);
        }
        rubble(hit);
    }

    // --- mass housing on the ruins and beyond ---
    void mass_housing(int era) {
        const size_t N = size_t(n) * n;
        // Large cleared areas: the ruined plots joined into one, cut by a planned grid of avenues on the river's
        // axis, then each piece a panel-block lot.
        std::vector<char> cleared(N, 0);
        for (size_t i = 0; i < N; ++i) {
            const int id = c.plot[i];
            cleared[i] = id >= 0 && c.plots[id].destroyed && c.plots[id].ruined;
        }
        std::vector<int> part(N, -1);
        std::vector<size_t> sizes;
        for (size_t s = 0; s < N; ++s) {
            if (!cleared[s] || part[s] >= 0) continue;
            std::vector<size_t> todo{s};
            part[s] = int(sizes.size());
            size_t k = 0;
            while (!todo.empty()) {
                const size_t i = todo.back();
                todo.pop_back();
                ++k;
                const int x = int(i % n), y = int(i / n);
                for (int d = 0; d < 4; ++d) {
                    static const int dx[4] = {1, -1, 0, 0}, dy[4] = {0, 0, 1, -1};
                    const int nx = x + dx[d], ny = y + dy[d];
                    if (!inside(nx, ny)) continue;
                    const size_t j = at(nx, ny);
                    if (cleared[j] && part[j] < 0) part[j] = part[s], todo.push_back(j);
                }
            }
            sizes.push_back(k);
        }
        const size_t large = size_t(9000 / (cell * cell));
        std::vector<char> estate(N, 0);
        for (size_t i = 0; i < N; ++i)
            if (part[i] >= 0 && sizes[size_t(part[i])] >= large) estate[i] = 1;
        // The avenue grid through the estates and across the new outer ring.
        const double spacing = 170;
        for (int line = -30; line <= 30; ++line)
            for (int dir = 0; dir < 2; ++dir) {
                const vec2 d = dir ? axis : across, o = dir ? across : axis;
                std::vector<vec2> segment;
                auto flush = [&]() { if (segment.size() > 1) stamp(segment, Street::Avenue, era); segment.clear(); };
                for (double t = -p.size; t <= p.size; t += 8) {
                    const vec2 q = c.founding + o * float(line * spacing) + d * float(t);
                    if (!inside(cx(q.x), cx(q.y))) { flush(); continue; }
                    const size_t i = at(cx(q.x), cx(q.y));
                    const double r = glm::length(q - c.founding);
                    const vec2 rel = q - c.founding;
                    const double sector = value_noise(std::atan2(rel.y, rel.x) * 1.6 + 7, 0.5, p.seed + 61);
                    const bool want = estate[i] || (r > reach[5] && r < reach[era] && !c.water[i] && c.plot[i] < 0 && sector > 0.15);
                    if (want && !c.water[i]) segment.push_back(q); else flush();
                }
                flush();
            }
        // Estate lots: what is left of the cleared ground between avenues, in pieces no longer than a slab block.
        for (size_t i = 0; i < N; ++i)
            if (estate[i] && !c.street[i]) c.plot[i] = -1;
        for (Plot& pl : c.plots)
            if (pl.destroyed && pl.ruined) {
                // Smaller ruins: rebuilt one by one, or left.
                const bool rebuilt = rnd(pl.id, 91) < 0.55;
                if (rebuilt) pl.ruined = false, pl.rebuilt.push_back({era, Style::Infill}), pl.style = Style::Infill;
            }
        plots_estate(era);
        // The new outer ring: panel estates where the avenues went, ordinary streets and houses elsewhere.
        infill_streets(era, 120, Street::Street);
        plots(era, Style::Panel, 45, 80, 40);
    }
    void plots_estate(int era) {
        measure_streets();
        const size_t N = size_t(n) * n;
        std::vector<char> seen(N, 0);
        for (size_t s = 0; s < N; ++s) {
            if (seen[s] || c.plot[s] >= 0 || c.street[s] || c.water[s]) continue;
            const vec2 q0 = pos(s);
            if (glm::length(q0 - c.founding) > reach[5]) continue;
            // Only ground that was a ruin becomes an estate lot.
            bool ruin_ground = c.ground[s] - c.natural[s] > 2;
            if (!ruin_ground) continue;
            std::vector<size_t> part{s}, todo{s};
            seen[s] = 1;
            while (!todo.empty()) {
                const size_t i = todo.back();
                todo.pop_back();
                const int x = int(i % n), y = int(i / n);
                for (int d = 0; d < 4; ++d) {
                    static const int dx[4] = {1, -1, 0, 0}, dy[4] = {0, 0, 1, -1};
                    const int nx = x + dx[d], ny = y + dy[d];
                    if (!inside(nx, ny)) continue;
                    const size_t j = at(nx, ny);
                    if (!seen[j] && c.plot[j] < 0 && !c.street[j] && !c.water[j] && c.ground[j] - c.natural[j] > 2) seen[j] = 1, todo.push_back(j), part.push_back(j);
                }
            }
            if (part.size() * cell * cell < 1500) continue;
            Plot pl;
            pl.id = int(c.plots.size());
            pl.era = era;
            pl.style = Style::Panel;
            for (size_t i : part) c.plot[i] = pl.id;
            c.plots.push_back(pl);
            c.era_plots[era] += 1;
        }
    }

    // --- the upper city: its own grid, pylons, the deck, light wells ---
    void upper_city(int era) {
        c.deck_angle = std::atan2(axis.y, axis.x) + 0.31;
        const vec2 u(float(std::cos(c.deck_angle)), float(std::sin(c.deck_angle))), v(-u.y, u.x);
        const double span = 160;
        const vec2 centre = c.founding + axis * 250.f;   // towards the harbour
        const size_t N = size_t(n) * n;
        // Deck panels: grid squares near the centre, more of them closer in, irregular at the edge.
        for (size_t i = 0; i < N; ++i) {
            const vec2 q = pos(i) - centre;
            const double gu = std::floor(glm::dot(q, u) / span), gv = std::floor(glm::dot(q, v) / span);
            const vec2 mid = centre + u * float((gu + 0.5) * span) + v * float((gv + 0.5) * span);
            const double r = glm::length(mid - centre);
            const double keep = 1 - r / 1050 + 0.35 * value_noise(gu * 0.7, gv * 0.7, p.seed + 41);
            if (keep > 0.3) c.deck[i] = 1;
        }
        // Light wells over the widest open places under the deck: squares, quays, the bridgehead.
        std::vector<vec2> candidates = {c.founding, c.harbour};
        for (int k = 0; k < 40; ++k) {
            const vec2 q = centre + vec2(float((rnd(era, k) - 0.5) * 1800), float((rnd(era + 1, k) - 0.5) * 1800));
            candidates.push_back(q);
        }
        for (const vec2& q : candidates) {
            if (c.wells.size() >= 7 || !inside(cx(q.x), cx(q.y)) || c.deck[at(cx(q.x), cx(q.y))] != 1) continue;
            bool apart = true;
            for (auto& w : c.wells) apart &= glm::length(w.centre - q) > 260;
            if (!apart) continue;
            c.wells.push_back({q, float(35 + 35 * rnd(era * 9, c.wells.size()))});
        }
        for (size_t i = 0; i < N; ++i)
            for (auto& w : c.wells)
                if (glm::length(pos(i) - w.centre) < w.radius) c.deck[i] = 3;
        // Pylons at the grid's corners under the deck, never in water or a light well; each takes a 22 m square
        // out of whatever plot stands there.
        for (int gu = -12; gu <= 12; ++gu)
            for (int gv = -12; gv <= 12; ++gv) {
                const vec2 q = centre + u * float(gu * span) + v * float(gv * span);
                if (!inside(cx(q.x), cx(q.y))) continue;
                const size_t i = at(cx(q.x), cx(q.y));
                if (c.deck[i] != 1 || c.water[i]) continue;
                bool clear = true;
                for (auto& w : c.wells) clear &= glm::length(w.centre - q) > w.radius + 20;
                if (!clear) continue;
                // A pylon never stands in a main street; shift it along its grid line off the carriageway.
                vec2 at_ = q;
                for (int k = 0; k < 6 && c.street[at(cx(at_.x), cx(at_.y))] && street_width(Street(c.street[at(cx(at_.x), cx(at_.y))])) >= 12; ++k) at_ += u * 8.f;
                if (!inside(cx(at_.x), cx(at_.y)) || c.water[at(cx(at_.x), cx(at_.y))]) continue;
                c.pylons.push_back(at_);
                for (int y = cx(at_.y) - 5; y <= cx(at_.y) + 5; ++y)
                    for (int x = cx(at_.x) - 5; x <= cx(at_.x) + 5; ++x) {
                        if (!inside(x, y)) continue;
                        const size_t k = at(x, y);
                        if (c.street[k]) continue;   // streets run on past a pylon's foot
                        if (c.plot[k] >= 0) c.plots[c.plot[k]].pylon = true;
                        c.plot[k] = -1;
                        c.built_era[k] = 0;
                        c.deck[k] = 2;
                    }
            }
        // Plots mostly under the deck lose their light.
        std::vector<int> under(c.plots.size(), 0), all(c.plots.size(), 0);
        for (size_t i = 0; i < N; ++i)
            if (c.plot[i] >= 0) ++all[c.plot[i]], under[c.plot[i]] += c.deck[i] == 1;
        for (Plot& pl : c.plots) pl.under_deck = all[pl.id] && under[pl.id] * 2 > all[pl.id];
    }

    // --- indoors: passages through blocks, roofed courtyards, enclosed bridges ---
    void indoors() {
        measure_streets();
        const size_t N = size_t(n) * n;
        // Blocks: land between streets that holds plots.
        std::vector<int> block(N, -1);
        int blocks = 0;
        for (size_t s = 0; s < N; ++s) {
            if (block[s] >= 0 || c.plot[s] < 0) continue;
            std::vector<size_t> cells{s}, todo{s};
            block[s] = blocks;
            while (!todo.empty()) {
                const size_t i = todo.back();
                todo.pop_back();
                const int x = int(i % n), y = int(i / n);
                for (int d = 0; d < 4; ++d) {
                    static const int dx[4] = {1, -1, 0, 0}, dy[4] = {0, 0, 1, -1};
                    const int nx = x + dx[d], ny = y + dy[d];
                    if (!inside(nx, ny)) continue;
                    const size_t j = at(nx, ny);
                    if (block[j] < 0 && c.plot[j] >= 0) block[j] = blocks, todo.push_back(j), cells.push_back(j);
                }
            }
            // A passage through old blocks big enough to need one: from one street front to the farthest other.
            const int founded = c.plots[c.plot[s]].era;
            const double area = cells.size() * cell * cell;
            const bool covered = c.deck[s] == 1;
            if (founded <= 4 && area > 3500 && rnd(blocks, 5) < (covered ? 0.9 : 0.6)) passage(cells, blocks);
            ++blocks;
        }
        // Roofed courtyards in tenement-age and later plots, more under the deck.
        for (size_t i = 0; i < N; ++i) {
            const int id = c.plot[i];
            if (id < 0 || c.built_era[i] || c.indoor[i]) continue;
            const Plot& pl = c.plots[id];
            const int last = pl.rebuilt.empty() ? pl.era : pl.rebuilt.back().first;
            if (last >= 4 && pl.area < 900 && rnd(id, 13) < (pl.under_deck ? 0.6 : 0.35)) c.indoor[i] = 2, c.plots[id].courtyard_roof = true;
        }
        // Enclosed bridges over narrow streets, between plots facing each other.
        for (size_t i = 0; i < N && c.bridges.size() < 80; i += 97) {
            const uint8_t s = c.street[i];
            if (s != uint8_t(Street::Lane) && s != uint8_t(Street::Street)) continue;
            const int x = int(i % n), y = int(i / n);
            for (int dir = 0; dir < 2; ++dir) {
                const int dx = dir ? 0 : 1, dy = dir ? 1 : 0;
                int a = -1, b = -1, ka = 0, kb = 0;
                for (int k = 1; k < 8 && a < 0; ++k) if (inside(x - dx * k, y - dy * k) && c.plot[at(x - dx * k, y - dy * k)] >= 0) a = c.plot[at(x - dx * k, y - dy * k)], ka = k;
                for (int k = 1; k < 8 && b < 0; ++k) if (inside(x + dx * k, y + dy * k) && c.plot[at(x + dx * k, y + dy * k)] >= 0) b = c.plot[at(x + dx * k, y + dy * k)], kb = k;
                if (a < 0 || b < 0 || a == b || (ka + kb) * cell > 12) continue;
                const int last = std::max(c.plots[a].era, c.plots[b].era);
                if (last < 2 || rnd(i, 17) > 0.25) continue;
                c.bridges.push_back({pos(at(x - dx * ka, y - dy * ka)), pos(at(x + dx * kb, y + dy * kb)), a, b, std::max(4, last)});
                break;
            }
        }
    }
    void passage(const std::vector<size_t>& cells, int salt) {
        std::vector<size_t> front;
        for (size_t i : cells)
            if (to_street[i] <= float(cell) + 0.01f) front.push_back(i);
        if (front.size() < 10) return;
        const size_t a = front[size_t(rnd(salt, 3) * front.size()) % front.size()];
        size_t b = a;
        double far = 0;
        for (size_t i : front) {
            const double d = glm::length(pos(i) - pos(a));
            if (d > far) far = d, b = i;
        }
        if (far < 40 || far > 220) return;
        // Shortest way through the block's cells.
        std::map<size_t, size_t> from;
        std::vector<char> in(size_t(n) * n, 0);
        for (size_t i : cells) in[i] = 1;
        std::queue<size_t> q;
        q.push(a);
        from[a] = a;
        while (!q.empty() && !from.count(b)) {
            const size_t i = q.front();
            q.pop();
            const int x = int(i % n), y = int(i / n);
            for (int d = 0; d < 4; ++d) {
                static const int dx[4] = {1, -1, 0, 0}, dy[4] = {0, 0, 1, -1};
                const int nx = x + dx[d], ny = y + dy[d];
                if (!inside(nx, ny)) continue;
                const size_t j = at(nx, ny);
                if (in[j] && !from.count(j)) from[j] = i, q.push(j);
            }
        }
        if (!from.count(b)) return;
        Passage ps;
        std::vector<int> through;
        for (size_t i = b;; i = from[i]) {
            c.indoor[i] = 1;
            ps.path.push_back(pos(i));
            const int id = c.plot[i];
            if (id >= 0 && (through.empty() || through.back() != id)) through.push_back(id);
            if (i == a) break;
        }
        std::sort(through.begin(), through.end());
        through.erase(std::unique(through.begin(), through.end()), through.end());
        for (int id : through) ++c.plots[id].passages;
        ps.era = 0;
        for (int id : through) ps.era = std::max(ps.era, c.plots[id].era);
        // Thin the stored path to every fourth point.
        std::vector<vec2> thin;
        for (size_t k = 0; k < ps.path.size(); k += 4) thin.push_back(ps.path[k]);
        thin.push_back(ps.path.back());
        ps.path.swap(thin);
        c.passages.push_back(std::move(ps));
    }

    // One network: pieces of street that reach no other street (avenue stubs, quays cut by later work) are joined
    // to the main network by the cheapest way; scraps too small to matter go.
    void connect_networks(int era) {
        const size_t N = size_t(n) * n;
        for (int round = 0; round < 3; ++round) {
            std::vector<int> label(N, -1);
            std::vector<size_t> size_of, first;
            for (size_t s = 0; s < N; ++s) {
                if (!c.street[s] || label[s] >= 0) continue;
                const int id = int(size_of.size());
                std::vector<size_t> todo{s};
                label[s] = id;
                size_t k = 0, dry = s;
                bool found = false;
                while (!todo.empty()) {
                    const size_t i = todo.back();
                    todo.pop_back();
                    ++k;
                    // Start the joining street from a piece of this one that is not over water.
                    if (!found && !blocked[size_t(i / n / COARSE) * m + (i % n) / COARSE]) dry = i, found = true;
                    const int x = int(i % n), y = int(i / n);
                    for (int dy = -1; dy <= 1; ++dy)
                        for (int dx = -1; dx <= 1; ++dx)
                            if (inside(x + dx, y + dy) && c.street[at(x + dx, y + dy)] && label[at(x + dx, y + dy)] < 0)
                                label[at(x + dx, y + dy)] = id, todo.push_back(at(x + dx, y + dy));
                }
                size_of.push_back(k);
                first.push_back(dry);
            }
            if (size_of.size() <= 1) return;
            const int main = int(std::max_element(size_of.begin(), size_of.end()) - size_of.begin());
            std::vector<uint8_t> saved = c.street;
            for (size_t i = 0; i < N; ++i)
                if (label[i] >= 0 && label[i] != main) c.street[i] = 0;
            std::vector<std::vector<vec2>> joins;
            std::vector<int> scraps;
            for (int id = 0; id < int(size_of.size()); ++id) {
                if (id == main) continue;
                if (size_of[id] * cell * cell < 300) { scraps.push_back(id); continue; }
                const vec2 from = pos(first[id]);
                bridging = true;   // a piece across the water gets a bridge of its own
                auto line = path(from, from, true, 1e7);
                bridging = false;
                if (line.size() >= 2) joins.push_back(line);
            }
            c.street = saved;
            for (size_t i = 0; i < N; ++i)
                if (label[i] >= 0 && std::find(scraps.begin(), scraps.end(), label[i]) != scraps.end()) c.street[i] = 0;
            bridging = true;
            for (auto& line : joins) stamp(line, Street::Street, era);
            bridging = false;
        }
    }

    // Sunken lanes: stairs where they meet the raised streets.
    void stairs() {
        const size_t N = size_t(n) * n;
        std::vector<char> seen(N, 0);
        for (size_t s = 0; s < N; ++s) {
            if (!c.sunken[s] || !c.street[s] || seen[s]) continue;
            std::vector<size_t> todo{s}, part;
            seen[s] = 1;
            int made = 0;
            while (!todo.empty()) {
                const size_t i = todo.back();
                todo.pop_back();
                part.push_back(i);
                const int x = int(i % n), y = int(i / n);
                for (int d = 0; d < 4; ++d) {
                    static const int dx[4] = {1, -1, 0, 0}, dy[4] = {0, 0, 1, -1};
                    const int nx = x + dx[d], ny = y + dy[d];
                    if (!inside(nx, ny)) continue;
                    const size_t j = at(nx, ny);
                    if (!c.street[j]) continue;
                    if (c.sunken[j] && !seen[j]) { seen[j] = 1, todo.push_back(j); continue; }
                    if (!c.sunken[j] && made < 6 && c.ground[j] - c.ground[i] > 1) {
                        c.stairs.push_back({pos(j), c.ground[j] - c.ground[i]});
                        ++made;
                    }
                }
            }
            // A lane left low with no way up to the raised streets was filled in after all.
            if (!made)
                for (size_t i : part) c.sunken[i] = 0, c.ground[i] += 2.6f;
        }
        for (size_t i = 0; i < N; ++i)
            if (!c.street[i]) c.sunken[i] = 0;
    }
};

}  // namespace

City build(const Region& region, const Params& p) {
    City c;
    Builder b(region, c, p);
    b.setup();
    // Era 1: the crossing and the harbour village.
    b.roads(1);
    b.infill_streets(1, 70, Street::Lane);
    b.plots(1, Style::Timber, 6, 10, 34);
    // Era 2: the walled merchant town, its quays and warehouses.
    b.roads(2);
    b.infill_streets(2, 80, Street::Lane);
    {
        // Quays along the water within the town.
        b.measure_streets();
        const size_t N = size_t(c.n) * c.n;
        for (size_t i = 0; i < N; ++i) {
            if (c.water[i] || c.street[i]) continue;
            const glm::vec2 q = b.pos(i);
            if (glm::length(q - c.founding) > b.reach[2]) continue;
            const int x = int(i % c.n), y = int(i / c.n);
            bool shore = false;
            for (int dy = -6; dy <= 6 && !shore; ++dy)
                for (int dx = -6; dx <= 6 && !shore; ++dx)
                    shore = b.inside(x + dx, y + dy) && c.water[b.at(x + dx, y + dy)] == 1;
            if (shore) c.street[i] = uint8_t(Street::Quay), c.street_era[i] = 2, c.plot[i] = -1;
        }
    }
    b.plots(2, Style::Merchant, 6, 12, 38);
    // The wall: a ring at the town's edge, kept as a line until the boulevards take it.
    for (int k = 0; k < 96; ++k) {
        const double a = k * 6.2832 / 96;
        const double r = b.reach[2] * (1 + 0.1 * value_noise(std::cos(a) * 3, std::sin(a) * 3, p.seed + 9));
        b.wall.push_back(c.founding + glm::vec2(float(std::cos(a) * r), float(std::sin(a) * r)));
    }
    b.flood_silt(2);
    b.build_on(2);
    // Era 3: the baroque age: rebuilding the richest plots, squares, growth.
    for (Plot& pl : c.plots)
        if (pl.era <= 2 && b.value_at(pl.front, 3) > 0.45 && b.rnd(pl.id, 31) < 0.35) pl.rebuilt.push_back({3, Style::Baroque}), pl.style = Style::Baroque;
    b.roads(3);
    b.infill_streets(3, 90, Street::Street);
    b.plots(3, Style::Baroque, 9, 16, 40);
    b.flood_silt(3);
    b.build_on(3);
    // Era 4: the industrial age: the wall becomes a boulevard, boulevards cut to the bridge and the station,
    // tenements, the great flood and the raising of the low town.
    {
        std::vector<glm::vec2> ring = b.wall;
        ring.push_back(ring.front());
        std::vector<glm::vec2> land;
        auto flush = [&]() { if (land.size() > 1) b.stamp(land, Street::Boulevard, 4); land.clear(); };
        for (auto& q : ring) {
            if (b.inside(b.cx(q.x), b.cx(q.y)) && !c.water[b.at(b.cx(q.x), b.cx(q.y))]) land.push_back(q); else flush();
        }
        flush();
        for (int k = 0; k < 3; ++k)
            if (!b.gates[k].empty()) {
                const glm::vec2 to = b.gates[k][std::min<size_t>(2, b.gates[k].size() - 1)];
                std::vector<glm::vec2> straight;
                for (int s = 0; s <= 40; ++s) {
                    const glm::vec2 q = glm::mix(c.founding, to, s / 40.f);
                    if (c.water[b.at(b.cx(q.x), b.cx(q.y))]) { if (straight.size() > 1) b.stamp(straight, Street::Boulevard, 4); straight.clear(); continue; }
                    straight.push_back(q);
                }
                if (straight.size() > 1) b.stamp(straight, Street::Boulevard, 4);
            }
        // The railway up the valley to a station at the edge of the old town.
        const glm::vec2 station = b.land_near(c.founding - b.axis * float(b.reach[3]));
        const glm::vec2 out = b.land_near(c.founding - b.axis * float(p.size * 0.48));
        auto line = b.path(out, station, false, 1e9);
        if (!line.empty()) b.stamp(line, Street::Rail, 4);
    }
    for (Plot& pl : c.plots)
        if (pl.era <= 3 && b.value_at(pl.front, 4) > 0.3 && b.rnd(pl.id, 41) < 0.3) pl.rebuilt.push_back({4, Style::Tenement}), pl.style = Style::Tenement;
    b.roads(4);
    b.infill_streets(4, 110, Street::Street);
    b.raise_low_town(4);
    b.plots(4, Style::Tenement, 12, 22, 42);
    b.build_on(4);
    // Era 5: the war.
    b.summarise();
    b.war(5);
    b.build_on(5);
    // Era 6: mass housing and heavy industry.
    b.mass_housing(6);
    b.roads(6);
    b.infill_streets(6, 150, Street::Avenue);
    b.connect_networks(6);
    b.flood_silt(6);
    b.build_on(6);
    // Era 7: decline.
    b.summarise();
    for (Plot& pl : c.plots) {
        if (pl.ruined) continue;
        const double low = pl.ground_now < 5 ? 0.2 : 0;
        const double chance = 0.1 + low + (pl.style == Style::Panel ? 0.05 : 0) + (pl.destroyed ? 0.15 : 0);
        if (b.rnd(pl.id, 71) < chance) pl.abandoned = true;
    }
    // Era 8: the upper city.
    b.upper_city(8);
    b.connect_networks(8);
    b.build_on(8);
    b.indoors();
    b.stairs();
    b.summarise();
    // Storeys by style and place.
    for (Plot& pl : c.plots) {
        static const int base[] = {0, 2, 3, 4, 4, 5, 10, 4, 2};
        pl.storeys = base[int(pl.style)] + int(b.value_at(pl.front, 4) * 2 * b.rnd(pl.id, 51) + 0.5) - (pl.under_deck && pl.style != Style::Panel ? 1 : 0);
        pl.storeys = std::max(1, pl.storeys);
        const size_t f = b.at(b.cx(pl.front.x), b.cx(pl.front.y));
        pl.ground_founded = c.natural[f];
        pl.sunken = pl.era <= 3 && pl.ground_now - pl.ground_founded > 1.5 && !pl.destroyed;
    }
    return c;
}

uint64_t City::digest() const {
    uint64_t h = 1469598103934665603ull;
    auto add = [&](const void* d, size_t bytes) {
        auto b = static_cast<const unsigned char*>(d);
        for (size_t i = 0; i < bytes; ++i) h = (h ^ b[i]) * 1099511628211ull;
    };
    add(plot.data(), plot.size() * 4);
    add(street.data(), street.size());
    add(ground.data(), ground.size() * 4);
    add(deck.data(), deck.size());
    add(indoor.data(), indoor.size());
    for (auto& p : plots) add(&p.storeys, 4), add(&p.style, 1);
    return h;
}

}  // namespace city
