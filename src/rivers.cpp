#include "terrain_bake.h"
#include <numbers>
#include <stdexcept>
#include "rivers.h"
#include "noise.h"
#include "planet.h"
#include "terrain.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <queue>
#include <thread>

using glm::dvec3;

static constexpr int R = Rivers::RES, FACE = R * R, CELLS = 6 * FACE;

int Rivers::cell(const dvec3& dir) const {
    if(bake_) return int(bake_->cell_index(dir.x,dir.y,dir.z));
    const terrain::Key k = terrain::under(0, dir, 8);
    static_assert(1 << 8 == R);
    return int(k.face) * FACE + int(k.y) * R + int(k.x);
}

dvec3 Rivers::centre(int c) const {
    if(bake_) {
        int n=int(bake_->side());
        auto p=bake_->cell_direction(c/(n*n),c%n,(c/n)%n);
        return {p[0],p[1],p[2]};
    }
    const int face = c / FACE, j = c / R % R, i = c % R;
    return terrain::direction(face, (2 * (i + 0.5)) / R - 1, (2 * (j + 0.5)) / R - 1);
}

Rivers::Rivers(double radius) : radius_(radius) {
    const auto t0 = std::chrono::steady_clock::now();
    ground.resize(CELLS), filled.resize(CELLS), flow.resize(CELLS), down.assign(CELLS, -1), sea.resize(CELLS), river.resize(CELLS);
    near_.assign(size_t(CELLS) * 8, -1);
    std::vector<float> rain(CELLS), loss(CELLS);

    // Height and rain of each cell, a face to a thread. Only what a cell can show: the finer octaves would only be noise.
    const double texel = radius * 1.5708 / R;
    std::vector<std::thread> threads;
    for (int face = 0; face < 6; ++face)
        threads.emplace_back([&, face] {
            for (int k = face * FACE; k < (face + 1) * FACE; ++k) {
                const dvec3 d = centre(k);
                const double h = planet::height(d * radius, texel);
                const planet::Base b = planet::base(d, radius);
                ground[size_t(k)] = float(h);
                sea[size_t(k)] = h < 0;
                // Ice holds its water: no rivers run from or across frozen ground.
                const double thaw = glm::smoothstep(-9.0, -4.0, b.t0 - 6.5e-3 * std::max(h, 0.0));
                rain[size_t(k)] = float((b.m0 * b.m0 + 0.02) * thaw);
                // Water soaks away and dries up, little where it is wet and cool, much in deserts.
                loss[size_t(k)] = float(0.01 + 0.14 * glm::smoothstep(0.35, 0.05, b.m0) * glm::smoothstep(0.0, 20.0, b.t0) + 0.5 * (1 - thaw));
                const int j = k / R % R, i = k % R;
                int n = 0;
                for (int dj = -1; dj <= 1; ++dj)
                    for (int di = -1; di <= 1; ++di) {
                        if (!di && !dj) continue;
                        // Past the edge of a face the same formula goes on a little, onto the next face.
                        const dvec3 o = terrain::direction(face, (2 * (i + 0.5 + di)) / R - 1, (2 * (j + 0.5 + dj)) / R - 1);
                        const int c = cell(o);
                        near_[size_t(k) * 8 + size_t(n++)] = c == k ? -1 : c;
                    }
            }
        });
    for (auto& t : threads) t.join();

    // Fill every hollow from the sea inwards (priority flood). The cell a cell was reached from is where its water goes.
    std::vector<int32_t> order;   // from the sea uphill
    order.reserve(CELLS);
    using Item = std::pair<float, int32_t>;
    std::priority_queue<Item, std::vector<Item>, std::greater<>> open;
    std::vector<uint8_t> seen(CELLS);
    for (int k = 0; k < CELLS; ++k)
        if (sea[size_t(k)]) {
            seen[size_t(k)] = 1;
            filled[size_t(k)] = ground[size_t(k)];
            open.push({ground[size_t(k)], k});
        }
    while (!open.empty()) {
        const auto [h, k] = open.top();
        open.pop();
        order.push_back(k);
        for (int n = 0; n < 8; ++n) {
            const int32_t c = near_[size_t(k) * 8 + size_t(n)];
            if (c < 0 || seen[size_t(c)]) continue;
            seen[size_t(c)] = 1;
            filled[size_t(c)] = std::max(ground[size_t(c)], std::nextafter(h, 1e9f) + 0.01f);
            down[size_t(c)] = k;
            open.push({filled[size_t(c)], c});
        }
    }
    // Land no sea can be reached from keeps its own water.
    for (int k = 0; k < CELLS; ++k)
        if (!seen[size_t(k)]) filled[size_t(k)] = ground[size_t(k)];

    // Water gathers downhill, losing some on the way.
    for (int k = 0; k < CELLS; ++k) flow[size_t(k)] = rain[size_t(k)];
    for (size_t o = order.size(); o-- > 0;) {
        const int32_t k = order[o], d = down[size_t(k)];
        if (sea[size_t(k)] || d < 0) continue;
        flow[size_t(d)] += flow[size_t(k)] * (1 - loss[size_t(k)]);
    }
    // A river where more gathers than in all but a few cells of the land.
    std::vector<float> land;
    for (int k = 0; k < CELLS; ++k)
        if (!sea[size_t(k)]) land.push_back(flow[size_t(k)]);
    if (!land.empty()) {
        const size_t q = size_t(double(land.size()) * 0.965);
        std::nth_element(land.begin(), land.begin() + ptrdiff_t(q), land.end());
        threshold = land[q];
    }
    std::vector<std::vector<uint32_t>> at(CELLS);
    for (int k = 0; k < CELLS; ++k) {
        const int32_t d = down[size_t(k)];
        if (sea[size_t(k)] || d < 0 || flow[size_t(k)] < threshold) continue;
        river[size_t(k)] = 1;
        const double f = flow[size_t(k)] / threshold;
        const uint32_t s = uint32_t(segments_.size());
        segments_.push_back({centre(k), centre(d), float(std::clamp(10 * std::sqrt(f), 10.0, 450.0)), float(f)});
        at[size_t(k)].push_back(s);
        at[size_t(d)].push_back(s);
    }
    first_.assign(CELLS + 1, 0);
    for (int k = 0; k < CELLS; ++k) {
        first_[size_t(k) + 1] = first_[size_t(k)] + uint32_t(at[size_t(k)].size());
        list_.insert(list_.end(), at[size_t(k)].begin(), at[size_t(k)].end());
    }
    seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
}

