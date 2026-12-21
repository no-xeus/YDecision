#include "tectonics/plates.h"
#include "noise.h"
#include <algorithm>
#include <cmath>
#include <map>
#include <numeric>
#include <queue>
#include <thread>
#include <cstdio>
#include <cstdlib>

namespace tectonics {
using glm::dvec3;

namespace {

// Portable randomness: the same numbers on every compiler and library.
struct Random {
    uint64_t s;
    explicit Random(uint64_t seed) : s(seed * 0x9E3779B97F4A7C15ull + 0x632BE59BD9B4E019ull) {}
    uint64_t next() {
        uint64_t z = (s += 0x9E3779B97F4A7C15ull);
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
        return z ^ (z >> 31);
    }
    double uniform() { return double(next() >> 11) * 0x1.0p-53; }
    double range(double a, double b) { return a + (b - a) * uniform(); }
    dvec3 direction() {
        const double z = range(-1, 1), phi = range(0, 6.283185307179586), r = std::sqrt(1 - z * z);
        return {r * std::cos(phi), r * std::sin(phi), z};
    }
};

constexpr float NEVER = -1e9f;        // a time that never happened

// What a cell carries along with its plate.
struct Crust {
    float cont = 0;                   // 0 ocean floor .. 1 continent
    float born = 0;                   // Myr, when this crust formed (ocean floor) or was last reworked into continent
    float orogen = 0;                 // metres of mountain
    float raised = NEVER;             // Myr, last time it was raised
    float volc = 0;                   // metres of volcano
    float rift = NEVER;               // Myr, when a rift last ran through it
    uint8_t arc = 0;                  // last raised by a subduction arc rather than a collision
};

enum Kind : uint8_t { NONE, COLLIDE, SUBDUCT, ARC };

// Ocean floor depth from its age: the GDH1 plate model (Stein & Stein 1992), metres below the sea.
double ocean_depth(double age) {
    age = std::max(age, 0.0);
    return age < 20 ? 2600 + 365 * std::sqrt(age) : 5651 - 2473 * std::exp(-0.0278 * age);
}

template <class F> void parallel(size_t n, F f) {
    const unsigned workers = std::max(1u, std::min(8u, std::thread::hardware_concurrency()));
    std::vector<std::thread> pool;
    for (unsigned w = 0; w < workers; ++w)
        pool.emplace_back([&, w] { for (size_t i = n * w / workers; i < n * (w + 1) / workers; ++i) f(i); });
    for (auto& t : pool) t.join();
}

struct Sim {
    const Params& p;
    const Grid& g;
    Random rng;
    double R, t;
    std::vector<Plate> plates;
    std::vector<int16_t> plate;
    std::vector<Crust> crust;
    std::vector<uint8_t> kind;        // what happened to each cell in the last step
    std::vector<float> overlapped;    // Myr, the last time plates overlapped at each cell
    std::vector<Event> events;
    struct Contact { double first, last, area, step, slow = 1e9; };
    std::map<std::pair<int, int>, Contact> contacts;
    std::vector<dvec3> hotspots;

    Sim(const Params& params, const Grid& grid) : p(params), g(grid), rng(params.seed), R(params.radius()), t(params.start) {}

    double km(double radians) const { return radians * R; }
    int rings(double distance_km) const { return std::max(1, int(std::lround(distance_km / km(g.spacing)))); }
    double max_spin() const { return 100.0 / R; }        // 10 cm a year
    int add_plate(const dvec3& spin) {
        Plate pl;
        pl.spin = spin;
        pl.alive = true;
        pl.born = t;
        plates.push_back(pl);
        return int(plates.size() - 1);
    }
    void clamp_spin(Plate& pl) const {
        const double s = glm::length(pl.spin);
        if (s > max_spin()) pl.spin *= max_spin() / s;
    }
    void measure() {
        for (auto& pl : plates) pl.area = pl.continental = 0;
        for (size_t c = 0; c < g.size(); ++c) {
            if (plate[c] < 0) continue;
            plates[plate[c]].area += g.area[c];
            plates[plate[c]].continental += g.area[c] * (crust[c].cont > 0.5f);
        }
        for (auto& pl : plates) {
            if (pl.area > 0) pl.continental /= pl.area;
            pl.alive = pl.area > 0;
        }
    }
    dvec3 centroid(int k, bool continent_only = false) const {
        dvec3 s{};
        for (size_t c = 0; c < g.size(); ++c)
            if (plate[c] == k && (!continent_only || crust[c].cont > 0.5f)) s += g.dir[c] * g.area[c];
        return glm::length(s) > 1e-12 ? glm::normalize(s) : g.dir[0];
    }

