#include "terrain_identity.h"
#include "tectonics/regional.h"
#include "noise.h"
#include "tectonics/output.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <queue>
#include <sstream>

namespace tectonics {
using glm::dvec2;
using glm::dvec3;

namespace {
constexpr double SECONDS_PER_YEAR = 3.15576e7;

dvec3 east_at(const dvec3& d) {
    dvec3 e = glm::cross(d, dvec3(0, 1, 0));
    return glm::length(e) > 1e-9 ? glm::normalize(e) : dvec3(1, 0, 0);
}
double latitude_of(const dvec3& d) { return std::asin(std::clamp(d.y, -1.0, 1.0)) * 57.29577951308232; }

// The planet's fields at any direction: a Gaussian blend over the cell and two rings around it.
struct Sampler {
    const Tectonics& t;
    double sigma;
    explicit Sampler(const Tectonics& tt) : t(tt), sigma(tt.grid.spacing * 0.5) {}
    template <class F> double operator()(const dvec3& d, F field) const {
        const Grid& g = t.grid;
        const int c = g.cell(d);
        int near[64], k = 0;
        near[k++] = c;
        const int32_t* a = g.neighbours(c);
        for (int i = 0; i < 8; ++i)
            if (a[i] >= 0) near[k++] = a[i];
        const int first = k;
        for (int j = 1; j < first; ++j) {
            const int32_t* b = g.neighbours(near[j]);
            for (int i = 0; i < 8 && k < 64; ++i) {
                if (b[i] < 0) continue;
                bool seen = false;
                for (int m = 0; m < k && !seen; ++m) seen = near[m] == b[i];
                if (!seen) near[k++] = b[i];
            }
        }
        double s = 0, w = 0;
        for (int i = 0; i < k; ++i) {
            const double x = angle(d, g.dir[near[i]]) / sigma, f = std::exp(-x * x);
            s += f * field(near[i]), w += f;
        }
        return s / w;
    }
};
}  // namespace

glm::dvec3 Region::direction(double x, double y) const {
    const double half = params.n * params.cell * 0.5;
    return glm::normalize(centre * radius + east * (x - half) + north * (y - half));
}

// --- the site ---
Site choose_site(const Tectonics& t) {
    const Grid& g = t.grid;
    const size_t n = g.size();
    const double R = t.params.radius();
    std::vector<char> sea(n, 0);
    for (size_t c = 0; c < n; ++c) sea[c] = t.water_kind[c] == uint8_t(Water::Sea);
    // Upstream structure: donors, drained length.
    std::vector<std::vector<int>> donors(n);
    for (size_t c = 0; c < n; ++c)
        if (t.receiver[c] >= 0) donors[t.receiver[c]].push_back(int(c));
    std::vector<double> longest(n, 0);
    {
        std::vector<int> left(n, 0), ready;
        for (size_t c = 0; c < n; ++c) left[c] = int(donors[c].size());
        for (size_t c = 0; c < n; ++c)
            if (!left[c]) ready.push_back(int(c));
        while (!ready.empty()) {
            const int c = ready.back();
            ready.pop_back();
            const int r = t.receiver[c];
            if (r < 0) continue;
            longest[r] = std::max(longest[r], longest[c] + angle(g.dir[c], g.dir[r]) * R);
            if (--left[r] == 0) ready.push_back(r);
        }
    }
    std::vector<float> land_rain;
    for (size_t c = 0; c < n; ++c)
        if (!sea[c]) land_rain.push_back(t.precipitation[c]);
    std::sort(land_rain.begin(), land_rain.end());
    const float wet = land_rain.empty() ? 0 : land_rain[land_rain.size() * 7 / 10];

    struct Candidate { Site s; bool parts[6]; double score; };
    std::vector<Candidate> all;
    for (size_t c = 0; c < n; ++c) {
        const auto coast = Coast(t.coast[c]);
        if (coast != Coast::Estuary && coast != Coast::Delta) continue;
        Candidate k{};
        Site& s = k.s;
        s.cell = int(c);
        const dvec3 d = g.dir[c];
        s.latitude = latitude_of(d);
        s.rainfall = t.precipitation[c];
        s.discharge = t.discharge[c];
        s.river_km = longest[c];
        s.westerly = t.wind_east[c] > 0.3f;
        const dvec3 e = east_at(d), w = e * double(t.wind_east[c]) + glm::cross(e, d) * double(t.wind_north[c]);
        int open = 0;
        for (int i = 1; i <= 6; ++i) open += sea[g.cell(d - w * (i * g.spacing))];
        s.exposed = open >= 3;
        double age = 0, mountain = 0;
        int k8 = 0;
        const int32_t* nb = g.neighbours(int(c));
        for (int i = -1; i < 8; ++i) {
            const int m = i < 0 ? int(c) : nb[i];
            if (m < 0 || sea[m]) continue;
            age += t.orogen_age[m], mountain += t.orogen[m], ++k8;
        }
        if (k8) age /= k8, mountain /= k8;
        s.old_land = age > 150 || mountain < 400;
        // The nearest young range in the basin upstream.
        s.range_km = 1e9;
        std::vector<int> todo{int(c)};
        while (!todo.empty()) {
            const int m = todo.back();
            todo.pop_back();
            if (t.orogen_age[m] < 80 && t.orogen[m] > 1500) {
                const double km = angle(d, g.dir[m]) * R;
                if (km < s.range_km) s.range_km = km;
                s.range_height = std::max(s.range_height, double(t.elevation_tectonic[m]));
            }
            for (int u : donors[m]) todo.push_back(u);
        }
        const double lat = std::abs(s.latitude);
        k.parts[0] = lat >= 45 && lat <= 60;
        k.parts[1] = s.westerly && s.exposed;
        k.parts[2] = s.rainfall >= wet;
        k.parts[3] = s.river_km >= 1000;
        k.parts[4] = s.range_km >= 600 && s.range_km < 1e8;
        k.parts[5] = s.old_land;
        // A great navigable river suits a harbour capital; the largest rivers on the planet are too big to bridge.
        k.score = std::exp(-std::pow(std::log(std::max(s.discharge, 1.0) / 3000.0), 2) / 2) * (coast == Coast::Estuary ? 1.5 : 1.0);
        all.push_back(k);
    }
    static const char* names[6] = {"latitude 45-60", "facing the westerlies", "wet", "long river", "distant young range", "old land"};
    Site best;
    std::vector<std::string> relaxed;
    for (int keep = 6; keep >= 0 && best.cell < 0; --keep) {
        double top = -1;
        for (auto& k : all) {
            bool ok = true;
            for (int i = 0; i < keep; ++i) ok &= k.parts[i];
            if (ok && k.score > top) top = k.score, best = k.s;
        }
        if (best.cell < 0 && keep > 0) relaxed.push_back(names[keep - 1]);
    }
    best.relaxed = relaxed;
    if (best.cell < 0) return best;
    // The main river, mouth first: always the donor that brings the most water.
    for (int at = best.cell; at >= 0;) {
        best.river.push_back(at);
        int up = -1;
        for (int u : donors[at])
            if (!sea[u] && (up < 0 || t.discharge[u] > t.discharge[up])) up = u;
        at = up;
        if (best.river.size() > 4000) break;
    }
    return best;
}

// --- the tile ---
static Region build_at(const Tectonics& t, const RegionParams& p, const Site& site, double shift);

Region build_region(const Tectonics& t, const RegionParams& p) {
    const Site site = choose_site(t);
    // A great river's valley drowns far inland; if the tidal limit falls beyond the tile, move the tile up the river
    // until the head and the river above it are inside.
    Region r;
    for (int attempt = 0; attempt < 4; ++attempt) {
        r = build_at(t, p, site, attempt * 0.3 * p.n * p.cell);
        r.attempts = attempt + 1;
        if (site.cell < 0 || r.head_inside) break;
    }
    r.parent_id = yd::terrain::ground_id(t.params.seed,t.elevation);
    return r;
}

static Region build_at(const Tectonics& t, const RegionParams& p, const Site& site, double shift) {
    Region r;
    r.params = p;
    r.site = site;
    r.radius = t.params.radius() * 1000;
    const int N = p.n;
    const double L = N * p.cell, dx = p.cell;
    const size_t cells = size_t(N) * N;
    if (r.site.cell < 0) return r;
    const Grid& g = t.grid;
    Sampler sample(t);

    // The coast where the river meets the sea, between the mouth cell and the sea cell it drains to.
    const dvec3 mouth_dir = g.dir[r.site.cell], sea_dir = g.dir[t.receiver[r.site.cell]];
    dvec3 coast = mouth_dir;
    {
        double lo = 0, hi = 1;
        auto at = [&](double f) { return glm::normalize(glm::mix(mouth_dir, sea_dir, f)); };
        for (int i = 0; i < 40; ++i) {
            const double mid = (lo + hi) / 2;
            if (sample(at(mid), [&](int c) { return t.water_kind[c] == uint8_t(Water::Sea) ? 1.0 : 0.0; }) < 0.5) lo = mid; else hi = mid;
        }
        coast = at(lo);
    }
    // The tile: centred a little upstream of the coast, so the estuary and the land around it both fit.
    const dvec3 upstream = r.site.river.size() > 1 ? g.dir[r.site.river[1]] : mouth_dir;
    dvec3 inland = upstream - coast * glm::dot(upstream, coast);
    inland = glm::length(inland) > 1e-12 ? glm::normalize(inland) : east_at(coast);
    r.centre = glm::normalize(coast * r.radius + inland * (0.22 * L + shift));
    r.east = east_at(r.centre);
    r.north = glm::cross(r.east, r.centre);
    auto local = [&](const dvec3& d) {   // a direction to metres in the tile
        const dvec3 v = d * r.radius - r.centre * r.radius;
        return dvec2(glm::dot(v, r.east) + L / 2, glm::dot(v, r.north) + L / 2);
    };

    // The planet's fields on a lattice every 500 m, then bilinear onto the tile.
    const int M = int(std::ceil(L / 500.0)) + 1;
    std::vector<double> lat_ground(size_t(M) * M), lat_rain(size_t(M) * M), lat_sea(size_t(M) * M);
    std::vector<int> lat_rock(size_t(M) * M);
    for (int j = 0; j < M; ++j)
        for (int i = 0; i < M; ++i) {
            const dvec3 d = r.direction(i * 500.0, j * 500.0);
            lat_ground[size_t(j) * M + i] = sample(d, [&](int c) { return double(t.elevation[c]); });
            lat_rain[size_t(j) * M + i] = sample(d, [&](int c) { return double(t.precipitation[c]); });
            lat_sea[size_t(j) * M + i] = sample(d, [&](int c) { return t.water_kind[c] == uint8_t(Water::Sea) ? 1.0 : 0.0; });
            lat_rock[size_t(j) * M + i] = t.rock_top[g.cell(d)];
        }
    auto lattice = [&](const std::vector<double>& f, double x, double y) {
        const double u = std::clamp(x / 500.0, 0.0, M - 1.001), v = std::clamp(y / 500.0, 0.0, M - 1.001);
        const int i = int(u), j = int(v);
        const double a = u - i, b = v - j;
        auto F = [&](int ii, int jj) { return f[size_t(jj) * M + ii]; };
        return glm::mix(glm::mix(F(i, j), F(i + 1, j), a), glm::mix(F(i, j + 1), F(i + 1, j + 1), a), b);
    };

    // The planet's ground with the shore put where its sea cells say, a coastal plain rising inland and a shelf
    // falling away. The blend runs about 60 km from all sea to all land, so `inland` is roughly kilometres from the
    // shore, negative at sea; noise bends the shore into headlands and bays.
    const uint32_t shore_seed = uint32_t(t.params.seed * 2246822519u + 108);
    auto shore = [&](double px, double py) {
        return (0.5 - lattice(lat_sea, px, py) + 0.035 * fbm(dvec3(px / 6000.0, py / 6000.0, 1.7), 5, shore_seed)) * 60;
    };
    auto ground_at = [&](double px, double py) {
        const double inland = shore(px, py), b = lattice(lat_ground, px, py);
        return inland > 0 ? std::max(b, 1 + 2.5 * inland) : std::min(b, -3 + 2.0 * inland);
    };

    // The main river across the tile: the planet's cells are as wide as the tile, so its course inside comes from the
    // directions they give: it enters from the side its river comes from, meets the coast where the planet's does,
    // and meanders on the way.
    const dvec2 coast_at = local(coast);
    dvec2 from_inland = local(upstream) - coast_at;
    from_inland = glm::length(from_inland) > 1 ? glm::normalize(from_inland) : dvec2(1, 0);
    const double out = std::min({from_inland.x > 1e-6 ? (L - coast_at.x) / from_inland.x : 1e9, from_inland.x < -1e-6 ? -coast_at.x / from_inland.x : 1e9,
                                 from_inland.y > 1e-6 ? (L - coast_at.y) / from_inland.y : 1e9, from_inland.y < -1e-6 ? -coast_at.y / from_inland.y : 1e9});
    std::vector<dvec2> path = {coast_at + from_inland * (out + 2000), coast_at, coast_at - from_inland * 8000.0};
    std::vector<dvec2> fine;
    for (size_t i = 0; i + 1 < path.size(); ++i)
        for (int k = 0; k < 64; ++k) fine.push_back(glm::mix(path[i], path[i + 1], k / 64.0));
    fine.push_back(path.back());
    const uint32_t seed = uint32_t(t.params.seed * 2246822519u + 101);
    {
        std::vector<dvec2> bent(fine.size());
        double run = 0;
        for (size_t i = 0; i < fine.size(); ++i) {
            if (i) run += glm::length(fine[i] - fine[i - 1]);
            const dvec2 dir = glm::normalize(fine[std::min(i + 1, fine.size() - 1)] - fine[i ? i - 1 : 0] + dvec2(1e-9, 0));
            const dvec2 side(-dir.y, dir.x);
            bent[i] = fine[i] + side * (900 * fbm(dvec3(run / 9000.0, 0.5, 0.25), 3, seed));
        }
        fine.swap(bent);
    }
    for (const dvec2& q : fine)
        if (q.x >= 0 && q.y >= 0 && q.x < L && q.y < L) r.main_river.push_back(glm::vec2(q));

    // Ground: the planet's ground, detail by rock on land, and the main valley.
    r.ground.resize(cells);
    r.base.resize(cells);
    r.rock.resize(cells);
    std::vector<double> h(cells), rain(cells);
    static const double amplitude[] = {40, 140, 140, 110, 70, 90, 20};   // by Rock
    for (int y = 0; y < N; ++y)
        for (int x = 0; x < N; ++x) {
            const size_t c = r.at(x, y);
            const double px = (x + 0.5) * dx, py = (y + 0.5) * dx;
            const double inland = shore(px, py), b = ground_at(px, py);
            const int rk = lat_rock[size_t(std::clamp(int(py / 500 + 0.5), 0, M - 1)) * M + std::clamp(int(px / 500 + 0.5), 0, M - 1)];
            r.base[c] = float(b);
            r.rock[c] = uint8_t(rk);
            rain[c] = lattice(lat_rain, px, py);
            const dvec3 q(px / 7000.0, py / 7000.0, 0.37);
            const dvec3 warp(fbm(q * 0.7, 3, seed + 1), fbm(q * 0.7, 3, seed + 2), 0);
            const double hills = 0.55 * fbm(q + warp * 0.6, 6, seed + 3) + 0.45 * (ridged((q + warp * 0.4) * 2.2, 5, seed + 4) - 0.35);
            const double on_land = glm::smoothstep(-0.5, 3.0, inland);
            h[c] = b + amplitude[rk] * (0.25 + 0.75 * on_land) * hills * 2;
        }
    // Carve the main valley so the river starts where the planet says it runs: a floor that only ever falls from
    // where it enters to the sea, a few metres under the planet's ground, widening towards the coast.
    {
        std::vector<double> floor(fine.size());
        double lowest = 1e18;
        for (size_t i = 0; i < fine.size(); ++i) {
            const dvec2 q = glm::clamp(fine[i], dvec2(0), dvec2(L - 1));
            lowest = std::min(lowest, ground_at(q.x, q.y) - 6);
            floor[i] = lowest;
        }
        std::vector<double> best(cells, 1e18), bed(cells, 0);
        const int reach = int(std::ceil(2200 / dx));
        for (size_t i = 0; i < fine.size(); i += 2) {
            const dvec2 q = fine[i];
            if (q.x < -3000 || q.y < -3000 || q.x > L + 3000 || q.y > L + 3000) continue;
            const int cx = int(q.x / dx), cy = int(q.y / dx);
            for (int y = std::max(0, cy - reach); y <= std::min(N - 1, cy + reach); ++y)
                for (int x = std::max(0, cx - reach); x <= std::min(N - 1, cx + reach); ++x) {
                    const double d = glm::length(dvec2((x + 0.5) * dx, (y + 0.5) * dx) - q);
                    if (d < best[r.at(x, y)]) best[r.at(x, y)] = d, bed[r.at(x, y)] = floor[i];
                }
        }
        for (size_t c = 0; c < cells; ++c)
            if (best[c] < 1e17) {
                const double w = std::exp(-std::pow(best[c] / 900, 2));
                h[c] = glm::mix(h[c], std::min(h[c], bed[c]), w);
            }
    }
    // Where the river enters, and how much it brings: the planet's discharge at the mouth less the tile's own rain.
    // It enters a little inside the edge, and the edge next to it does not drain away, so the river stays in.
    int entry = -1;
    glm::vec2 entered{};
    const double inset = std::min(2000.0, L * 0.05);
    for (const glm::vec2& q : r.main_river) {
        if (q.x < inset || q.y < inset || q.x > L - inset || q.y > L - inset) continue;
        entry = int(r.at(int(q.x / dx), int(q.y / dx)));
        entered = q;
        break;
    }
    double own = 0;
    for (size_t c = 0; c < cells; ++c) own += rain[c] * 1e-3 * dx * dx / SECONDS_PER_YEAR;
    r.inflow = std::max(r.site.discharge * 0.5, r.site.discharge - own);

    // --- rivers and hillslopes at work ---
    const int off[8][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}, {1, 1}, {-1, 1}, {1, -1}, {-1, -1}};
    const double dist[8] = {dx, dx, dx, dx, dx * 1.41421356, dx * 1.41421356, dx * 1.41421356, dx * 1.41421356};
    std::vector<double> filled(cells), q(cells), qs(cells), sediment(cells, 0), eroded(cells, 0), length(cells, dx);
    std::vector<int32_t> receiver(cells, -1);
    std::vector<char> sea(cells, 0), edge(cells, 0);
    std::vector<size_t> stack;
    stack.reserve(cells);
    // The side the main river comes in from is upstream country: water there runs into the tile, never out of it.
    // Land on the other sides may drain off the tile.
    const double to_side[4] = {entered.x, L - entered.x, entered.y, L - entered.y};
    const int inland_side = int(std::min_element(to_side, to_side + 4) - to_side);
    for (int y = 0; y < N; ++y)
        for (int x = 0; x < N; ++x) {
            const bool side[4] = {x == 0, x == N - 1, y == 0, y == N - 1};
            bool border = false;
            for (int k = 0; k < 4; ++k) border |= side[k] && (k != inland_side || entry < 0);
            edge[r.at(x, y)] = border;
        }
    double eroded_volume = 0, deposited_volume = 0, exported = 0;
    const double area = dx * dx;
    std::vector<double> rough(cells);
    for (int y = 0; y < N; ++y)
        for (int x = 0; x < N; ++x) rough[r.at(x, y)] = 0.3 * noise(dvec3(x * 0.37, y * 0.37, 3.3), seed + 9);

