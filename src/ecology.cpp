#include "terrain_bake.h"
#include "ecology.h"
#include "terrain.h"
#include "../shaders/flora_hash.h"
namespace {
using glm::vec4;
#include "../shaders/community.h"
}

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <sstream>
#include <stdexcept>

namespace {
constexpr int grid = 128;

unsigned lattice(double radius, bool grass) {
    const int shift = std::max(0, int(std::round(std::log2(radius/PlanetProfile::legacy_radius))));
    return (grass ? FLORA_GRASS_LEVEL : FLORA_TREE_LEVEL) + shift;
}

bool valid_cell(double radius, Ecology::Cell c) {
    const auto level = lattice(radius,c[0]&1);
    return c[0] < 12 && level < 32 && c[1] < (1u<<level) && c[2] < (1u<<level);
}
constexpr uint64_t hour_us = 3600000000ULL;
glm::dvec3 cube(glm::dvec3 d) {
    double scale = glm::max(glm::max(std::abs(d.x), std::abs(d.y)), std::abs(d.z));
    if (!(scale > 0) || !std::isfinite(d.x+d.y+d.z)) throw std::invalid_argument("invalid region direction");
    return (d / scale) * double(grid);
}
bool valid(Ecology::Key k, Ecology::Soil s) {
    bool edge = false;
    for (int i : k) {
        if (i < -grid || i > grid) return false;
        edge |= std::abs(i) == grid;
    }
    for (double v : {s.water_mm,s.rain_mm_h,s.evaporation_mm_h,s.nutrient_g_m2,s.toxin_mg_m2})
        if (!(v >= 0 && v <= 1e12)) return false;
    return edge;
}
}

Ecology::Ecology(double radius) : radius_(radius) {
    if (!(radius > 0 && std::isfinite(radius))) throw std::invalid_argument("invalid ecology radius");
}

Ecology::Key Ecology::nearest(glm::dvec3 d) {
    auto p = glm::round(cube(d));
    return {int(p.x),int(p.y),int(p.z)};
}

Ecology::Soil Ecology::supplement(glm::dvec3 d) const {
    const auto p = cube(d), base = glm::floor(p), f = p-base;
    Soil out;
    for (int i = 0; i < 8; ++i) {
        Key k;
        double w = 1;
        for (int j = 0; j < 3; ++j) {
            bool high = i & (1 << j);
            k[j] = int(base[j]) + high;
            w *= high ? f[j] : 1-f[j];
        }
        if (!w) continue;
        auto it = nodes_.find(k);
        if (it == nodes_.end()) continue;
        const Soil& s = it->second.soil;
        out.water_mm += w*s.water_mm;
        out.rain_mm_h += w*s.rain_mm_h;
        out.evaporation_mm_h += w*s.evaporation_mm_h;
        out.nutrient_g_m2 += w*s.nutrient_g_m2;
        out.toxin_mg_m2 += w*s.toxin_mg_m2;
    }
    return out;
}

Ecology::Soil Ecology::sample(glm::dvec3 d) const {
    Soil out = supplement(d);
    if (weather) {
        auto region = weather->sample(d);
        out.water_mm += region.soil;
        if (civilisation.active()) out.nutrient_g_m2 += 20*civilisation.at(weather->region(d)).fertility;
        out.toxin_mg_m2 += region.toxin;
    }
    return out;
}

void Ecology::set(Key k, Soil s) {
    if (!valid(k,s)) throw std::invalid_argument("invalid soil node");
    auto it = nodes_.find(k);
    if (it != nodes_.end()) pending_.erase({it->second.hour,k});
    auto hour = clock.elapsed_us/hour_us;
    nodes_[k] = {s,hour};
    pending_.insert({hour,k});
}

size_t Ecology::advance(uint64_t real_us, size_t budget) {
    clock.advance(real_us);
    size_t done = 0;
    while (weather && done < std::min<size_t>(budget,4) && weather->hour < clock.elapsed_us/hour_us) {
        weather->step();
        if (civilisation.active()) {
            bool loss = civilisation.pendingLoss()==weather->hour;
            civilisation.step(*weather);
            if (loss && !history.empty()) project();
        }
        if (!history.empty() && weather->hour%20==0) recover();
        ++done;
    }
    while (done < budget && !pending_.empty() && pending_.begin()->first < clock.elapsed_us/hour_us) {
        auto task = pending_.extract(pending_.begin());
        auto& n = nodes_.at(task.value().second);
        auto& s = n.soil;
        s.water_mm = std::clamp(s.water_mm + s.rain_mm_h - s.evaporation_mm_h, 0., 1e12);
        task.value().first = ++n.hour;
        pending_.insert(std::move(task));
        ++done;
    }
    return done;
}

