// The same ground as src/world.cpp and src/noise.h make, in floats, and only as fine as a map can show.
uint hash3(ivec3 p, uint seed) {
    uint64_t h = uint64_t(int64_t(p.x)) * 0x9E3779B97F4A7C15ul ^ uint64_t(int64_t(p.y)) * 0xC2B2AE3D27D4EB4Ful ^ uint64_t(int64_t(p.z)) * 0x165667B19E3779F9ul ^ (uint64_t(seed) * 0xD6E8FEB86659FD93ul);
    h ^= h >> 32;
    h *= 0xD6E8FEB86659FD93ul;
    h ^= h >> 32;
    return uint(h & 0xfffffffful);
}
float corner(ivec3 i, vec3 f, ivec3 o, uint seed) {
    uint g = hash3(i + o, seed) & 15u;
    vec3 d = f - vec3(o);
    if (g >= 12) g = g == 12 ? 0 : g == 13 ? 1 : g == 14 ? 9 : 11;
    float a = (g & 1u) == 0 ? 1 : -1, b = (g & 2u) == 0 ? 1 : -1;
    return g < 4 ? a * d.x + b * d.y : g < 8 ? a * d.x + b * d.z : a * d.y + b * d.z;
}
float noise(vec3 p, uint seed) {
    vec3 f0 = floor(p), f = p - f0, u = f * f * f * (f * (f * 6 - 15) + 10);
    ivec3 i = ivec3(f0);
    float c[8];
    for (int k = 0; k < 8; ++k) c[k] = corner(i, f, ivec3(k & 1, k >> 1 & 1, k >> 2), seed);
    return mix(mix(mix(c[0], c[1], u.x), mix(c[2], c[3], u.x), u.y), mix(mix(c[4], c[5], u.x), mix(c[6], c[7], u.x), u.y), u.z);
}
float texel;   // metres
float fbm(vec3 p, float cell, int octaves, uint seed) {
    float sum = 0, amp = 0.5;
    p /= cell;
    for (int i = 0; i < octaves && cell > texel * 2; ++i, p *= 2.03, cell /= 2.03, amp *= 0.5) sum += amp * noise(p, seed + i);
    return sum;
}
float ridged(vec3 p, float cell, int octaves, uint seed) {
    float sum = 0, amp = 0.5, weight = 1;
    p /= cell;
    for (int i = 0; i < octaves && cell > texel * 2; ++i, p *= 2.03, cell /= 2.03, amp *= 0.5) {
        float n = 1 - abs(noise(p, seed + i));
        n = n * n * weight;
        weight = clamp(n * 1.6, 0, 1);
        sum += n * amp;
    }
    return sum;
}
// src/planet.cpp, line for line.
float planet_height(vec3 p) {
    vec3 w = p / 900e3, q = p + 260e3 * vec3(noise(w, 1), noise(w, 2), noise(w, 3));
    float coast = fbm(q, 1500e3, 7, 10) - 0.035;
    float land = smoothstep(-0.02, 0.10, coast);
    float plate = fbm(q, 800e3, 3, 20), broken = smoothstep(-0.15, 0.2, fbm(q, 600e3, 2, 22));
    float edge = (1 - smoothstep(0, 0.085, abs(plate))) * broken;
    float inner = smoothstep(0.14, 0.36, fbm(q, 380e3, 4, 25));
    float belt = max(edge, inner) * land;
    float y = p.y / length(p), wet = (0.55 + 0.4 * cos(6 * asin(clamp(y, -1, 1)))) * (1 - 0.55 * smoothstep(0.02, 0.3, coast));
    float dry = (1 - smoothstep(0.16, 0.32, wet)) * (1 - belt) * land;
    float deep = smoothstep(0.035, 0.2, -coast);
    float sea = coast < 0 ? -140 * clamp(-coast / 0.035, 0, 1) - 3500 * deep + (deep > 0 ? 300 * deep * fbm(p, 250e3, 2, 40) : 0) : 0;
    float rise = coast > 0 ? 650 * smoothstep(0, 0.35, coast) + 350 * smoothstep(0.25, 0.6, coast) : 0;
    float above = smoothstep(-0.015, 0.03, coast), fine = smoothstep(-0.035, 0, coast);
    float peaks = belt > 0 ? 7000 * belt * sqrt(belt) * ridged(q, 75e3, 9, 30) : 0;
    float hills = above > 0 ? (55 + 420 * belt) * fbm(p, 6e3, 6, 50) * above : 0;
    float plains = above > 0 ? 40 * fbm(p, 25e3, 3, 45) * above : 0;
    float dunes = dry > 0 ? dry * (14 * ridged(p, 300, 3, 80) + 9 * fbm(p, 1500, 2, 85)) : 0;
    float ground = fine > 0 ? 10 * fbm(p, 140, 7, 60) * (0.35 + 0.65 * belt) * (1 - 0.7 * dry) * fine : 0;
    return sea + rise + peaks + hills + plains + dunes + ground;
}
float craters(vec3 p, float cell, uint seed) {
    if (cell * 0.2 < texel) return 0;
    vec3 q = p / cell, base = floor(q - 0.5);
    float sum = 0;
    for (int i = 0; i < 8; ++i) {
        vec3 c = base + vec3(i & 1, i >> 1 & 1, i >> 2 & 1);
        uint h = hash3(ivec3(c), seed);
        if ((h & 1u) != 0) continue;
        vec3 at = c + 0.25 + 0.5 * vec3(h >> 1 & 255u, h >> 9 & 255u, h >> 17 & 255u) / 255;
        float size = 0.16 + 0.24 * float(h >> 25) / 127, d = length(q - at) / size;
        if (d >= 1.8) continue;
        float bowl = d < 1 ? -0.2 * (1 - d * d) * (1.1 - 0.1 * d) : 0, o = clamp((1.8 - d) / 0.8, 0, 1);
        sum += (bowl + (d < 1 ? 0.045 * d * d * d * d : 0.045 * o * o * o)) * size * cell;
    }
    return sum;
}
float moon_height(vec3 p) {
    const float cells[9] = float[9](110e3, 41e3, 13e3, 4.3e3, 1.4e3, 460, 150, 47, 14);
    float h = 2600 * fbm(p, 190e3, 6, 100) + 350 * fbm(p, 9e3, 6, 110) + 5 * fbm(p, 90, 7, 120);
    for (int i = 0; i < 9; ++i) h += craters(p, cells[i], 200 + i);
    return h;
}