    // --- the start: an assembled supercontinent with a seeded older history ---
    void begin() {
        const size_t n = g.size();
        plate.assign(n, -1);
        crust.assign(n, Crust{});
        kind.assign(n, NONE);
        overlapped.assign(n, NEVER);
        const dvec3 centre = rng.direction();
        const uint32_t seed = uint32_t(p.seed * 2654435761u);
        std::vector<double> shape(n);
        for (size_t c = 0; c < n; ++c) {
            const dvec3 d = g.dir[c];
            const dvec3 warp = d + 0.35 * dvec3(fbm(d * 1.7, 4, seed + 1), fbm(d * 1.7, 4, seed + 2), fbm(d * 1.7, 4, seed + 3));
            shape[c] = glm::dot(glm::normalize(warp), centre) + 0.22 * fbm(d * 3.1, 5, seed + 4);
        }
        // The threshold that puts the asked share of the sphere under continent.
        std::vector<size_t> order(n);
        std::iota(order.begin(), order.end(), 0);
        std::sort(order.begin(), order.end(), [&](size_t a, size_t b) { return shape[a] > shape[b] || (shape[a] == shape[b] && a < b); });
        double covered = 0, threshold = shape[order.back()];
        for (size_t c : order) {
            covered += g.area[c];
            if (covered >= p.continent) { threshold = shape[c]; break; }
        }
        // Cratons: ancient cores, and between them old sutures worn down since they formed.
        std::vector<dvec3> cratons;
        std::vector<double> craton_age;
        for (int tries = 0; cratons.size() < 7 && tries < 4000; ++tries) {
            const size_t c = size_t(rng.uniform() * n) % n;
            if (shape[c] < threshold + 0.08) continue;
            bool apart = true;
            for (auto& k : cratons) apart &= angle(k, g.dir[c]) > 1400 / R;
            if (!apart) continue;
            cratons.push_back(g.dir[c]);
            craton_age.push_back(-rng.range(2500, 3600));
        }
        // When each pair of neighbouring cratons was welded: one recent assembly, the others older.
        std::map<std::pair<int, int>, double> welded;
        auto weld = [&](int a, int b) {
            const std::pair<int, int> key{std::min(a, b), std::max(a, b)};
            auto it = welded.find(key);
            if (it != welded.end()) return it->second;
            const double when = welded.empty() ? p.start - rng.range(15, 40) : p.start - rng.range(80, 900);
            return welded[key] = when;
        };
        const double tau = 200;
        for (size_t c = 0; c < n; ++c) {
            Crust& k = crust[c];
            const dvec3 d = g.dir[c];
            const float noise_age = float(0.5 + 0.5 * fbm(d * 2.3, 4, seed + 9));
            if (shape[c] < threshold) {
                k.cont = 0;
                k.born = float(p.start - 15 - 165 * noise_age);
                continue;
            }
            k.cont = 1;
            int first = -1, second = -1;
            double d1 = 1e9, d2 = 1e9;
            for (int i = 0; i < int(cratons.size()); ++i) {
                const double a = km(angle(cratons[i], d)) * (1 + 0.25 * fbm(d * 4.0, 3, seed + 20 + i));
                if (a < d1) d2 = d1, second = first, d1 = a, first = i;
                else if (a < d2) d2 = a, second = i;
            }
            if (first >= 0 && d1 < 900) {
                k.born = float(craton_age[first]);
            } else if (first >= 0 && second >= 0 && d2 - d1 < 260) {
                const double when = weld(first, second);
                k.born = float(when);
                k.raised = float(when);
                k.orogen = float(5200 * (1 - (d2 - d1) / 260) * std::exp(-(p.start - when) / tau));
            } else {
                k.born = float(p.start - 600 - 1200 * noise_age);   // continent reworked after the cratons formed
            }
        }
        // Seven plates as a noisy Voronoi partition; the supercontinent spans several, as Pangaea did.
        std::vector<dvec3> seeds;
        for (int i = 0; i < 7; ++i) {
            seeds.push_back(rng.direction());
            dvec3 axis = rng.direction();
            add_plate(axis * rng.range(0.25, 0.55) * max_spin());
        }
        for (size_t c = 0; c < n; ++c) {
            double best = 1e9;
            for (int i = 0; i < 7; ++i) {
                const double a = angle(seeds[i], g.dir[c]) + 0.18 * fbm(g.dir[c] * 2.5, 4, seed + 40 + i);
                if (a < best) best = a, plate[c] = int16_t(i);
            }
        }
        for (int i = 0; i < 5; ++i) hotspots.push_back(rng.direction());
        tidy();
        measure();
        // The assembled supercontinent moves as one: plates that carry much of it share one motion, so it holds
        // together until rifts break it.
        const dvec3 together = rng.direction() * (0.2 * max_spin());
        for (auto& pl : plates)
            if (pl.alive && pl.continental > 0.2) pl.spin = together;
    }

    // --- rifts: a plate breaks along a great circle and its halves move apart ---
    bool split(int k, const dvec3& through, const char* what, double spread) {
        const dvec3 a0 = glm::normalize(glm::cross(through, std::abs(through.z) < 0.9 ? dvec3(0, 0, 1) : dvec3(1, 0, 0)));
        const dvec3 b0 = glm::cross(through, a0);
        dvec3 best_m{};
        double best = 0;
        const double phase = rng.range(0, 3.14159);
        // Rifts wander: the dividing surface is a great circle bent by noise, so new ridges are not straight lines.
        const uint32_t bend = uint32_t(rng.next());
        auto side_of = [&](const dvec3& d, const dvec3& m) { return glm::dot(d, m) + 0.09 * fbm(d * 3.0, 4, bend); };
        for (int i = 0; i < 24; ++i) {
            const double phi = phase + i * 3.14159265 / 24;
            const dvec3 m = std::cos(phi) * a0 + std::sin(phi) * b0;
            double side = 0;
            for (size_t c = 0; c < g.size(); ++c)
                if (plate[c] == k && side_of(g.dir[c], m) > 0) side += g.area[c];
            const double balance = std::min(side, plates[k].area - side) / plates[k].area;
            if (balance > best) best = balance, best_m = m;
        }
        if (best < 0.2) return false;
        const dvec3 parent = plates[k].spin;
        const dvec3 axis = glm::normalize(glm::cross(through, best_m));
        const double rate = spread * max_spin();
        plates[k].spin = parent + axis * rate;
        clamp_spin(plates[k]);
        const int other = add_plate(parent - axis * rate);
        clamp_spin(plates[other]);
        const double rift_width = std::sin(220 / R);
        for (size_t c = 0; c < g.size(); ++c) {
            if (plate[c] != k) continue;
            const double side = side_of(g.dir[c], best_m);
            if (side < 0) plate[c] = int16_t(other);
            if (crust[c].cont > 0.5f && std::abs(side) < rift_width) crust[c].rift = float(t);
        }
        events.push_back({t, what, k, other});
        tidy();
        measure();
        return true;
    }