    auto route = [&](double level) {
        // The sea: below sea level and joined to the tile's edge below sea level.
        std::fill(sea.begin(), sea.end(), 0);
        std::vector<size_t> todo;
        for (size_t c = 0; c < cells; ++c)
            if (edge[c] && h[c] < level) sea[c] = 1, todo.push_back(c);
        while (!todo.empty()) {
            const size_t c = todo.back();
            todo.pop_back();
            const int x = int(c % N), y = int(c / N);
            for (auto& o : off) {
                const int nx = x + o[0], ny = y + o[1];
                if (nx < 0 || ny < 0 || nx >= N || ny >= N) continue;
                const size_t m = r.at(nx, ny);
                if (!sea[m] && h[m] < level) sea[m] = 1, todo.push_back(m);
            }
        }
        using Item = std::pair<double, size_t>;
        std::priority_queue<Item, std::vector<Item>, std::greater<Item>> open;
        std::vector<char> done(cells, 0);
        std::vector<int32_t> parent(cells, -1);
        for (size_t c = 0; c < cells; ++c)
            if (sea[c] || edge[c]) filled[c] = sea[c] ? h[c] : h[c] + rough[c], done[c] = 1, open.push({filled[c], c});
        while (!open.empty()) {
            const auto [z, c] = open.top();
            open.pop();
            const int x = int(c % N), y = int(c / N);
            for (auto& o : off) {
                const int nx = x + o[0], ny = y + o[1];
                if (nx < 0 || ny < 0 || nx >= N || ny >= N) continue;
                const size_t m = r.at(nx, ny);
                if (done[m]) continue;
                done[m] = 1;
                parent[m] = int32_t(c);
                filled[m] = std::max(h[m] + rough[m], (sea[c] ? std::max(z, level) : z) + 1e-3);
                open.push({filled[m], m});
            }
        }
        for (size_t c = 0; c < cells; ++c) {
            receiver[c] = -1;
            if (sea[c] || edge[c]) continue;
            receiver[c] = parent[c];
            length[c] = parent[c] >= 0 && (size_t(parent[c]) % N != c % N) && (size_t(parent[c]) / N != c / N) ? dx * 1.41421356 : dx;
            const int x = int(c % N), y = int(c / N);
            double best = 0;
            for (int k = 0; k < 8; ++k) {
                const int nx = x + off[k][0], ny = y + off[k][1];   // border cells by the entry are routed too
                if (nx < 0 || ny < 0 || nx >= N || ny >= N) continue;
                const size_t m = r.at(nx, ny);
                if (filled[m] >= filled[c]) continue;
                const double s = (filled[c] - filled[m]) / dist[k];
                if (s > best) best = s, receiver[c] = int32_t(m), length[c] = dist[k];
            }
        }
        // Stack and discharge.
        std::vector<int> donors(cells + 1, 0);
        for (size_t c = 0; c < cells; ++c)
            if (receiver[c] >= 0) ++donors[size_t(receiver[c]) + 1];
        for (size_t c = 0; c < cells; ++c) donors[c + 1] += donors[c];
        std::vector<int32_t> list(cells);
        std::vector<int> fill_at(donors.begin(), donors.end() - 1);
        for (size_t c = 0; c < cells; ++c)
            if (receiver[c] >= 0) list[size_t(fill_at[receiver[c]]++)] = int32_t(c);
        stack.clear();
        std::vector<size_t> todo2;
        for (size_t root = 0; root < cells; ++root) {
            if (receiver[root] >= 0) continue;
            todo2.push_back(root);
            while (!todo2.empty()) {
                const size_t c = todo2.back();
                todo2.pop_back();
                stack.push_back(c);
                for (int k = donors[c]; k < donors[c + 1]; ++k) todo2.push_back(size_t(list[k]));
            }
        }
        for (size_t c = 0; c < cells; ++c) q[c] = std::max(30.0, rain[c]) * 1e-3 * area;
        if (entry >= 0) q[entry] += r.inflow * SECONDS_PER_YEAR;
        for (size_t i = cells; i-- > 0;) {
            const size_t c = stack[i];
            if (receiver[c] >= 0) q[receiver[c]] += q[c];
        }
    };

