// yd-city: the city generator of Documentation/CityBenchmark.md (C1). Reads the capital region written by
// `yd-terrain capital`. Compact JSON on stdout; exit 0 good, 1 checks failed, 2 usage.
#include "city/city.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>

int main(int argc, char** argv) {
    if (argc < 2 || std::strcmp(argv[1], "build") != 0) {
        std::fputs("yd-city build --region FILE.ydr [--seed N] [--size M] [--cell M] [--out FOLDER] [--pictures WIDTH]\n"
                   "    grows the Old Town through eight eras on the capital region; writes FOLDER/city.ydcity, city.json\n"
                   "    and plan pictures. Prints a summary and any failed checks.\n", stderr);
        return 2;
    }
    city::Params p;
    std::string region_path, out;
    int width = 0;
    for (int i = 2; i < argc; ++i) {
        auto value = [&](const char* name) -> const char* { return std::strcmp(argv[i], name) == 0 && i + 1 < argc ? argv[++i] : nullptr; };
        if (auto v = value("--region")) region_path = v;
        else if (auto v = value("--seed")) p.seed = std::strtoull(v, nullptr, 10);
        else if (auto v = value("--size")) p.size = std::atof(v);
        else if (auto v = value("--cell")) p.cell = std::atof(v);
        else if (auto v = value("--out")) out = v;
        else if (auto v = value("--pictures")) width = std::atoi(v);
        else return std::fputs("unknown option\n", stderr), 2;
    }
    if (region_path.empty() || p.size < 256 || p.size > 16384 || p.cell < 0.5 || p.cell > 16) return std::fputs("{\"error\":\"PARAMS\"}\n", stdout), 2;
    city::Region region;
    std::string error;
    if (!city::load_region(region_path, region, error)) return std::printf("{\"error\":\"REGION\",\"detail\":\"%s\"}\n", error.c_str()), 2;
    const auto begun = std::chrono::steady_clock::now();
    const city::City c = city::build(region, p);
    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - begun).count();
    const auto failures = city::check(c);
    std::string record = city::json(c, seconds);
    if (!out.empty()) {
        std::filesystem::create_directories(out);
        city::save(c, out + "/city.ydcity");
        std::ofstream(out + "/city.json") << record << "\n";
        if (width > 0) city::pictures(c, out, width);
    }
    // The summary only on stdout: the full record is in city.json.
    const size_t cut = record.find(",\"eras\"");
    std::string summary = record.substr(0, cut) + ",\"failures\":[";
    for (size_t i = 0; i < failures.size(); ++i) summary += (i ? ",\"" : "\"") + failures[i] + "\"";
    summary += "]}";
    std::puts(summary.c_str());
    return failures.empty() ? 0 : 1;
}
