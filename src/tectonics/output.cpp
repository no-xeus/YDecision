#include "tectonics/output.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace tectonics {
using glm::dvec3;

// --- .ydt: magic, version, seed, n, circumference, start, step, then named fields ---
bool save_ydt(const Tectonics& t, const std::string& path) {
    std::ofstream f(path, std::ios::binary);
    if (!f) return false;
    auto put = [&](const void* p, size_t n) { f.write(static_cast<const char*>(p), std::streamsize(n)); };
    const char magic[4] = {'Y', 'D', 'T', 0};
    put(magic, 4);
    const uint32_t version = YDT_VERSION, n = uint32_t(t.params.n);
    put(&version, 4);
    put(&t.params.seed, 8);
    put(&n, 4);
    put(&t.params.circumference, 8);
    put(&t.params.start, 8);
    put(&t.params.step, 8);
    struct Field { const char* name; uint8_t type; const void* data; size_t count; };
    // type 1: float32, 2: uint8, 3: int16, 4: int32
    const Field fields[] = {
        {"plate", 3, t.plate.data(), t.plate.size()},            {"continental", 1, t.continental.data(), t.continental.size()},
        {"elevation", 1, t.elevation.data(), t.elevation.size()}, {"thickness", 1, t.thickness.data(), t.thickness.size()},
        {"crust_age", 1, t.crust_age.data(), t.crust_age.size()}, {"orogen_age", 1, t.orogen_age.data(), t.orogen_age.size()},
        {"orogen", 1, t.orogen.data(), t.orogen.size()},          {"volcanic", 1, t.volcanic.data(), t.volcanic.size()},
        {"uplift", 1, t.uplift.data(), t.uplift.size()},          {"boundary", 2, t.boundary.data(), t.boundary.size()},
        {"rock_top", 2, t.rock_top.data(), t.rock_top.size()},    {"rock_base", 2, t.rock_base.data(), t.rock_base.size()},
        {"cover", 1, t.cover.data(), t.cover.size()},
    };
    std::vector<Field> all(std::begin(fields), std::end(fields));
    if (t.precipitation.size() == t.plate.size()) {
        all.push_back({"temperature", 1, t.temperature.data(), t.temperature.size()});
        all.push_back({"precipitation", 1, t.precipitation.data(), t.precipitation.size()});
        all.push_back({"wind_east", 1, t.wind_east.data(), t.wind_east.size()});
        all.push_back({"wind_north", 1, t.wind_north.data(), t.wind_north.size()});
        all.push_back({"ice", 2, t.ice.data(), t.ice.size()});
    }
    if (t.receiver.size() == t.plate.size()) {
        all.push_back({"elev_tectonic", 1, t.elevation_tectonic.data(), t.elevation_tectonic.size()});
        all.push_back({"receiver", 4, t.receiver.data(), t.receiver.size()});
        all.push_back({"discharge", 1, t.discharge.data(), t.discharge.size()});
        all.push_back({"eroded", 1, t.eroded.data(), t.eroded.size()});
        all.push_back({"sediment", 1, t.sediment.data(), t.sediment.size()});
        all.push_back({"lake", 1, t.lake.data(), t.lake.size()});
    }
    if (t.water_kind.size() == t.plate.size()) {
        all.push_back({"water_kind", 2, t.water_kind.data(), t.water_kind.size()});
        all.push_back({"water_level", 1, t.water_level.data(), t.water_level.size()});
        all.push_back({"coast", 2, t.coast.data(), t.coast.size()});
        all.push_back({"aridity", 1, t.aridity.data(), t.aridity.size()});
    }
    const uint32_t count = uint32_t(all.size());
    put(&count, 4);
    for (auto& fl : all) {
        char name[16] = {};
        std::strncpy(name, fl.name, 15);
        put(name, 16);
        const uint8_t pad[4] = {fl.type, 0, 0, 0};
        put(pad, 4);
        const uint64_t c = fl.count;
        put(&c, 8);
        put(fl.data, fl.count * (fl.type == 1 || fl.type == 4 ? 4 : fl.type == 2 ? 1 : 2));
    }
    return bool(f);
}

