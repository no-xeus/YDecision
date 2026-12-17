#include "cockpit_displays.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

using glm::dvec3;
using namespace craft;

// ---- the canvas

void Canvas::blend(int x, int y, uint32_t c, float cover) {
    if (x < 0 || y < 0 || x >= w || y >= h || cover <= 0) return;
    const float a = std::min(cover, 1.0f) * float(c >> 24) / 255.0f;
    uint32_t& d = px[size_t(y) * w + x];
    auto mix = [&](int sh) { return uint32_t(float((d >> sh) & 255) * (1 - a) + float((c >> sh) & 255) * a + 0.5f) << sh; };
    const uint32_t da = std::min(255u, uint32_t(float(d >> 24) * (1 - a) + 255 * a + 0.5f));
    d = mix(0) | mix(8) | mix(16) | da << 24;
}

void Canvas::rect(float x0, float y0, float x1, float y1, uint32_t c) {
    for (int y = std::max(0, int(std::floor(y0))); y < std::min(h, int(std::ceil(y1))); ++y)
        for (int x = std::max(0, int(std::floor(x0))); x < std::min(w, int(std::ceil(x1))); ++x) {
            const float cx = std::clamp(std::min(x + 1.0f, x1) - std::max(float(x), x0), 0.0f, 1.0f);
            const float cy = std::clamp(std::min(y + 1.0f, y1) - std::max(float(y), y0), 0.0f, 1.0f);
            blend(x, y, c, cx * cy);
        }
}

void Canvas::frame(float x0, float y0, float x1, float y1, float t, uint32_t c) {
    rect(x0, y0, x1, y0 + t, c), rect(x0, y1 - t, x1, y1, c);
    rect(x0, y0 + t, x0 + t, y1 - t, c), rect(x1 - t, y0 + t, x1, y1 - t, c);
}

void Canvas::line(float x0, float y0, float x1, float y1, float width, uint32_t c) {
    const float r = width * 0.5f;
    const int xa = std::max(0, int(std::floor(std::min(x0, x1) - r - 1))), xb = std::min(w - 1, int(std::ceil(std::max(x0, x1) + r + 1)));
    const int ya = std::max(0, int(std::floor(std::min(y0, y1) - r - 1))), yb = std::min(h - 1, int(std::ceil(std::max(y0, y1) + r + 1)));
    const float dx = x1 - x0, dy = y1 - y0, ll = std::max(dx * dx + dy * dy, 1e-6f);
    for (int y = ya; y <= yb; ++y)
        for (int x = xa; x <= xb; ++x) {
            const float px_ = x + 0.5f, py_ = y + 0.5f;
            const float t = std::clamp(((px_ - x0) * dx + (py_ - y0) * dy) / ll, 0.0f, 1.0f);
            const float ex = px_ - (x0 + dx * t), ey = py_ - (y0 + dy * t);
            blend(x, y, c, std::clamp(r + 0.5f - std::sqrt(ex * ex + ey * ey), 0.0f, 1.0f));
        }
}

void Canvas::circle(float cx, float cy, float r, float width, uint32_t c) {
    const int n = std::max(12, int(r * 0.8f));
    for (int k = 0; k < n; ++k) {
        const float a = 6.2831853f * k / n, b = 6.2831853f * (k + 1) / n;
        line(cx + r * std::cos(a), cy + r * std::sin(a), cx + r * std::cos(b), cy + r * std::sin(b), width, c);
    }
}

void Canvas::fill_side(float a, float b, float c, uint32_t colour) {
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const float s = a * (x + 0.5f) + b * (y + 0.5f) + c;
            if (s > -0.5f) blend(x, y, colour, std::clamp(s + 0.5f, 0.0f, 1.0f));
        }
}

