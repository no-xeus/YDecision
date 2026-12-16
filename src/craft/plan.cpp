#include "plan.h"

#include "layout.h"

#include <algorithm>
#include <cmath>
#include <fstream>

namespace craft {

namespace {

struct Rgb { uint8_t r, g, b; };
constexpr Rgb BACK{250, 250, 247}, ROOM{214, 218, 222}, WALL{40, 44, 52}, PART{120, 126, 140}, OPEN{40, 170, 80}, SHUT{200, 60, 50},
              STRUCT{236, 233, 226}, CUT{220, 0, 200};

Rgb network_colour(const std::string& n) {
    if (n == "power") return {230, 160, 0};
    if (n == "coolant") return {0, 140, 220};
    if (n == "propellant") return {170, 60, 160};
    if (n == "reactor_fuel") return {200, 40, 40};
    if (n == "data") return {60, 180, 120};
    if (n == "hydraulic") return {150, 100, 40};
    return {90, 90, 90};
}
Rgb ramp(double t) {   // 0 red .. 1 blue, through yellow
    t = std::clamp(t, 0.0, 1.0);
    if (t < 0.5) return {230, uint8_t(60 + 360 * t), 40};
    return {uint8_t(230 - 400 * (t - 0.5)), uint8_t(240 - 100 * (t - 0.5)), uint8_t(40 + 400 * (t - 0.5))};
}

struct Canvas {
    Image im;
    Box view;              // ship-space box seen
    double s = 1;          // px per metre
    bool side = false;
    // Ship point to pixel, z across with the nose (-z) at the left. Top: starboard (+x) down. Side: up (+y) up.
    glm::dvec2 px(const dvec3& p) const {
        return side ? glm::dvec2((p.z - view.min.z) * s, (view.max.y - p.y) * s) : glm::dvec2((p.z - view.min.z) * s, (p.x - view.min.x) * s);
    }
    void dot(int x, int y, Rgb c) {
        if (x < 0 || y < 0 || x >= im.w || y >= im.h) return;
        uint8_t* q = &im.rgb[size_t(y * im.w + x) * 3];
        q[0] = c.r, q[1] = c.g, q[2] = c.b;
    }
    void fill(const Box& b, Rgb c) {
        const glm::dvec2 a = px(b.min), z = px(b.max);
        const int x0 = int(std::floor(std::min(a.x, z.x))), x1 = int(std::ceil(std::max(a.x, z.x)));
        const int y0 = int(std::floor(std::min(a.y, z.y))), y1 = int(std::ceil(std::max(a.y, z.y)));
        for (int y = std::max(y0, 0); y < std::min(y1, im.h); ++y)
            for (int x = std::max(x0, 0); x < std::min(x1, im.w); ++x) dot(x, y, c);
    }
    void line(const dvec3& p, const dvec3& q, Rgb c, int thick = 1) {
        const glm::dvec2 a = px(p), b = px(q);
        const int n = int(std::max(std::abs(b.x - a.x), std::abs(b.y - a.y))) + 1;
        for (int i = 0; i <= n; ++i) {
            const glm::dvec2 m = a + (b - a) * (double(i) / n);
            for (int dy = -thick / 2; dy <= thick / 2; ++dy)
                for (int dx = -thick / 2; dx <= thick / 2; ++dx) dot(int(m.x) + dx, int(m.y) + dy, c);
        }
    }
    void outline(const Box& b, Rgb c, int thick = 1) {
        const dvec3 a = b.min, z = b.max;
        if (side) {
            line({0, a.y, a.z}, {0, a.y, z.z}, c, thick), line({0, z.y, a.z}, {0, z.y, z.z}, c, thick);
            line({0, a.y, a.z}, {0, z.y, a.z}, c, thick), line({0, a.y, z.z}, {0, z.y, z.z}, c, thick);
        } else {
            line({a.x, 0, a.z}, {z.x, 0, a.z}, c, thick), line({a.x, 0, z.z}, {z.x, 0, z.z}, c, thick);
            line({a.x, 0, a.z}, {a.x, 0, z.z}, c, thick), line({z.x, 0, a.z}, {z.x, 0, z.z}, c, thick);
        }
    }
};

}  // namespace

Image plan(const Definition& d, const Compiled& c, const State* s, const Snapshot* sn, const PlanOptions& o, PlanLegend* legend) {
    double y0 = -1e9, y1 = 1e9;
    if (!o.deck.empty())
        for (const auto& k : d.decks) if (k.id == o.deck) y0 = k.floor_y, y1 = k.floor_y + k.height;
    auto in_band = [&](const Box& b) { return b.max.y > y0 + 1e-6 && b.min.y < y1 - 1e-6; };
    auto room_in = [&](const Compartment& r) {
        for (const Box& b : r.volumes) if (in_band(b)) return true;
        return false;
    };

    Canvas k;
    k.side = o.side;
    k.view = c.lod[0].bounds;
    for (const auto& sec : d.sectors) k.view = {glm::min(k.view.min, sec.box.min), glm::max(k.view.max, sec.box.max)};
    const dvec3 pad(1.0);
    k.view = {k.view.min - pad, k.view.max + pad};
    const double across = k.view.size().z, down = o.side ? k.view.size().y : k.view.size().x;
    k.s = double(std::max(o.width, 64)) / across;
    k.im.w = std::max(o.width, 64);
    k.im.h = std::clamp(int(std::ceil(down * k.s)), 16, 8192);
    k.im.rgb.assign(size_t(k.im.w * k.im.h) * 3, 0);
    for (size_t i = 0; i < k.im.rgb.size(); i += 3) k.im.rgb[i] = BACK.r, k.im.rgb[i + 1] = BACK.g, k.im.rgb[i + 2] = BACK.b;

    for (const auto& st : d.structure) if (in_band(st.box)) k.fill(st.box, STRUCT);
    // Rooms.
    for (size_t ri = 0; ri < d.compartments.size(); ++ri) {
        const auto& r = d.compartments[ri];
        if (!room_in(r)) continue;
        Rgb col = ROOM;
        if (o.overlay == "pressure" && sn && ri < sn->rooms.size()) col = ramp(sn->rooms[ri].pressure_pa / 101325.0);
        if (r.crawl) col = {196, 204, 186};
        for (const Box& b : r.volumes) if (in_band(b)) k.fill(b, col);
    }
    if (o.overlay == "lod")
        for (size_t i = 0; i < d.sectors.size(); ++i) {
            const Rgb col = ramp(double(i) / std::max<size_t>(1, d.sectors.size() - 1));
            k.outline(d.sectors[i].box, col, 3);
        }
    if (o.overlay == "damage")
        for (const auto& r : d.regions) {
            double worst = 1;
            if (s) if (auto it = s->damage.find(r.id); it != s->damage.end()) for (double v : it->second) worst = std::min(worst, v);
            k.fill(r.box, ramp(worst));
            k.outline(r.box, WALL);
        }
    // Walls (or every shape for the collision overlay).
    for (const auto& x : c.collision) {
        if (!in_band(x.box)) continue;
        if (o.overlay == "collision") { k.outline(x.box, x.kind == "wall" ? WALL : x.kind == "leaf" ? SHUT : x.kind == "structure" ? Rgb{150, 140, 120} : PART); continue; }
        // Slabs facing the viewer (floors and ceilings from above, side walls from the side) would hide the rooms.
        const dvec3 sz = x.box.size();
        const int thin = sz.x <= sz.y && sz.x <= sz.z ? 0 : sz.y <= sz.z ? 1 : 2;
        if (x.kind == "wall" && thin != (o.side ? 0 : 1)) k.fill(x.box, WALL);
    }
    // Parts.
    for (size_t pi = 0; pi < d.components.size(); ++pi) {
        const Aabb a = aabb(d, d.components[pi]);
        const Box b{a.min, a.max};
        if (!in_band(b)) continue;
        Rgb col = PART;
        if (sn && pi < sn->parts.size() && (o.overlay == "power")) col = sn->parts[pi].powered ? Rgb{240, 190, 40} : Rgb{90, 90, 100};
        if (s && o.overlay == "rooms") if (auto it = s->components.find(d.components[pi].id); it != s->components.end() && it->second.condition < 1) col = ramp(it->second.condition);
        k.fill(b, col);
        k.outline(b, WALL);
    }
    // Openings.
    for (const auto& op : d.openings) {
        if (op.at.y < y0 - 0.6 || op.at.y > y1 + 0.6) continue;
        double open = op.normally == "open" ? 1 : 0;
        if (s) if (auto it = s->openings.find(op.id); it != s->openings.end()) open = it->second.pos;
        const Rgb col = op.kind == "stair" || op.kind == "ladder" || op.kind == "lift" ? Rgb{60, 120, 220} : open > 0.5 ? OPEN : SHUT;
        Box mark{op.at - dvec3(0.3), op.at + dvec3(0.3)};   // stairs, ladders, lifts: a square
        for (const auto& x : c.collision)
            if (x.kind == "leaf" && x.owner == op.id) mark = {x.box.min - dvec3(0.12), x.box.max + dvec3(0.12)};   // the aperture
        k.fill(mark, col);
    }
    // Networks.
    const bool network = o.overlay != "rooms" && o.overlay != "pressure" && o.overlay != "collision" && o.overlay != "nav" && o.overlay != "lod" && o.overlay != "damage";
    size_t runs = 0, cut = 0;
    if (network)
        for (const auto& n : d.connections) {
            if (n.network != o.overlay || n.from < 0 || n.to < 0) continue;
            const bool broken = s && s->broken.count(n.id);
            const Rgb col = broken ? CUT : network_colour(n.network);
            std::vector<dvec3> pts{d.components[size_t(n.from)].at};
            pts.insert(pts.end(), n.route.begin(), n.route.end());
            pts.push_back(d.components[size_t(n.to)].at);
            for (size_t i = 0; i + 1 < pts.size(); ++i) k.line(pts[i], pts[i + 1], col, n.concealed ? 1 : 3);
            ++runs, cut += broken;
        }
    if (o.overlay == "nav")
        for (const auto& e : c.nav) {
            if (e.room < 0) continue;
            const auto& r = d.compartments[size_t(e.room)];
            if (!room_in(r)) continue;
            dvec3 m{0};
            for (const Box& b : r.volumes) m += b.mid();
            m /= double(r.volumes.size());
            k.line(m, d.openings[size_t(e.opening)].at, {30, 90, 200}, 2);
        }
    if (legend) {
        legend->overlay = o.overlay, legend->view = o.side ? "side" : "top", legend->metres_per_px = 1 / k.s, legend->seen = k.view;
        if (network) legend->notes.push_back(std::to_string(runs) + " runs, " + std::to_string(cut) + " cut");
        if (o.overlay == "pressure" && !sn) legend->notes.push_back("no snapshot: rooms not coloured");
    }
    return k.im;
}

namespace {
uint32_t crc(const uint8_t* p, size_t n, uint32_t c = 0) {
    static uint32_t table[256];
    static const bool made = [] {
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t v = i;
            for (int j = 0; j < 8; ++j) v = v & 1 ? 0xEDB88320u ^ (v >> 1) : v >> 1;
            table[i] = v;
        }
        return true;
    }();
    (void)made;
    c = ~c;
    for (size_t i = 0; i < n; ++i) c = table[(c ^ p[i]) & 0xFF] ^ (c >> 8);
    return ~c;
}
void be32(std::vector<uint8_t>& o, uint32_t v) { for (int i = 3; i >= 0; --i) o.push_back(uint8_t(v >> (8 * i))); }
void chunk(std::vector<uint8_t>& o, const char* type, const std::vector<uint8_t>& data) {
    be32(o, uint32_t(data.size()));
    const size_t at = o.size();
    o.insert(o.end(), type, type + 4);
    o.insert(o.end(), data.begin(), data.end());
    be32(o, crc(&o[at], data.size() + 4));
}
}  // namespace