    auto step = [&](double level, double dt, bool cut) {
        route(level);
        // Which cells hold standing water is decided before anything is cut, so a channel cut this step is not
        // mistaken for a hollow and filled straight back in.
        std::vector<char> ponded(cells);
        for (size_t c = 0; c < cells; ++c) ponded[c] = !sea[c] && filled[c] > h[c] + rough[c] + 0.5;
        std::vector<double> lowered(cells, 0);
        if (cut)
            for (size_t c : stack) {
                const int rr = receiver[c];
                const double raised = h[c] + p.uplift * dt;
                if (rr < 0 || ponded[c]) { if (!sea[c] && !edge[c]) h[c] = raised; continue; }
                const double k = p.k * rock_info(Rock(sediment[c] > 2 ? uint8_t(Rock::Sediment) : r.rock[c])).erodibility;
                const double f = k * dt * std::pow(q[c], 0.5) / length[c];
                double next = std::max((raised + f * h[rr]) / (1 + f), h[rr]);
                lowered[c] = std::max(0.0, raised - next);
                h[c] = raised - lowered[c];
            }
        // Carry and lay down, upstream first.
        std::fill(qs.begin(), qs.end(), 0);
        for (size_t i = cells; i-- > 0;) {
            const size_t c = stack[i];
            const double from_sediment = std::min(lowered[c], sediment[c]);
            sediment[c] -= from_sediment;
            eroded[c] += lowered[c] - from_sediment;
            eroded_volume += (lowered[c] - from_sediment) * area;
            deposited_volume -= from_sediment * area;
            qs[c] += lowered[c] * area;
            const int rr = receiver[c];
            if (rr < 0) continue;
            double drop = 0;
            if (ponded[c]) drop = std::min(qs[c], std::max(0.0, filled[c] - h[c] - rough[c]) * area);
            else {
                const double slope = (h[c] - h[rr]) / length[c];
                if (slope < 4e-4) drop = std::min(0.05 * qs[c], std::max(0.0, h[rr] + 4e-4 * length[c] - h[c]) * area);
            }
            h[c] += drop / area, sediment[c] += drop / area, deposited_volume += drop;
            qs[rr] += qs[c] - drop;
        }
        // At the sea: a bay-head delta just below the water, then a gentle shelf; at the tile's land edge it leaves.
        std::vector<char> mark(cells, 0);
        for (size_t mouth = 0; mouth < cells; ++mouth) {
            if (receiver[mouth] >= 0 || qs[mouth] <= 0) continue;
            if (!sea[mouth]) { exported += qs[mouth]; continue; }
            double load = qs[mouth];
            using Near = std::pair<double, size_t>;
            std::priority_queue<Near, std::vector<Near>, std::greater<Near>> wave;
            std::vector<size_t> reached;
            wave.push({0, mouth});
            mark[mouth] = 1;
            const double mx = double(mouth % N), my = double(mouth / N);
            while (!wave.empty() && load > 0 && reached.size() < 200000) {
                const size_t c = wave.top().second;
                wave.pop();
                reached.push_back(c);
                const double far = std::hypot(double(c % N) - mx, double(c / N) - my) * dx;
                const double top = level - 1 - 0.002 * far;
                const double room = std::max(0.0, top - h[c]) * area, drop = std::min(load, room);
                h[c] += drop / area, sediment[c] += drop / area, deposited_volume += drop, load -= drop;
                const int x = int(c % N), y = int(c / N);
                for (auto& o : off) {
                    const int nx = x + o[0], ny = y + o[1];
                    if (nx < 0 || ny < 0 || nx >= N || ny >= N) continue;
                    const size_t m = r.at(nx, ny);
                    if (mark[m] || !sea[m]) continue;
                    mark[m] = 1;
                    wave.push({std::hypot(double(nx) - mx, double(ny) - my) * dx + 50 * std::max(0.0, level - h[m]), m});
                }
            }
            if (load > 0) exported += load;   // carried out of the tile by the sea
            for (size_t c : reached) mark[c] = 0;
            while (!wave.empty()) mark[wave.top().second] = 0, wave.pop();
        }
        // Hillslope creep, flux form so it moves ground without making or losing any; the edge holds still.
        const double k = p.diffusion * dt / (dx * dx);
        std::vector<double> flux(cells, 0);
        for (int y = 1; y < N - 1; ++y)
            for (int x = 1; x < N - 1; ++x) {
                const size_t c = r.at(x, y);
                const double lap = h[c - 1] + h[c + 1] + h[c - N] + h[c + N] - 4 * h[c];
                flux[c] = k * lap;
            }
        for (size_t c = 0; c < cells; ++c) h[c] += flux[c];
        // Valley sides fail where they stand steeper than a hillslope can: a channel cut fast becomes a V-shaped
        // valley, not a slot. Ground moves from the high side to the low side, so none is made or lost.
        const double limit = p.critical_slope * dx;
        for (int pass = 0; pass < 3; ++pass) {
            std::fill(flux.begin(), flux.end(), 0);
            for (int y = 1; y < N - 1; ++y)
                for (int x = 1; x < N - 1; ++x) {
                    const size_t c = r.at(x, y);
                    for (size_t m : {c + 1, c + size_t(N)}) {
                        const double d = h[c] - h[m];
                        if (std::abs(d) <= limit) continue;
                        const double move = 0.2 * (std::abs(d) - limit) * (d > 0 ? 1 : -1);
                        flux[c] -= move, flux[m] += move;
                    }
                }
            for (size_t c = 0; c < cells; ++c) h[c] += flux[c];
        }
    };