    // --- one step of motion ---
    void advect() {
        const size_t n = g.size();
        struct Move { dvec3 axis, centre; double angle, reach; };
        std::vector<Move> moves(plates.size());
        std::vector<double> reach(plates.size(), 0);
        for (int k = 0; k < int(plates.size()); ++k) {
            if (!plates[k].alive) continue;
            const double s = glm::length(plates[k].spin);
            moves[k].axis = s > 0 ? plates[k].spin / s : dvec3(0, 0, 1);
            moves[k].angle = -s * p.step;
            moves[k].centre = centroid(k);
        }
        for (size_t c = 0; c < n; ++c)
            if (plate[c] >= 0) reach[plate[c]] = std::max(reach[plate[c]], angle(moves[plate[c]].centre, g.dir[c]));
        for (int k = 0; k < int(plates.size()); ++k) moves[k].reach = reach[k] + std::abs(moves[k].angle) + 2 * g.spacing;

        std::vector<int16_t> next_plate(n, -1), loser(n, -1);
        std::vector<Crust> next(n);
        std::vector<uint8_t> next_kind(n, NONE);
        parallel(n, [&](size_t c) {
            const dvec3 d = g.dir[c];
            int win = -1, from = -1, lose = -1, lose_from = -1, claims = 0;
            for (int k = 0; k < int(plates.size()); ++k) {
                if (!plates[k].alive || angle(moves[k].centre, d) > moves[k].reach) continue;
                const int src = g.cell(turn(d, moves[k].axis, moves[k].angle));
                if (plate[src] != k) continue;
                ++claims;
                if (win < 0) { win = k, from = src; continue; }
                // Which crust stays on top: continent over ocean floor, younger and lighter floor over older,
                // the larger plate where two continents meet.
                const Crust &a = crust[from], &b = crust[src];
                bool b_wins;
                if ((a.cont > 0.5f) != (b.cont > 0.5f)) b_wins = b.cont > 0.5f;
                else if (a.cont <= 0.5f) b_wins = b.born > a.born;
                else b_wins = plates[k].area > plates[win].area;
                if (b_wins) lose = win, lose_from = from, win = k, from = src;
                else if (lose < 0) lose = k, lose_from = src;
            }
            if (win < 0) return;              // a gap: new ocean floor, filled below
            next_plate[c] = int16_t(win);
            next[c] = crust[from];
            if (claims < 2) return;
            loser[c] = int16_t(lose);
            const Crust& under = crust[lose_from];
            if (next[c].cont > 0.5f && under.cont > 0.5f) next_kind[c] = COLLIDE;
            else if (next[c].cont > 0.5f) next_kind[c] = SUBDUCT;
            else next_kind[c] = ARC;
        });
        plate.swap(next_plate);
        crust.swap(next);
        kind.swap(next_kind);
        for (size_t c = 0; c < n; ++c)
            if (kind[c] != NONE) overlapped[c] = float(t);
        // Gaps take the plate most of their neighbours belong to, so ridges form between the plates that left them.
        // A lone gap surrounded by one plate is a hole left by resampling, not a ridge: it takes its neighbours' crust.
        std::vector<size_t> gaps;
        for (size_t c = 0; c < n; ++c) {
            if (plate[c] >= 0) continue;
            gaps.push_back(c);
            const int32_t* nb = g.neighbours(int(c));
            int assigned = 0, valid = 0, donor = -1;
            for (int i = 0; i < 8; ++i) {
                if (nb[i] < 0) continue;
                ++valid;
                if (plate[nb[i]] < 0) continue;
                ++assigned;
                if (donor < 0 || (plate[nb[i]] == plate[donor] && crust[nb[i]].cont > crust[donor].cont)) donor = nb[i];
            }
            bool one_plate = donor >= 0;
            for (int i = 0; i < 8 && one_plate; ++i) one_plate = nb[i] < 0 || plate[nb[i]] < 0 || plate[nb[i]] == plate[donor];
            if (one_plate && assigned >= valid - 2) {
                crust[c] = crust[donor];
            } else {
                Crust fresh;
                fresh.born = float(t);
                crust[c] = fresh;
            }
        }
        fill(gaps);
        // Continental collisions, counted per pair of plates, weld the plates once they have lasted.
        for (size_t c = 0; c < n; ++c) {
            if (kind[c] != COLLIDE || loser[c] < 0 || plate[c] < 0) continue;
            const std::pair<int, int> key{std::min<int>(plate[c], loser[c]), std::max<int>(plate[c], loser[c])};
            auto it = contacts.find(key);
            if (it == contacts.end() || it->second.last < t - 2 * p.step) contacts[key] = {t, t, 0, 0, 1e9};
            auto& ct = contacts[key];
            ct.last = t;
            ct.area += g.area[c];
            ct.step += g.area[c];
        }
        conserve();
        // Continents are too light to sink, so colliding plates brake each other towards a common motion.
        for (auto& [key, ct] : contacts) {
            if (ct.last != t || ct.step <= 0) continue;
            Plate &a = plates[key.first], &b = plates[key.second];
            const double wa = a.area, wb = b.area, k = std::min(0.15, 0.03 + ct.step / 0.01);
            const dvec3 shared = (a.spin * wa + b.spin * wb) / (wa + wb);
            a.spin += (shared - a.spin) * k;
            b.spin += (shared - b.spin) * k;
            ct.step = 0;
        }
    }