// --- report ---
std::string report_json(const Tectonics& t, double seconds) {
    const Grid& g = t.grid;
    const double R = t.params.radius(), spacing_km = g.spacing * R;
    std::ostringstream o;
    o.setf(std::ios::fixed);
    o.precision(4);
    o << "{\"seed\":" << t.params.seed << ",\"n\":" << t.params.n << ",\"cells\":" << g.size()
      << ",\"cell_km\":" << spacing_km << ",\"circumference_km\":" << t.params.circumference << ",\"start_myr\":" << t.params.start
      << ",\"step_myr\":" << t.params.step << ",\"seconds\":" << seconds << ",\"ocean_share\":" << t.ocean_share() << ",\"sea_level_m\":" << t.sea_level;
    o << ",\"plates\":{\"large\":" << t.count(t.params.large_share, 2) << ",\"medium\":"
      << t.count(t.params.medium_share, t.params.large_share) << ",\"small\":" << t.count(0, t.params.medium_share) << ",\"list\":[";
    bool first = true;
    for (int k = 0; k < int(t.plates.size()); ++k) {
        const Plate& p = t.plates[k];
        if (!p.alive) continue;
        const char* size = p.area >= t.params.large_share ? "large" : p.area >= t.params.medium_share ? "medium" : "small";
        o << (first ? "" : ",") << "{\"id\":" << k << ",\"class\":\"" << size << "\",\"share\":" << p.area
          << ",\"continental\":" << p.continental << ",\"speed_km_per_myr\":" << glm::length(p.spin) * R
          << ",\"born_myr\":" << p.born << "}";
        first = false;
    }
    o << "]},\"boundary_km\":{";
    double length[int(Boundary::Count)] = {};
    for (size_t c = 0; c < g.size(); ++c) length[t.boundary[c]] += spacing_km * 0.5;   // both sides are counted
    for (int b = 1; b < int(Boundary::Count); ++b)
        o << (b > 1 ? "," : "") << "\"" << boundary_name(Boundary(b)) << "\":" << std::lround(length[b]);
    double land = 0, high = 0, top = -1e9, deep = 1e9;
    double rock[int(Rock::Count)] = {};
    for (size_t c = 0; c < g.size(); ++c) {
        top = std::max(top, double(t.elevation[c]));
        deep = std::min(deep, double(t.elevation[c]));
        if (t.elevation[c] < 0) continue;
        land += g.area[c];
        high += t.elevation[c] > 2000 ? g.area[c] : 0;
        rock[t.rock_top[c]] += g.area[c];
    }
    o << "},\"elevation_m\":{\"highest\":" << std::lround(top) << ",\"deepest\":" << std::lround(deep)
      << ",\"land_above_2000m\":" << (land > 0 ? high / land : 0) << "},\"land_rock\":{";
    for (int r = 0; r < int(Rock::Count); ++r)
        o << (r ? "," : "") << "\"" << rock_info(Rock(r)).name << "\":" << (land > 0 ? rock[r] / land : 0);
    o << "}";
    if (t.precipitation.size() == g.size()) {
        double land_rain = 0, sea_rain = 0, land_area = 0, ice_area = 0;
        for (size_t c = 0; c < g.size(); ++c) {
            const bool on_land = t.elevation[c] >= 0;
            (on_land ? land_rain : sea_rain) += t.precipitation[c] * g.area[c];
            land_area += on_land ? g.area[c] : 0;
            ice_area += t.ice[c] ? g.area[c] : 0;
        }
        o << ",\"climate\":{\"land_mm\":" << land_rain / std::max(land_area, 1e-12) << ",\"sea_mm\":"
          << sea_rain / std::max(1 - land_area, 1e-12) << ",\"ice_share_of_sphere_at_glacial_maximum\":" << ice_area << "}";
    }
    if (t.receiver.size() == g.size()) {
        double biggest = 0, lakes = 0, sediment_land = 0, eroded_max = 0;
        for (size_t c = 0; c < g.size(); ++c) {
            if (t.elevation[c] >= 0 && t.receiver[c] >= 0 && t.elevation[t.receiver[c]] < 0) biggest = std::max(biggest, double(t.discharge[c]));
            lakes += t.lake[c] > 0 ? g.area[c] : 0;
            sediment_land += t.elevation[c] >= 0 && t.sediment[c] > 30 ? g.area[c] : 0;
            eroded_max = std::max(eroded_max, double(t.eroded[c]));
        }
        o << ",\"erosion\":{\"eroded_km3\":" << t.eroded_volume << ",\"deposited_km3\":" << t.deposited_volume
          << ",\"sea_rise_m\":" << t.sea_rise << ",\"deepest_cut_m\":" << std::lround(eroded_max) << ",\"largest_river_m3_s\":" << std::lround(biggest)
          << ",\"lake_share_of_sphere\":" << lakes << ",\"sediment_land_share_of_sphere\":" << sediment_land << "}";
    }
    if (t.water_kind.size() == g.size()) {
        double kinds[int(Water::Count)] = {}, coasts[int(Coast::Count)] = {}, desert = 0, land = 0;
        for (size_t c = 0; c < g.size(); ++c) {
            kinds[t.water_kind[c]] += g.area[c];
            coasts[t.coast[c]] += 1;
            if (t.water_kind[c] != uint8_t(Water::Sea)) land += g.area[c], desert += t.aridity[c] < 0.2 ? g.area[c] : 0;
        }
        int closed = 0;
        for (auto& lk : t.lakes) closed += lk.closed;
        o << ",\"water\":{\"rivers\":" << t.rivers.size() << ",\"lakes\":" << t.lakes.size() << ",\"closed_lakes\":" << closed
          << ",\"desert_share_of_land\":" << (land > 0 ? desert / land : 0) << ",\"share\":{";
        for (int k = 0; k < int(Water::Count); ++k) o << (k ? "," : "") << "\"" << water_name(Water(k)) << "\":" << kinds[k];
        o << "},\"coast_cells\":{";
        for (int k = 1; k < int(Coast::Count); ++k) o << (k > 1 ? "," : "") << "\"" << coast_name(Coast(k)) << "\":" << std::lround(coasts[k]);
        o << "}}";
    }
    o << ",\"events\":[";
    for (size_t i = 0; i < t.events.size(); ++i)
        o << (i ? "," : "") << "{\"myr\":" << t.events[i].time << ",\"kind\":\"" << t.events[i].kind << "\",\"a\":" << t.events[i].a
          << ",\"b\":" << t.events[i].b << "}";
    char digest[32];
    std::snprintf(digest, sizeof digest, "%016llx", (unsigned long long)t.digest());
    o << "],\"digest\":\"" << digest << "\"}";
    return o.str();
}