    const int long_steps = int(std::lround(p.years / p.step));
    for (int s = 0; s < long_steps; ++s) step(0, p.step, true);
    // The shelf beyond the tile reaches the low sea within a few kilometres, so the sea edge of the tile stands at it.
    for (size_t c = 0; c < cells; ++c)
        if (edge[c] && h[c] < 0) h[c] = std::min(h[c], p.low_sea - 1);
    const int ice_steps = int(std::lround(p.ice_years / p.ice_step));
    for (int s = 0; s < ice_steps; ++s) step(p.low_sea, p.ice_step, true);
    // Through the lowstand a great river swings from side to side across its valley and planes it off near its own
    // bed: the meander belt, some fifteen channel widths across. That broad cut floor is what the sea comes back
    // into, so estuaries are wide, not slots.
    {
        route(p.low_sea);
        std::vector<double> bed(cells, 1e18), reach(cells, 0);
        std::vector<int> from(cells, -1);
        std::queue<size_t> wave;
        for (size_t c = 0; c < cells; ++c) {
            const double flow = q[c] / SECONDS_PER_YEAR;
            if (sea[c] || edge[c] || flow < 100) continue;
            from[c] = int(c), bed[c] = h[c], reach[c] = std::min(4000.0, 7.5 * river_width(flow)), wave.push(c);
        }
        while (!wave.empty()) {
            const size_t c = wave.front();
            wave.pop();
            const size_t src = size_t(from[c]);
            const int x = int(c % N), y = int(c / N);
            for (int k = 0; k < 4; ++k) {
                const int nx = x + off[k][0], ny = y + off[k][1];
                if (nx < 1 || ny < 1 || nx >= N - 1 || ny >= N - 1) continue;
                const size_t m = r.at(nx, ny);
                if (from[m] >= 0) continue;
                const double d = std::hypot(double(nx) - double(src % N), double(ny) - double(src / N)) * dx;
                if (d > reach[src]) continue;
                from[m] = int(src);
                wave.push(m);
            }
        }
        double planed = 0;
        for (size_t c = 0; c < cells; ++c) {
            if (from[c] < 0 || sea[c]) continue;
            const size_t src = size_t(from[c]);
            const double d = std::hypot(double(c % N) - double(src % N), double(c / N) - double(src / N)) * dx;
            const double floor = h[src] + 1.5 + 4 * std::pow(d / std::max(reach[src], 1.0), 4);
            if (h[c] <= floor) continue;
            const double cut = h[c] - floor;
            const double from_sediment = std::min(cut, sediment[c]);
            sediment[c] -= from_sediment;
            eroded[c] += cut - from_sediment;
            eroded_volume += (cut - from_sediment) * area;
            deposited_volume -= from_sediment * area;
            planed += cut * area;
            h[c] = floor;
        }
        exported += planed;   // carried out across the exposed shelf
    }
    const int holocene_steps = int(std::lround(p.holocene_years / p.holocene_step));
    for (int s = 0; s < holocene_steps; ++s) step(0, p.holocene_step, true);
    route(0);

