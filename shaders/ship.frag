#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
#include "light.glsl"
#include "sets.glsl"
#include "air.glsl"
#include "relief.glsl"
#include "clouds.glsl"
#include "ship.glsl"
layout(constant_id = 0) const int GLASS = 0;
layout(location = 0) in vec3 from_camera;
layout(location = 1) in vec3 normal_in;
layout(location = 2) in vec3 local;
layout(location = 3) in vec3 local_normal;
layout(location = 4) in float open_in;
layout(location = 5) flat in uint kind;
layout(location = 0) out vec4 color;

// As in models/ship.py.
const uint WHITE = 0, GREY = 1, BLACK = 2, ORANGE = 3, METAL = 4, WALL = 5, FLOOR = 6, SEAT = 7, LAMP = 8, SCREEN = 9, RED = 10, GREEN = 11, HOT = 12, HAZARD = 13, MARK = 14;

float chance(ivec2 c, int salt) { return float(hash(ivec3(c, salt)) & 1023u) / 1023; }

// Plates in rows, some split in two. x: 1 in the gap between them, y: a number of each plate, z: 1 on a rivet.
vec3 plates(vec2 q, vec2 size, float pixel, int salt) {
    float row = floor(q.y / size.y), in_row = q.y - row * size.y;
    float x = q.x / size.x + chance(ivec2(row, 7), salt) * 0.8, col = floor(x), wide = size.x, in_col = (x - col) * size.x;
    ivec2 id = ivec2(int(col) * 2, row);
    if (chance(id, salt + 1) > 0.55) {
        wide *= 0.5;
        if (in_col > wide) in_col -= wide, id.x += 1;
    }
    vec2 e = min(vec2(in_col, in_row), vec2(wide, size.y) - vec2(in_col, in_row));
    float gap = smoothstep(0.0035 + pixel * 0.7, 0.0025 - pixel * 0.2, min(e.x, e.y)) * clamp(0.007 / pixel, 0, 1);
    float rivet = 0;
    if (pixel < 0.006 && chance(id, salt + 2) > 0.35) {
        vec2 along = e.x < e.y ? vec2(e.x, in_row) : vec2(e.y, in_col);
        vec2 d = vec2(along.x - 0.022, abs(fract(along.y / 0.07) - 0.5) * 0.07);
        rivet = smoothstep(0.006 + pixel, 0.004, length(d)) * smoothstep(0.006, 0.002, pixel);
    }
    return vec3(gap, chance(id, salt + 3), rivet);
}

// Shine of one light. l towards it.
float shine(vec3 n, vec3 v, vec3 l, float rough, float f0) {
    vec3 h = normalize(v + l);
    float a = rough * rough, a2 = a * a, nh = max(dot(n, h), 0), nl = max(dot(n, l), 0), nv = max(dot(n, v), 1e-3);
    float d = nh * nh * (a2 - 1) + 1, k = a * 0.5;
    float g = 1 / ((nl * (1 - k) + k) * (nv * (1 - k) + k));
    return a2 / (d * d) * g * 0.25 * nl * (f0 + (1 - f0) * pow(1 - max(dot(v, h), 0), 5));
}

// Dark glass with something moving on it. q in metres.
vec3 show(vec2 q, float pixel, float number) {
    float t = pc.frame.time;
    vec2 g = abs(fract(q / 0.025) - 0.5) * 0.025;
    float w = 0.0007 + pixel * 0.5;
    vec3 c = vec3(0.004, 0.018, 0.024);
    c += vec3(0.02, 0.09, 0.11) * smoothstep(w, 0, 0.0125 - max(g.x, g.y)) * clamp(0.003 / pixel, 0, 1);
    float wave = 0.022 * sin(q.x * 38 + t * 1.1 + number) * sin(q.x * 13 - t * 0.6) + 0.01 * sin(q.x * 90 + t * 2.3);
    c += vec3(0.15, 0.75, 0.85) * smoothstep(w * 2, 0, abs(q.y - wave));
    vec2 b = vec2(fract(q.x / 0.05), q.y + 0.065);
    float high = 0.012 + 0.02 * fract(sin(floor(q.x / 0.05) * 12.9 + number) * 43.7) * (0.8 + 0.2 * sin(t + floor(q.x / 0.05)));
    c += vec3(0.75, 0.36, 0.08) * step(abs(b.x - 0.5), 0.32) * step(0, b.y) * step(b.y, high);
    return c;
}

