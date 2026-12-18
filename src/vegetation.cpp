#include "geology.h"
#include "vegetation.h"
#include "planet.h"
#include "rivers.h"
#include "sites.h"
#include "terrain.h"
#include "../shaders/flora_hash.h"

#include <algorithm>
#include <cmath>
#include <map>

namespace {
using glm::dvec3;
using glm::vec2;
using glm::vec4;
#include "../shaders/community.h"

constexpr int N = terrain::N;

float smooth(float lo, float hi, float x) {
    const float t = std::clamp((x - lo) / (hi - lo), 0.f, 1.f);
    return t * t * (3 - 2 * t);
}

// As clumps() in shaders/flora.comp.
float clumps(uint32_t face, float x, float y) {
    const vec2 i = glm::floor(vec2(x, y)), f = vec2(x, y) - i, u = f * f * (3.f - 2.f * f);
    auto at = [&](uint32_t dx, uint32_t dy) { return float(flora_hash(face, uint32_t(i.x) + dx, uint32_t(i.y) + dy, 7u) & 1023u) / 1023; };
    return glm::mix(glm::mix(at(0, 0), at(1, 0), u.x), glm::mix(at(0, 1), at(1, 1), u.x), u.y);
}

uint32_t shift_of(const Body& b) {
    return uint32_t(std::max(0., std::round(std::log2(b.radius / PlanetProfile::legacy_radius))));
}

uint64_t cell_id(int body, uint32_t face, uint32_t gx, uint32_t gy) {
    return uint64_t(body) << 59 | uint64_t(face) << 56 | uint64_t(gx) << 28 | gy;
}
}  // namespace

double Tree::breaks_at(double at) const {
    const double t = std::clamp(at / std::max(trunk, 0.1), 0.0, 1.0);
    const double r = radius * glm::mix(1.0, 0.35 / 1.25, t);
    return 40e6 * 3.14159265358979 * r * r * r / 4 / std::max(at, 0.3);
}

Vegetation::Vegetation(const World& world, Ecology* ecology, const std::vector<Site>* sites)
    : world_(world), ecology_(ecology), sites_(sites) {}

