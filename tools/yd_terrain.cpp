// yd-terrain: the offline terrain generator of Documentation/TerrainFormation.md. Compact JSON on stdout,
// exit status 0 good, 1 checks failed, 2 usage. Only T1 (plates) and T2 (rock) exist so far.
#include "tectonics/output.h"
#include "tectonics/plates.h"
#include "tectonics/regional.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>

using namespace tectonics;

static int usage() {
    std::fputs("yd-terrain plates|shape|capital [--seed N] [--res N] [--circumference KM] [--start MYR] [--step MYR]\n"
               "                                [--out FOLDER] [--pictures WIDTH]\n"
               "    plates: plates through the simulated history and the rock they leave (T1, T2).\n"
               "    shape:  the same, then climate, erosion and water (T3, T4, T5); also writes FOLDER/water.json.\n"
               "    capital [--tile N] [--cell M]: the same, then picks the capital's site and refines an N×N tile of\n"
               "            M-metre cells around it (T6, default 1280 × 50 m); writes capital_region.ydr and region.json.\n"
               "            --search K tries K seeds from --seed on and keeps the first whose site meets the whole rule.\n"
               "    Writes FOLDER/terrain.ydt, FOLDER/report.json and, with --pictures, equirectangular PNGs.\n"
               "    Prints the report and any failed checks.\n",
               stderr);
    return 2;
}

int main(int argc, char** argv) {
    if (argc < 2 || (std::strcmp(argv[1], "plates") != 0 && std::strcmp(argv[1], "shape") != 0 && std::strcmp(argv[1], "capital") != 0))
        return usage();
    const bool capital = std::strcmp(argv[1], "capital") == 0;
    const bool shape = capital || std::strcmp(argv[1], "shape") == 0;
    RegionParams region;
    int search = 1;   // capital: seeds to try, from --seed on, until one meets the whole capital rule
    Params p;
    std::string out;
    int width = 0;
    for (int i = 2; i < argc; ++i) {
        auto value = [&](const char* name) -> const char* {
            if (std::strcmp(argv[i], name) != 0 || i + 1 >= argc) return nullptr;
            return argv[++i];
        };
        if (auto v = value("--seed")) p.seed = std::strtoull(v, nullptr, 10);
        else if (auto v = value("--res")) p.n = std::atoi(v);
        else if (auto v = value("--circumference")) p.circumference = std::atof(v);
        else if (auto v = value("--start")) p.start = std::atof(v);
        else if (auto v = value("--step")) p.step = std::atof(v);
        else if (auto v = value("--out")) out = v;
        else if (auto v = value("--pictures")) width = std::atoi(v);
        else if (auto v = value("--search")) search = std::atoi(v);
        else if (auto v = value("--tile")) region.n = std::atoi(v);
        else if (auto v = value("--cell")) region.cell = std::atof(v);
        else return usage();
    }
    if (p.n < 16 || p.n > 2048 || p.circumference < 30000 || p.circumference > 35000 || p.start >= 0 || p.step <= 0) {
        std::fputs("{\"error\":\"PARAMS\",\"detail\":\"res 16..2048, circumference 30000..35000 km, start < 0, step > 0\"}\n", stdout);
        return 2;
    }
    const auto begun = std::chrono::steady_clock::now();
    if (capital && search > 1) {
        // Look for a world whose capital site meets the whole rule; the first that does is used.
        for (int i = 0; i < search; ++i, ++p.seed) {
            Tectonics probe = simulate(p);
            climate(probe);
            erode(probe);
            water(probe);
            const Site s = choose_site(probe);
            std::fprintf(stderr, "seed %llu: %s\n", (unsigned long long)p.seed, s.cell >= 0 && s.relaxed.empty() ? "site meets the rule" : "site rule relaxed");
            if (s.cell >= 0 && s.relaxed.empty()) break;
        }
    }
    Tectonics t = simulate(p);
    auto failures = check(t);
    if (shape) {
        climate(t);
        erode(t);
        for (auto& f : check_shaping(t)) failures.push_back(f);
        water(t);
        for (auto& f : check_water(t)) failures.push_back(f);
    }
    if (capital) {
        if (region.n < 64 || region.n > 4096 || region.cell < 5 || region.cell > 1000) {
            std::fputs("{\"error\":\"PARAMS\",\"detail\":\"tile 64..4096 cells, cell 5..1000 m\"}\n", stdout);
            return 2;
        }
        const auto started = std::chrono::steady_clock::now();
        const Region r = build_region(t, region);
        const double took = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
        for (auto& f : check_region(t, r)) failures.push_back(f);
        if (!out.empty()) {
            std::filesystem::create_directories(out);
            if (!save_region(r, out + "/capital_region.ydr")) return std::fputs("{\"error\":\"WRITE_REGION\"}\n", stdout), 2;
            std::ofstream(out + "/region.json") << region_json(r, took) << "\n";
            region_pictures(r, out);
        }
        std::fprintf(stderr, "%s\n", region_json(r, took).c_str());
    }
    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - begun).count();
    std::string report = report_json(t, seconds);
    report.pop_back();
    report += ",\"failures\":[";
    for (size_t i = 0; i < failures.size(); ++i) report += (i ? ",\"" : "\"") + failures[i] + "\"";
    report += "]";
    if (!out.empty()) {
        std::filesystem::create_directories(out);
        if (!save_ydt(t, out + "/terrain.ydt")) return std::fputs("{\"error\":\"WRITE\"}\n", stdout), 2;
        report += ",\"files\":[\"" + out + "/terrain.ydt\",\"" + out + "/report.json\"";
        if (!t.water_kind.empty()) {
            std::ofstream(out + "/water.json") << water_json(t) << "\n";
            report += ",\"" + out + "/water.json\"";
        }
        if (width > 0)
            for (auto& f : save_pictures(t, out, width)) report += ",\"" + f + "\"";
        report += "]";
    }
    report += "}";
    if (!out.empty()) std::ofstream(out + "/report.json") << report << "\n";
    std::puts(report.c_str());
    return failures.empty() ? 0 : 1;
}
