// C1 checks, the .ydcity file, the JSON record and plan pictures. See city.h.
#include "city/city.h"
#include "tectonics/output.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>

namespace city {
using glm::vec2;

std::vector<std::string> check(const City& c) {
    std::vector<std::string> fail;
    auto say = [&](auto... parts) {
        std::ostringstream o;
        (o << ... << parts);
        fail.push_back(o.str());
    };
    const int n = c.n;
    const size_t N = size_t(n) * n;
    auto inside = [&](int x, int y) { return x >= 0 && y >= 0 && x < n && y < n; };
    static const int dx[4] = {1, -1, 0, 0}, dy[4] = {0, 0, 1, -1};
    // Plots: on land, never on a street, each one piece, each reaching a street or a passage.
    size_t wet = 0, on_street = 0;
    std::vector<int> pieces(c.plots.size(), 0);
    std::vector<char> reaches(c.plots.size(), 0), seen(N, 0);
    for (size_t i = 0; i < N; ++i) {
        const int id = c.plot[i];
        if (id < 0) continue;
        wet += c.water[i] != 0;
        on_street += c.street[i] != 0;
        const int x = int(i % n), y = int(i / n);
        for (int d = 0; d < 4; ++d)
            if (inside(x + dx[d], y + dy[d])) {
                const size_t j = c.at(x + dx[d], y + dy[d]);
                if (c.street[j] || c.indoor[i] == 1) reaches[id] = 1;
            }
        if (seen[i]) continue;
        ++pieces[id];
        std::vector<size_t> todo{i};
        seen[i] = 1;
        while (!todo.empty()) {
            const size_t k = todo.back();
            todo.pop_back();
            const int kx = int(k % n), ky = int(k / n);
            for (int d = 0; d < 4; ++d)
                if (inside(kx + dx[d], ky + dy[d])) {
                    const size_t j = c.at(kx + dx[d], ky + dy[d]);
                    if (!seen[j] && c.plot[j] == id) seen[j] = 1, todo.push_back(j);
                }
        }
    }
    size_t split = 0, landlocked = 0, live = 0;
    for (const Plot& pl : c.plots) {
        if (pl.area <= 0) continue;
        ++live;
        split += pieces[pl.id] > 1;
        landlocked += !reaches[pl.id];
    }
    if (wet) say("PLOT_WATER ", wet, " plot cells on water");
    if (on_street) say("PLOT_STREET ", on_street, " plot cells on a street");
    if (split) say("PLOT_SPLIT ", split, " plots in more than one piece");
    if (landlocked) say("PLOT_NO_ACCESS ", landlocked, " plots reach neither a street nor a passage");
    if (live < 500) say("PLOTS only ", live);
    for (int e : {1, 2, 3, 4, 6})
        if (!c.era_plots[e]) say("ERA_EMPTY no plots founded in era ", e, " (", era_name(e), ")");
    // Streets: one connected network.
    {
        std::vector<char> mark(N, 0);
        size_t total = 0, largest = 0;
        for (size_t s = 0; s < N; ++s) {
            if (!c.street[s] || mark[s]) continue;
            size_t k = 0;
            std::vector<size_t> todo{s};
            mark[s] = 1;
            while (!todo.empty()) {
                const size_t i = todo.back();
                todo.pop_back();
                ++k;
                const int x = int(i % n), y = int(i / n);
                for (int ddy = -1; ddy <= 1; ++ddy)
                    for (int ddx = -1; ddx <= 1; ++ddx)
                        if (inside(x + ddx, y + ddy)) {
                            const size_t j = c.at(x + ddx, y + ddy);
                            if (!mark[j] && c.street[j]) mark[j] = 1, todo.push_back(j);
                        }
            }
            total += k, largest = std::max(largest, k);
        }
        if (total && double(largest) / total < 0.97) say("STREETS_DISCONNECTED largest network holds ", double(largest) / total, " of street ground");
    }
    // Sunken lanes all reach stairs.
    {
        std::vector<char> mark(N, 0);
        size_t stranded = 0;
        for (size_t s = 0; s < N; ++s) {
            if (!c.sunken[s] || mark[s]) continue;
            std::vector<size_t> todo{s}, part;
            mark[s] = 1;
            while (!todo.empty()) {
                const size_t i = todo.back();
                todo.pop_back();
                part.push_back(i);
                const int x = int(i % n), y = int(i / n);
                for (int d = 0; d < 4; ++d)
                    if (inside(x + dx[d], y + dy[d])) {
                        const size_t j = c.at(x + dx[d], y + dy[d]);
                        if (!mark[j] && c.sunken[j]) mark[j] = 1, todo.push_back(j);
                    }
            }
            bool stair = false;
            for (const Stair& st : c.stairs)
                for (size_t k = 0; k < part.size() && !stair; k += 3) stair = glm::length(st.at - vec2((part[k] % n + 0.5f) * float(c.params.cell), (part[k] / n + 0.5f) * float(c.params.cell))) < 6;
            stranded += !stair && part.size() > 4;
        }
        if (stranded) say("SUNKEN_STRANDED ", stranded, " sunken lanes with no stair up");
    }
    // Light wells keep the sky; pylons stand on dry ground, never in a main street or a well.
    for (const Well& w : c.wells) {
        size_t open = 0, all = 0;
        const int r = int(w.radius / c.params.cell);
        const int x0 = int(w.centre.x / c.params.cell), y0 = int(w.centre.y / c.params.cell);
        for (int y = y0 - r; y <= y0 + r; ++y)
            for (int x = x0 - r; x <= x0 + r; ++x)
                if (inside(x, y) && std::hypot(x - x0, y - y0) <= r * 0.9) ++all, open += c.deck[c.at(x, y)] == 3;
        if (all && open < all * 0.95) say("WELL_COVERED a light well at ", w.centre.x, ",", w.centre.y, " is ", 1 - double(open) / all, " covered");
    }
    for (const vec2& q : c.pylons) {
        const int x = int(q.x / c.params.cell), y = int(q.y / c.params.cell);
        if (!inside(x, y)) continue;
        const size_t i = c.at(x, y);
        if (c.water[i]) say("PYLON_WET at ", q.x, ",", q.y);
        for (const Well& w : c.wells)
            if (glm::length(w.centre - q) < w.radius) say("PYLON_IN_WELL at ", q.x, ",", q.y);
    }
    if (c.wells.empty()) say("WELLS none left open in the deck");
    if (c.pylons.empty()) say("PYLONS none");
    if (c.passages.empty()) say("PASSAGES none");
    return fail;
}

bool save(const City& c, const std::string& path) {
    std::ofstream f(path, std::ios::binary);
    if (!f) return false;
    auto put = [&](const void* p, size_t n) { f.write(static_cast<const char*>(p), std::streamsize(n)); };
    const char magic[4] = {'Y', 'D', 'C', 0};
    put(magic, 4);
    const uint32_t version = 1, n = uint32_t(c.n);
    put(&version, 4);
    put(&c.params.seed, 8);
    put(&n, 4);
    put(&c.params.cell, 8);
    put(&c.origin, 8);
    struct Field { const char* name; uint8_t type; const void* data; size_t count; };
    const Field fields[] = {
        {"ground", 1, c.ground.data(), c.ground.size()}, {"natural", 1, c.natural.data(), c.natural.size()},
        {"plot", 4, c.plot.data(), c.plot.size()},       {"street", 2, c.street.data(), c.street.size()},
        {"street_era", 2, c.street_era.data(), c.street_era.size()}, {"water", 2, c.water.data(), c.water.size()},
        {"deck", 2, c.deck.data(), c.deck.size()},       {"indoor", 2, c.indoor.data(), c.indoor.size()},
        {"sunken", 2, c.sunken.data(), c.sunken.size()}, {"built_era", 2, c.built_era.data(), c.built_era.size()},
    };
    const uint32_t count = uint32_t(std::size(fields));
    put(&count, 4);
    for (auto& fl : fields) {
        char name[16] = {};
        std::strncpy(name, fl.name, 15);
        put(name, 16);
        const uint8_t pad[4] = {fl.type, 0, 0, 0};
        put(pad, 4);
        const uint64_t k = fl.count;
        put(&k, 8);
        put(fl.data, fl.count * (fl.type == 2 ? 1 : 4));
    }
    return bool(f);
}

std::string json(const City& c, double seconds) {
    std::ostringstream o;
    o.setf(std::ios::fixed);
    o.precision(1);
    size_t live = 0, sunken = 0, ruined = 0, abandoned = 0, under = 0, roofs = 0;
    std::map<std::string, size_t> styles;
    for (const Plot& p : c.plots) {
        if (p.area <= 0) continue;
        ++live, sunken += p.sunken, ruined += p.ruined, abandoned += p.abandoned, under += p.under_deck, roofs += p.courtyard_roof;
        ++styles[style_name(p.style)];
    }
    o << "{\"seed\":" << c.params.seed << ",\"seconds\":" << seconds << ",\"size_m\":" << c.params.size << ",\"cell_m\":" << c.params.cell
      << ",\"origin_in_region_m\":[" << c.origin.x << "," << c.origin.y << "],\"founding_m\":[" << c.founding.x << "," << c.founding.y
      << "],\"harbour_m\":[" << c.harbour.x << "," << c.harbour.y << "],\"deck_angle_deg\":" << c.deck_angle * 57.29578
      << ",\"summary\":{\"plots\":" << live << ",\"sunken\":" << sunken << ",\"ruined\":" << ruined << ",\"abandoned\":" << abandoned
      << ",\"under_deck\":" << under << ",\"roofed_courtyards\":" << roofs << ",\"passages\":" << c.passages.size()
      << ",\"bridges\":" << c.bridges.size() << ",\"stairs\":" << c.stairs.size() << ",\"pylons\":" << c.pylons.size()
      << ",\"light_wells\":" << c.wells.size() << ",\"styles\":{";
    bool first = true;
    for (auto& [k, v] : styles) o << (first ? "" : ",") << "\"" << k << "\":" << v, first = false;
    o << "},\"plots_founded_by_era\":[";
    for (int e = 1; e <= ERAS; ++e) o << (e > 1 ? "," : "") << c.era_plots[e];
    o << "]},\"eras\":[";
    for (int e = 1; e <= ERAS; ++e) o << (e > 1 ? "," : "") << "\"" << era_name(e) << "\"";
    o << "],\"plots\":[";
    first = true;
    for (const Plot& p : c.plots) {
        if (p.area <= 0) continue;
        o << (first ? "" : ",") << "{\"id\":" << p.id << ",\"era\":" << p.era << ",\"style\":\"" << style_name(p.style) << "\",\"storeys\":" << p.storeys
          << ",\"area_m2\":" << p.area << ",\"frontage_m\":" << p.frontage << ",\"faces\":\"" << street_name(p.faces) << "\",\"front_m\":["
          << p.front.x << "," << p.front.y << "],\"ground_founded_m\":" << p.ground_founded << ",\"ground_now_m\":" << p.ground_now
          << ",\"rebuilt\":[";
        for (size_t k = 0; k < p.rebuilt.size(); ++k) o << (k ? "," : "") << "[" << p.rebuilt[k].first << ",\"" << style_name(p.rebuilt[k].second) << "\"]";
        o << "]";
        if (p.sunken) o << ",\"sunken\":true";
        if (p.destroyed) o << ",\"destroyed\":true";
        if (p.ruined) o << ",\"ruined\":true";
        if (p.abandoned) o << ",\"abandoned\":true";
        if (p.under_deck) o << ",\"under_deck\":true";
        if (p.courtyard_roof) o << ",\"courtyard_roof\":true";
        if (p.pylon) o << ",\"pylon\":true";
        if (p.passages) o << ",\"passages\":" << p.passages;
        o << "}";
        first = false;
    }
    o << "],\"passages\":[";
    for (size_t i = 0; i < c.passages.size(); ++i) {
        o << (i ? "," : "") << "{\"era\":" << c.passages[i].era << ",\"path_m\":[";
        for (size_t k = 0; k < c.passages[i].path.size(); ++k) o << (k ? "," : "") << "[" << c.passages[i].path[k].x << "," << c.passages[i].path[k].y << "]";
        o << "]}";
    }
    o << "],\"bridges\":[";
    for (size_t i = 0; i < c.bridges.size(); ++i)
        o << (i ? "," : "") << "{\"a_m\":[" << c.bridges[i].a.x << "," << c.bridges[i].a.y << "],\"b_m\":[" << c.bridges[i].b.x << "," << c.bridges[i].b.y
          << "],\"plots\":[" << c.bridges[i].plot_a << "," << c.bridges[i].plot_b << "],\"era\":" << c.bridges[i].era << "}";
    o << "],\"stairs\":[";
    for (size_t i = 0; i < c.stairs.size(); ++i) o << (i ? "," : "") << "{\"at_m\":[" << c.stairs[i].at.x << "," << c.stairs[i].at.y << "],\"drop_m\":" << c.stairs[i].drop << "}";
    o << "],\"pylons_m\":[";
    for (size_t i = 0; i < c.pylons.size(); ++i) o << (i ? "," : "") << "[" << c.pylons[i].x << "," << c.pylons[i].y << "]";
    o << "],\"light_wells\":[";
    for (size_t i = 0; i < c.wells.size(); ++i) o << (i ? "," : "") << "{\"centre_m\":[" << c.wells[i].centre.x << "," << c.wells[i].centre.y << "],\"radius_m\":" << c.wells[i].radius << "}";
    o << "],\"war_damage_centres_m\":[";
    for (size_t i = 0; i < c.blasts.size(); ++i) o << (i ? "," : "") << "[" << c.blasts[i].x << "," << c.blasts[i].y << "]";
    char digest[32];
    std::snprintf(digest, sizeof digest, "%016llx", (unsigned long long)c.digest());
    o << "],\"digest\":\"" << digest << "\"}";
    return o.str();
}

std::vector<std::string> pictures(const City& c, const std::string& folder, int width) {
    std::filesystem::create_directories(folder);
    std::vector<std::string> out;
    const int n = c.n, W = std::min(width, n);
    const double step = double(n) / W;
    auto shade = [&](int x, int y) {
        auto g = [&](int xx, int yy) { return c.ground[c.at(std::clamp(xx, 0, n - 1), std::clamp(yy, 0, n - 1))]; };
        const double gx = (g(x + 2, y) - g(x - 2, y)) / 8, gy = (g(x, y + 2) - g(x, y - 2)) / 8;
        return std::clamp(0.85 + 1.2 * (-gx + gy), 0.6, 1.15);
    };
    static const glm::dvec3 ERA[] = {{0, 0, 0}, {0.55, 0.38, 0.25}, {0.78, 0.52, 0.32}, {0.85, 0.72, 0.45}, {0.75, 0.7, 0.62},
                                     {0.5, 0.2, 0.2}, {0.62, 0.66, 0.7}, {0.55, 0.55, 0.55}, {0.6, 0.62, 0.7}};
    auto save_one = [&](const char* name, auto colour) {
        std::vector<uint8_t> rgb(size_t(W) * W * 3);
        for (int j = 0; j < W; ++j)
            for (int i = 0; i < W; ++i) {
                const int x = int(i * step), y = n - 1 - int(j * step);
                const glm::dvec3 col = glm::clamp(colour(x, y), 0.0, 1.0);
                for (int k = 0; k < 3; ++k) rgb[(size_t(j) * W + i) * 3 + k] = uint8_t(std::lround(col[k] * 255));
            }
        const std::string path = folder + "/" + name + ".png";
        if (tectonics::write_png(path, W, W, rgb)) out.push_back(path);
    };
    auto plan = [&](int x, int y, bool upper) {
        const size_t i = c.at(x, y);
        if (c.water[i]) return c.water[i] == 1 ? glm::dvec3(0.28, 0.45, 0.58) : glm::dvec3(0.3, 0.5, 0.65);
        glm::dvec3 col(0.66, 0.68, 0.58);
        if (c.street[i]) {
            const auto s = Street(c.street[i]);
            col = s == Street::Rail ? glm::dvec3(0.35, 0.3, 0.3) : s == Street::Boulevard || s == Street::Avenue ? glm::dvec3(0.9, 0.88, 0.84) : glm::dvec3(0.8, 0.79, 0.76);
            if (c.sunken[i]) col = glm::dvec3(0.55, 0.45, 0.6);
        } else if (c.plot[i] >= 0) {
            const Plot& p = c.plots[c.plot[i]];
            const int last = p.rebuilt.empty() ? p.era : p.rebuilt.back().first;
            col = c.built_era[i] ? ERA[last] : glm::mix(ERA[last], glm::dvec3(0.82, 0.8, 0.7), 0.6);
            if (p.ruined) col = glm::dvec3(0.45, 0.28, 0.22);
            if (c.indoor[i] == 1) col = glm::dvec3(0.95, 0.85, 0.2);
            if (c.indoor[i] == 2) col = glm::mix(col, glm::dvec3(0.6, 0.85, 0.9), 0.5);
        }
        col *= shade(x, y);
        if (upper) {
            if (c.deck[i] == 1) col = glm::mix(col, glm::dvec3(0.15, 0.17, 0.22), 0.55);
            if (c.deck[i] == 2) col = glm::dvec3(0.05, 0.05, 0.08);
            if (c.deck[i] == 3) col = glm::mix(col, glm::dvec3(1, 0.95, 0.7), 0.15);
        }
        return col;
    };
    save_one("city_plan", [&](int x, int y) { return plan(x, y, false); });
    save_one("city_upper", [&](int x, int y) { return plan(x, y, true); });
    save_one("city_ground", [&](int x, int y) {
        const size_t i = c.at(x, y);
        if (c.water[i]) return glm::dvec3(0.25, 0.4, 0.55);
        const double raised = c.ground[i] - c.natural[i];
        if (c.sunken[i]) return glm::dvec3(0.5, 0.2, 0.7);
        return glm::mix(glm::dvec3(0.85, 0.85, 0.8), glm::dvec3(0.75, 0.35, 0.1), std::clamp(raised / 5.0, 0.0, 1.0)) * shade(x, y);
    });
    save_one("city_eras", [&](int x, int y) {
        const size_t i = c.at(x, y);
        if (c.water[i]) return glm::dvec3(0.28, 0.45, 0.58);
        if (c.street[i]) return glm::dvec3(0.95);
        if (c.plot[i] < 0) return glm::dvec3(0.7, 0.72, 0.62) * shade(x, y);
        return ERA[c.plots[c.plot[i]].era] * shade(x, y);
    });
    return out;
}

}  // namespace city