Rivers::Rivers(std::shared_ptr<const yd::terrain::Bake> source) : bake_(std::move(source)) {
    if(!bake_) throw std::invalid_argument("missing drainage");
    const auto start=std::chrono::steady_clock::now();
    radius_=bake_->circumference_m()/(2*std::numbers::pi);
    int n=int(bake_->side()), count=int(bake_->receivers().size());
    ground=bake_->global_ground();
    filled=ground;
    flow=bake_->discharge();
    down=bake_->receivers();
    sea.resize(count); river.resize(count);
    near_.assign(size_t(count)*8,-1);
    threshold=150; // T5 discharge in cubic metres per second
    std::vector<std::vector<uint32_t>> bins(count);
    for(int c=0;c<count;++c) {
        auto water=bake_->water_kind()[c];
        sea[c]=water==1;
        river[c]=water==5;
        if(water==3 || water==4 || sea[c]) down[c]=-1;
        int index=0;
        for(int j=-1;j<=1;++j) for(int i=-1;i<=1;++i) {
            if(!i && !j) continue;
            auto d=bake_->cell_direction(c/(n*n),c%n+i,(c/n)%n+j);
            near_[size_t(c)*8+index++]=int(bake_->cell_index(d[0],d[1],d[2]));
        }
        int target=down[c];
        if(!river[c] || target<0) continue;
        uint32_t id=uint32_t(segments_.size());
        segments_.push_back({centre(c),centre(target),float(4.5*std::sqrt(flow[c])),float(flow[c]/threshold)});
        bins[c].push_back(id);
        bins[target].push_back(id);
    }
    first_.resize(count+1);
    for(int c=0;c<count;++c) {
        list_.insert(list_.end(),bins[c].begin(),bins[c].end());
        first_[c+1]=uint32_t(list_.size());
    }
    seconds=std::chrono::duration<double>(std::chrono::steady_clock::now()-start).count();
}

double Rivers::distance(const dvec3& dir) const {
    const int c = cell(dir);
    // Any segment nearby? Most of the land has none.
    bool any = first_[size_t(c) + 1] > first_[size_t(c)];
    for (int n = 0; n < 8 && !any; ++n) {
        const int32_t o = near_[size_t(c) * 8 + size_t(n)];
        any = o >= 0 && first_[size_t(o) + 1] > first_[size_t(o)];
    }
    if (!any) return bake_ ? bake_->river_bank(dir.x,dir.y,dir.z,1e9) : 1e9;
    // Bends: the straight courses between cells are looked at from a place pushed about.
    const dvec3 p = dir * radius_, w = p / 9000.0;
    const dvec3 bent = bake_ ? dir : glm::normalize(dir + dvec3(noise(w, 300), noise(w, 301), noise(w, 302)) * (2200.0 / radius_));
    double best = 1e9;
    auto look = [&](int cell) {
        for (uint32_t i = first_[size_t(cell)]; i < first_[size_t(cell) + 1]; ++i) {
            const Segment& s = segments_[list_[i]];
            const dvec3 ab = s.b - s.a;
            const double t = glm::clamp(glm::dot(bent - s.a, ab) / std::max(glm::dot(ab, ab), 1e-30), 0.0, 1.0);
            const dvec3 projected=s.a+ab*t;
            // Compare on the sphere. A coarse chord can be tens of metres below the surface.
            best=std::min(best,glm::length(bent-(bake_?glm::normalize(projected):projected))*radius_-s.width*.5);
        }
    };
    look(c);
    for (int n = 0; n < 8; ++n)
        if (const int32_t o = near_[size_t(c) * 8 + size_t(n)]; o >= 0) look(o);
    return bake_ ? bake_->river_bank(dir.x,dir.y,dir.z,best) : best;
}
