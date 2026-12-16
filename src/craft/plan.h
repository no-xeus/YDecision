#pragma once
// Plan pictures for agents and authors (S10): a ship seen from above or from the side, always with z across and the
// nose (-z) at the left (top view: starboard down; side view: up is up), one deck or all, with an overlay drawn from the same data the runtime uses. CPU only, a PNG
// with no compression library (stored deflate), deterministic bytes for the same input.
//
// Overlays: rooms (default: rooms, walls, openings, parts), pressure (rooms by pressure, from a systems snapshot),
// power | coolant | propellant | reactor_fuel | data | hydraulic | air (that network's runs; cut ones magenta),
// collision (every compiled shape), nav (room middles to openings), lod (sectors), damage (regions by integrity).
#include "compile.h"
#include "systems.h"

namespace craft {

struct PlanOptions {
    std::string overlay = "rooms";
    std::string deck;                           // "" every deck; else only what overlaps the deck's height band
    bool side = false;                          // side view (z across, y up) instead of the top view
    int width = 1200;                           // pixels across; the height follows the ship's proportions
};

struct Image {
    int w = 0, h = 0;
    std::vector<uint8_t> rgb;
};

struct PlanLegend { std::string overlay, view; double metres_per_px = 0; Box seen; std::vector<std::string> notes; };

// `snapshot` is optional (pressure, powered parts); `state` optional (doors, broken lines, damage).
Image plan(const Definition& d, const Compiled& c, const State* s, const Snapshot* sn, const PlanOptions& o, PlanLegend* legend = nullptr);
std::vector<uint8_t> png(const Image& im);
bool write_png(const Image& im, const std::string& path);

}  // namespace craft