    // --- results ---
    r.discharge.resize(cells);
    r.sediment.resize(cells);
    r.eroded.resize(cells);
    r.water.resize(cells);
    r.receiver = receiver;
    for (size_t c = 0; c < cells; ++c) {
        r.ground[c] = float(h[c]);
        r.discharge[c] = float(q[c] / SECONDS_PER_YEAR);
        r.sediment[c] = float(sediment[c]);
        r.eroded[c] = float(eroded[c]);
        if (sea[c]) r.water[c] = uint8_t(Water::Sea);
        else if (filled[c] > h[c] + rough[c] + 1) r.water[c] = uint8_t(Water::Lake);
        else if (r.discharge[c] > 5) r.water[c] = uint8_t(Water::River);
        else r.water[c] = uint8_t(Water::Land);
        if (sediment[c] > 2 && !sea[c]) r.rock[c] = uint8_t(Rock::Sediment);
    }
    // Small hollows that hold water at this scale are ponds in the detail, not lakes: under a quarter of a square
    // kilometre they count as land.
    {
        std::vector<char> seen(cells, 0);
        const size_t smallest = size_t(250000 / area);
        for (size_t s0 = 0; s0 < cells; ++s0) {
            if (seen[s0] || r.water[s0] != uint8_t(Water::Lake)) continue;
            std::vector<size_t> part{s0}, todo{s0};
            seen[s0] = 1;
            while (!todo.empty()) {
                const size_t c = todo.back();
                todo.pop_back();
                const int x = int(c % N), y = int(c / N);
                for (int k = 0; k < 4; ++k) {
                    const int nx = x + off[k][0], ny = y + off[k][1];
                    if (nx < 0 || ny < 0 || nx >= N || ny >= N) continue;
                    const size_t m = r.at(nx, ny);
                    if (!seen[m] && r.water[m] == uint8_t(Water::Lake)) seen[m] = 1, todo.push_back(m), part.push_back(m);
                }
            }
            if (part.size() < smallest)
                for (size_t c : part) r.water[c] = uint8_t(Water::Land);
        }
    }
    r.eroded_volume = eroded_volume * 1e-9;
    r.deposited_volume = (deposited_volume + exported) * 1e-9;