std::vector<uint8_t> png(const Image& im) {
    std::vector<uint8_t> raw;
    raw.reserve(size_t(im.h) * (size_t(im.w) * 3 + 1));
    for (int y = 0; y < im.h; ++y) {
        raw.push_back(0);
        raw.insert(raw.end(), im.rgb.begin() + y * im.w * 3, im.rgb.begin() + (y + 1) * im.w * 3);
    }
    std::vector<uint8_t> z{0x78, 0x01};
    uint32_t a = 1, b = 0;
    for (uint8_t v : raw) a = (a + v) % 65521, b = (b + a) % 65521;
    for (size_t i = 0; i < raw.size() || i == 0; i += 65535) {
        const size_t n = std::min<size_t>(65535, raw.size() - i);
        z.push_back(i + n >= raw.size() ? 1 : 0);
        z.push_back(uint8_t(n)), z.push_back(uint8_t(n >> 8)), z.push_back(uint8_t(~n)), z.push_back(uint8_t(~n >> 8));
        z.insert(z.end(), raw.begin() + long(i), raw.begin() + long(i + n));
        if (raw.empty()) break;
    }
    be32(z, (b << 16) | a);
    std::vector<uint8_t> o{0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
    std::vector<uint8_t> hdr;
    be32(hdr, uint32_t(im.w)), be32(hdr, uint32_t(im.h));
    hdr.insert(hdr.end(), {8, 2, 0, 0, 0});
    chunk(o, "IHDR", hdr);
    chunk(o, "IDAT", z);
    chunk(o, "IEND", {});
    return o;
}

bool write_png(const Image& im, const std::string& path) {
    const auto bytes = png(im);
    std::ofstream f(path, std::ios::binary);
    f.write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size()));
    return bool(f);
}

}  // namespace craft
