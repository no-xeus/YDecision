#include "ecology.h"
#include <algorithm>
#include <cmath>
#include <iomanip>
#include <sstream>
#include <stdexcept>

namespace {
constexpr int grid = 128;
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

Ecology::Soil Ecology::sample(glm::dvec3 d) const {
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
    data << std::setprecision(17) << "YDREG 1 " << radius_ << ' ' << clock.elapsed_us << ' '
         << clock.acceleration << ' ' << nodes_.size() << '\n';
    for (auto& [k,n] : nodes_) {
        auto& s = n.soil;
        data << k[0] << ' ' << k[1] << ' ' << k[2] << ' ' << n.hour << ' ' << s.water_mm << ' '
             << s.rain_mm_h << ' ' << s.evaporation_mm_h << ' ' << s.nutrient_g_m2 << ' ' << s.toxin_mg_m2 << '\n';
    }
    out << data.str();
}

bool Ecology::load(std::istream& in) {
    Ecology next(radius_);
    std::string tag;
    int version;
    double radius;
    size_t count;
    if (!(in >> tag >> version >> radius >> next.clock.elapsed_us >> next.clock.acceleration >> count)
        || tag != "YDREG" || version != 1 || radius != radius_ || count > 6*256*256+2) return false;
    for (size_t i = 0; i < count; ++i) {
        Key k;
        Node n;
        auto& s = n.soil;
        if (!(in >> k[0] >> k[1] >> k[2] >> n.hour >> s.water_mm >> s.rain_mm_h
                 >> s.evaporation_mm_h >> s.nutrient_g_m2 >> s.toxin_mg_m2)
            || !valid(k,s) || n.hour > next.clock.elapsed_us/hour_us || !next.nodes_.emplace(k,n).second) return false;
        next.pending_.insert({n.hour,k});
    }
    in >> std::ws;
    if (!in.eof()) return false;
    *this = std::move(next);
    return true;
}
