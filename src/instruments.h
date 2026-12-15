#pragma once
#include "sim.h"
#include <array>
#include <cmath>
#include <cstdio>
#include <string_view>

namespace instruments {
// Each octal digit is a three-pixel scan line, top first.
constexpr unsigned glyph(char c) {
    constexpr std::string_view chars = "0123456789ABCDEFGHIKLMNOPRSTUVY/-";
    constexpr unsigned ink[] = {
        075557, 026227, 071747, 071717, 055711, 074717, 074757, 071222, 075757, 075717,
        025755, 065656, 074447, 065556, 074647, 074644, 074557, 055755, 072227, 055655,
        044447, 057755, 057775, 025552, 075744, 075765, 074717, 072222, 055557, 055552,
        055222, 011244, 000700
    };
    static_assert(chars.size() == std::size(ink));
    auto i = chars.find(c);
    return i == chars.npos ? 0 : ink[i];
}

// Two rows of up to eight characters. Each uint holds one horizontal scan line.
using Display = std::array<uint32_t, 10>;
inline Display display(std::string_view title, std::string_view value, int width = 8) {
    Display out{};
    int base = 0;
    for (auto line : {title, value}) {
        if (line.size() > size_t(width)) line = "----";
        int x = (width - int(line.size())) * 2;
        for (char c : line) {
            unsigned bits = glyph(c);
            for (int y = 4; y >= 0; --y, bits >>= 3) out[base + y] |= (bits & 7) << x;
            x += 4;
        }
        base += 5;
    }
    return out;
}
inline Display reading(double v, const char* units, const char* kilo) {
    if (!std::isfinite(v) || v < 0) return display(units, "----");
    bool scaled = v >= 99999.5;
    char digits[32];
    std::snprintf(digits, sizeof digits, "%.0f", scaled ? v / 1000 : v);
    return display(scaled ? kilo : units, digits);
}
using Panel = std::array<Display, 6>;
inline Panel panel(const ShipState& s) {
    return {reading(glm::length(s.vel), "SPD M/S", "SPD KM/S"),
            display("ASST", s.assist ? "ON" : "OFF", 4),
            reading(std::max(s.height, 0.0), "AGL M", "AGL KM"),
            display("ENGINE", s.engines ? "ON" : "OFF"),
            display("GEAR", s.gear > .99 ? "OUT" : s.gear < .01 ? "IN" : "MOVING"),
            display("DOOR", s.door > .99 ? "OPEN" : s.door < .01 ? "SHUT" : "PART", 4)};
}
} // namespace instruments