    // Continental crust does not sink. Where two continents overlap, the crust pushed under is not lost: it is added
    // back along the same plate's quiet continental margins, away from any plate boundary, the way margins build out
    // with sediment and accreted terranes. What cannot be placed this step waits for the next.
    double debt = 0;
    void conserve() {
        const size_t n = g.size();
        for (size_t c = 0; c < n; ++c)
            if (kind[c] == COLLIDE) debt += g.area[c];
        if (debt <= 0) return;
        // Distances in kilometres, so the rule holds at any resolution: quiet means about 190 km from any plate
        // boundary, and margins build out about one 63 km cell's width a step.
        const int quiet = rings(190), passes = rings(63.5);
        std::vector<int> edge(n, 1 << 20);
        std::queue<size_t> q;
        for (size_t c = 0; c < n; ++c) {
            const int32_t* nb = g.neighbours(int(c));
            for (int i = 0; i < 8; ++i)
                if (nb[i] >= 0 && plate[nb[i]] != plate[c]) { edge[c] = 0, q.push(c); break; }
        }
        while (!q.empty()) {
            const size_t c = q.front();
            q.pop();
            if (edge[c] >= quiet) continue;
            const int32_t* nb = g.neighbours(int(c));
            for (int i = 0; i < 8; ++i)
                if (nb[i] >= 0 && edge[nb[i]] > edge[c] + 1) edge[nb[i]] = edge[c] + 1, q.push(nb[i]);
        }
        for (int pass = 0; pass < passes && debt > 0; ++pass) {
            std::vector<std::pair<uint64_t, size_t>> margin;
            const uint64_t salt = (uint64_t(std::llround(t * 1000)) * 0x9E3779B97F4A7C15ull) ^ uint64_t(pass);
            for (size_t c = 0; c < n; ++c) {
                if (crust[c].cont > 0.5f || edge[c] < quiet) continue;
                const int32_t* nb = g.neighbours(int(c));
                int land = 0;
                for (int i = 0; i < 8; ++i) land += nb[i] >= 0 && plate[nb[i]] == plate[c] && crust[nb[i]].cont > 0.5f;
                if (land >= 3) margin.push_back({(uint64_t(c) * 0xD6E8FEB86659FD93ull) ^ salt, c});
            }
            if (margin.empty()) break;
            std::sort(margin.begin(), margin.end());
            for (auto& [key, c] : margin) {
                if (debt <= 0) break;
                crust[c].cont = 1;
                crust[c].born = float(t);
                debt -= g.area[c];
            }
        }
    }

    // Unassigned cells take the most common plate among assigned neighbours, ring by ring.
    void fill(std::vector<size_t> open) {
        while (!open.empty()) {
            std::vector<size_t> still;
            std::vector<std::pair<size_t, int16_t>> chosen;
            for (size_t c : open) {
                int16_t best = -1;
                int votes = 0;
                const int32_t* nb = g.neighbours(int(c));
                for (int i = 0; i < 8; ++i) {
                    if (nb[i] < 0 || plate[nb[i]] < 0) continue;
                    int v = 0;
                    for (int j = 0; j < 8; ++j) v += nb[j] >= 0 && plate[nb[j]] == plate[nb[i]];
                    if (v > votes || (v == votes && plate[nb[i]] < best)) votes = v, best = plate[nb[i]];
                }
                if (best >= 0) chosen.push_back({c, best});
                else still.push_back(c);
            }
            if (chosen.empty()) break;
            for (auto& [c, k] : chosen) plate[c] = k;
            open.swap(still);
        }
    }

    // Plates are rigid and whole: pieces cut off from their plate by resampling join their neighbours, single cells
    // surrounded by another plate join it, and plates too small to matter dissolve.
    void tidy() {
        const size_t n = g.size();
        measure();
        std::vector<size_t> open;
        for (size_t c = 0; c < n; ++c)
            if (plate[c] >= 0 && plates[plate[c]].area < 0.0004) plate[c] = -1, open.push_back(c);
        for (size_t c = 0; c < n; ++c) {
            if (plate[c] < 0) continue;
            int same = 0, valid = 0;
            const int32_t* nb = g.neighbours(int(c));
            for (int i = 0; i < 8; ++i) valid += nb[i] >= 0, same += nb[i] >= 0 && plate[nb[i]] == plate[c];
            if (same <= 1 && valid > 3) open.push_back(c);
        }
        for (size_t c : open) plate[c] = -1;
        // Largest connected piece of each plate stays.
        std::vector<int> piece(n, -1);
        std::vector<double> piece_area;
        std::vector<int16_t> piece_plate;
        for (size_t s = 0; s < n; ++s) {
            if (plate[s] < 0 || piece[s] >= 0) continue;
            const int id = int(piece_area.size());
            piece_area.push_back(0);
            piece_plate.push_back(plate[s]);
            std::vector<size_t> stack{s};
            piece[s] = id;
            while (!stack.empty()) {
                const size_t c = stack.back();
                stack.pop_back();
                piece_area[id] += g.area[c];
                const int32_t* nb = g.neighbours(int(c));
                for (int i = 0; i < 8; ++i)
                    if (nb[i] >= 0 && piece[nb[i]] < 0 && plate[nb[i]] == plate[s]) piece[nb[i]] = id, stack.push_back(nb[i]);
            }
        }
        std::vector<int> keep(plates.size(), -1);
        for (int i = 0; i < int(piece_area.size()); ++i) {
            int& k = keep[piece_plate[i]];
            if (k < 0 || piece_area[i] > piece_area[k]) k = i;
        }
        for (size_t c = 0; c < n; ++c)
            if (plate[c] >= 0 && keep[plate[c]] != piece[c]) plate[c] = -1, open.push_back(c);
        std::sort(open.begin(), open.end());
        open.erase(std::unique(open.begin(), open.end()), open.end());
        fill(open);
        measure();
    }