std::string water_json(const Tectonics& t) {
    const Grid& g = t.grid;
    std::ostringstream o;
    o.setf(std::ios::fixed);
    o.precision(6);
    o << "{\"version\":" << YDT_VERSION << ",\"seed\":" << t.params.seed << ",\"n\":" << t.params.n << ",\"rivers\":[";
    for (size_t i = 0; i < t.rivers.size(); ++i) {
        const River& rv = t.rivers[i];
        o << (i ? "," : "") << "{\"ends\":\"" << rv.ends << "\",\"cells\":[";
        for (size_t k = 0; k < rv.cells.size(); ++k) o << (k ? "," : "") << rv.cells[k];
        o << "],\"points\":[";
        for (size_t k = 0; k < rv.cells.size(); ++k) {
            const auto d = g.dir[rv.cells[k]];
            o << (k ? "," : "") << "[" << d.x << "," << d.y << "," << d.z << "]";
        }
        o.precision(1);
        o << "],\"discharge\":[";
        for (size_t k = 0; k < rv.discharge.size(); ++k) o << (k ? "," : "") << rv.discharge[k];
        o << "],\"width_m\":[";
        for (size_t k = 0; k < rv.discharge.size(); ++k) o << (k ? "," : "") << river_width(rv.discharge[k]);
        o << "],\"depth_m\":[";
        for (size_t k = 0; k < rv.discharge.size(); ++k) o << (k ? "," : "") << river_depth(rv.discharge[k]);
        o << "]}";
        o.precision(6);
    }
    o << "],\"lakes\":[";
    o.precision(1);
    for (size_t i = 0; i < t.lakes.size(); ++i) {
        const Lake& lk = t.lakes[i];
        o << (i ? "," : "") << "{\"closed\":" << (lk.closed ? "true" : "false") << ",\"surface_m\":" << lk.surface
          << ",\"area_km2\":" << lk.area << ",\"inflow_m3_s\":" << lk.inflow << ",\"evaporation_m3_s\":" << lk.evaporation
          << ",\"outflow_m3_s\":" << lk.outflow << ",\"outlet\":" << lk.outlet << ",\"cells\":[";
        for (size_t k = 0; k < lk.cells.size(); ++k) o << (k ? "," : "") << lk.cells[k];
        o << "]}";
    }
    o << "]}";
    return o.str();
}

