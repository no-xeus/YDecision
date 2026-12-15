#include "planet.h"
#include "noise.h"
#include <algorithm>
#include <cmath>
#include <iterator>

using glm::dvec3;

const char* biome_name(Biome b) {
    static const char* names[] = {"ocean", "shore", "ice", "tundra", "boreal forest", "temperate forest", "grassland",
                                  "savanna", "sand desert", "stony desert", "alpine rock", "snow", "riverbank", "river"};
    return size_t(b) < std::size(names) ? names[size_t(b)] : "?";
}

namespace planet {

// As fbm and ridged in noise.h, measured in metres, and leaving out what is finer than `texel`. shaders/relief.comp has the
// same in floats. With texel 0 nothing is left out.
static double fbmc(dvec3 p, double cell, int octaves, uint32_t seed, double texel) {
    double sum = 0, amp = 0.5;
    p /= cell;
    for (int i = 0; i < octaves && cell > texel * 2; ++i, p *= 2.03, cell /= 2.03, amp *= 0.5) sum += amp * noise(p, seed + i);
    return sum;
}
static double ridgedc(dvec3 p, double cell, int octaves, uint32_t seed, double texel) {
    double sum = 0, amp = 0.5, weight = 1;
    p /= cell;
    for (int i = 0; i < octaves && cell > texel * 2; ++i, p *= 2.03, cell /= 2.03, amp *= 0.5) {
        double n = 1.0 - std::abs(noise(p, seed + i));
        n = n * n * weight;
        weight = glm::clamp(n * 1.6, 0.0, 1.0);
        sum += n * amp;
    }
    return sum;
}

// Where continents end. Tuned so that a little more than half of the globe lies under the sea (tests/world_test.cpp).
constexpr double SHORE = 0.035;

// Wet by the equator, dry around 30°, wet again around 55°, dry by the poles: the belts of the winds.
static double rain_band(double y) { return 0.55 + 0.4 * std::cos(6 * std::asin(glm::clamp(y, -1.0, 1.0))); }

Coarse coarse(const dvec3& p, double texel) {
    const dvec3 w = p / (900 * KM);
    const dvec3 q = p + 260 * KM * dvec3(noise(w, 1), noise(w, 2), noise(w, 3));
    const double coast = fbmc(q, 1500 * KM, 7, 10, texel) - SHORE;
    const double land = glm::smoothstep(-0.02, 0.10, coast);
    // Long ranges where the slow noise crosses zero, broken here and there; and some masses inside the continents.
    const double plate = fbmc(q, 800 * KM, 3, 20, texel);
    const double broken = glm::smoothstep(-0.15, 0.2, fbmc(q, 600 * KM, 2, 22, texel));
    const double edge = (1 - glm::smoothstep(0.0, 0.085, std::abs(plate))) * broken;
    const double inner = glm::smoothstep(0.14, 0.36, fbmc(q, 380 * KM, 4, 25, texel));
    const double belt = std::max(edge, inner) * land;
    const double y = glm::length(p) > 0 ? p.y / glm::length(p) : 0;
    const double inland = glm::smoothstep(0.02, 0.3, coast);
    const double wet = rain_band(y) * (1 - 0.55 * inland);
    const double dry = glm::smoothstep(0.32, 0.16, wet) * (1 - belt) * land;
    return {coast, belt, dry, q};
}

double height(const dvec3& p, double texel) {
    const Coarse c = coarse(p, texel);
    // The sea floor: a shelf, its slope, and the deep plain. Coarse on purpose: nobody goes down there yet.
    const double deep = glm::smoothstep(0.035, 0.2, -c.coast);
    const double sea = c.coast < 0 ? -140 * glm::clamp(-c.coast / 0.035, 0.0, 1.0) - 3500 * deep + (deep > 0 ? 300 * deep * fbmc(p, 250 * KM, 2, 40, texel) : 0) : 0;
    // Low ground by the sea, rising inland.
    const double rise = c.coast > 0 ? 650 * glm::smoothstep(0.0, 0.35, c.coast) + 350 * glm::smoothstep(0.25, 0.6, c.coast) : 0;
    const double above = glm::smoothstep(-0.015, 0.03, c.coast);   // hills reach a little into the sea: islands and bays
    const double fine = glm::smoothstep(-0.035, 0.0, c.coast);
    // Terms whose mask is exactly zero are not worked out: the same result, much sooner over sea and plains.
    const double peaks = c.belt > 0 ? 7000 * c.belt * std::sqrt(c.belt) * ridgedc(c.q, 75 * KM, 9, 30, texel) : 0;
    const double hills = above > 0 ? (55 + 420 * c.belt) * fbmc(p, 6 * KM, 6, 50, texel) * above : 0;
    const double plains = above > 0 ? 40 * fbmc(p, 25 * KM, 3, 45, texel) * above : 0;
    const double dunes = c.dry > 0 ? c.dry * (14 * ridgedc(p, 300, 3, 80, texel) + 9 * fbmc(p, 1500, 2, 85, texel)) : 0;
    const double ground = fine > 0 ? 10 * fbmc(p, 140, 7, 60, texel) * (0.35 + 0.65 * c.belt) * (1 - 0.7 * c.dry) * fine : 0;
    return sea + rise + peaks + hills + plains + dunes + ground;
}

Base base(const dvec3& dir, double radius) {
    const dvec3 p = dir * radius;
    const Coarse c = coarse(p);
    const double y = dir.y, y2 = y * y;
    const double t0 = 28 - 28 * y2 - 28 * y2 * y2 * y2 + 3 * noise(c.q / (700 * KM), 90);
    // Winds from the east in the tropics and by the poles, from the west between. Ranges upwind keep rain away.
    double shadow = 0;
    if (std::abs(y) < 0.999) {
        const dvec3 east = glm::normalize(glm::cross(dvec3(0, 1, 0), dir));
        const double lat = std::abs(std::asin(y));
        const double from = lat < 0.52 || lat > 1.05 ? 1 : -1;   // +1: wind comes from the east
        const dvec3 up = glm::normalize(dir + east * from * 0.25);
        shadow = coarse(up * radius).belt * (1 - c.belt);
    }
    const double inland = glm::smoothstep(0.02, 0.3, c.coast);
    double m0 = rain_band(y) * (1 - 0.55 * inland) + 0.15 * noise(c.q / (400 * KM), 95) - 0.45 * shadow + 0.12 * c.belt;
    m0 = glm::clamp(m0, 0.0, 1.0);
    return {t0, m0, c.coast, c.belt, c.dry};
}

Climate finish(const Base& b, double h, double river) {
    Climate c;
    c.height = h;
    c.coast = b.coast;
    c.river = river;
    c.temperature = b.t0 - 6.5e-3 * std::max(h, 0.0);
    c.moisture = glm::clamp(b.m0 + 0.3 * std::exp(-std::max(river, 0.0) / 2500), 0.0, 1.0);
    return c;
}

static double band(double x, double lo, double hi, double soft) {
    return glm::smoothstep(lo - soft, lo + soft, x) * (1 - glm::smoothstep(hi - soft, hi + soft, x));
}

void weights(const Climate& c, double dry, double w[int(Biome::Count)]) {
    const double T = c.temperature, M = c.moisture, h = c.height;
    const double sea = 1 - glm::smoothstep(-2.0, 0.0, h), land = 1 - sea;
    const double frozen = glm::smoothstep(-7.0, -11.0, T);
    const double high = glm::smoothstep(1800.0, 2600.0, h);
    const double thaw = land * (1 - frozen);
    const double open = thaw * (1 - high);                        // below the tree line
    const double field = glm::smoothstep(0.25, 0.6, dry);         // dune fields, as the ground has them
    for (int i = 0; i < int(Biome::Count); ++i) w[i] = 0;
    w[int(Biome::Ocean)] = sea;
    w[int(Biome::Shore)] = land * (1 - glm::smoothstep(1.5, 6.0, h)) * (1 - frozen) * 1.4;
    w[int(Biome::Ice)] = land * frozen * (1 - high);
    w[int(Biome::Snow)] = land * frozen * high + land * high * glm::smoothstep(-2.0, -6.0, T);
    w[int(Biome::Alpine)] = thaw * high * (1 - glm::smoothstep(-2.0, -6.0, T));
    w[int(Biome::Tundra)] = open * band(T, -11, -2, 2);
    w[int(Biome::Boreal)] = open * band(T, -4, 8, 2) * glm::smoothstep(0.26, 0.4, M);
    w[int(Biome::Forest)] = open * band(T, 6, 30, 2.5) * glm::smoothstep(0.5, 0.64, M);
    w[int(Biome::Grassland)] = open * band(T, 3, 21, 2.5) * band(M, 0.2, 0.54, 0.06);
    w[int(Biome::Savanna)] = open * glm::smoothstep(18.0, 23.0, T) * band(M, 0.14, 0.5, 0.06);
    w[int(Biome::Sand)] = open * glm::smoothstep(8.0, 14.0, T) * glm::smoothstep(0.2, 0.1, M) * field;
    w[int(Biome::Stony)] = open * glm::smoothstep(-3.0, 3.0, T) * glm::smoothstep(0.24, 0.12, M) * (1 - field * 0.85);
    const double bank = thaw * (1 - glm::smoothstep(40.0, 220.0, c.river));
    w[int(Biome::Riverbank)] = bank * 1.6;
    w[int(Biome::River)] = thaw * (1 - glm::smoothstep(-2.0, 0.0, c.river)) * 4;
    // Nothing else fits, which is rare: grass.
    double sum = 0;
    for (int i = 0; i < int(Biome::Count); ++i) sum += w[i];
    if (sum < 1e-3) w[int(Biome::Grassland)] = 1e-3;
}

Biomes classify(const Climate& c, double dry) {
    double w[int(Biome::Count)];
    weights(c, dry, w);
    int a = 0, b = -1;
    for (int i = 1; i < int(Biome::Count); ++i)
        if (w[i] > w[a]) a = i;
    for (int i = 0; i < int(Biome::Count); ++i)
        if (i != a && (b < 0 || w[i] > w[b])) b = i;
    Biomes out;
    out.a = Biome(a);
    out.b = Biome(b);
    out.blend = w[a] + w[b] > 0 ? w[b] / (w[a] + w[b]) : 0;
    return out;
}

}   // namespace planet