    // --- mountains: raised next to where plates meet, on the plate that stays on top ---
    void raise(Kind which, double rate, double reach_km, double cap, double accrete) {
        const size_t n = g.size();
        const int reach = rings(reach_km);
        std::vector<int> ring(n, 1 << 20);
        std::queue<size_t> q;
        for (size_t c = 0; c < n; ++c)
            if (kind[c] == which) ring[c] = 0, q.push(c);
        std::vector<size_t> touched;
        while (!q.empty()) {
            const size_t c = q.front();
            q.pop();
            touched.push_back(c);
            if (ring[c] >= reach) continue;
            const int32_t* nb = g.neighbours(int(c));
            for (int i = 0; i < 8; ++i)
                if (nb[i] >= 0 && plate[nb[i]] == plate[c] && ring[nb[i]] > ring[c] + 1) ring[nb[i]] = ring[c] + 1, q.push(nb[i]);
        }
        for (size_t c : touched) {
            const double f = 1 - double(ring[c]) / (reach + 1);
            Crust& k = crust[c];
            if (k.orogen < cap) k.orogen = float(std::min(cap, k.orogen + rate * p.step * f));
            if (f > 0.3) k.raised = float(t), k.arc = which != COLLIDE;
            if (accrete > 0 && f > 0.5 && k.cont < 0.45f) k.cont = float(std::min(0.45, k.cont + accrete * p.step * f));
        }
    }

    void volcanoes() {
        for (const dvec3& h : hotspots) {
            // Tall shield volcanoes on ocean floor; on continents a broad volcanic plateau.
            const int c = g.cell(h);
            const bool land = crust[c].cont > 0.5f;
            crust[c].volc = std::max(crust[c].volc, land ? 1800.f : 6500.f);
            const int32_t* nb = g.neighbours(c);
            for (int i = 0; i < 8; ++i)
                if (nb[i] >= 0) crust[nb[i]].volc = std::max(crust[nb[i]].volc, land ? 1200.f : 3000.f);
        }
    }

    // Erosion with isostatic rebound, coarsely: high ranges lose height fast (about 35 Myr e-folding near 7 km),
    // worn ones slowly (200 Myr near sea level), so a range outlives its collision by a while and old ones linger
    // as hills. T4 replaces this with real erosion; here it only keeps the history plausible.
    void wear() {
        const float volcano = float(std::exp(-p.step / 40.0));
        for (auto& k : crust) {
            const double tau = 200.0 * 1500.0 / (1500.0 + k.orogen);
            k.orogen *= float(std::exp(-p.step / tau));
            k.volc *= volcano;
        }
    }

    void weld() {
        for (auto it = contacts.begin(); it != contacts.end();) {
            auto [a, b] = it->first;
            const Contact& ct = it->second;
            const bool over = ct.last < t - 2 * p.step;
            const double closing = glm::length(plates[a].spin - plates[b].spin) * R;   // km/Myr at most
            // Weld once the collision has lasted and the plates have nearly stopped closing for 20 Myr; until then
            // the suture is still an active boundary.
            it->second.slow = closing < 12 ? std::min(it->second.slow, t) : 1e9;
            if (!over && t - ct.first >= 70 && ct.area >= 0.003 && t - ct.slow >= 20 && plates[a].alive && plates[b].alive) {
                const int big = plates[a].area >= plates[b].area ? a : b, small = big == a ? b : a;
                for (auto& k : plate) if (k == small) k = int16_t(big);
                plates[small].alive = false;
                events.push_back({t, "merge", big, small});
                measure();
                it = contacts.erase(it);
                continue;
            }
            it = over ? contacts.erase(it) : std::next(it);
        }
    }

    void wander() {
        for (auto& pl : plates) {
            if (!pl.alive) continue;
            pl.spin += rng.direction() * (0.12 * max_spin());
            clamp_spin(pl);
        }
    }

    // --- the Wilson cycle closing: ocean floor grows heavy with age, and where old floor meets its own plate's
    // continent the margin fails and a new subduction zone starts there ---
    void close_old_oceans() {
        for (int k = 0; k < int(plates.size()); ++k) {
            if (!plates[k].alive || plates[k].continental < 0.05) continue;
            std::vector<size_t> old;
            double area = 0;
            dvec3 ocean{}, land{};
            for (size_t c = 0; c < g.size(); ++c) {
                if (plate[c] != k) continue;
                if (crust[c].cont > 0.5f) { land += g.dir[c] * g.area[c]; continue; }
                if (t - crust[c].born < 160) continue;
                old.push_back(c);
                area += g.area[c];
                ocean += g.dir[c] * g.area[c];
            }
            if (area < 0.012 || plates[k].area - area < p.medium_share) continue;
            // The old floor becomes its own plate, turning towards the continent it was attached to.
            const dvec3 from = glm::normalize(ocean), to = glm::normalize(land);
            const dvec3 axis = glm::cross(from, to);
            if (glm::length(axis) < 1e-6) continue;
            const int other = add_plate(plates[k].spin + glm::normalize(axis) * (0.45 * max_spin()));
            clamp_spin(plates[other]);
            for (size_t c : old) plate[c] = int16_t(other);
            events.push_back({t, "subduction starts", k, other});
            tidy();
        }
    }