// --- PNG with stored deflate blocks: no library, larger files, exact pixels ---
namespace {
uint32_t crc(const unsigned char* p, size_t n, uint32_t c = 0xFFFFFFFFu) {
    static constexpr auto table = [] {
        std::array<uint32_t,256> entries{};
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t v = i;
            for (int k = 0; k < 8; ++k) v = v & 1 ? 0xEDB88320u ^ (v >> 1) : v >> 1;
            entries[i] = v;
        }
        return entries;
    }();
    for (size_t i = 0; i < n; ++i) c = table[(c ^ p[i]) & 0xFF] ^ (c >> 8);
    return c;
}
void be32(std::vector<unsigned char>& v, uint32_t x) {
    for (int s = 24; s >= 0; s -= 8) v.push_back((unsigned char)(x >> s));
}
void chunk(std::ofstream& f, const char* type, const std::vector<unsigned char>& data) {
    // Stream the payload once without allocating a second full-size IDAT.
    auto word=[&](uint32_t value) {
        for(int shift=24;shift>=0;shift-=8) f.put(char((value>>shift)&255));
    };
    if(data.size()>0x7fffffff) { f.setstate(std::ios::failbit); return; }
    word(uint32_t(data.size()));
    f.write(type,4);
    if(!data.empty()) f.write(reinterpret_cast<const char*>(data.data()),std::streamsize(data.size()));
    const uint32_t tag=crc(reinterpret_cast<const unsigned char*>(type),4);
    word(crc(data.data(),data.size(),tag)^0xFFFFFFFFu);
}
}  // namespace

bool write_png(const std::string& path, int w, int h, const std::vector<uint8_t>& rgb) {
    std::ofstream f(path, std::ios::binary);
    if (!f) return false;
    const unsigned char sig[8] = {137, 80, 78, 71, 13, 10, 26, 10};
    f.write(reinterpret_cast<const char*>(sig), 8);
    std::vector<unsigned char> ihdr;
    be32(ihdr, uint32_t(w));
    be32(ihdr, uint32_t(h));
    ihdr.insert(ihdr.end(), {8, 2, 0, 0, 0});
    chunk(f, "IHDR", ihdr);
    std::vector<unsigned char> raw;
    raw.reserve(size_t(h) * (w * 3 + 1));
    for (int y = 0; y < h; ++y) {
        raw.push_back(0);
        raw.insert(raw.end(), rgb.begin() + size_t(y) * w * 3, rgb.begin() + size_t(y + 1) * w * 3);
    }
    std::vector<unsigned char> z = {0x78, 0x01};
    uint32_t a = 1, b = 0;
    for (unsigned char c : raw) a = (a + c) % 65521, b = (b + a) % 65521;
    for (size_t i = 0; i < raw.size(); i += 65535) {
        const size_t len = std::min<size_t>(65535, raw.size() - i);
        z.push_back(i + len == raw.size());
        z.push_back(len & 0xFF), z.push_back(len >> 8), z.push_back(~len & 0xFF), z.push_back((~len >> 8) & 0xFF);
        z.insert(z.end(), raw.begin() + i, raw.begin() + i + len);
    }
    be32(z, (b << 16) | a);
    chunk(f, "IDAT", z);
    chunk(f, "IEND", {});
    return bool(f);
}

// --- pictures ---
namespace {
using Colour = glm::dvec3;
Colour ramp(const std::vector<std::pair<double, Colour>>& stops, double x) {
    if (x <= stops.front().first) return stops.front().second;
    for (size_t i = 1; i < stops.size(); ++i)
        if (x <= stops[i].first) {
            const double f = (x - stops[i - 1].first) / (stops[i].first - stops[i - 1].first);
            return glm::mix(stops[i - 1].second, stops[i].second, f);
        }
    return stops.back().second;
}
Colour hashed(int k) {
    uint32_t h = uint32_t(k + 1) * 2654435761u;
    return Colour((h >> 8) & 255, (h >> 16) & 255, (h >> 24) & 255) * (0.55 / 255) + 0.3;
}
Colour elevation_colour(double e) {
    if (e < 0)
        return ramp({{-7000, {8, 18, 50}}, {-4500, {18, 45, 95}}, {-1500, {35, 85, 150}}, {-150, {70, 140, 190}}, {0, {110, 175, 205}}}, e) / 255.0;
    return ramp({{0, {70, 120, 65}}, {400, {110, 145, 80}}, {1200, {160, 150, 100}}, {2500, {140, 115, 95}},
                 {4000, {170, 160, 155}}, {6000, {245, 245, 250}}}, e) / 255.0;
}
const Colour ROCK[] = {{30, 40, 70}, {205, 120, 120}, {150, 80, 150}, {60, 60, 60}, {210, 180, 110}, {170, 210, 220}, {240, 225, 160}};
const Colour BOUNDARY[] = {{0, 0, 0}, {255, 30, 30}, {255, 140, 0}, {255, 230, 0}, {0, 230, 255}, {40, 220, 60}, {255, 255, 255}};
}  // namespace