// One woody cell, as shaders/flora.comp makes it on the finest patch (vertices exactly as src/terrain.cpp's build):
// everything but the soil's productivity and the ecology's edits, which change and are applied in near().
Vegetation::Potential Vegetation::cell(const Body& b, int, uint32_t face, uint32_t gx, uint32_t gy) {
    Potential out;
    const uint32_t cells = FLORA_TREE_LEVEL + shift_of(b);
    const uint32_t level = std::min<uint32_t>(uint32_t(terrain::max_level(b)), cells);
    const uint32_t shift = cells - level, side = 1u << shift;
    if (shift > 7) return out;
    const uint32_t px = gx >> shift, py = gy >> shift, cx = gx - (px << shift), cy = gy - (py << shift);
    const uint32_t h = flora_hash(face, gx, gy, 0u), h2 = flora_next(h);
    const vec2 g = (vec2(float(cx), float(cy)) + vec2(float(h & 0xffffu), float(h >> 16)) / 65536.f) / float(side) * float(N);
    const glm::ivec2 s = glm::min(glm::ivec2(g), glm::ivec2(N - 1));
    const vec2 q = g - vec2(s);

    const double total = double(uint64_t(N) << level);
    auto dir = [&](int64_t I, int64_t J) { return terrain::direction(int(face), (2.0 * double(I) - total) / total, (2.0 * double(J) - total) / total); };
    std::map<std::pair<int64_t, int64_t>, dvec3> known;
    auto pos = [&](int64_t I, int64_t J) {
        auto [it, fresh] = known.try_emplace({I, J});
        if (fresh) { const dvec3 d = dir(I, J); it->second = d * (b.radius + b.height(d)); }
        return it->second;
    };
    const int64_t I0 = int64_t(px) * N + s.x, J0 = int64_t(py) * N + s.y;
    // The nearest corner gives the cover and the scars.
    const int64_t In = I0 + (q.x >= 0.5f), Jn = J0 + (q.y >= 0.5f);

    // Cover at a vertex: the slow climate on every fourth vertex of the patch, mixed; the rest from the vertex itself.
    auto surface = [&](int64_t I, int64_t J) {
        const int64_t i = I - int64_t(px) * N, j = J - int64_t(py) * N;
        constexpr int G = N / 4 + 1;
        const int64_t gi = std::min<int64_t>(i / 4, G - 2), gj = std::min<int64_t>(j / 4, G - 2);
        const double fx = double(i - gi * 4) / 4.0, fy = double(j - gj * 4) / 4.0;
        planet::Base c[4];
        for (int k = 0; k < 4; ++k)
            c[k] = planet::base(glm::normalize(pos(int64_t(px) * N + (gi + (k & 1)) * 4, int64_t(py) * N + (gj + (k >> 1)) * 4)), b.radius);
        auto mixed = [&](double planet::Base::*f) { return glm::mix(glm::mix(c[0].*f, c[1].*f, fx), glm::mix(c[2].*f, c[3].*f, fx), fy); };
        const planet::Base base{mixed(&planet::Base::t0), mixed(&planet::Base::m0), mixed(&planet::Base::coast),
                                mixed(&planet::Base::belt), mixed(&planet::Base::dry)};
        const dvec3 p = pos(I, J), d = glm::normalize(p);
        const Climate cl = planet::finish(base, glm::length(p) - b.radius - b.sea, b.rivers ? b.rivers->distance(d) : 1e9);
        return terrain::pack_surface(planet::classify(cl, base.dry), cl.moisture);
    };
    if (b.geology && b.geology->woody_bank && b.rivers &&
        terrain::pack_bank(b.rivers->distance(glm::normalize(pos(In,Jn))))<b.geology->woody_bank) return out;
    const uint32_t sf = surface(In, Jn);
    const uint32_t ba = sf & 15u, bb = sf >> 4 & 15u;
    if (std::min(ba, bb) > 13 || (BIOME_TREES[ba] + BIOME_SHRUBS[ba] + BIOME_TREES[bb] + BIOME_SHRUBS[bb]) <= 0) return out;
    const unsigned wear = b.scars ? b.scars->sample(glm::normalize(pos(In, Jn)) * b.radius).cover : 0;
    out.disturbance = float(wear & 15u) / 15.f;
    if (1.f - smooth(.04f, .48f, out.disturbance) <= .03f) return out;

    const dvec3 A = pos(I0, J0), B = pos(I0 + 1, J0), C = pos(I0, J0 + 1), D = pos(I0 + 1, J0 + 1);
    const dvec3 local = q.x >= q.y ? A + (B - A) * double(q.x) + (D - B) * double(q.y) : A + (C - A) * double(q.y) + (D - C) * double(q.x);
    if (b.geology) for (const auto& area:b.geology->clearings)
        if (area.contains(local)) return out;
    if (glm::length(local) < b.radius + b.sea + .3) return out;   // under the sea
    auto normal = [&](int64_t I, int64_t J) {
        if (!I || !J || I==total || J==total)
            return terrain::seam_normal(b,glm::normalize(pos(I,J)),1.5707963267948966/total);
        return glm::normalize(glm::cross(pos(I + 1, J) - pos(I - 1, J), pos(I, J + 1) - pos(I, J - 1)));
    };
    const dvec3 up = glm::normalize(local);
    const dvec3 n = glm::normalize(glm::mix(glm::mix(normal(I0, J0), normal(I0 + 1, J0), double(q.x)),
                                            glm::mix(normal(I0, J0 + 1), normal(I0 + 1, J0 + 1), double(q.x)), double(q.y)));
    const float flat_ = float(glm::dot(n, up));
    const float r1 = float(h2 & 0xffffu) / 65536.f, r2 = float(h2 >> 16) / 65536.f;
    const float blend = float(sf >> 8 & 15u) / 30, wet = float(sf >> 12 & 15u) / 15;
    vec4 weight = glm::mix(woody_community(int(ba), wet), woody_community(int(bb), wet), blend);
    const float slope = smooth(.78f, .93f, flat_);
    const float k1 = slope * (.35f + .9f * clumps(face, float(gx) / 11, float(gy) / 11));
    weight.x *= k1, weight.y *= k1, weight.z *= k1;
    weight.w *= (.3f + .7f * slope) * (.5f + clumps(face, float(gx) / 5, float(gy) / 5));
    const float total_woody = weight.x + weight.y + weight.z + weight.w;
    if (total_woody <= 0) return out;
    const float pick = float(flora_next(h2) & 65535u) / 65536 * total_woody;
    const int kind = pick < weight.x ? 0 : pick < weight.x + weight.y ? 1 : pick < weight.x + weight.y + weight.z ? 2 : 3;
    float tall = kind == 1 ? 11 + 15 * r2 : kind == 2 ? 4.5f + 4 * r2 : 8 + 13 * r2;
    tall = kind == 3 ? .5f + 1.6f * r2 * (.5f + wet) : tall * (.7f + .4f * wet);

    out.any = true;
    Tree& t = out.tree;
    t.root = b.pos + local - up * .15;
    t.up = up;
    t.height = tall;
    t.kind = kind;
    t.cell = {2u * face, gx, gy};
    out.r1 = r1, out.woody = total_woody;   // whether it grows also depends on the soil's productivity (near)
    return out;
}