namespace {
// A classic 5 x 7 font, rows top first, bit 4 the leftmost column. '^' draws a degree sign.
const unsigned char* glyph(char ch) {
    static const struct { char c; unsigned char r[7]; } F[] = {
        {'0', {14, 17, 19, 21, 25, 17, 14}}, {'1', {4, 12, 4, 4, 4, 4, 14}}, {'2', {14, 17, 1, 2, 4, 8, 31}}, {'3', {31, 2, 4, 2, 1, 17, 14}},
        {'4', {2, 6, 10, 18, 31, 2, 2}}, {'5', {31, 16, 30, 1, 1, 17, 14}}, {'6', {6, 8, 16, 30, 17, 17, 14}}, {'7', {31, 1, 2, 4, 8, 8, 8}},
        {'8', {14, 17, 17, 14, 17, 17, 14}}, {'9', {14, 17, 17, 15, 1, 2, 12}}, {'A', {14, 17, 17, 17, 31, 17, 17}}, {'B', {30, 17, 17, 30, 17, 17, 30}},
        {'C', {14, 17, 16, 16, 16, 17, 14}}, {'D', {28, 18, 17, 17, 17, 18, 28}}, {'E', {31, 16, 16, 30, 16, 16, 31}}, {'F', {31, 16, 16, 30, 16, 16, 16}},
        {'G', {14, 17, 16, 23, 17, 17, 15}}, {'H', {17, 17, 17, 31, 17, 17, 17}}, {'I', {14, 4, 4, 4, 4, 4, 14}}, {'J', {7, 2, 2, 2, 2, 18, 12}},
        {'K', {17, 18, 20, 24, 20, 18, 17}}, {'L', {16, 16, 16, 16, 16, 16, 31}}, {'M', {17, 27, 21, 21, 17, 17, 17}}, {'N', {17, 17, 25, 21, 19, 17, 17}},
        {'O', {14, 17, 17, 17, 17, 17, 14}}, {'P', {30, 17, 17, 30, 16, 16, 16}}, {'Q', {14, 17, 17, 17, 21, 18, 13}}, {'R', {30, 17, 17, 30, 20, 18, 17}},
        {'S', {15, 16, 16, 14, 1, 1, 30}}, {'T', {31, 4, 4, 4, 4, 4, 4}}, {'U', {17, 17, 17, 17, 17, 17, 14}}, {'V', {17, 17, 17, 17, 17, 10, 4}},
        {'W', {17, 17, 17, 21, 21, 21, 10}}, {'X', {17, 17, 10, 4, 10, 17, 17}}, {'Y', {17, 17, 17, 10, 4, 4, 4}}, {'Z', {31, 1, 2, 4, 8, 16, 31}},
        {'.', {0, 0, 0, 0, 0, 12, 12}}, {',', {0, 0, 0, 0, 12, 4, 8}}, {':', {0, 12, 12, 0, 12, 12, 0}}, {'-', {0, 0, 0, 31, 0, 0, 0}},
        {'+', {0, 4, 4, 31, 4, 4, 0}}, {'/', {0, 1, 2, 4, 8, 16, 0}}, {'%', {24, 25, 2, 4, 8, 19, 3}}, {'(', {2, 4, 8, 8, 8, 4, 2}},
        {')', {8, 4, 2, 2, 2, 4, 8}}, {'<', {2, 4, 8, 16, 8, 4, 2}}, {'>', {8, 4, 2, 1, 2, 4, 8}}, {'=', {0, 0, 31, 0, 31, 0, 0}},
        {'*', {0, 4, 21, 14, 21, 4, 0}}, {'_', {0, 0, 0, 0, 0, 0, 31}}, {'!', {4, 4, 4, 4, 4, 0, 4}}, {'?', {14, 17, 1, 2, 4, 0, 4}},
        {'#', {10, 10, 31, 10, 31, 10, 10}}, {'\'', {12, 4, 8, 0, 0, 0, 0}}, {'^', {12, 18, 18, 12, 0, 0, 0}}, {'[', {14, 8, 8, 8, 8, 8, 14}},
        {']', {14, 2, 2, 2, 2, 2, 14}}};
    const char u = ch >= 'a' && ch <= 'z' ? char(ch - 32) : ch;
    for (const auto& g : F) if (g.c == u) return g.r;
    return nullptr;
}
}  // namespace

float Canvas::text(float x, float y, const std::string& s, float size, uint32_t c, int align) {
    const float adv = 6 * size, width = adv * float(s.size()) - size;
    if (align == 0) x -= width / 2;
    if (align > 0) x -= width;
    for (char ch : s) {
        if (const unsigned char* g = glyph(ch))
            for (int r = 0; r < 7; ++r)
                for (int k = 0; k < 5; ++k)
                    if (g[r] & (16 >> k)) rect(x + k * size, y + r * size, x + (k + 1) * size, y + (r + 1) * size, c);
        x += adv;
    }
    return width;
}

// ---- what the pages read