void main() {
    uint what = kind & 255u;
    bool inside = (kind & 256u) != 0;
    vec3 n = normalize(normal_in), m = normalize(local_normal), v = -normalize(from_camera), up = pc.ground.xyz, sun = pc.sun.xyz;
    float far = length(from_camera), pixel = far * pc.up.w * 2 / pc.back.w;

    vec3 sunny, sky, high;
    bool airy = light_at(from_camera, sunny, sky, high);
    if (!airy) sunny = vec3(1, 0.98, 0.95) * pc.ground.w, sky = vec3(0.0006);
    float day = max(dot(up, sun), 0);
    vec3 ground = 0.14 * vec3(1, 0.9, 0.8) * sunny * day;   // what the ground throws back

    if (GLASS == 1) {
        if (dot(n, v) < 0) n = -n;
        float rim = 0.04 + 0.96 * pow(1 - max(dot(n, v), 0), 5);
        vec3 r = reflect(-v, n);
        bool from_in = all(lessThan(abs(turn_back(pc.ship_rot, -pc.ship_at.xyz) - vec3(0, 1.2, -1)), vec3(2.1, 1.4, 6)));
        // From inside one sees the dim cabin in it, from outside the sky.
        vec3 mirror = from_in ? vec3(0.02, 0.018, 0.015) : mix(ground, sky * 1.2, smoothstep(-0.1, 0.15, dot(r, up)));
        float glint = from_in ? 0 : shine(n, v, sun, 0.08, 0.04) * past_ship(from_camera, n, pixel);
        color = vec4(mirror * rim + sunny * min(glint, 60), 0.05 + rim * 0.6);
        return;
    }

    // ---- what it is made of
    vec3 w = abs(m);
    vec2 q = w.y > max(w.x, w.z) ? local.zx : w.x > w.z ? local.zy : local.xy;
    float worn = texture(puff_tex, local * 0.37).r * 0.6 + texture(puff_tex, local * 1.9 + 0.3).b * 0.4;
    float fine = pixel < 0.01 ? texture(puff_tex, local * 11).g : 0.5;
    vec3 albedo, glow = vec3(0);
    float rough = 0.5, metal = 0;
    if (what == LAMP) {
        color = vec4(vec3(2.6, 2.35, 1.95), 1);
        return;
    }
    if (what == RED || what == GREEN) {
        color = vec4(what == RED ? vec3(3, 0.12, 0.06) : vec3(0.08, 2.6, 0.4), 1);
        return;
    }
    if (what == WHITE || what == GREY || what == ORANGE) {
        albedo = what == WHITE ? vec3(0.60, 0.605, 0.61) : what == GREY ? vec3(0.13, 0.137, 0.15) : vec3(0.62, 0.17, 0.025);
        rough = what == GREY ? 0.48 : 0.38;
        metal = what == GREY ? 0.4 : 0;
        vec3 p = plates(q, inside ? vec2(0.9, 0.6) : vec2(1.25, 0.62), pixel, int(what) * 8 + int(w.y > 0.7) * 100);
        albedo *= 0.90 + 0.16 * p.y;
        rough += 0.12 * (p.y - 0.5);
        albedo *= 1 - 0.75 * p.x;
        albedo *= 1 + 0.25 * p.z;
        // Dust gathers low down and runs back with the wind.
        float streak = texture(puff_tex, vec3(local.x * 1.6, local.y * 1.6, local.z * 0.12)).g;
        float dirt = inside ? 0.12 : clamp(0.15 + 0.5 * smoothstep(0.9, -0.5, local.y), 0, 1) * smoothstep(0.35, 0.75, streak * 0.6 + worn * 0.5);
        albedo = mix(albedo, vec3(0.23, 0.16, 0.11), dirt * 0.55);
        rough = mix(rough, 0.8, dirt);
    } else if (what == METAL) {
        albedo = vec3(0.50, 0.47, 0.43) * (0.75 + 0.4 * worn);
        rough = 0.32 + 0.15 * fine;
        metal = 1;
        if (local.z > 4.9 && w.x < 2) albedo *= mix(vec3(1), vec3(0.72, 0.55, 0.62), smoothstep(5.0, 5.7, local.z));   // heat leaves colours
    } else if (what == WALL) {
        albedo = vec3(0.50, 0.49, 0.46) * (0.92 + 0.12 * worn);
        rough = 0.55 + 0.1 * fine;
    } else if (what == FLOOR) {
        // Raised studs, and plates with screws.
        vec2 s = vec2(q.x + q.y, q.x - q.y) / 0.034;
        float stud = smoothstep(0.34 + pixel * 12, 0.30, length(fract(s) - 0.5)) * smoothstep(0.012, 0.004, pixel);
        vec3 p = plates(q, vec2(1.0, 1.0), pixel, 5);
        albedo = vec3(0.085, 0.088, 0.095) * (1 + 0.9 * stud) * (0.8 + 0.4 * worn) * (1 - 0.7 * p.x);
        rough = mix(0.62, 0.42, stud);
        metal = 0.5;
    } else if (what == SEAT) {
        float seam = smoothstep(0.004 + pixel, 0.002, abs(fract(local.y / 0.12 + 0.2) - 0.5) * 0.12) * step(w.y, 0.6);
        albedo = vec3(0.045, 0.042, 0.040) * (0.7 + 0.6 * fine) * (1 - 0.6 * seam);
        rough = 0.75;
    } else if (what == SCREEN) {
        albedo = vec3(0.004);
        rough = 0.12;
        glow = show(w.x > 0.6 ? local.zy - vec2(0, 1.32) : vec2(local.x - sign(local.x) * (abs(local.x) > 0.2 ? 0.55 : 0), (abs(local.x) < 1.2 ? (local.y - 0.85) * 1.1 : -(local.z + 4.0) * 0.7)), pixel, floor(local.x * 3)) * 1.3;
    } else if (what == HOT) {
        albedo = vec3(0.06, 0.05, 0.045);
        rough = 0.6;
        metal = 0.5;
        float main_ = step(4.6, local.z) * step(abs(abs(local.x) - 3.1), 0.65);
        glow = (vec3(0.35, 0.6, 1.0) * 4 + vec3(1.2, 0.35, 0.08)) * pc.ship.burn * main_;
    } else if (what == HAZARD) {
        float s = (w.y > 0.7 ? local.x + local.z : local.y + local.x * 0.5 + local.z) / 0.16;
        float a = pixel / 0.08, k = smoothstep(0.25 - a, 0.25 + a, abs(fract(s) - 0.5));
        albedo = mix(vec3(0.03), vec3(0.62, 0.33, 0.02), k) * (0.7 + 0.5 * worn);
        rough = 0.5;
    } else {
        albedo = what == MARK ? vec3(0.05, 0.055, 0.06) : vec3(0.022, 0.023, 0.025);
        rough = what == MARK ? 0.45 : 0.42 + 0.15 * fine;
    }

    // ---- light
    float f0 = mix(0.04, 0.6, metal), closed = open_in * open_in * 0.4 + open_in * 0.6;
    vec3 tint = mix(vec3(1), albedo / max(max(albedo.r, max(albedo.g, albedo.b)), 1e-3), metal), dull = albedo * (1 - metal * 0.9);
    float light = dot(n, sun) > 0 ? past_things(from_camera, n, sun, pixel, -1).x * past_ship(from_camera, n, pixel) : 0;
    vec3 at = from_camera - pc.frame.map_centre;
    if (light > 0) light *= over_mountains(normalize(at), dot(from_camera, up) + pc.frame.map_high, pixel);
    vec3 r = reflect(-v, n);
    float nv = max(dot(n, v), 0), mirror = f0 + (max(1 - rough, f0) - f0) * pow(1 - nv, 5);
    vec3 result = sunny * light * (dull * max(dot(n, sun), 0) + tint * shine(n, v, sun, rough, f0));
    if (inside) {
        vec3 p = turn_back(pc.ship_rot, from_camera - pc.ship_at.xyz), pn = turn_back(pc.ship_rot, n), pr = turn_back(pc.ship_rot, r);
        float windows = p.z < -1.9 ? 0.40 * smoothstep(-1.9, -3.5, p.z) + 0.04 : 0.02;
        vec3 lamps = cabin(p, pn);
        vec3 low = sky * (0.5 + 0.5 * dot(n, up)) + ground * (0.5 - 0.5 * dot(n, up));
        result += dull * (lamps + low * windows) * closed;
        result += tint * mirror * (cabin(p, pr) * 0.8 + sky * windows) * closed;
        // The lamp strips themselves in what shines.
        float strip = smoothstep(0.35 + rough, 0.05, abs(pr.x * max(2.3 - p.y, 0.1) / max(pr.y, 0.05) + p.x)) * step(0.05, pr.y);
        result += tint * mirror * strip * vec3(1.2, 1.1, 0.9) * (1 - rough) * closed;
    } else {
        // Below the hull the ground lies in its shadow.
        float under = mix(1, 0.35, smoothstep(0, -1, dot(n, turn(pc.ship_rot, vec3(0, 1, 0)))));
        vec3 low = (sky * (0.5 + 0.5 * dot(n, up)) + ground * (0.5 - 0.5 * dot(n, up)) * under) * closed;
        float blur = 0.08 + rough * 0.6;
        vec3 seen = mix(ground * 1.3 * under, sky * mix(1.5, 0.85, max(dot(r, up), 0)), smoothstep(-blur, blur, dot(r, up)));
        result += dull * low + tint * mirror * seen * closed;
    }
    vec3 left = vec3(1), air = far > 30 ? through_air(-v, far, 4, left) : vec3(0);
    color = vec4((result + glow) * left + air, 1);
}