    // --- the present-day count: split, carve or merge until 6 large and 8 medium plates remain ---
    // The neighbour to merge into: never one it is colliding or subducting against, so active ranges keep their
    // boundary; among the rest the largest, or the one sharing the longest border.
    int neighbour_plate(int k, bool largest, bool* quiet = nullptr) {
        std::map<int, double> shared;
        std::map<int, int> converging;
        for (size_t c = 0; c < g.size(); ++c) {
            if (plate[c] != k) continue;
            const int32_t* nb = g.neighbours(int(c));
            for (int i = 0; i < 8; ++i)
                if (nb[i] >= 0 && plate[nb[i]] != k) {
                    shared[plate[nb[i]]] += g.area[c];
                    if (overlapped[c] > t - 16 || overlapped[nb[i]] > t - 16) ++converging[plate[nb[i]]];
                }
        }
        int best = -1;
        double score = -1;
        for (int pass = 0; pass < 2 && best < 0; ++pass) {
            for (auto& [o, s] : shared) {
                if (pass == 0 && converging[o] > 0) continue;
                const double v = largest ? plates[o].area : s;
                if (v > score) score = v, best = o;
            }
            if (quiet) *quiet = pass == 0 && best >= 0;
        }
        return best;
    }
    // Merge the smallest of `candidates` that has a quiet neighbour; only if none has, the smallest anyway.
    void merge_one(const std::vector<int>& candidates, bool largest) {
        for (int k : candidates) {
            bool quiet = false;
            const int into = neighbour_plate(k, largest, &quiet);
            if (into >= 0 && quiet) return merge_into(k, into, "merge");
        }
        merge_into(candidates.front(), neighbour_plate(candidates.front(), largest), "merge");
    }
    void merge_into(int small, int big, const char* what) {
        for (auto& k : plate) if (k == small) k = int16_t(big);
        plates[small].alive = false;
        events.push_back({t, what, big, small});
        measure();
    }
    bool carve(int k, double share) {
        // Grow a compact, irregular piece from a cell on the plate's edge, preferring ocean floor.
        std::vector<size_t> edge;
        for (size_t c = 0; c < g.size(); ++c) {
            if (plate[c] != k || crust[c].cont > 0.5f) continue;
            const int32_t* nb = g.neighbours(int(c));
            for (int i = 0; i < 8; ++i)
                if (nb[i] >= 0 && plate[nb[i]] != k) { edge.push_back(c); break; }
        }
        if (edge.empty()) return false;
        const size_t start = edge[size_t(rng.uniform() * edge.size()) % edge.size()];
        const uint32_t seed = uint32_t(rng.next());
        using Item = std::pair<double, size_t>;
        std::priority_queue<Item, std::vector<Item>, std::greater<Item>> q;
        std::vector<char> seen(g.size(), 0);
        q.push({0, start});
        seen[start] = 1;
        std::vector<size_t> taken;
        double area = 0;
        while (!q.empty() && area < share) {
            const size_t c = q.top().second;
            q.pop();
            taken.push_back(c);
            area += g.area[c];
            const int32_t* nb = g.neighbours(int(c));
            for (int i = 0; i < 8; ++i) {
                const int m = nb[i];
                if (m < 0 || seen[m] || plate[m] != k) continue;
                seen[m] = 1;
                q.push({angle(g.dir[start], g.dir[m]) * (1 + 0.6 * fbm(g.dir[m] * 6.0, 3, seed)), size_t(m)});
            }
        }
        if (area < share * 0.8 || plates[k].area - area < p.large_share) return false;
        dvec3 spin = plates[k].spin + rng.direction() * (0.35 * max_spin());
        const int other = add_plate(spin);
        clamp_spin(plates[other]);
        for (size_t c : taken) plate[c] = int16_t(other);
        events.push_back({t, "carve", k, other});
        measure();
        return true;
    }
    void present_count() {
        for (int round = 0; round < 80; ++round) {
            measure();
            std::vector<int> large, medium;
            for (int k = 0; k < int(plates.size()); ++k) {
                if (!plates[k].alive) continue;
                if (plates[k].area >= p.large_share) large.push_back(k);
                else if (plates[k].area >= p.medium_share) medium.push_back(k);
            }
            auto by_area = [&](int a, int b) { return plates[a].area < plates[b].area; };
            std::sort(large.begin(), large.end(), by_area);
            std::sort(medium.begin(), medium.end(), by_area);
            if (int(large.size()) < p.large) {
                const int k = large.back();
                if (!split(k, centroid(k), "split", 0.25)) carve(k, plates[k].area * 0.4);
            } else if (int(large.size()) > p.large) {
                merge_one(large, true);
            } else if (int(medium.size()) < p.medium) {
                bool done = false;
                for (int tries = 0; tries < 6 && !done; ++tries) {
                    const int k = large[large.size() - 1 - size_t(rng.uniform() * large.size()) % large.size()];
                    done = carve(k, rng.range(0.008, 0.035));
                }
                if (!done) break;
            } else if (int(medium.size()) > p.medium) {
                merge_one(medium, false);
            } else {
                break;
            }
        }
    }