namespace {

const uint32_t INK = rgba(214, 236, 240), DIM = rgba(108, 140, 150), CYAN = rgba(84, 214, 236), AMBER = rgba(255, 176, 40),
               RED = rgba(255, 70, 52), GREEN = rgba(90, 230, 120), BACK = rgba(4, 7, 10), SKY = rgba(36, 86, 150), GROUND = rgba(104, 68, 34);

std::string fmt(const char* f, double v) {
    char b[64];
    std::snprintf(b, sizeof b, f, v);
    return b;
}
std::string upper(std::string s) {
    for (char& c : s) if (c >= 'a' && c <= 'z') c = char(c - 32); else if (c == '_') c = ' ';
    return s;
}
double compass(double deg) { const double r = std::fmod(std::round(deg) + 360, 360); return r >= 359.5 ? 0 : r; }
std::string metres(double m) { return std::abs(m) >= 1e5 ? fmt("%.0fKM", m / 1e3) : std::abs(m) >= 1e4 ? fmt("%.1fKM", m / 1e3) : fmt("%.0fM", m); }

struct Page {
    const Vessel& v;
    const World& w;
    const Definition& d;
    const State& st;
    const Snapshot& sn;
    const Flight& f;
    const Panel* panel;
    Canvas& c;
    float s;                                    // text size: font pixels for this canvas
    Scope scope() const { return {d, st, sn, f, panel}; }
    int find(const char* family, const char* tag = nullptr) const {
        for (size_t i = 0; i < d.components.size(); ++i) {
            const auto& t = d.type_of(d.components[i]);
            if (t.family == family && (!tag || t.tags.count(tag))) return int(i);
        }
        return -1;
    }
    double temp(int i) const { return st.components.at(d.components[size_t(i)].id).temp_k; }
    bool working(int i) const { return i >= 0 && size_t(i) < sn.parts.size() && sn.parts[size_t(i)].working; }
    bool on(int i) const { return i >= 0 && st.components.at(d.components[size_t(i)].id).on; }
    void title(const std::string& t, const std::string& right = "") {
        c.rect(0, 0, float(c.w), 11 * s, rgba(16, 30, 38));
        c.text(4 * s, 2 * s, t, s, CYAN);
        if (!right.empty()) c.text(float(c.w) - 4 * s, 2 * s, right, s, DIM, 1);
    }
    void bar(float x, float y, float wd, float ht, double share, uint32_t col) {
        c.frame(x, y, x + wd, y + ht, std::max(1.0f, s * 0.5f), DIM);
        c.rect(x + s, y + s, x + s + (wd - 2 * s) * float(std::clamp(share, 0.0, 1.0)), y + ht - s, col);
    }
};

void flight(Page& p) {
    Canvas& c = p.c;
    const float W = float(c.w), H = float(c.h), s = p.s;
    const float cx = W * 0.5f, cy = H * 0.46f, ppd = H / 70.0f;   // pixels per degree of pitch
    // Attitude: sky over ground, turned by the roll and moved by the pitch.
    const double roll = glm::radians(p.f.roll);
    const float nx = float(std::sin(roll)), ny = float(std::cos(roll));   // horizon normal, up the screen when level
    const float off = float(p.f.pitch) * ppd;
    c.clear(rgba(GROUND & 255, (GROUND >> 8) & 255, (GROUND >> 16) & 255));
    c.fill_side(nx, -ny, -(nx * cx - ny * cy) - off, SKY);
    // The pitch ladder every 10 deg, along the horizon's turn.
    for (int k = -9; k <= 9; ++k) {
        if (k == 0) continue;
        const float d = (float(p.f.pitch) - k * 10) * ppd;   // below the aircraft symbol by this much, along the normal
        const float mx = cx - nx * -d, my = cy + ny * -d;
        const float hw = (k % 3 == 0 ? 0.16f : 0.10f) * W;
        const float ax = ny, ay = nx;
        if (std::abs(my - cy) > H * 0.36f) continue;
        c.line(mx - ax * hw, my - ay * hw, mx + ax * hw, my + ay * hw, s * 0.6f, INK);
        c.text(mx + ax * (hw + 2 * s), my + ay * (hw + 2 * s) - 3.5f * s, std::to_string(std::abs(k * 10)), s * 0.8f, INK);
    }
    {   // the horizon itself
        const float hx = cx - nx * -(float(p.f.pitch) * ppd), hy = cy + ny * -(float(p.f.pitch) * ppd);
        c.line(hx - ny * W, hy - nx * W, hx + ny * W, hy + nx * W, s * 0.7f, INK);
    }
    // The aircraft symbol, fixed.
    c.line(cx - 0.22f * W, cy, cx - 0.07f * W, cy, s * 1.2f, AMBER);
    c.line(cx + 0.07f * W, cy, cx + 0.22f * W, cy, s * 1.2f, AMBER);
    c.rect(cx - s, cy - s, cx + s, cy + s, AMBER);
    // Speed tape (m/s) left, altitude tape right, as boxes with ticks.
    auto tape = [&](float x0, float wd, double value, double step, int labels, bool right, const std::string& label, double least) {
        c.rect(x0, H * 0.12f, x0 + wd, H * 0.80f, rgba(0, 0, 0, 150));
        const float span = H * 0.34f, per = span / float(step * 4);
        for (int k = -5; k <= 5; ++k) {
            const double v = (std::floor(value / step) + k) * step;
            const float y = cy - float(v - value) * per;
            if (v < least) continue;
            if (y < H * 0.13f || y > H * 0.79f) continue;
            c.rect(right ? x0 : x0 + wd - 3 * s, y - 0.3f * s, right ? x0 + 3 * s : x0 + wd, y + 0.3f * s, INK);
            if (int(std::llround(v / step)) % labels == 0) c.text(right ? x0 + 4 * s : x0 + wd - 4 * s, y - 3.5f * s, fmt("%.0f", v), s * 0.8f, INK, right ? -1 : 1);
        }
        c.rect(x0, cy - 5 * s, x0 + wd, cy + 5 * s, BACK);
        c.frame(x0, cy - 5 * s, x0 + wd, cy + 5 * s, s * 0.5f, INK);
        c.text(x0 + wd / 2, cy - 3.5f * s, label, s, INK, 0);
    };
    const bool air = p.f.outside_pa > 1000;
    tape(2 * s, 0.20f * W, air ? p.f.airspeed : p.f.speed, 10, 2, false, fmt("%.0f", air ? p.f.airspeed : p.f.speed), 0);
    tape(W - 0.22f * W, 0.20f * W, p.f.altitude, 100, 2, true, p.f.altitude >= 1e4 ? fmt("%.1fK", p.f.altitude / 1e3) : fmt("%.0f", p.f.altitude), -1e9);
    c.text(2 * s + 0.10f * W, H * 0.12f - 8 * s, air ? "IAS M/S" : "SPD M/S", s * 0.8f, DIM, 0);
    c.text(W - 0.12f * W, H * 0.12f - 8 * s, "ALT M", s * 0.8f, DIM, 0);
    // Heading along the bottom, vertical speed and g at the side.
    c.rect(0.25f * W, H * 0.83f, 0.75f * W, H * 0.92f, BACK);
    for (int k = -3; k <= 3; ++k) {
        const double hd = (std::floor(p.f.heading / 10) + k) * 10;
        const float x = cx + float(hd - p.f.heading) * W * 0.016f;
        if (x < 0.26f * W || x > 0.74f * W) continue;
        c.rect(x - 0.3f * s, H * 0.83f, x + 0.3f * s, H * 0.85f, INK);
        if (int(std::fmod(hd + 360, 360)) % 30 == 0) c.text(x, H * 0.855f, fmt("%03.0f", std::fmod(hd + 360, 360)), s * 0.8f, INK, 0);
    }
    c.frame(cx - 9 * s, H * 0.92f, cx + 9 * s, H * 0.92f + 10 * s, s * 0.5f, INK);
    c.text(cx, H * 0.92f + 1.5f * s, fmt("%03.0f", compass(p.f.heading)), s, INK, 0);
    c.text(2 * s, H * 0.84f, fmt("VS %+.0f", p.f.vertical_speed), s * 0.9f, std::abs(p.f.vertical_speed) > 30 ? AMBER : INK);
    c.text(2 * s, H * 0.90f, fmt("G %.1f", p.f.g), s * 0.9f, p.f.g > 6 || p.f.g < -2 ? AMBER : INK);
    c.text(2 * s, H * 0.96f, fmt("AOA %.0f", p.f.aoa), s * 0.9f, std::abs(p.f.aoa) > 14 ? AMBER : INK);
    // Gear and flaps on the right.
    const auto rd = p.v.readings(p.w);
    float y = H * 0.84f;
    std::string gear;
    bool all_down = !rd.gear.empty(), any_moving = false;
    for (const auto& g : rd.gear) all_down &= g.down > 0.99 && g.locked, any_moving |= g.moving || (g.down > 0.01 && g.down < 0.99);
    gear = rd.gear.empty() ? "" : all_down ? "GEAR DN" : any_moving ? "GEAR TRN" : "GEAR UP";
    if (!gear.empty()) c.text(W - 2 * s, y, gear, s * 0.9f, all_down ? GREEN : any_moving ? AMBER : INK, 1);
    if (auto fl = p.v.commanded("flap")) c.text(W - 2 * s, y + 6 * s * 1.0f, fmt("FLAP %.0f%%", *fl * 100), s * 0.9f, INK, 1);
    c.text(W - 2 * s, y + 12 * s, air ? "ATMO" : "VAC", s * 0.9f, CYAN, 1);
}

void engine(Page& p) {
    Canvas& c = p.c;
    const float W = float(c.w), s = p.s;
    p.title("ENGINE", p.f.outside_pa > 1000 ? "ATMO" : "VAC");
    float y = 15 * s;
    int n = 0;
    for (size_t i = 0; i < p.d.components.size(); ++i) {
        const auto& t = p.d.type_of(p.d.components[i]);
        if (t.family != "thruster" || n >= 2) continue;
        const auto& part = p.st.components.at(p.d.components[i].id);
        const auto& sp = p.sn.parts[i];
        const double idle = p.d.components[i].cap(t, "idle_share", 0);
        const std::string state = !part.on ? "OFF" : part.condition <= 0 ? "FAIL" : !sp.working ? "NO START" : idle > 0 && part.level < idle - 1e-6 ? "START" : "RUN";
        const float x = 4 * s + n * W * 0.5f;
        c.text(x, y, upper(p.d.components[i].id), s * 0.9f, INK);
        c.text(x, y + 9 * s, state, s, state == "RUN" ? GREEN : state == "START" ? AMBER : state == "OFF" ? DIM : RED);
        c.text(x, y + 20 * s, "LEVEL", s * 0.8f, DIM);
        p.bar(x, y + 27 * s, W * 0.42f, 7 * s, part.level, CYAN);
        c.text(x + W * 0.42f, y + 37 * s, fmt("%.0f%%", part.level * 100), s, INK, 1);
        c.text(x, y + 47 * s, "TEMP K", s * 0.8f, DIM);
        const double hot = t.max_temp_k > 0 ? part.temp_k / t.max_temp_k : 0;
        p.bar(x, y + 54 * s, W * 0.42f, 7 * s, hot, hot > 0.92 ? RED : hot > 0.8 ? AMBER : CYAN);
        c.text(x + W * 0.42f, y + 64 * s, fmt("%.0f", part.temp_k), s, INK, 1);
        c.text(x, y + 74 * s, fmt("%.1f KN", sp.output / 1e3), s, INK);
        ++n;
    }
    y += 88 * s;
    c.line(4 * s, y, W - 4 * s, y, s * 0.4f, DIM);
    y += 4 * s;
    // Generators and the APU: every electrical source and what it gives.
    for (size_t i = 0; i < p.d.components.size(); ++i) {
        const auto& t = p.d.type_of(p.d.components[i]);
        if (t.family != "reactor") continue;
        const auto& part = p.st.components.at(p.d.components[i].id);
        const bool shaft = t.tags.count("driven_by") > 0;
        const std::string state = !part.on ? "OFF" : p.sn.parts[i].working ? (part.level < 0.99 && !shaft ? "START" : "ON") : "NO DRIVE";
        c.text(4 * s, y, upper(p.d.components[i].id), s * 0.9f, INK);
        c.text(W * 0.50f, y, state, s * 0.9f, state == "ON" ? GREEN : state == "OFF" ? DIM : AMBER);
        c.text(W - 4 * s, y, fmt("%.1f KW", p.sn.parts[i].generated_w / 1e3), s * 0.9f, INK, 1);
        y += 9 * s;
    }
    y += 2 * s;
    c.line(4 * s, y, W - 4 * s, y, s * 0.4f, DIM);
    y += 4 * s;
    c.text(4 * s, y, "PROPELLANT", s * 0.9f, DIM);
    c.text(W - 4 * s, y, fmt("%.1f KG/S", p.sn.propellant_kg_s), s * 0.9f, INK, 1);
    y += 10 * s;
    for (size_t i = 0; i < p.d.components.size(); ++i) {
        const auto& t = p.d.type_of(p.d.components[i]);
        if (t.family != "tank" || !t.tags.count("contents") || t.tags.at("contents") != "propellant") continue;
        const double fill = p.st.components.at(p.d.components[i].id).fill;
        c.text(4 * s, y, upper(p.d.components[i].id), s * 0.8f, INK);
        p.bar(W * 0.45f, y - s, W * 0.36f, 8 * s, fill, fill < 0.15 ? AMBER : CYAN);
        c.text(W - 4 * s, y, fmt("%.0f%%", fill * 100), s * 0.8f, INK, 1);
        y += 10 * s;
    }
}

void systems(Page& p) {
    Canvas& c = p.c;
    const float W = float(c.w), s = p.s;
    p.title("SYSTEMS");
    float y = 15 * s;
    const double batt = value(p.scope(), Term{"battery"});
    c.text(4 * s, y, "BATTERY", s * 0.9f, DIM);
    p.bar(W * 0.36f, y - s, W * 0.34f, 8 * s, batt, batt < 0.2 ? AMBER : CYAN);
    c.text(W - 4 * s, y, fmt("%.0f%%", batt * 100), s * 0.9f, INK, 1);
    y += 10 * s;
    c.text(4 * s, y, p.sn.battery_w > 1 ? fmt("DISCHARGE %.1f KW", p.sn.battery_w / 1e3) : p.sn.battery_w < -1 ? fmt("CHARGE %.1f KW", -p.sn.battery_w / 1e3) : "BATTERY IDLE",
           s * 0.9f, p.sn.battery_w > 1 ? AMBER : INK);
    y += 10 * s;
    c.text(4 * s, y, fmt("GEN %.1f KW", p.sn.generated_w / 1e3), s * 0.9f, INK);
    c.text(W - 4 * s, y, fmt("LOAD %.1f KW", p.sn.demand_w / 1e3), s * 0.9f, INK, 1);
    y += 12 * s;
    // Buses (distributors): on, and whether anything on them is served.
    for (size_t i = 0; i < p.d.components.size(); ++i) {
        const auto& t = p.d.type_of(p.d.components[i]);
        if (t.family != "distributor") continue;
        const bool on = p.on(int(i));
        c.text(4 * s, y, upper(p.d.components[i].id), s * 0.8f, INK);
        c.text(W - 4 * s, y, on ? "ON" : "OFF", s * 0.8f, on ? GREEN : DIM, 1);
        y += 8 * s;
    }
    y += 2 * s;
    c.line(4 * s, y, W - 4 * s, y, s * 0.4f, DIM);
    y += 4 * s;
    // Pumps and computers: on, working.
    for (size_t i = 0; i < p.d.components.size(); ++i) {
        const auto& t = p.d.type_of(p.d.components[i]);
        if (t.family != "hydraulic_pump" && t.family != "pump" && t.family != "computer" && t.family != "air_handler" && t.family != "oxygen_recycler" && t.family != "reaction_wheel") continue;
        if (y > c.h - 32 * s) break;
        const bool on = p.on(int(i)), ok = p.working(int(i));
        c.text(4 * s, y, upper(p.d.components[i].id), s * 0.8f, INK);
        c.text(W - 4 * s, y, !on ? "OFF" : ok ? "ON" : "FAULT", s * 0.8f, !on ? DIM : ok ? GREEN : AMBER, 1);
        y += 8 * s;
    }
    // The cabin: its air, from the room the helm is in.
    int room = -1;   // the helm's room
    for (size_t i = 0; i < p.d.components.size() && room < 0; ++i)
        if (p.d.type_of(p.d.components[i]).family == "seat" && p.d.components[i].cap(p.d.type_of(p.d.components[i]), "helm") > 0) room = p.d.components[i].compartment;
    if (room >= 0 && size_t(room) < p.sn.rooms.size()) {
        const auto& r = p.sn.rooms[size_t(room)];
        const float yb = float(c.h) - 31 * s;
        c.line(4 * s, yb - 3 * s, W - 4 * s, yb - 3 * s, s * 0.4f, DIM);
        c.text(4 * s, yb, fmt("CABIN %.1f KPA", r.pressure_pa / 1e3), s * 0.9f, r.pressure_pa < 60e3 ? AMBER : INK);
        c.text(W - 4 * s, yb, fmt("%.0f^C", r.temp_k - 273.15), s * 0.9f, INK, 1);
        c.text(4 * s, yb + 10 * s, fmt("O2 %.1f KPA", r.pp_o2 / 1e3), s * 0.9f, r.air == craft::Air::Ok ? INK : RED);
        c.text(W - 4 * s, yb + 10 * s, fmt("OUT %.1f KPA", p.f.outside_pa / 1e3), s * 0.9f, DIM, 1);
    }
}

void checklist(Page& p) {
    Canvas& c = p.c;
    const float W = float(c.w), s = p.s;
    if (!p.panel || p.d.procedures.empty()) { p.title("CHECKLIST"); c.text(4 * s, 20 * s, "NO PROCEDURES", s, DIM); return; }
    const auto& run = p.panel->running();
    // The procedure under way, or else the first one not complete (start-up before shut-down).
    int pr = run.procedure >= 0 ? run.procedure : 0;
    if (!run.active && run.procedure < 0)
        for (size_t k = 0; k < p.d.procedures.size(); ++k)
            if (p.panel->current(p.scope(), int(k)) < int(p.d.procedures[k].steps.size())) { pr = int(k); break; }
    const Procedure& proc = p.d.procedures[size_t(pr)];
    const int cur = p.panel->current(p.scope(), pr), n = int(proc.steps.size());
    p.title(upper(proc.name.empty() ? proc.id : proc.name), fmt("%.0f", double(std::min(cur, n))) + "/" + std::to_string(n));
    const int rows = int((c.h - 40 * s) / (9 * s));
    const int first = std::clamp(cur - rows / 2, 0, std::max(0, n - rows));
    float y = 15 * s;
    for (int k = first; k < std::min(n, first + rows); ++k) {
        const bool done = p.panel->step_done(p.scope(), pr, k), here = k == cur;
        if (here) c.rect(0, y - 1.5f * s, W, y + 8 * s, rgba(20, 52, 64));
        c.text(4 * s, y, done ? "*" : here ? ">" : " ", s * 0.9f, done ? GREEN : CYAN);
        std::string t = upper(proc.steps[size_t(k)].text);
        if (t.size() > size_t((W - 14 * s) / (6 * s * 0.85f))) t.resize(size_t((W - 14 * s) / (6 * s * 0.85f)));
        c.text(11 * s, y, t, s * 0.85f, done ? DIM : INK);
        y += 9 * s;
    }
    const float yb = float(c.h) - 22 * s;
    c.line(4 * s, yb - 3 * s, W - 4 * s, yb - 3 * s, s * 0.4f, DIM);
    std::string status;
    uint32_t col = INK;
    if (run.active && run.procedure == pr) status = "AUTO: " + upper(run.status), col = CYAN;
    else if (run.failed && run.procedure == pr) status = "STOPPED: " + upper(run.status), col = RED;
    else if (cur >= n) status = "COMPLETE", col = GREEN;
    else if (const std::string need = p.panel->waiting_for(p.scope(), pr); !need.empty()) status = "NEEDS " + upper(need), col = AMBER;
    else status = "READY: " + upper(proc.steps[size_t(cur)].text);
    const size_t per = size_t((W - 8 * s) / (6 * s * 0.8f));
    c.text(4 * s, yb, status.substr(0, per), s * 0.8f, col);
    if (status.size() > per) c.text(4 * s, yb + 9 * s, status.substr(per, per), s * 0.8f, col);
}

void nav(Page& p) {
    Canvas& c = p.c;
    const float W = float(c.w), s = p.s;
    const auto rd = p.v.readings(p.w);
    p.title("NAV", upper(rd.body));
    float y = 16 * s;
    auto row = [&](const char* k, const std::string& v, uint32_t col = INK) {
        c.text(4 * s, y, k, s * 0.9f, DIM);
        c.text(W - 4 * s, y, v, s * 0.9f, col, 1);
        y += 10 * s;
    };
    row("ALTITUDE", metres(p.f.altitude));
    row("ABOVE GROUND", p.f.clearance < 1e8 ? metres(p.f.clearance) : "----");
    row("SPEED", fmt("%.0f M/S", p.f.speed));
    row("VERTICAL", fmt("%+.0f M/S", p.f.vertical_speed));
    row("HEADING", fmt("%03.0f", compass(p.f.heading)));
    row("PITCH ROLL", fmt("%+.0f", p.f.pitch) + fmt(" %+.0f", p.f.roll));
    row("OUTSIDE", p.f.outside_pa > 1000 ? fmt("%.1f KPA", p.f.outside_pa / 1e3) : "VACUUM", p.f.outside_pa > 1000 ? INK : CYAN);
    row("MASS", fmt("%.0f KG", p.f.mass));
    row("FELT", fmt("%.2f G", rd.felt_g));
    if (!rd.envelope.empty()) row("ENVELOPE", upper(rd.envelope), AMBER);
    if (rd.route) {
        row("ROUTE", upper(rd.route->kind + " " + rd.route->phase), CYAN);
        row("REMAINING", metres(rd.route->remaining_m));
        row("ETA", rd.route->eta_s < 1e8 ? fmt("%.0f S", rd.route->eta_s) : "----");
    } else row("ROUTE", "NONE", DIM);
}

void alerts(Page& p) {
    Canvas& c = p.c;
    const float W = float(c.w), s = p.s;
    p.title("ALERTS", std::to_string(p.sn.alerts.size()));
    float y = 16 * s;
    if (p.sn.alerts.empty()) c.text(4 * s, y, "NO ALERTS", s, GREEN);
    for (const auto& a : p.sn.alerts) {
        if (y > c.h - 10 * s) break;
        const bool bad = a.code == "BREACH" || a.code == "LIFE_SUPPORT" || a.code == "OVERHEAT" || a.code == "NO_PROPELLANT";
        std::string t = upper(a.code + " " + a.subject);
        if (std::isfinite(a.timer_s) && a.timer_s > 0) t += fmt(" %.0fS", a.timer_s);
        c.text(4 * s, y, t.substr(0, size_t((W - 8 * s) / (6 * s * 0.85f))), s * 0.85f, bad ? RED : AMBER);
        y += 9 * s;
    }
}

// The head-up combiner: symbology drawn where the world lies through the glass from the design eye, so it overlies what
// it marks (conformal); transparent (black) elsewhere.
void hud(Page& p, int index) {
    Canvas& c = p.c;
    c.clear(rgba(0, 0, 0, 0));
    const Display& x = p.d.displays[size_t(index)];
    const dvec3 E = displays::design_eye(p.v), C = x.at, R = x.right, U = x.up, N = glm::normalize(glm::cross(R, U));
    const float W = float(c.w), H = float(c.h), s = p.s;
    const uint32_t G = rgba(120, 255, 190), GD = rgba(120, 255, 190, 150);
    auto project = [&](dvec3 dir, float& px, float& py) {
        const double den = glm::dot(dir, N);
        if (std::abs(den) < 1e-9) return false;
        const double t = glm::dot(C - E, N) / den;
        if (t <= 0) return false;
        const dvec3 q = E + dir * t - C;
        px = float((glm::dot(q, R) / glm::dot(R, R) + 1) * 0.5 * W), py = float((1 - glm::dot(q, U) / glm::dot(U, U)) * 0.5 * H);
        return true;
    };
    const craft::ShipFrame fr = p.v.frame();
    const glm::dmat3 to_ship = glm::transpose(glm::mat3_cast(fr.rot));
    const Body& b = p.w.nearest(fr.pos);
    const dvec3 up = glm::normalize(to_ship * (fr.pos - b.pos));
    dvec3 ahead = dvec3(0, 0, -1) - up * -up.z;
    ahead = glm::length(ahead) > 1e-6 ? glm::normalize(ahead) : dvec3(0, -1, 0);
    const dvec3 side = glm::normalize(glm::cross(ahead, up));
    auto dir = [&](double elev, double az) {
        const double e = glm::radians(elev), a = glm::radians(az);
        return glm::normalize((ahead * std::cos(a) + side * std::sin(a)) * std::cos(e) + up * std::sin(e));
    };
    auto seg = [&](dvec3 a, dvec3 b2, float wd, uint32_t col) {
        float x0, y0, x1, y1;
        if (project(a, x0, y0) && project(b2, x1, y1)) c.line(x0, y0, x1, y1, wd, col);
    };
    // Horizon and the pitch ladder every 5 deg (ticks down at the ends below the horizon).
    for (int az = -40; az < 40; az += 4) seg(dir(0, az), dir(0, az + 4), s * 0.7f, G);
    for (int e = -30; e <= 30; e += 5) {
        if (e == 0) continue;
        const double el = std::round(p.f.pitch / 5) * 5 + e;
        if (el <= -90 || el >= 90) continue;
        const double gap = 3, len = 7;
        for (int sd : {-1, 1}) {
            seg(dir(el, sd * gap), dir(el, sd * (gap + len)), s * 0.6f, G);
            seg(dir(el, sd * (gap + len)), dir(el + (el > 0 ? -1.2 : 1.2), sd * (gap + len)), s * 0.6f, G);
        }
        float lx, ly;
        if (project(dir(el, gap + len + 2.5), lx, ly)) c.text(lx, ly - 3 * s, fmt("%.0f", std::abs(el)), s * 0.8f, G);
    }
    // The flight path marker: where the ship is going (through the air, or along its orbit in vacuum).
    const dvec3 vel = to_ship * fr.vel;
    float fx, fy;
    if (glm::length(vel) > 2 && project(glm::normalize(vel), fx, fy) && fx > 0 && fy > 0 && fx < W && fy < H) {
        c.circle(fx, fy, 4 * s, s * 0.7f, G);
        c.line(fx - 9 * s, fy, fx - 4 * s, fy, s * 0.7f, G), c.line(fx + 4 * s, fy, fx + 9 * s, fy, s * 0.7f, G);
        c.line(fx, fy - 4 * s, fx, fy - 7 * s, s * 0.7f, G);
    }
    // The boresight: the nose.
    float bx, by;
    if (project(dvec3(0, 0, -1), bx, by)) {
        c.line(bx - 4 * s, by, bx + 4 * s, by, s * 0.6f, GD), c.line(bx, by - 4 * s, bx, by + 2 * s, s * 0.6f, GD);
    }
    // Numbers round the edge: heading, speed, altitude, throttle and mode, g; warnings from the state in the middle.
    const bool air = p.f.outside_pa > 1000;
    c.text(W / 2, 3 * s, fmt("%03.0f", compass(p.f.heading)), s, G, 0);
    c.frame(W / 2 - 11 * s, 1.5f * s, W / 2 + 11 * s, 11.5f * s, s * 0.4f, G);
    c.text(4 * s, H * 0.45f, fmt("%.0f", air ? p.f.airspeed : p.f.speed), s * 1.1f, G);
    c.text(4 * s, H * 0.45f + 10 * s, air ? "IAS" : "SPD", s * 0.8f, GD);
    c.text(W - 4 * s, H * 0.45f, p.f.altitude >= 1e4 ? fmt("%.1fK", p.f.altitude / 1e3) : fmt("%.0f", p.f.altitude), s * 1.1f, G, 1);
    c.text(W - 4 * s, H * 0.45f + 10 * s, fmt("%+.0f", p.f.vertical_speed), s * 0.8f, GD, 1);
    c.text(4 * s, H - 20 * s, fmt("G %.1f", p.f.g), s * 0.9f, G);
    c.text(4 * s, H - 10 * s, air ? "ATMO" : "VAC", s * 0.9f, G);
    double throttle = 0;
    if (p.st.joints.count("throttle_lever")) {   // the lever as the hand holds it, else the engines' level
        const int j = p.d.find("joint", "throttle_lever");
        const Joint& jt = p.d.joints[size_t(j)];
        throttle = jt.gain != 0 ? (p.st.joints.at(jt.id) - jt.rest) / jt.gain : 0;
    }
    c.text(W - 4 * s, H - 20 * s, fmt("THR %.0f%%", std::clamp(throttle, 0.0, 1.0) * 100 + 0.0), s * 0.9f, G, 1);
    const auto rd = p.v.readings(p.w);
    bool down = !rd.gear.empty();
    for (const auto& g : rd.gear) down &= g.down > 0.99;
    if (!rd.gear.empty()) c.text(W - 4 * s, H - 10 * s, down ? "GEAR" : "", s * 0.9f, G, 1);
    std::string warn;
    if (rd.envelope.find("ENVELOPE_STALL") != std::string::npos) warn = "STALL";
    else if (air && p.f.clearance < 60 && p.f.vertical_speed < -8 && !down) warn = "TERRAIN";
    else if (rd.envelope.find("ENVELOPE_Q") != std::string::npos) warn = "OVERSPEED";
    else if (rd.envelope.find("ENVELOPE_HEATING") != std::string::npos) warn = "HEAT";
    if (!warn.empty()) c.text(W / 2, H * 0.70f, warn, s * 1.4f, G, 0);
}

}  // namespace