std::vector<std::string> save_pictures(const Tectonics& t, const std::string& folder, int width) {
    std::filesystem::create_directories(folder);
    const Grid& g = t.grid;
    const int w = width, h = width / 2;
    std::vector<int> cell(size_t(w) * h);
    std::vector<double> height(size_t(w) * h);
    const double sigma = g.spacing * 0.7;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const double lat = (0.5 - (y + 0.5) / h) * 3.141592653589793, lon = ((x + 0.5) / w * 2 - 1) * 3.141592653589793;
            const dvec3 d(std::cos(lat) * std::cos(lon), std::sin(lat), std::cos(lat) * std::sin(lon));
            const int c = g.cell(d);
            cell[size_t(y) * w + x] = c;
            // Smooth height for shading: the cell and its neighbours, weighted by distance.
            double s = 0, ws = 0;
            const int32_t* nb = g.neighbours(c);
            for (int i = -1; i < 8; ++i) {
                const int m = i < 0 ? c : nb[i];
                if (m < 0) continue;
                const double a = angle(d, g.dir[m]) / sigma, k = std::exp(-a * a);
                s += k * t.elevation[m], ws += k;
            }
            height[size_t(y) * w + x] = s / ws;
        }
    const double pixel_km = t.params.circumference / w;
    auto shade = [&](int x, int y) {
        const int xl = (x + w - 1) % w, xr = (x + 1) % w, yu = std::max(0, y - 1), yd = std::min(h - 1, y + 1);
        const double dx = (height[size_t(y) * w + xr] - height[size_t(y) * w + xl]) / (2 * pixel_km * 1000);
        const double dy = (height[size_t(yd) * w + x] - height[size_t(yu) * w + x]) / (2 * pixel_km * 1000);
        const dvec3 n = glm::normalize(dvec3(-dx * 40, -dy * 40, 1));
        return std::clamp(0.55 + 0.6 * glm::dot(n, glm::normalize(dvec3(-1, -1, 1.2))), 0.35, 1.25);
    };
    std::vector<std::string> written;
    auto save = [&](const char* name, auto colour) {
        std::vector<uint8_t> rgb(size_t(w) * h * 3);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                const Colour c = glm::clamp(colour(cell[size_t(y) * w + x], x, y), 0.0, 1.0);
                for (int k = 0; k < 3; ++k) rgb[(size_t(y) * w + x) * 3 + k] = uint8_t(std::lround(c[k] * 255));
            }
        const std::string path = folder + "/" + name + ".png";
        if (write_png(path, w, h, rgb)) written.push_back(path);
    };
    save("plates", [&](int c, int, int) {
        if (t.boundary[c]) return BOUNDARY[t.boundary[c]] / 255.0;
        return hashed(t.plate[c]) * (t.continental[c] > 0.5f ? 1.15 : 0.7);
    });
    save("elevation", [&](int c, int x, int y) {
        (void)c;
        const double e = height[size_t(y) * w + x];
        return elevation_colour(e) * (e >= 0 ? shade(x, y) : 1.0);
    });
    save("crust_age", [&](int c, int, int) {
        const double a = t.crust_age[c];
        if (t.continental[c] <= 0.5f)
            return ramp({{0, {230, 40, 40}}, {40, {240, 200, 40}}, {90, {60, 190, 90}}, {150, {40, 110, 200}}, {250, {40, 30, 110}}}, a) / 255.0;
        return Colour(0.25 + 0.6 * std::clamp(std::log10(std::max(a, 1.0)) / 3.6, 0.0, 1.0));
    });
    save("orogen_age", [&](int c, int x, int y) {
        if (t.elevation[c] < 0) return Colour(0.06, 0.08, 0.14);
        if (t.orogen[c] < 200) return Colour(0.3) * shade(x, y);
        return ramp({{0, {240, 40, 30}}, {60, {250, 170, 40}}, {150, {120, 190, 90}}, {300, {60, 120, 200}}, {800, {70, 50, 140}}}, t.orogen_age[c]) / 255.0 * shade(x, y);
    });
    save("rock", [&](int c, int x, int y) {
        const Colour r = ROCK[t.rock_top[c]] / 255.0;
        return t.elevation[c] < 0 ? r * 0.6 : r * shade(x, y);
    });
    save("uplift", [&](int c, int, int) {
        const double u = t.uplift[c];
        return u <= 0 ? (t.elevation[c] < 0 ? Colour(0.05, 0.07, 0.12) : Colour(0.2)) : ramp({{0, {60, 0, 60}}, {60, {230, 40, 180}}, {150, {255, 255, 255}}}, u) / 255.0;
    });
    if (t.precipitation.size() == g.size()) {
        save("precipitation", [&](int c, int x, int y) {
            const Colour r = ramp({{0, {120, 70, 30}}, {250, {210, 170, 90}}, {600, {230, 230, 150}}, {1000, {120, 200, 120}},
                                   {1800, {40, 140, 170}}, {3000, {20, 60, 160}}}, t.precipitation[c]) / 255.0;
            return t.elevation[c] < 0 ? r * 0.55 : r * shade(x, y);
        });
        save("temperature", [&](int c, int, int) {
            return ramp({{-30, {230, 230, 255}}, {-10, {90, 120, 220}}, {0, {120, 200, 220}}, {10, {150, 210, 120}},
                         {20, {240, 200, 80}}, {28, {220, 80, 40}}}, t.temperature[c]) / 255.0 * (t.ice[c] ? 1.1 : 1.0);
        });
        save("ice", [&](int c, int x, int y) {
            if (t.ice[c]) return Colour(0.93, 0.96, 1.0) * shade(x, y);
            return elevation_colour(height[size_t(y) * w + x]) * 0.6;
        });
    }
    if (t.receiver.size() == g.size()) {
        save("rivers", [&](int c, int x, int y) {
            const double e = height[size_t(y) * w + x];
            Colour base = elevation_colour(e) * (e >= 0 ? shade(x, y) : 1.0);
            if (t.elevation[c] >= 0 && t.lake[c] > 0) return Colour(0.25, 0.5, 0.85);
            const double flow = std::log10(std::max(1.0, double(t.discharge[c])));
            if (t.elevation[c] >= 0 && flow > 2.6) return glm::mix(base, Colour(0.1, 0.3, 0.95), std::clamp((flow - 2.6) / 1.4, 0.35, 1.0));
            return base;
        });
        save("erosion", [&](int c, int x, int y) {
            if (t.sediment[c] > 5 && t.sediment[c] >= t.eroded[c])
                return ramp({{0, {250, 240, 200}}, {300, {240, 200, 60}}, {2000, {200, 120, 20}}}, t.sediment[c]) / 255.0;
            if (t.eroded[c] > 5) return ramp({{0, {230, 220, 240}}, {500, {200, 120, 220}}, {3000, {90, 20, 120}}}, t.eroded[c]) / 255.0 * shade(x, y);
            return t.elevation[c] < 0 ? Colour(0.08, 0.1, 0.16) : Colour(0.5) * shade(x, y);
        });
    }
    if (t.water_kind.size() == g.size()) {
        const Colour COAST[] = {{0, 0, 0}, {120, 70, 50}, {150, 140, 130}, {240, 220, 150}, {90, 140, 90}, {200, 150, 60}, {240, 120, 40}, {200, 230, 255}};
        save("water", [&](int c, int x, int y) {
            const auto k = Water(t.water_kind[c]);
            const double e = height[size_t(y) * w + x];
            if (k == Water::Sea) return elevation_colour(e) * 0.8;
            if (t.coast[c]) return COAST[t.coast[c]] / 255.0;
            if (k == Water::Lake) return Colour(0.2, 0.45, 0.85);
            if (k == Water::ClosedLake) return Colour(0.25, 0.7, 0.65);
            if (k == Water::DryBed) return Colour(0.95, 0.93, 0.85);
            Colour base = glm::mix(Colour(0.72, 0.6, 0.42), Colour(0.32, 0.5, 0.3), std::clamp(double(t.aridity[c]), 0.0, 1.0)) * shade(x, y);
            if (k == Water::River) return glm::mix(base, Colour(0.1, 0.3, 0.95), std::clamp(std::log10(std::max(1.f, t.discharge[c])) / 4.5, 0.4, 1.0));
            return base;
        });
    }
    return written;
}

}  // namespace tectonics