    // The estuary: the tidal head is the first point of the main river's course, coming down from where it enters,
    // that lies in the sea; the mouth is where the water around opens out to the sea on all sides. Its length is
    // measured along the river's course between the two.
    if (entry >= 0 && !r.main_river.empty()) {
        auto cell_of = [&](glm::vec2 q) { return r.at(std::clamp(int(q.x / dx), 0, N - 1), std::clamp(int(q.y / dx), 0, N - 1)); };
        auto open_sea = [&](size_t c) {
            const int x = int(c % N), y = int(c / N), span = int(3000 / dx);
            int wet = 0, all = 0;
            for (int a = 0; a < 16; ++a) {
                const double phi = a * 3.14159265 / 8;
                const int sx = x + int(std::lround(std::cos(phi) * span)), sy = y + int(std::lround(std::sin(phi) * span));
                ++all;
                wet += sx < 0 || sy < 0 || sx >= N || sy >= N || sea[r.at(sx, sy)];
            }
            return wet * 4 >= all * 3;
        };
        size_t first = r.main_river.size();
        for (size_t i = 0; i < r.main_river.size(); ++i)
            if (sea[cell_of(r.main_river[i])]) { first = i; break; }
        if (first < r.main_river.size()) {
            size_t last = first;
            double run = 0;
            while (last + 1 < r.main_river.size() && !open_sea(cell_of(r.main_river[last]))) {
                run += glm::length(r.main_river[last + 1] - r.main_river[last]);
                ++last;
            }
            r.estuary_km = run / 1000;
            r.head = r.main_river[first];
            r.mouth = r.main_river[last];
            r.head_inside = first > 0;
        }
    }
    return r;
}