void Ecology::save(std::ostream& out) const {
    std::ostringstream data;
    data.imbue(std::locale::classic());
    // Keep the original YDREG stream unchanged on procedural worlds.
    if(weather && weather->body.benchmark_ground)
        data << "YDBAKE 1 " << weather->body.benchmark_ground->identity() << '\n';
    data << std::setprecision(17) << (weather ? (civilisation.active() ? (lastEvent ? "YDREG 7 " : "YDREG 6 ") : "YDREG 5 ") : "YDREG 3 ") << radius_ << ' ' << clock.elapsed_us << ' '
         << clock.acceleration << ' ' << nodes_.size() << '\n';
    for (auto& [k,n] : nodes_) {
        auto& s = n.soil;
        data << k[0] << ' ' << k[1] << ' ' << k[2] << ' ' << n.hour << ' ' << s.water_mm << ' '
             << s.rain_mm_h << ' ' << s.evaporation_mm_h << ' ' << s.nutrient_g_m2 << ' ' << s.toxin_mg_m2 << '\n';
    }
    data << changes_.size() << '\n';
    for (auto& [k,c] : changes_)
        data << k[0] << ' ' << k[1] << ' ' << k[2] << ' ' << c.start << ' ' << c.duration << '\n';
    if (weather) weather->save(data);
    if (weather && civilisation.active()) civilisation.save(data,*weather);
    if (lastEvent) writeHistory(data);
    out << data.str() << "END\n";
}

bool Ecology::load(std::istream& in) {
    Ecology next(radius_);
    std::string tag;
    int version;
    double radius;
    size_t count;
    if(weather && weather->body.benchmark_ground) {
        uint64_t identity;
        if(!(in >> tag >> version >> identity) || tag!="YDBAKE" || version!=1 ||
           identity!=weather->body.benchmark_ground->identity()) return false;
    }
    if (!(in >> tag >> version >> radius >> next.clock.elapsed_us >> next.clock.acceleration >> count)
        || tag != "YDREG" || (version < 1 || version > 7) || radius != radius_ || count > 6*256*256+2) return false;
    for (size_t i = 0; i < count; ++i) {
        Key k;
        Node n;
        auto& s = n.soil;
        if (!(in >> k[0] >> k[1] >> k[2] >> n.hour >> s.water_mm >> s.rain_mm_h
                 >> s.evaporation_mm_h >> s.nutrient_g_m2 >> s.toxin_mg_m2)
            || !valid(k,s) || n.hour > next.clock.elapsed_us/hour_us || !next.nodes_.emplace(k,n).second) return false;
        next.pending_.insert({n.hour,k});
    }
    if (version >= 2) {
        if (!(in >> count)) return false;
        for (size_t i = 0; i < count; ++i) {
            Cell k;
            Change c;
            if (!(in >> k[0] >> k[1] >> k[2] >> c.start >> c.duration)
                || !valid_cell(radius_,k) || c.start > next.clock.elapsed_us
                || !next.changes_.emplace(k,c).second) return false;
        }
    }
    next.weather = weather;
    if (next.weather) next.weather->body.scars.reset();
    if (version >= 4) {
        if (!next.weather || !next.weather->load(in,version == 4) || next.weather->hour > next.clock.elapsed_us/hour_us) return false;
    } else if (next.weather) {
        next.weather.emplace(weather->body);
        next.weather->hour = next.clock.elapsed_us/hour_us;
    }
    if (version >= 6 && !next.civilisation.load(in,*next.weather,next.clock.elapsed_us/hour_us)) return false;
    if (version == 7 && !next.readHistory(in)) return false;
    if (version >= 3 && (!(in >> tag) || tag != "END")) return false;
    in >> std::ws;
    if (!in.eof()) return false;
    *this = std::move(next);
    return true;
}

Ecology::Community Ecology::community(uint32_t s) {
    static_assert(int(Biome::Count) == 14);
    unsigned a = std::min(s & 15u,13u), b = std::min((s >> 4) & 15u,13u);
    float t = float(s >> 8 & 15u)/30;
    auto soft = glm::mix(BIOME_SOFT[a],BIOME_SOFT[b],t);
    auto hard = glm::mix(BIOME_HARD[a],BIOME_HARD[b],t);
    const float wet = float(s >> 12 & 15u)/15;
    return {soft,hard,soft.x + .3*soft.y + .35*hard.y,
            glm::mix(BIOME_TREES[a],BIOME_TREES[b],t),glm::mix(BIOME_SHRUBS[a],BIOME_SHRUBS[b],t),
            glm::mix(woody_community(a,wet),woody_community(b,wet),t)};
}

double Ecology::productivity(Soil s) {
    // Supplements to baseline rainfall and fertility. Pollution remains independent.
    return (1 + .4*s.water_mm/(20+s.water_mm) + .6*s.nutrient_g_m2/(10+s.nutrient_g_m2))
           / (1 + s.toxin_mg_m2/50);
}

Ecology::Cell Ecology::cell(glm::dvec3 d, bool grass) const {
    const auto k = terrain::under(0,cube(d),int(lattice(radius_,grass)));
    return {2u*k.face+grass,k.x,k.y};
}

void Ecology::disturb(Cell c) {
    if (!valid_cell(radius_,c)) throw std::invalid_argument("invalid vegetation cell");
    changes_[c] = {clock.elapsed_us,0};
}

void Ecology::reclaim(Cell c, uint64_t duration_us) {
    if (!duration_us) throw std::invalid_argument("missing recruitment duration");
    if (auto i = changes_.find(c); i != changes_.end()) i->second = {clock.elapsed_us,duration_us};
}

std::vector<Ecology::Edit> Ecology::edits() const {
    std::vector<Edit> result;
    for (auto& [k,c] : changes_) {
        const double age = double(clock.elapsed_us-c.start);
        if (!c.duration || age < c.duration)
            result.push_back({k, c.duration ? float(glm::smoothstep(0.,double(c.duration),age)) : 0.f});
    }
    return result;
}