std::vector<Tree> Vegetation::near(const dvec3& centre, double reach) {
    std::vector<Tree> found;
    int body = 0;
    for (size_t i = 0; i < world_.bodies.size(); ++i)
        if (&world_.bodies[i] == &world_.nearest(centre)) body = int(i);
    const Body& b = world_.bodies[size_t(body)];
    if (b.kind != Kind::Planet) return found;
    const uint32_t cells = FLORA_TREE_LEVEL + shift_of(b);
    const uint32_t level = std::min<uint32_t>(uint32_t(terrain::max_level(b)), cells);
    const double cell_m = b.radius * 1.5707963 / double(1u << cells);   // at a face's middle; down to ~0.7 of it at its edges
    const dvec3 up = glm::normalize(centre - b.pos);
    const dvec3 e1 = glm::normalize(glm::cross(std::abs(up.y) < 0.9 ? dvec3(0, 1, 0) : dvec3(1, 0, 0), up)), e2 = glm::cross(up, e1);
    const dvec3 ground = b.pos + up * (b.radius + b.height(up));
    // Every cell under a fine grid of directions around the place (crossing faces where it must).
    std::vector<uint64_t> ids;
    const double step = cell_m * 0.45;
    const int span = int(std::ceil((reach + 2 * cell_m) / step));
    for (int j = -span; j <= span; ++j)
        for (int i = -span; i <= span; ++i) {
            const dvec3 p = ground + e1 * (i * step) + e2 * (j * step) - b.pos;
            const terrain::Key k = terrain::under(body, glm::normalize(p), int(cells));
            ids.push_back(cell_id(body, k.face, k.x, k.y));
        }
    std::sort(ids.begin(), ids.end());
    ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
    std::map<Ecology::Cell, float> grown;
    if (ecology_) for (const auto& e : ecology_->edits()) grown[e.cell] = e.growth;
    std::map<uint64_t, double> productivity;   // per finest patch, from its centre as the renderer does
    for (uint64_t id : ids) {
        const uint32_t face = uint32_t(id >> 56 & 7), gx = uint32_t(id >> 28 & 0xfffffff), gy = uint32_t(id & 0xfffffff);
        auto it = cells_.find(id);
        if (it == cells_.end()) {
            // Evict only derived placement. The Ecology edit ledger and
            // temporary fell set outlive every traversal of the cache.
            if (order_.size()==capacity) {
                cells_.erase(order_.front());
                order_.pop_front();
            }
            it=cells_.emplace(id,cell(b,body,face,gx,gy)).first;
            order_.push_back(id);
        }
        const Potential& pt = it->second;
        if (!pt.any || glm::length(pt.tree.root - centre) > reach) continue;
        float maturity = 1;
        if (auto g = grown.find(pt.tree.cell); g != grown.end()) maturity = g->second;
        if (felled_.count(pt.tree.cell)) maturity = 0;
        if (maturity <= 0) continue;
        maturity *= 1.f - smooth(.04f, .48f, pt.disturbance);
        if (maturity <= .03f) continue;
        const uint32_t shift = cells - level, px = gx >> shift, py = gy >> shift;
        const uint64_t patch = uint64_t(face) << 56 | uint64_t(px) << 28 | py;
        auto pr = productivity.find(patch);
        if (pr == productivity.end()) {
            double prod = 1;
            if (ecology_) {
                const double total = double(uint64_t(N) << level);
                const dvec3 d = terrain::direction(int(face), (2.0 * (double(px) * N + N / 2) - total) / total, (2.0 * (double(py) * N + N / 2) - total) / total);
                prod = float(Ecology::productivity(ecology_->sample(d * (b.radius + b.height(d)))));
            }
            if (b.geology) prod=float(prod)*b.geology->density;
            pr = productivity.emplace(patch, prod).first;
        }
        if (pt.r1 >= pt.woody * float(pr->second)) continue;
        if (sites_) {
            bool cleared = false;
            for (const Site& s : *sites_) {
                const bool rail = s.surface == Site::Surface::Rail;
                const glm::dvec2 v = s.local(pt.tree.root + pt.tree.up * .15) - glm::dvec2(0, rail ? 15 : 6);
                if (std::abs(v.x) < (rail ? 49 : 14) && std::abs(v.y) < (rail ? 48 : 14) &&
                    std::abs(glm::dot(pt.tree.root - s.centre, glm::normalize(s.centre - b.pos))) < 50) cleared = true;
            }
            if (cleared) continue;
        }
        Tree t = pt.tree;
        t.height *= maturity;
        const double share = t.kind == 1 ? .92 : t.kind == 2 ? .62 : t.kind == 3 ? .18 : .55;
        const double thick = t.height * (t.kind == 1 ? .016 : t.kind == 2 ? .022 : t.kind == 3 ? .02 : .019) + .04;
        t.trunk = t.height * share;
        t.radius = thick * 1.25 * (t.kind == 3 ? .6 : 1);
        found.push_back(t);
    }
    return found;
}

void Vegetation::fell(const Tree& t) {
    if (ecology_) ecology_->disturb(t.cell);
    else felled_.insert(t.cell);
}
