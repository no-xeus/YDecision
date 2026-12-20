#pragma once
// Writing what the generator made: the versioned .ydt field file, a compact JSON report and pictures.
#include "tectonics/plates.h"
#include <string>

namespace tectonics {

constexpr uint32_t YDT_VERSION = 3;   // bump when a field changes meaning; a new version is a new world
                                      // 2: T3 and T4 fields when present; `elevation` is then the eroded ground
                                      // 3: T5 fields when present

bool save_ydt(const Tectonics& t, const std::string& path);
std::string report_json(const Tectonics& t, double seconds);
// Rivers as polylines (unit directions from the body's centre, discharge, width and depth) and lakes, for T6 and the
// game. Compact JSON.
std::string water_json(const Tectonics& t);
// Equirectangular PNGs: plates, elevation, crust_age, orogen_age, rock, uplift; after T3 and T4 also
// precipitation, temperature, rivers, erosion and ice. Returns the files written.
std::vector<std::string> save_pictures(const Tectonics& t, const std::string& folder, int width);
bool write_png(const std::string& path, int w, int h, const std::vector<uint8_t>& rgb);

}  // namespace tectonics
