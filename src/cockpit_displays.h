#pragma once
// What an SDK ship's screens show (craft/panel.h displays): each page painted on the CPU from the ship's own state, the
// panel, its procedures and the last step's flight values, never invented. The game puts the picture on the screen's
// physical surface (src/screens.h): multifunction displays on the instrument panel, and the head-up combiner, whose
// symbology is conformal from the design eye (drawn where the outside world lies through the glass). No Vulkan here.
//
// Pages: flight (attitude, speed and altitude tapes, heading, vertical speed, load factor, gear and flaps), engine
// (both engines, generators, APU, propellant), systems (electrical, hydraulics, cooling, cabin), checklist (a procedure
// step by step, with what it waits for), nav (where the ship is: body, altitude, speed, environment, route), alerts,
// and hud. Colour is always paired with text or shape.
#include "vessel.h"

#include <cstdint>
#include <string>
#include <vector>

struct Canvas {
    int w = 0, h = 0;
    std::vector<uint32_t> px;                       // RGBA8 (sRGB), row 0 at the top
    void resize(int width, int height) { w = width, h = height, px.assign(size_t(w) * h, 0); }
    void clear(uint32_t c) { std::fill(px.begin(), px.end(), c); }
    void blend(int x, int y, uint32_t c, float cover);   // over what is there, by cover 0..1
    void rect(float x0, float y0, float x1, float y1, uint32_t c);
    void frame(float x0, float y0, float x1, float y1, float width, uint32_t c);
    void line(float x0, float y0, float x1, float y1, float width, uint32_t c);   // antialiased
    void circle(float cx, float cy, float r, float width, uint32_t c);
    // 5x7 capitals, digits and signs; `size` pixels per font pixel; align -1 left, 0 middle, 1 right. Returns width.
    float text(float x, float y, const std::string& s, float size, uint32_t c, int align = -1);
    // Inside a convex region given by half planes (a x + b y + c >= 0 for each), for fills such as sky and ground.
    void fill_side(float a, float b, float c, uint32_t colour);
};

constexpr uint32_t rgba(int r, int g, int b, int a = 255) { return uint32_t(r) | uint32_t(g) << 8 | uint32_t(b) << 16 | uint32_t(a) << 24; }

namespace displays {
// The design eye the head-up symbology is drawn for (ship axes): from the cockpit metadata, else the helm seat's eyes.
glm::dvec3 design_eye(const Vessel& v);
// Paints display `index` of the vessel's definition at its current page. False when it is unpowered (blank).
bool paint(const Vessel& v, const World& w, int index, Canvas& out);
// The page a display shows now (its pages[], by its page control), "" when it has none.
std::string page(const Vessel& v, int index);
}  // namespace displays
