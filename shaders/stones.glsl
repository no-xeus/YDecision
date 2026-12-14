// Stones on the ground, from src/stones.cpp.
const int STONES = 128;
// A stone is what a few random cuts leave of a ball. Returns how far its face is in direction v, and that face's normal.
float stone_face(uint seed, vec3 v, out vec3 n) {
    float best = 1e9;
    uint h = seed;
    n = v;
    for (int i = 0; i < 11; ++i) {
        h = h * 1664525u + 1013904223u;
        uint g = (h ^ (h >> 15)) * 2246822519u;
        float y = (i + 0.5) / 5.5 - 1, f = i * 2.39996 + float(g & 255u) / 255 * 1.3;
        vec3 c = vec3(sqrt(1 - y * y) * cos(f), y, sqrt(1 - y * y) * sin(f));
        float d = 0.62 + 0.38 * float(g >> 8 & 255u) / 255, a = dot(v, c);
        if (a > 0.01 && d / a < best) best = d / a, n = c;
    }
    return min(best, 1.15);
}
vec3 stone_shape(uint seed) { return vec3(1, 0.5 + 0.4 * float(seed >> 4 & 255u) / 255, 0.65 + 0.35 * float(seed >> 12 & 255u) / 255); }
// Its axes: y is up.
mat3 stone_axes(uint seed, vec3 up) {
    vec3 e = normalize(cross(abs(up.y) < 0.9 ? vec3(0, 1, 0) : vec3(1, 0, 0), up)), f = cross(e, up);
    float a = float(seed >> 20) * 0.00153398;
    vec3 x = e * cos(a) + f * sin(a);
    return mat3(x, up, cross(x, up));
}
void stone_shadow(ivec2 cell, vec3 at, vec3 up, vec3 sun, float pixel, inout vec2 open) {
    cell &= STONES - 1;
    Stone s = pc.frame.stones.s[cell.y * STONES + cell.x];
    if (s.size <= 0) return;
    float flat_ = stone_shape(s.seed).y, r = s.size * 0.85;
    vec3 c = s.pos - at;
    float d = length(c - up * dot(c, up));
    open.y = min(open.y, 1 - 0.6 * smoothstep(r * 2.0, r * 0.7, d));
    // Pulled along its upright axis until it is a ball.
    float k = 1 / flat_ - 1;
    vec3 q = c + up * dot(c, up) * k, l = sun + up * dot(sun, up) * k;
    float along = dot(q, l) / dot(l, l);
    if (along <= 0) return;
    float edge = along * 0.0093 + pixel + 0.004;
    open.x = min(open.x, smoothstep(r - edge, r + edge, length(q - l * along)));
}
// What the stones around leave of the sun (x) and of the sky (y).
vec2 past_stones(vec3 at, vec3 up, vec3 sun, float pixel) {
    vec2 open = vec2(1);
    if (pc.frame.has_stones == 0 || dot(at, at) > 70 * 70) return open;
    vec2 p = pc.frame.stone_zero + vec2(dot(at, pc.frame.stone_across), dot(at, pc.frame.stone_along));
    ivec2 c = ivec2(floor(p));
    for (int y = -1; y <= 1; ++y)
        for (int x = -1; x <= 1; ++x) stone_shadow(c + ivec2(x, y), at, up, sun, pixel, open);
    // A low sun throws long shadows: further along towards it.
    if (dot(sun, up) < 0.3) {
        vec3 level = normalize(sun - up * dot(sun, up));
        vec2 step_ = vec2(dot(level, pc.frame.stone_across), dot(level, pc.frame.stone_along)) * 1.2;
        for (int i = 2; i < 7; ++i) {
            ivec2 q = ivec2(floor(p + step_ * i - 0.5));
            for (int k = 0; k < 4; ++k) stone_shadow(q + ivec2(k & 1, k >> 1), at, up, sun, pixel, open);
        }
    }
    return open;
}
