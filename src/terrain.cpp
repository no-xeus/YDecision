#include "terrain.h"
#include "rivers.h"
#include <algorithm>
#include <array>
#include <cmath>

using glm::dvec3;
using glm::vec3;

namespace terrain {

static const dvec3 AXES[6] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
static const double QUARTER = 0.78539816339744830962;

dvec3 direction(int face, double u, double v) {
    const dvec3 n = AXES[face], a(n.y, n.z, n.x), b = glm::cross(n, a);   // a x b = n
    // The tangent makes patches nearly the same size across a face.
    auto tangent=[](double t){ return std::abs(t)==1 ? t : std::tan(t*QUARTER); };
    return glm::normalize(n + a*tangent(u) + b*tangent(v));
}

// A face-local halo samples a different pair of slopes on either side of
// an edge. At shared vertices use the same tangent stencil on every face.
dvec3 seam_normal(const Body& b, dvec3 up, double step) {
    // At least two components tie on an edge, so Y cannot be parallel.
    const auto right=glm::normalize(glm::cross(dvec3(0,1,0),up));
    auto sample=[&](dvec3 offset){
        auto d=glm::normalize(up+offset*step);
        return d*(b.radius+b.height(d));
    };
    auto slope=[&](dvec3 axis){ return sample(axis)-sample(-axis); };
    return glm::normalize(glm::cross(slope(right),slope(glm::cross(up,right))));
}

Key under(int body, const dvec3& dir, int level) {
    int face = 0;
    for (int f = 1; f < 6; ++f)
        if (glm::dot(AXES[f], dir) > glm::dot(AXES[face], dir)) face = f;
    const dvec3 n = AXES[face], a(n.y, n.z, n.x), b = glm::cross(n, a);
    const double depth = glm::dot(n, dir), count = double(1u << level);
    auto cell = [&](const dvec3& axis) {
        const double u = std::atan(glm::dot(axis, dir) / depth) / QUARTER;
        return uint32_t(std::clamp((u + 1) * 0.5 * count, 0.0, count - 1));
    };
    return {uint8_t(body), uint8_t(face), uint8_t(level), cell(a), cell(b)};
}

double range(const Body& b, int level) { return DETAIL * b.radius * 1.57079632679 / double(1u << level); }

int max_level(const Body& b) {
    // Squares of about 40 cm at the finest.
    return std::max(0, int(std::round(std::log2(b.radius * 1.57079632679 / N / 0.4))));
}

static uint32_t pack_normal(vec3 n) {   // octahedral
    n /= std::abs(n.x) + std::abs(n.y) + std::abs(n.z);
    glm::vec2 e(n.x, n.y);
    if (n.z < 0) e = (1.0f - glm::abs(glm::vec2(n.y, n.x))) * glm::vec2(n.x >= 0 ? 1 : -1, n.y >= 0 ? 1 : -1);
    const int x = int(std::round(glm::clamp(e.x, -1.f, 1.f) * 32767)), y = int(std::round(glm::clamp(e.y, -1.f, 1.f) * 32767));
    return uint32_t(x & 0xffff) | uint32_t(y & 0xffff) << 16;
}

uint32_t pack_bank(double metres) {
    return uint32_t(glm::clamp(std::round(metres*4)+64,0.,255.));
}

uint32_t pack_surface(const Biomes& b, double moisture) {
    const uint32_t blend = uint32_t(std::clamp(int(std::lround(b.blend * 30)), 0, 15));
    const uint32_t wet = uint32_t(std::clamp(int(std::lround(moisture * 15)), 0, 15));
    return uint32_t(b.a) | uint32_t(b.b) << 4 | blend << 8 | wet << 12;
}

// Parent interpolation residual includes curvature and displacement. A
// steep face gets a larger allowance for unresolved silhouette detail.
// Never prune contact or let this heuristic skip two successive levels.
double Error::threshold(double distance,double pitch,double focal) const {
    if (focal<=0 || distance<=100) return distance;
    double pixels=focal*(bend+.12*pitch*slope)/distance;
    double weight=glm::smoothstep(.15,.85,pixels);
    return std::max(100.,distance*(.60+.40*weight));
}

Mesh build(const Body& b, Key key) {
    constexpr int B = 2, W = N + 1 + 2 * B;   // a border of two, for normals that agree with the neighbours
    static thread_local std::array<dvec3, W * W> pos;
    static thread_local std::array<double, W * W> high;
    const double total = double(uint64_t(N) << key.level);
    auto at = [](int i, int j) { return (j + B) * W + i + B; };

    for (int j = -B; j <= N + B; ++j)
        for (int i = -B; i <= N + B; ++i) {
            // Whole numbers until the division: a vertex shared by two patches gets exactly the same place in both.
            const double u = (2 * (double(key.x) * N + i) - total) / total;
            const double v = (2 * (double(key.y) * N + j) - total) / total;
            const dvec3 d = direction(key.face, u, v);
            const double h = b.height(d);
            high[at(i, j)] = h;
            pos[at(i, j)] = d * (b.radius + h);
        }
    auto normal = [&](int i, int j, int s) {
        auto u=key.x*N+i, v=key.y*N+j;
        if (u==0 || v==0 || u==total || v==total)
            return seam_normal(b,glm::normalize(pos[at(i,j)]),2*QUARTER*s/total);
        return glm::normalize(glm::cross(pos[at(i + s, j)] - pos[at(i - s, j)], pos[at(i, j + s)] - pos[at(i, j - s)]));
    };

    // The slow part of the climate on a grid of every fourth vertex; the rest from the height and rivers of each vertex.
    constexpr int G = N / 4 + 1;
    static thread_local std::array<planet::Base, G * G> slow;
    static thread_local std::array<uint32_t, (N + 1) * (N + 1)> cover;
    static thread_local std::array<uint32_t, (N + 1) * (N + 1)> banks;
    Mesh m;
    const bool planet = b.kind == Kind::Planet;
    if (planet) {
        for (int j = 0; j < G; ++j)
            for (int i = 0; i < G; ++i) slow[size_t(j * G + i)] = planet::base(glm::normalize(pos[at(i * 4, j * 4)]), b.radius);
        for (int j = 0; j <= N; ++j)
            for (int i = 0; i <= N; ++i) {
                const int gi = std::min(i / 4, G - 2), gj = std::min(j / 4, G - 2);
                const double fx = (i - gi * 4) / 4.0, fy = (j - gj * 4) / 4.0;
                auto mixed = [&](double planet::Base::*f) {
                    const auto& s00 = slow[size_t(gj * G + gi)], &s10 = slow[size_t(gj * G + gi + 1)];
                    const auto& s01 = slow[size_t((gj + 1) * G + gi)], &s11 = slow[size_t((gj + 1) * G + gi + 1)];
                    return glm::mix(glm::mix(s00.*f, s10.*f, fx), glm::mix(s01.*f, s11.*f, fx), fy);
                };
                const planet::Base base{mixed(&planet::Base::t0), mixed(&planet::Base::m0), mixed(&planet::Base::coast),
                                        mixed(&planet::Base::belt), mixed(&planet::Base::dry)};
                const dvec3 d = glm::normalize(pos[at(i, j)]);
                const Climate c = planet::finish(base, high[at(i, j)] - b.sea, b.rivers ? b.rivers->distance(d) : 1e9);
                // Four low bits per octahedral component retain 12 bits per axis.
                // Bank offset in 25 cm steps, saturated outside the flood zone.
                auto bank = pack_bank(c.river);
                banks[size_t(j*(N+1)+i)] = (bank&15) | ((bank>>4)<<16);
                m.channel |= bank < 128;
                cover[size_t(j * (N + 1) + i)] = pack_surface(planet::classify(c, base.dry), c.moisture);
            }
    }

    m.key = key;
    m.centre = pos[at(N / 2, N / 2)];
    m.verts.resize(VERTS);
    for (int j = 0; j <= N; ++j)
        for (int i = 0; i <= N; ++i) {
            // On the parent, a vertex with an odd index is the middle of an edge or of the diagonal.
            const int a = i & 1, c = j & 1;
            const dvec3 p = pos[at(i, j)], parent = 0.5 * (pos[at(i - a, j - c)] + pos[at(i + a, j + c)]);
            Vertex& o = m.verts[j * (N + 1) + i];
            o.pos = vec3(p - m.centre);
            o.height = float(high[at(i, j)]);
            o.morph = vec3(parent - p);
            auto fine=normal(i,j,1);
            m.error.bend=std::max(m.error.bend,glm::length(parent-p));
            m.error.slope=std::max(m.error.slope,1.-glm::dot(fine,glm::normalize(p)));
            o.normal = pack_normal(vec3(fine));
            o.parent_normal = pack_normal(vec3(glm::normalize(normal(i - a, j - c, 2) + normal(i + a, j + c, 2))));
            if (planet) {
                auto bits = banks[size_t(j*(N+1)+i)];
                o.normal = (o.normal & 0xfff0fff0u) | bits;
                // Only the fine normal carries river stage. The parent has two spare nibbles.
                unsigned wear = b.scars ? b.scars->sample(glm::normalize(p)*b.radius).cover : 0;
                o.parent_normal = (o.parent_normal & 0xfff0fff0u) | (bits ^ ((wear&15) | ((wear>>4)<<16)));
            }
            // The parent has no vertex in the middle of an edge: it takes that of one end.
            o.surface = planet ? cover[size_t(j * (N + 1) + i)] | cover[size_t((j - c) * (N + 1) + i - a)] << 16 : 0;
        }
    const double drop = 3 * b.radius * 1.57079632679 / total;
    int k = (N + 1) * (N + 1);
    for (int side = 0; side < 4; ++side)
        for (int t = 0; t <= N; ++t) {
            const int i = side == 0 ? t : side == 1 ? N : side == 2 ? t : 0;
            const int j = side == 0 ? 0 : side == 1 ? t : side == 2 ? N : t;
            Vertex o = m.verts[j * (N + 1) + i];
            o.pos -= vec3(glm::normalize(pos[at(i, j)]) * drop);
            m.verts[k++] = o;
        }
    float reach = 0;
    for (const Vertex& v : m.verts) reach = std::max({reach, glm::length(v.pos), glm::length(v.pos + v.morph)});
    m.reach = reach;
    return m;
}

std::vector<uint16_t> indices() {
    std::vector<uint16_t> out;
    auto tri = [&](int a, int b, int c) { out.insert(out.end(), {uint16_t(a), uint16_t(b), uint16_t(c)}); };
    for (int j = 0; j < N; ++j)
        for (int i = 0; i < N; ++i) {
            const int a = j * (N + 1) + i, b = a + 1, c = a + N + 1, d = c + 1;
            tri(a, b, d);
            tri(a, d, c);
        }
    for (int side = 0; side < 4; ++side)
        for (int t = 0; t < N; ++t) {
            auto edge = [&](int q) {
                return side == 0 ? q : side == 1 ? q * (N + 1) + N : side == 2 ? N * (N + 1) + q : q * (N + 1);
            };
            const int a = edge(t), b = edge(t + 1), c = (N + 1) * (N + 1) + side * (N + 1) + t, d = c + 1;
            if (side == 0 || side == 1) {   // facing away from the patch
                tri(a, c, b);
                tri(b, c, d);
            } else {
                tri(a, b, c);
                tri(b, d, c);
            }
        }
    return out;
}

Streamer::Streamer(const World& world, uint32_t slots, int threads) : source_(world), world_(world) {
    for (uint32_t i = slots; i-- > 0;) free_.push_back(i);
    if (threads <= 0) threads = std::max(1, int(std::thread::hardware_concurrency()) - 2);
    for (int i = 0; i < threads; ++i) threads_.emplace_back([this] { work(); });
}

Streamer::~Streamer() {
    {
        std::lock_guard l(lock_);
        stop_ = true;
    }
    wake_.notify_all();
    for (auto& t : threads_) t.join();
}

void Streamer::work() {
    std::unique_lock l(lock_);
    for (;;) {
        wake_.wait(l, [&] { return stop_ || (!queue_.empty() && busy_.size()<MAX_BUSY); });
        if (stop_) return;
        const auto request=queue_.back();
        const Key key = request.key;
        queue_.pop_back();
        busy_.insert(key.id());
        Body body = world_.bodies[key.body];
        l.unlock();
        auto start=std::chrono::steady_clock::now();
        Mesh m = build(body, key);
        auto end=std::chrono::steady_clock::now();
        m.build_ms=std::chrono::duration<double,std::milli>(end-start).count();
        m.requested=request.requested;
        m.latency_ms=std::chrono::duration<double,std::milli>(end-request.requested).count();
        l.lock();
        if (body.scars != world_.bodies[key.body].scars) {
            busy_.erase(key.id());
            continue;
        }
        done_.push_back(std::move(m));
    }
}

bool Streamer::free_some() {
    if (!free_.empty()) return true;
    std::vector<std::pair<uint64_t, uint64_t>> old;   // when last used, id
    for (auto& [id, n] : nodes_)
        if (n.used + 4 < frame_ && n.key.level > 0) old.push_back({n.used, id});   // the card may still read newer ones
    const size_t count = std::min<size_t>(old.size(), 256);
    // Of patches as old as each other the smaller go first, as a patch is always used when its children are.
    std::partial_sort(old.begin(), old.begin() + count, old.end(), [&](auto& a, auto& b) {
        return a.first != b.first ? a.first < b.first : (a.second >> 48 & 31) > (b.second >> 48 & 31);
    });
    for (size_t i = 0; i < count; ++i) {
        auto it = nodes_.find(old[i].second);
        free_.push_back(it->second.slot);
        dirty_.erase(it->first);
        nodes_.erase(it);
    }
    return !free_.empty();
}

// Only rebuild coarse ancestors if a sampled vertex (including the normal
// border) can be touched. Angle in either face axis changes by at most
// radius/depth radians, with margin for a point close to a face edge.
static bool samples(Key key, const Scars::Mark& mark) {
    auto n=AXES[key.face], a=dvec3(n.y,n.z,n.x);
    double depth=glm::dot(n,mark.centre);
    if (depth<=mark.radius) return false;
    // At a face boundary, off-grid normal samples may hit a small scar
    // missed by the regular lattice test. The caller already checked reach.
    double scale=double(uint64_t(N)<<key.level)*.5;
    auto near_seam=[&](dvec3 axis,uint32_t k){
        if (k!=0 && k+1!=(1u<<key.level)) return false;
        const double edge=std::abs(depth-std::abs(glm::dot(mark.centre,axis)))/std::sqrt(2.);
        return edge<=mark.radius+glm::length(mark.centre)*2*QUARTER/scale;
    };
    if (near_seam(a,key.x) || near_seam(glm::cross(n,a),key.y)) return true;
    double margin=scale*mark.radius/((depth-mark.radius)*QUARTER);
    auto overlaps=[&](dvec3 axis,uint32_t k) {
        double u=scale*(1+std::atan(glm::dot(axis,mark.centre)/depth)/QUARTER)-double(k)*N;
        return u>=-2-margin && u<=N+2+margin && std::abs(u-std::round(u))<=margin;
    };
    return overlaps(a,key.x) && overlaps(glm::cross(n,a),key.y);
}

std::vector<std::pair<uint32_t, Mesh>> Streamer::collect(size_t most) {
    std::vector<std::pair<uint32_t, Mesh>> out;
    auto& planet = world_.bodies.front();
    auto next = source_.bodies.front().scars;
    if (planet.scars != next) {
        // Walking normally changes just one bin. Compare immutable projections
        // before testing patch bounds, including the border used for normals.
        const std::vector<Scars::Mark> empty;
        const auto& old = planet.scars ? planet.scars->marks : empty;
        const auto& fresh = next ? next->marks : empty;
        std::vector<Scars::Mark> changed;
        for (size_t i=0;i<std::max(old.size(),fresh.size());++i) {
            if (i<old.size() && i<fresh.size() && old[i]==fresh[i]) continue;
            if (i<old.size()) changed.push_back(old[i]);
            if (i<fresh.size()) changed.push_back(fresh[i]);
        }
        for (auto& [id,n] : nodes_) {
            if (n.key.body) continue;
            auto centre = glm::normalize(n.centre)*planet.radius;
            for (auto& m : changed)
                if (glm::length(m.centre-centre) <= m.radius+1.25*n.reach && samples(n.key,m)) {
                    dirty_.insert(id);
                    break;
                }
        }
        std::lock_guard l(lock_);
        planet.scars = next;
        for (auto& m : done_) busy_.erase(m.key.id());
        done_.clear();
    }
    while (out.size() < most) {
        Mesh m;
        {
            std::lock_guard l(lock_);
            if (done_.empty()) break;
            m = std::move(done_.front());
            done_.pop_front();
            busy_.erase(m.key.id());
        }
        if (auto it = nodes_.find(m.key.id()); it != nodes_.end()) {
            if (dirty_.erase(m.key.id())) {
                auto& n = it->second;
                n.centre = m.centre;
                n.reach = m.reach;
                n.channel = m.channel;
                n.error = m.error;
                n.used = frame_;
                out.emplace_back(n.slot,std::move(m));
            }
            continue;
        }
        if (!free_some()) continue;
        const uint32_t slot = free_.back();
        free_.pop_back();
        nodes_[m.key.id()] = {m.key, slot, m.centre, m.reach, frame_, m.channel, m.error};
        out.emplace_back(slot, std::move(m));
    }
    if (!out.empty()) wake_.notify_all();
    return out;
}

void Streamer::visit(Node& n, const View& view, const dvec3& local, std::vector<Draw>& out) {
    n.used = frame_;
    if (dirty_.contains(n.key.id())) {
        wishes_.push_back({-2.-n.key.level,n.key});
        ++missing_;
    }
    const Body& b = world_.bodies[n.key.body];
    const dvec3 to = n.centre - local;
    const double away = glm::length(to), d = std::max(0.0, away - n.reach);

    // Behind the horizon: further than two points above the lowest ground can see each other.
    const double r = b.radius + b.low, cam = glm::dot(local, local) - r * r, top = b.radius + b.high;
    if (cam > 0 && d > std::sqrt(cam) + std::sqrt(top * top - r * r)) return;
    bool seen = true;
    for (const dvec3& p : view.planes) seen &= glm::dot(p, to) > -n.reach;

    const double limit=range(b,n.key.level);
    const double split=n.error.threshold(limit,limit/(DETAIL*N),view.focal);
    const bool can_split = n.key.level < max_level(b);
    if (can_split && d < split) {
        Node* child[4];
        bool all = true;
        for (int i = 0; i < 4; ++i) {
            const Key k = n.key.child(i);
            auto it = nodes_.find(k.id());
            child[i] = it == nodes_.end() ? nullptr : &it->second;
            if (child[i]) {
                child[i]->used = frame_;
            } else {
                all = false;
                // What is in view first, then what the eye misses most. The rest is ready for when one turns round.
                wishes_.push_back({d / range(b, n.key.level) + n.key.level * 0.02 + (seen ? 0 : 100), k});
                missing_ += seen;
            }
        }
        if (all) {
            for (Node* c : child) visit(*c, view, local, out);
            return;
        }
    }
    // A leaf that will split soon can use spare worker time. Never count
    // speculative children as missing, draw them early or touch their LRU age.
    // These are disjoint from the children requested above.
    if (can_split && d >= split && d < split + lead_) {
        const dvec3 future = to - ahead_;
        const double reach = split + n.reach;
        if (glm::dot(future, future) < reach * reach) {
            for (int i = 0; i < 4; ++i) {
                const Key k = n.key.child(i);
                if (!nodes_.contains(k.id())) wishes_.push_back({(seen ? 10.0 : 110.0) + d / split, k});
            }
        }
    }
    if (seen) out.push_back({n.slot, n.key, n.centre, n.channel});
}

std::vector<Draw> Streamer::select(const View& view) {
    // Aim four view samples forward, capped to keep a jump from generating
    // a second working set. Current visible detail always has priority.
    const dvec3 step = view.pos - last_eye_;
    last_eye_ = view.pos;
    const double moved = glm::length(step);
    lead_ = frame_ && moved > 0.001 && moved < 1500.0 ? std::min(4.0 * moved, 640.0) : 0.0;
    ahead_ = lead_ > 0 ? step * (lead_ / moved) : dvec3(0);
    ++frame_;
    missing_ = 0;
    wishes_.clear();
    std::vector<Draw> out;
    for (size_t b = 0; b < world_.bodies.size(); ++b)
        for (int face = 0; face < 6; ++face) {
            const Key k{uint8_t(b), uint8_t(face)};
            auto it = nodes_.find(k.id());
            if (it != nodes_.end()) {
                visit(it->second, view, view.pos - world_.bodies[b].pos, out);
            } else {
                wishes_.push_back({-1, k});
                ++missing_;
            }
        }
    std::sort(wishes_.begin(), wishes_.end(), [](auto& a, auto& b) { return a.order > b.order; });
    {
        std::lock_guard l(lock_);
        // Preserve the first admission time across consecutive requests.
        // Dropped wishes lose priority and timing together.
        std::unordered_map<uint64_t,std::chrono::steady_clock::time_point> prior;
        for (auto& item:queue_) prior.emplace(item.key.id(),item.requested);
        queue_.clear();
        auto now=std::chrono::steady_clock::now();
        for (auto it=wishes_.rbegin();it!=wishes_.rend() && queue_.size()<MAX_QUEUE;++it)
            if (!busy_.contains(it->key.id())) {
                auto old=prior.find(it->key.id());
                queue_.push_back({it->order,it->key,old==prior.end() ? now : old->second});
            }
        std::reverse(queue_.begin(),queue_.end());
        pending_=queue_.size()+busy_.size();
    }
    wake_.notify_all();
    return out;
}

}   // namespace terrain