// G6 of Documentation/TerrainFormation.md.
std::vector<std::string> check_region(const Tectonics& t, const Region& r) {
    std::vector<std::string> fail;
    auto say = [&](auto... parts) {
        std::ostringstream o;
        (o << ... << parts);
        fail.push_back(o.str());
    };
    (void)t;
    if (r.site.cell < 0) { say("SITE none on the planet"); return fail; }
    for (auto& part : r.site.relaxed) say("SITE_RELAXED no estuary met: ", part);
    const int N = r.params.n;
    const size_t cells = size_t(N) * N;
    if (r.estuary_km < 3) say("ESTUARY ", r.estuary_km, " km of drowned valley, under 3");
    if (!r.head_inside) say("ESTUARY_HEAD the tidal limit is not in the tile: no river above it for the crossing");
    // The main river reaches the sea, and every land cell drains to the sea or off the tile.
    // Resolve each downstream path once. A visiting cell identifies a cycle,
    // including cycles that happen to pass through the edge of the tile.
    enum Route : uint8_t { Unknown, Visiting, Drains, Blocked };
    std::vector<Route> state(cells,Unknown);
    std::vector<size_t> path;
    size_t stuck=0;
    for (size_t c=0;c<cells;++c) {
        size_t at=c;
        path.clear();
        Route result=Blocked;
        while (at<cells) {
            if (r.water[at]==uint8_t(Water::Sea)) { result=Drains; break; }
            if (state[at]!=Unknown) { result=state[at]==Drains?Drains:Blocked; break; }
            state[at]=Visiting;
            path.push_back(at);
            if (r.receiver[at]<0) {
                const int x=int(at%N), y=int(at/N);
                if (x==0 || y==0 || x==N-1 || y==N-1) result=Drains;
                break;
            }
            at=size_t(r.receiver[at]);
        }
        for (auto index:path) state[index]=result;
        if (result==Blocked) ++stuck;
    }
    if (stuck) say("DRAINAGE ", stuck, " cells reach neither sea nor the tile's edge");
    const double balance = std::abs(r.eroded_volume - r.deposited_volume) / std::max(r.eroded_volume, 1e-12);
    if (balance > 1e-3) say("MASS_BALANCE eroded ", r.eroded_volume, " km3, laid down or carried off ", r.deposited_volume, " km3");
    // Detail must not change the big picture: 4 km blocks of the tile against the planet's ground.
    const int b = std::max(1, int(4000 / r.params.cell));
    double sum = 0, worst = 0;
    int blocks = 0;
    for (int by = 0; by + b <= N; by += b)
        for (int bx = 0; bx + b <= N; bx += b) {
            double g = 0, base = 0;
            for (int y = by; y < by + b; ++y)
                for (int x = bx; x < bx + b; ++x) g += r.ground[r.at(x, y)], base += r.base[r.at(x, y)];
            const double d = std::abs(g - base) / (b * b);
            sum += d, worst = std::max(worst, d), ++blocks;
        }
    if (blocks && sum / blocks > 120) say("CONTINUITY mean ", sum / blocks, " m between the tile and the planet's ground over 4 km blocks");
    if (worst > 450) say("CONTINUITY worst 4 km block ", worst, " m from the planet's ground");
    double top = -1e9;
    size_t land = 0;
    for (size_t c = 0; c < cells; ++c) top = std::max(top, double(r.ground[c])), land += r.water[c] != uint8_t(Water::Sea);
    if (land < cells / 5 || land > cells * 95 / 100) say("LAND share ", double(land) / cells, " of the tile");
    if (top > 2500) say("RELIEF ", top, " m on old land");
    return fail;
}

// --- .ydr: magic, version, seed, n, cell, centre, east, north, radius, mouth, head, then named fields ---
bool save_region(const Region& r, const std::string& path) {
    std::ofstream f(path, std::ios::binary);
    if (!f) return false;
    auto put = [&](const void* p, size_t n) { f.write(static_cast<const char*>(p), std::streamsize(n)); };
    const char magic[4] = {'Y', 'D', 'R', 0};
    put(magic, 4);
    const uint32_t version = 1, n = uint32_t(r.params.n);
    put(&version, 4);
    put(&n, 4);
    put(&r.params.cell, 8);
    for (const dvec3* v : {&r.centre, &r.east, &r.north}) put(v, 24);
    put(&r.radius, 8);
    put(&r.mouth, 8);
    put(&r.head, 8);
    struct Field { const char* name; uint8_t type; const void* data; size_t count; };
    const Field fields[] = {
        {"ground", 1, r.ground.data(), r.ground.size()},       {"base", 1, r.base.data(), r.base.size()},
        {"discharge", 1, r.discharge.data(), r.discharge.size()}, {"sediment", 1, r.sediment.data(), r.sediment.size()},
        {"eroded", 1, r.eroded.data(), r.eroded.size()},       {"receiver", 4, r.receiver.data(), r.receiver.size()},
        {"water", 2, r.water.data(), r.water.size()},          {"rock", 2, r.rock.data(), r.rock.size()},
    };
    const uint32_t count = uint32_t(std::size(fields)) + (r.parent_id ? 1u : 0u);
    put(&count, 4);
    for (auto& fl : fields) {
        char name[16] = {};
        std::strncpy(name, fl.name, 15);
        put(name, 16);
        const uint8_t pad[4] = {fl.type, 0, 0, 0};
        put(pad, 4);
        const uint64_t c = fl.count;
        put(&c, 8);
        put(fl.data, fl.count * (fl.type == 2 ? 1 : 4));
    }
    if (r.parent_id) {
        const char tag[16]="parent_height";
        const uint32_t type=2;
        const uint64_t size=8;
        put(tag,16); put(&type,4); put(&size,8); put(&r.parent_id,8);
    }
    f.flush();
    return bool(f);
}