namespace displays {

glm::dvec3 design_eye(const Vessel& v) {
    const Definition& d = v.def();
    for (size_t i = 0; i < d.components.size(); ++i) {
        const auto& t = d.type_of(d.components[i]);
        if (t.family == "seat" && d.components[i].cap(t, "helm") > 0) return v.seat(int(i)).eyes;
    }
    return v.compiled().lod[0].bounds.mid();
}

std::string page(const Vessel& v, int index) {
    const Display& x = v.def().displays[size_t(index)];
    if (x.pages.empty() || !v.panel()) return "";
    return x.pages[size_t(v.panel()->page(v.systems().state(), index))];
}

bool paint(const Vessel& v, const World& w, int index, Canvas& out) {
    const Display& x = v.def().displays[size_t(index)];
    if (out.w != x.pixels_w || out.h != x.pixels_h) out.resize(x.pixels_w, x.pixels_h);
    if (!v.panel() || !v.panel()->powered(index)) { out.clear(rgba(0, 0, 0, 0)); return false; }
    Page p{v, w, v.def(), v.systems().state(), v.systems().snapshot(), v.flight(), v.panel(), out, std::max(1.0f, float(out.h) / 192.0f)};
    const std::string pg = page(v, index);
    if (pg == "hud") { hud(p, index); return true; }
    out.clear(BACK);
    if (pg == "flight") flight(p);
    else if (pg == "engine") engine(p);
    else if (pg == "systems") systems(p);
    else if (pg == "checklist") checklist(p);
    else if (pg == "nav") nav(p);
    else if (pg == "alerts") alerts(p);
    else { p.title(upper(pg)); out.text(4 * p.s, 20 * p.s, "NO SUCH PAGE", p.s, AMBER); }
    // The page's name in the lower corner, so the selected page is never in doubt.
    if (pg != "flight") out.text(float(out.w) - 3 * p.s, float(out.h) - 9 * p.s, upper(pg), p.s * 0.7f, DIM, 1);
    return true;
}

}  // namespace displays
