// T4 of Documentation/TerrainFormation.md: rivers cut the ground while plates still lift it, and carry what they
// cut downstream to floodplains, lakes, deltas and the shelf.
//
// Each step: fill depressions to their spill level (priority flood, Barnes et al. 2014) so every cell drains to the
// sea; route water to the steepest lower neighbour; add up discharge from rainfall; lower each cell with the
// implicit stream power law (Braun and Willett 2013), stronger under ice and on soft rock; carry the cut material
// downstream, dropping it in lakes, on flat floodplains and at river mouths, where it builds the sea floor up into
// deltas and shelves. Every cubic metre cut is laid down somewhere.
#include "tectonics/plates.h"
#include "noise.h"
#include <algorithm>
#include <cmath>
#include <queue>

namespace tectonics {

namespace {
constexpr double SECONDS_PER_YEAR = 3.15576e7;
constexpr double POND = 8;   // metres of standing water that count as a lake; less is the routing roughness

// What the surface is made of now: fresh sediment, the top rock, or the base rock once the top is cut through.
double erodibility(const Tectonics& t, size_t c, double sediment, double eroded) {
    if (sediment > 10) return rock_info(Rock::Sediment).erodibility;
    if (eroded > t.cover[c] && t.cover[c] > 0) return rock_info(Rock(t.rock_base[c])).erodibility;
    return rock_info(Rock(t.rock_top[c])).erodibility;
}
}  // namespace

void erode(Tectonics& t, const Erosion& e) {
    const Grid& g = t.grid;
    const size_t n = g.size();
    const double R = t.params.radius() * 1000;   // metres
    if (t.precipitation.size() != n) climate(t);
    t.elevation_tectonic = t.elevation;
    std::vector<double> h(t.elevation.begin(), t.elevation.end()), sediment(n, 0), eroded(n, 0), filled(n);
    std::vector<double> area(n), uplift(n);
    for (size_t c = 0; c < n; ++c) {
        area[c] = g.area[c] * 4 * 3.141592653589793 * R * R;
        uplift[c] = e.rock_uplift * t.uplift[c] * 1e-6;   // m/yr
    }
    std::vector<double> distance(n * 8, 0);
    for (size_t c = 0; c < n; ++c)
        for (int i = 0; i < 8; ++i) {
            const int m = g.neighbours(int(c))[i];
            if (m >= 0) distance[c * 8 + i] = angle(g.dir[c], g.dir[m]) * R;
        }
    std::vector<int32_t> receiver(n, -1);
    std::vector<double> q(n), qs(n), length(n, 0);
    std::vector<size_t> stack;
    stack.reserve(n);
    std::vector<int32_t> donor_start(n + 1), donors(n);
    double eroded_volume = 0, deposited_volume = 0;
    std::vector<char> sea(n, 0);
    // A fixed few metres of roughness for routing only, so flats drain in natural directions, not grid diagonals.
    std::vector<double> rough(n);
    for (size_t c = 0; c < n; ++c) rough[c] = 3.0 * fbm(g.dir[c] * 40.0, 3, uint32_t(t.params.seed * 7919u + 3));
    const int steps = std::max(1, int(std::lround(e.years / e.step)));
    const double dt = e.years / steps;

    double sea_shift = 0;
    for (int s = 0; s <= steps; ++s) {
        if (s == steps) {
            // The water is the same as before, but sediment and new land have moved it: sea level settles where the
            // oceans again cover the asked share. Elevations are measured from that new sea level.
            std::vector<std::pair<double, double>> order(n);
            for (size_t c = 0; c < n; ++c) order[c] = {h[c], g.area[c]};
            std::sort(order.begin(), order.end());
            double below = 0;
            for (auto& [z, a] : order)
                if ((below += a) >= t.params.ocean) { sea_shift = z; break; }
            for (auto& z : h) z -= sea_shift;
        }
        // --- fill and route: the sea is base level; depressions fill to their spill level plus a hair ---
        std::fill(receiver.begin(), receiver.end(), -1);
        using Item = std::pair<double, size_t>;
        std::priority_queue<Item, std::vector<Item>, std::greater<Item>> open;
        // The sea is base level: ground below sea level joined to a large body of water. A small hollow below sea
        // level inland is a depression like any other and fills from the rivers.
        std::fill(sea.begin(), sea.end(), 0);
        {
            std::vector<int> label(n, -1);
            for (size_t s0 = 0; s0 < n; ++s0) {
                if (h[s0] >= 0 || label[s0] >= 0) continue;
                std::vector<size_t> part{s0}, todo{s0};
                label[s0] = int(s0);
                double a = 0;
                while (!todo.empty()) {
                    const size_t c = todo.back();
                    todo.pop_back();
                    a += g.area[c];
                    const int32_t* nb = g.neighbours(int(c));
                    for (int i = 0; i < 8; ++i)
                        if (nb[i] >= 0 && h[nb[i]] < 0 && label[nb[i]] < 0) label[nb[i]] = int(s0), todo.push_back(nb[i]), part.push_back(nb[i]);
                }
                if (a >= 0.002)
                    for (size_t c : part) sea[c] = 1;
            }
        }
        std::vector<char> done(n, 0);
        std::vector<int32_t> parent(n, -1);   // the cell each was flooded from, always lower
        for (size_t c = 0; c < n; ++c)
            if (sea[c]) filled[c] = h[c], done[c] = 1, open.push({h[c], c});
        auto ground = [&](int c) { return sea[c] ? h[c] : h[c] + rough[c]; };
        while (!open.empty()) {
            const auto [z, c] = open.top();
            open.pop();
            const int32_t* nb = g.neighbours(int(c));
            for (int i = 0; i < 8; ++i) {
                const int m = nb[i];
                if (m < 0 || done[m]) continue;
                done[m] = 1;
                parent[m] = int32_t(c);
                filled[m] = std::max(ground(m), (sea[c] ? std::max(z, 0.0) : z) + 0.01);
                open.push({filled[m], size_t(m)});
            }
        }
        for (size_t c = 0; c < n; ++c) {
            if (sea[c]) continue;
            // Near cube corners a neighbour list is not always mutual, so the flooding parent is the fallback.
            receiver[c] = parent[c];
            length[c] = parent[c] >= 0 ? angle(g.dir[c], g.dir[parent[c]]) * R : 1;
            double best = 0;
            const int32_t* nb = g.neighbours(int(c));
            for (int i = 0; i < 8; ++i) {
                const int m = nb[i];
                if (m < 0 || filled[m] >= filled[c]) continue;
                const double slope = (filled[c] - filled[m]) / distance[c * 8 + i];
                if (slope > best) best = slope, receiver[c] = m, length[c] = distance[c * 8 + i];
            }
        }
        // Stack: every cell after the cell it drains to.
        std::fill(donor_start.begin(), donor_start.end(), 0);
        for (size_t c = 0; c < n; ++c)
            if (receiver[c] >= 0) ++donor_start[receiver[c] + 1];
        for (size_t c = 0; c < n; ++c) donor_start[c + 1] += donor_start[c];
        std::vector<int32_t> fill_at(donor_start.begin(), donor_start.end() - 1);
        for (size_t c = 0; c < n; ++c)
            if (receiver[c] >= 0) donors[fill_at[receiver[c]]++] = int32_t(c);
        stack.clear();
        std::vector<size_t> todo;
        for (size_t root = 0; root < n; ++root) {
            if (receiver[root] >= 0) continue;
            todo.push_back(root);
            while (!todo.empty()) {
                const size_t c = todo.back();
                todo.pop_back();
                stack.push_back(c);
                for (int k = donor_start[c]; k < donor_start[c + 1]; ++k) todo.push_back(size_t(donors[k]));
            }
        }
        // Discharge, m³ a year.
        for (size_t c = 0; c < n; ++c) q[c] = std::max(30.f, t.precipitation[c]) * 1e-3 * area[c];   // no ground is rainless
        for (size_t i = n; i-- > 0;) {
            const size_t c = stack[i];
            if (receiver[c] >= 0) q[receiver[c]] += q[c];
        }
        if (s == steps) break;   // the last pass only routes the finished ground

        // --- cut: implicit stream power, downstream cells first. Standing water is decided before the cut, so a
        // channel cut this step is not taken for a hollow and filled straight back in. ---
        std::vector<char> ponded(n);
        for (size_t c = 0; c < n; ++c) ponded[c] = !sea[c] && filled[c] > ground(int(c)) + POND;
        std::vector<double> cut(n, 0);
        for (size_t c : stack) {
            // Crust cannot hold ground much above 7 km: plateaus spread under their own weight, so uplift fades
            // towards that height (Tibet and the Altiplano stand near 5 km).
            const double ceiling = std::max(0.0, 1 - std::pow(std::max(0.0, h[c]) / e.ceiling, 2));
            const double raised = h[c] + uplift[c] * dt * ceiling;
            const int r = receiver[c];
            if (r < 0 || ponded[c]) { h[c] = raised; continue; }   // sea floor, or under a lake
            const double k = e.k * erodibility(t, c, sediment[c], eroded[c]) * (t.ice[c] ? e.glacial : 1.0);
            const double f = k * dt * std::pow(q[c], e.m) / length[c];
            double lowered = (raised + f * h[r]) / (1 + f);
            lowered = std::max(lowered, h[r]);
            // Hillslopes fail beyond a critical slope, at this scale the steepest a range front stands.
            lowered = std::min(lowered, h[r] + e.critical_slope * length[c]);
            cut[c] = std::max(0.0, raised - lowered);
            h[c] = raised - cut[c];
        }
        // --- carry and lay down: upstream cells first ---
        std::fill(qs.begin(), qs.end(), 0);
        for (size_t i = n; i-- > 0;) {
            const size_t c = stack[i];
            const double from_sediment = std::min(cut[c], sediment[c]);
            sediment[c] -= from_sediment;
            eroded[c] += cut[c] - from_sediment;
            eroded_volume += cut[c] * area[c];
            qs[c] += cut[c] * area[c];
            const int r = receiver[c];
            if (r < 0) continue;   // the sea is handled below
            double drop = 0;
            if (ponded[c]) {
                drop = std::min(qs[c], std::max(0.0, filled[c] - ground(int(c))) * area[c]);   // a lake fills
            } else {
                // A floodplain: where the river is nearly flat and overloaded it drops part of its load, never
                // building the bed steeper than a floodplain's slope.
                const double flat = 1e-4, slope = (h[c] - h[r]) / length[c];
                const double capacity = e.carry * q[c] * slope * dt;
                if (qs[c] > capacity && slope < flat)
                    drop = std::min(0.1 * (qs[c] - capacity), (h[r] + flat * length[c] - h[c]) * area[c]);
            }
            h[c] += drop / area[c];
            sediment[c] += drop / area[c];
            deposited_volume += drop;
            qs[r] += qs[c] - drop;
        }
        // At the sea: each river mouth builds the sea floor up to the delta top, then the shelf and its front further
        // out, ring by ring, until the load is spent. Land grows seaward only where floodplains build out.
        std::vector<int> ring(n, -1);
        std::vector<size_t> reached;
        for (size_t mouth = 0; mouth < n; ++mouth) {
            if (receiver[mouth] >= 0 || qs[mouth] <= 0) continue;
            double load = qs[mouth];
            reached.clear();
            // Shallow, near sea floor first: sediment fills along the coast into a shelf before it builds out across
            // deep water. A metre of depth weighs like half a kilometre of distance.
            using Near = std::pair<double, size_t>;
            std::priority_queue<Near, std::vector<Near>, std::greater<Near>> wave;
            wave.push({0, mouth});
            ring[mouth] = 0;
            double spread = 0;   // share of the sphere reached, so the limit is the same at any resolution
            while (!wave.empty() && load > 0 && spread < 0.2) {
                const size_t at = wave.top().second;
                wave.pop();
                reached.push_back(at);
                spread += g.area[at];
                const double far = angle(g.dir[mouth], g.dir[at]) * R;
                const double top = e.delta_top - 0.4 * far / 1000;   // the shelf falls 0.4 m a km from the mouth
                const double drop = std::min(load, std::max(0.0, top - h[at]) * area[at]);
                h[at] += drop / area[at];
                sediment[at] += drop / area[at];
                deposited_volume += drop;
                load -= drop;
                const int32_t* nb = g.neighbours(int(at));
                for (int i = 0; i < 8; ++i)
                    if (nb[i] >= 0 && ring[nb[i]] < 0 && receiver[nb[i]] < 0)
                        ring[nb[i]] = 1, wave.push({angle(g.dir[mouth], g.dir[nb[i]]) * R + 500 * std::max(0.0, -h[nb[i]]), size_t(nb[i])});
            }
            if (load > 0) {   // a closed sea filled to the brim: spread the rest evenly over it
                double total = 0;
                for (size_t at : reached) total += area[at];
                for (size_t at : reached) h[at] += load / total, sediment[at] += load / total;
                deposited_volume += load;
            }
            for (size_t at : reached) ring[at] = -1;
            while (!wave.empty()) ring[wave.top().second] = -1, wave.pop();
        }
        // Waves and currents spread what the rivers laid at sea: diffusion of the sea floor where sediment lies, in
        // flux form between sea cells so nothing is made or lost, and never moving more than the sediment there.
        // Without it each mouth's fill order shows as rays and steps on the shelf.
        {
            const double spacing = g.spacing * R;
            const int sub = std::max(1, int(std::ceil(8 * e.marine * dt / (spacing * spacing))));
            const double coef = e.marine * dt / sub / (spacing * spacing) / 8;
            std::vector<double> flux(n);
            for (int k = 0; k < sub; ++k) {
                std::fill(flux.begin(), flux.end(), 0);
                for (size_t c = 0; c < n; ++c) {
                    if (!sea[c] || sediment[c] <= 0) continue;
                    const int32_t* nb = g.neighbours(int(c));
                    double out = 0;
                    double give[8] = {};
                    for (int i = 0; i < 8; ++i) {
                        const int m = nb[i];
                        if (m < 0 || !sea[m] || h[m] >= h[c]) continue;
                        give[i] = coef * (h[c] - h[m]) * area[c];   // m³ towards the lower neighbour
                        out += give[i];
                    }
                    if (out <= 0) continue;
                    const double scale = std::min(1.0, sediment[c] * area[c] / out);
                    for (int i = 0; i < 8; ++i)
                        if (give[i] > 0) flux[c] -= give[i] * scale, flux[nb[i]] += give[i] * scale;
                }
                for (size_t c = 0; c < n; ++c) {
                    if (flux[c] == 0) continue;
                    h[c] += flux[c] / area[c];
                    sediment[c] = std::max(0.0, sediment[c] + flux[c] / area[c]);
                }
            }
        }
    }

    t.elevation.resize(n);
    t.receiver = receiver;
    t.discharge.resize(n);
    t.eroded.resize(n);
    t.sediment.resize(n);
    t.lake.resize(n);
    for (size_t c = 0; c < n; ++c) {
        t.elevation[c] = float(h[c]);
        t.discharge[c] = float(q[c] / SECONDS_PER_YEAR);
        t.eroded[c] = float(eroded[c]);
        t.sediment[c] = float(sediment[c]);
        t.lake[c] = sea[c] ? 0.f : float(std::max(0.0, filled[c] - h[c] - rough[c]));
        if (t.lake[c] < POND) t.lake[c] = 0;
    }
    // Net volumes for the mass balance: rock cut from the bed against sediment still lying anywhere. Sediment
    // picked up and laid down again does not count twice.
    (void)eroded_volume;
    (void)deposited_volume;
    t.sea_rise = float(sea_shift);
    t.eroded_volume = t.deposited_volume = 0;
    for (size_t c = 0; c < n; ++c) t.eroded_volume += eroded[c] * area[c] * 1e-9, t.deposited_volume += sediment[c] * area[c] * 1e-9;

    // Rock now at the surface: fresh sediment over what lies beneath, or the base rock where the top was cut through.
    for (size_t c = 0; c < n; ++c) {
        if (sediment[c] > 30 && h[c] > -200) {
            t.rock_base[c] = t.rock_top[c];
            t.rock_top[c] = uint8_t(Rock::Sediment);
            t.cover[c] = float(sediment[c]);
        } else if (eroded[c] > t.cover[c] && t.cover[c] > 0) {
            t.rock_top[c] = t.rock_base[c];
            t.cover[c] = 0;
        } else {
            t.cover[c] = float(std::max(0.0, t.cover[c] - eroded[c]));
        }
    }
    // The climate of the finished ground, keeping the ice that did the eroding.
    const auto ice = t.ice;
    climate(t);
    t.ice = ice;
}

}  // namespace tectonics