std::string region_json(const Region& r, double seconds) {
    std::ostringstream o;
    o.setf(std::ios::fixed);
    o.precision(3);
    const Site& s = r.site;
    o << "{\"seconds\":" << seconds << ",\"n\":" << r.params.n << ",\"cell_m\":" << r.params.cell << ",\"site\":{\"cell\":" << s.cell
      << ",\"latitude\":" << s.latitude << ",\"rainfall_mm\":" << s.rainfall << ",\"discharge_m3_s\":" << s.discharge
      << ",\"river_km\":" << s.river_km << ",\"young_range_km\":" << (s.range_km < 1e8 ? s.range_km : -1) << ",\"young_range_m\":" << s.range_height
      << ",\"westerly\":" << (s.westerly ? "true" : "false") << ",\"exposed\":" << (s.exposed ? "true" : "false")
      << ",\"old_land\":" << (s.old_land ? "true" : "false") << ",\"relaxed\":[";
    for (size_t i = 0; i < s.relaxed.size(); ++i) o << (i ? "," : "") << "\"" << s.relaxed[i] << "\"";
    double top = -1e9, deep = 1e9;
    size_t land = 0;
    for (size_t c = 0; c < r.ground.size(); ++c) {
        top = std::max(top, double(r.ground[c])), deep = std::min(deep, double(r.ground[c]));
        land += r.water[c] != uint8_t(Water::Sea);
    }
    o << "]},\"tile\":{\"centre\":[" << r.centre.x << "," << r.centre.y << "," << r.centre.z << "],\"highest_m\":" << top
      << ",\"deepest_m\":" << deep << ",\"land_share\":" << double(land) / r.ground.size() << ",\"inflow_m3_s\":" << r.inflow
      << ",\"estuary_km\":" << r.estuary_km << ",\"head_inside\":" << (r.head_inside ? "true" : "false") << ",\"attempts\":" << r.attempts << ",\"mouth_m\":[" << r.mouth.x << "," << r.mouth.y << "],\"head_m\":[" << r.head.x
      << "," << r.head.y << "],\"eroded_km3\":" << r.eroded_volume << ",\"laid_down_or_carried_km3\":" << r.deposited_volume << "}}";
    return o.str();
}

std::vector<std::string> region_pictures(const Region& r, const std::string& folder) {
    std::filesystem::create_directories(folder);
    const int N = r.params.n, W = std::min(N, 1280);
    const double scale = double(N) / W;
    std::vector<std::string> out;
    auto ground = [&](int x, int y) { return double(r.ground[r.at(std::clamp(x, 0, N - 1), std::clamp(y, 0, N - 1))]); };
    auto save = [&](const char* name, auto colour) {
        std::vector<uint8_t> rgb(size_t(W) * W * 3);
        for (int j = 0; j < W; ++j)
            for (int i = 0; i < W; ++i) {
                const int x = int(i * scale), y = N - 1 - int(j * scale);   // north up
                const glm::dvec3 c = glm::clamp(colour(x, y), 0.0, 1.0);
                for (int k = 0; k < 3; ++k) rgb[(size_t(j) * W + i) * 3 + k] = uint8_t(std::lround(c[k] * 255));
            }
        const std::string path = folder + "/" + name + ".png";
        if (write_png(path, W, W, rgb)) out.push_back(path);
    };
    auto shade = [&](int x, int y) {
        const double s = r.params.cell * scale;
        const double gx = (ground(x + 1, y) - ground(x - 1, y)) / (2 * r.params.cell), gy = (ground(x, y + 1) - ground(x, y - 1)) / (2 * r.params.cell);
        (void)s;
        const glm::dvec3 n = glm::normalize(glm::dvec3(-gx * 3, -gy * 3, 1));
        return std::clamp(0.55 + 0.7 * glm::dot(n, glm::normalize(glm::dvec3(-1, 1, 1.4))), 0.25, 1.3);
    };
    save("region", [&](int x, int y) {
        const size_t c = r.at(x, y);
        const double e = r.ground[c];
        if (r.water[c] == uint8_t(Water::Sea)) {
            const double d = std::clamp(-e / 150, 0.0, 1.0);
            return glm::mix(glm::dvec3(0.42, 0.62, 0.66), glm::dvec3(0.08, 0.2, 0.36), d);
        }
        if (r.water[c] == uint8_t(Water::Lake)) return glm::dvec3(0.25, 0.48, 0.7);
        const double flow = std::log10(std::max(1.0, double(r.discharge[c])));
        glm::dvec3 land = e < 30 ? glm::mix(glm::dvec3(0.52, 0.6, 0.4), glm::dvec3(0.42, 0.55, 0.33), e / 30)
                                  : glm::mix(glm::dvec3(0.42, 0.55, 0.33), glm::dvec3(0.62, 0.56, 0.45), std::clamp((e - 30) / 600, 0.0, 1.0));
        if (r.sediment[c] > 2) land = glm::mix(land, glm::dvec3(0.7, 0.68, 0.55), 0.35);
        land *= shade(x, y);
        if (flow > 0.6) land = glm::mix(land, glm::dvec3(0.15, 0.35, 0.8), std::clamp((flow - 0.6) / 2.2, 0.35, 1.0));
        return land;
    });
    save("region_change", [&](int x, int y) {
        const size_t c = r.at(x, y);
        if (r.water[c] == uint8_t(Water::Sea)) return glm::dvec3(0.1, 0.15, 0.25);
        if (r.sediment[c] > 1) return glm::mix(glm::dvec3(0.95, 0.9, 0.7), glm::dvec3(0.85, 0.6, 0.1), std::clamp(r.sediment[c] / 40.0, 0.0, 1.0));
        return glm::mix(glm::dvec3(0.85, 0.85, 0.85), glm::dvec3(0.45, 0.1, 0.55), std::clamp(r.eroded[c] / 150.0, 0.0, 1.0)) * shade(x, y);
    });
    return out;
}

}  // namespace tectonics