    void run() {
        begin();
        const int steps = int(std::lround(-p.start / p.step));
        // Breakup of the supercontinent first, then of the large ocean plates; times in steps after the start.
        const int rift_at[] = {6, 14, 20, 27, 33, 40, 47, 53};
        bool counted = false;
        for (int s = 0; s < steps; ++s) {
            t = p.start + s * p.step;
            for (int i = 0; i < 8; ++i) {
                if (rift_at[i] != s) continue;
                int k = -1;
                double score = -1;
                for (int j = 0; j < int(plates.size()); ++j) {
                    if (!plates[j].alive) continue;
                    const double v = i < 4 ? plates[j].area * plates[j].continental : plates[j].area;
                    if (v > score) score = v, k = j;
                }
                if (k >= 0) split(k, centroid(k, i < 4), "rift", rng.range(0.3, 0.6));
            }
            if (s % 5 == 4) wander();
            if (s % 5 == 2) close_old_oceans();
            advect();
            tidy();
            raise(COLLIDE, 240, 420, 8800, 0);
            raise(SUBDUCT, 90, 260, 5200, 0);
            raise(ARC, 90, 130, 6000, 0.012);
            volcanoes();
            wear();
            weld();
            if (!counted && t >= -15) present_count(), counted = true;
            if (std::getenv("YD_TERRAIN_TRACE")) {
                double cont = 0, high = 0;
                int alive = 0;
                for (size_t c = 0; c < g.size(); ++c) cont += crust[c].cont > 0.5f ? g.area[c] : 0, high += crust[c].orogen > 2000 ? g.area[c] : 0;
                for (auto& pl : plates) alive += pl.alive;
                std::fprintf(stderr, "t %6.0f plates %2d continent %.3f orogen>2km %.3f debt %.4f\n", t, alive, cont, high, debt);
            }
        }
        t = 0;
        // Settle the count and keep every plate whole; carving can cut a thin plate in two.
        for (int round = 0; round < 6; ++round) {
            tidy();
            present_count();
            if (whole()) break;
        }
    }
    bool whole() {
        std::vector<char> seen(g.size(), 0);
        std::vector<int> pieces(plates.size(), 0);
        for (size_t s = 0; s < g.size(); ++s) {
            if (seen[s]) continue;
            if (++pieces[plate[s]] > 1) return false;
            std::vector<size_t> stack{s};
            seen[s] = 1;
            while (!stack.empty()) {
                const size_t c = stack.back();
                stack.pop_back();
                const int32_t* nb = g.neighbours(int(c));
                for (int i = 0; i < 8; ++i)
                    if (nb[i] >= 0 && !seen[nb[i]] && plate[nb[i]] == plate[s]) seen[nb[i]] = 1, stack.push_back(nb[i]);
            }
        }
        return true;
    }
};

}  // namespace

const RockInfo& rock_info(Rock r) {
    static const RockInfo info[] = {
        {"ocean basalt", 0.6, 35, 0}, {"granite", 0.3, 45, 0},  {"metamorphic", 0.45, 40, 0}, {"volcanic", 0.7, 38, 8},
        {"sedimentary", 1.0, 33, 12}, {"limestone", 0.6, 50, 6}, {"sediment", 3.0, 25, 0},
    };
    return info[int(r)];
}

const char* boundary_name(Boundary b) {
    static const char* names[] = {"none", "collision", "subduction", "island arc", "ridge", "rift", "transform"};
    return names[int(b)];
}

double Tectonics::ocean_share() const {
    double s = 0;
    for (size_t c = 0; c < grid.size(); ++c) s += elevation[c] < 0 ? grid.area[c] : 0;
    return s;
}

int Tectonics::count(double low, double high) const {
    int k = 0;
    for (auto& pl : plates) k += pl.alive && pl.area >= low && pl.area < high;
    return k;
}

uint64_t Tectonics::digest() const {
    uint64_t h = 1469598103934665603ull;
    auto mix = [&](const void* data, size_t bytes) {
        auto b = static_cast<const unsigned char*>(data);
        for (size_t i = 0; i < bytes; ++i) h = (h ^ b[i]) * 1099511628211ull;
    };
    mix(plate.data(), plate.size() * 2);
    for (auto* f : {&continental, &elevation, &thickness, &crust_age, &orogen_age, &orogen, &volcanic, &uplift, &cover,
                    &precipitation, &temperature, &discharge, &eroded, &sediment, &lake})
        mix(f->data(), f->size() * 4);
    mix(receiver.data(), receiver.size() * 4);
    mix(ice.data(), ice.size());
    mix(boundary.data(), boundary.size());
    mix(rock_top.data(), rock_top.size());
    mix(rock_base.data(), rock_base.size());
    return h;
}

Tectonics simulate(const Params& params) {
    Tectonics out(params);
    const Grid& g = out.grid;
    Sim sim(params, g);
    sim.run();
    const size_t n = g.size();
    const double R = params.radius();

    out.plates = sim.plates;
    out.events = sim.events;
    out.plate = sim.plate;
    out.continental.resize(n);
    out.elevation.resize(n);
    out.thickness.resize(n);
    out.crust_age.resize(n);
    out.orogen_age.resize(n);
    out.orogen.resize(n);
    out.volcanic.resize(n);
    out.uplift.assign(n, 0);
    out.boundary.assign(n, uint8_t(Boundary::None));

    // Continental shelves: the thinned edge of a continent lies under shallow water, except where a range stands.
    std::vector<int> inland(n, 1 << 20);
    {
        std::queue<size_t> q;
        for (size_t c = 0; c < n; ++c)
            if (sim.crust[c].cont <= 0.5f) inland[c] = 0, q.push(c);
        while (!q.empty()) {
            const size_t c = q.front();
            q.pop();
            if (inland[c] >= 8) continue;
            const int32_t* nb = g.neighbours(int(c));
            for (int i = 0; i < 8; ++i)
                if (nb[i] >= 0 && inland[nb[i]] > inland[c] + 1) inland[nb[i]] = inland[c] + 1, q.push(nb[i]);
        }
    }
    const double shelf = std::max(1.0, 140.0 / (g.spacing * R));   // cells of shelf, about 140 km
    std::vector<double> e(n);
    for (size_t c = 0; c < n; ++c) {
        const Crust& k = sim.crust[c];
        out.continental[c] = k.cont;
        out.crust_age[c] = -k.born;
        out.orogen_age[c] = k.raised > NEVER ? -k.raised : -k.born;
        out.orogen[c] = k.orogen;
        out.volcanic[c] = k.volc;
        const double rifted = k.rift > NEVER ? 600 * std::exp((k.rift - 0) / 120.0) : 0;
        double land = 650 + (k.born < -2400 ? 150 : 0) - rifted;
        if (k.cont > 0.5f && inland[c] <= shelf && k.orogen < 300)
            land = glm::mix(-160.0, land, std::pow(double(inland[c] - 1) / shelf, 1.5));
        const double blend = glm::smoothstep(0.25, 0.75, double(k.cont));
        e[c] = glm::mix(-ocean_depth(-k.born), land, blend) + k.orogen + k.volc;
        out.thickness[c] = float(glm::mix(7.0, 35.0, blend) + 6.0 * k.orogen / 1000);
    }
    // One light pass so the ground does not step from cell to cell.
    for (size_t c = 0; c < n; ++c) {
        double s = 0;
        int m = 0;
        const int32_t* nb = g.neighbours(int(c));
        for (int i = 0; i < 8; ++i)
            if (nb[i] >= 0) s += e[nb[i]], ++m;
        out.elevation[c] = float(0.6 * e[c] + 0.4 * s / std::max(m, 1));
    }
    // The planet holds as much water as floods the asked share of it: sea level sits where that much lies below.
    {
        std::vector<size_t> order(n);
        std::iota(order.begin(), order.end(), 0);
        std::sort(order.begin(), order.end(), [&](size_t a, size_t b) { return out.elevation[a] < out.elevation[b] || (out.elevation[a] == out.elevation[b] && a < b); });
        double below = 0;
        float level = out.elevation[order.back()];
        for (size_t c : order) {
            below += g.area[c];
            if (below >= params.ocean) { level = out.elevation[c]; break; }
        }
        out.sea_level = level;
        for (auto& v : out.elevation) v -= level;
    }

    // Present-day boundaries from the plates' relative motion across them.
    std::vector<double> closing(n, 0);
    std::vector<uint8_t> top(n, 0);   // this cell's plate stays on top here
    for (size_t c = 0; c < n; ++c) {
        const int a = out.plate[c];
        std::map<int, int> votes;
        const int32_t* nb = g.neighbours(int(c));
        for (int i = 0; i < 8; ++i)
            if (nb[i] >= 0 && out.plate[nb[i]] != a) ++votes[out.plate[nb[i]]];
        if (votes.empty()) continue;
        int b = -1, most = 0;
        dvec3 towards{};
        for (auto& [o, v] : votes) if (v > most) most = v, b = o;
        for (int i = 0; i < 8; ++i)
            if (nb[i] >= 0 && out.plate[nb[i]] == b) towards += g.dir[nb[i]] - g.dir[c];
        const dvec3 d = g.dir[c];
        dvec3 normal = towards - d * glm::dot(towards, d);
        if (glm::length(normal) < 1e-12) normal = glm::cross(d, dvec3(0, 0, 1));
        normal = glm::normalize(normal);
        const dvec3 rel = (glm::cross(sim.plates[b].spin, d) - glm::cross(sim.plates[a].spin, d)) * R;   // km/Myr
        const double close = -glm::dot(rel, normal), slide = glm::length(rel - normal * glm::dot(rel, normal));
        closing[c] = close;
        double other_cont = 0, other_born = 0;
        int counted = 0;
        for (int i = 0; i < 8; ++i)
            if (nb[i] >= 0 && out.plate[nb[i]] == b) other_cont += sim.crust[nb[i]].cont, other_born += sim.crust[nb[i]].born, ++counted;
        other_cont /= counted;
        other_born /= counted;
        const bool mine = sim.crust[c].cont > 0.5f, theirs = other_cont > 0.5;
        // Plates that just overlapped here are converging, however slowly braked continents now close.
        bool overlapped = sim.overlapped[c] > -11;
        for (int i = 0; i < 8; ++i) overlapped |= nb[i] >= 0 && out.plate[nb[i]] == b && sim.overlapped[nb[i]] > -11;
        Boundary type;
        if (!overlapped && (std::abs(close) < 0.35 * std::max(slide, 1e-9) || glm::length(rel) < 2)) type = Boundary::Transform;
        else if (close > 0 || overlapped) {
            type = mine && theirs ? Boundary::Collision : (mine || theirs) ? Boundary::Subduction : Boundary::IslandArc;
            top[c] = mine && theirs ? sim.plates[a].area >= sim.plates[b].area
                     : (mine || theirs) ? mine : sim.crust[c].born >= other_born;
        } else type = mine || theirs ? Boundary::Rift : Boundary::Ridge;
        out.boundary[c] = uint8_t(type);
    }
    // Uplift now, spread inland from the overriding side of convergent boundaries, scaled by how fast they close.
    {
        const double spacing_km = g.spacing * R;
        std::vector<double> best(n, 0);
        std::vector<int> ring(n, 1 << 20);
        std::queue<size_t> q;
        std::vector<double> source(n, 0);
        std::vector<int> reach(n, 0);
        for (size_t c = 0; c < n; ++c) {
            const auto b = Boundary(out.boundary[c]);
            if (!top[c] || (b != Boundary::Collision && b != Boundary::Subduction && b != Boundary::IslandArc)) continue;
            const double rate = b == Boundary::Collision ? 240 : b == Boundary::Subduction ? 90 : 90;
            const double km = b == Boundary::Collision ? 420 : b == Boundary::Subduction ? 260 : 130;
            source[c] = rate * std::clamp(std::abs(closing[c]) / 50.0, 0.3, 1.5);
            reach[c] = std::max(1, int(std::lround(km / spacing_km)));
            ring[c] = 0;
            q.push(c);
        }
        std::vector<size_t> from(n, 0);
        for (size_t c = 0; c < n; ++c) from[c] = c;
        while (!q.empty()) {
            const size_t c = q.front();
            q.pop();
            const size_t s = from[c];
            best[c] = std::max(best[c], source[s] * (1 - double(ring[c]) / (reach[s] + 1)));
            if (ring[c] >= reach[s]) continue;
            const int32_t* nb = g.neighbours(int(c));
            for (int i = 0; i < 8; ++i) {
                const int m = nb[i];
                if (m < 0 || out.plate[m] != out.plate[c] || ring[m] <= ring[c] + 1) continue;
                ring[m] = ring[c] + 1;
                from[m] = s;
                q.push(m);
            }
        }
        for (size_t c = 0; c < n; ++c) out.uplift[c] = float(best[c]);
    }
    assign_rock(out);
    return out;
}

}  // namespace tectonics
