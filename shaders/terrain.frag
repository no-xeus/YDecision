#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
#include "light.glsl"
#include "sets.glsl"
#include "air.glsl"
#include "relief.glsl"
#include "clouds.glsl"
#include "ship.glsl"
#include "stones.glsl"

layout(location = 0) in vec3 from_camera;
layout(location = 1) in vec3 from_centre;
layout(location = 2) in vec3 grain;
layout(location = 3) in vec3 normal_in;
layout(location = 4) in float height;
layout(location = 5) flat in uint instance;
layout(location = 0) out vec4 color;

// Value noise with its slope: x value -1..1, yzw slope. Repeats every `wrap` cells.
vec4 noise(vec3 p, int wrap) {
    ivec3 i = ivec3(floor(p));
    vec3 f = p - vec3(i), u = f * f * f * (f * (f * 6 - 15) + 10), du = 30 * f * f * (f * (f - 2) + 1);
    float c[8];
    for (int k = 0; k < 8; ++k) {
        ivec3 q = i + ivec3(k & 1, k >> 1 & 1, k >> 2);
        if (wrap > 0) q &= wrap - 1;
        c[k] = float(hash(q) & 0xffffu) / 32767.5 - 1;
    }
    float a = c[0], b = c[1] - a, d = c[2] - a, e = c[4] - a;
    float g = a - c[1] - c[2] + c[3], h = a - c[2] - c[4] + c[6], l = a - c[1] - c[4] + c[5];
    float m = -a + c[1] + c[2] - c[3] + c[4] - c[5] - c[6] + c[7];
    return vec4(a + b * u.x + d * u.y + e * u.z + g * u.x * u.y + h * u.y * u.z + l * u.z * u.x + m * u.x * u.y * u.z,
                du * (vec3(b, d, e) + u.yzx * vec3(g, h, l) + u.zxy * vec3(l, g, h) + u.yzx * u.zxy * m));
}

// Pebbles that lie in a grid of cells with side 1: xyz slope, w height, 0 between them. `there` is the share of cells with one.
vec4 pebbles(vec3 p, int wrap, float there) {
    ivec3 base = ivec3(floor(p - 0.5));
    vec4 best = vec4(0);
    for (int k = 0; k < 8; ++k) {
        ivec3 c = base + ivec3(k & 1, k >> 1 & 1, k >> 2);
        uint h = hash((c & (wrap - 1)) + 977);
        if (float(h & 255u) > there * 255) continue;
        vec3 at = vec3(c) + 0.3 + 0.4 * vec3(h >> 8 & 255u, h >> 16 & 255u, h >> 24) / 255;
        float r = 0.22 + 0.26 * float(h >> 4 & 63u) / 63;
        vec3 d = (p - at) / r * (0.8 + 0.4 * vec3(h >> 10 & 63u, h >> 14 & 63u, h >> 18 & 63u) / 63);
        float top = 1 - dot(d, d);
        if (top > 0 && sqrt(top) * r > best.w) best = vec4(-d, sqrt(top) * r);
    }
    return best;
}

void main() {
    Patch p = pc.patches.p[instance];
    vec3 up = normalize(from_centre);
    vec3 n = normalize(normal_in);
    float slope = 1 - clamp(dot(n, up), 0, 1);

    // Grain of the ground, 64 m down to 2 cm. Each size fades out before it is finer than a pixel.
    // Between the short and the long side of a pixel's footprint: far ground neither smears nor flickers.
    float pixel = sqrt(length(dFdx(from_camera)) * length(dFdy(from_camera)));
    vec3 bump = vec3(0);
    float mottle = 0;
    float cell = 64;
    int wrap = 16;
    for (int i = 0; i < 13; ++i, cell *= 0.5, wrap *= 2) {
        float w = clamp(cell / pixel * 0.25 - 0.5, 0, 1);
        if (w <= 0) break;
        vec4 v = noise(grain / cell, wrap);
        bump += v.yzw * w;
        mottle += v.x * w * 0.35;
    }
    bump -= up * dot(bump, up) * 0.5;
    // Gravel in patches, in two sizes.
    float gravel = smoothstep(-0.25, 0.45, noise(grain / 8, 128).x + 0.4 * noise(grain / 2, 512).x + slope), pebble = 0;
    vec3 lumps = vec3(0);
    for (int i = 0; i < 2; ++i) {
        float size = i == 0 ? 0.125 : 0.03125, w = clamp(size / pixel * 0.2 - 0.4, 0, 1);
        if (w <= 0) break;
        vec4 q = pebbles(grain / size, i == 0 ? 8192 : 32768, gravel * (i == 0 ? 0.45 : 0.8));
        if (q.w <= 0) continue;
        lumps = mix(lumps, q.xyz, w);
        pebble = max(pebble, w);
    }
    n = normalize(n - bump * (p.kind == 0 ? 0.05 : 0.04) * (1 + 2 * slope) * (1 - 0.6 * pebble) - (lumps - up * dot(lumps, up) * 0.6) * 0.6);

    // Broad colours, from places on the globe.
    vec3 globe = from_centre / p.radius;
    float broad = noise(globe * 7, 0).x * 0.6 + noise(globe * 19, 0).x * 0.3 + noise(globe * 53, 0).x * 0.15;
    float rock = smoothstep(0.06, 0.22, slope + mottle * 0.03);
    vec3 albedo;
    if (p.kind == 0) {
        vec3 dust = mix(vec3(0.36, 0.20, 0.11), vec3(0.50, 0.36, 0.22), smoothstep(-0.5, 0.5, broad));
        dust = mix(dust, vec3(0.20, 0.13, 0.10), smoothstep(300, -1500, height));
        // Layers in the cliffs.
        float layer = noise(vec3(height / 90, globe.xy * 40), 0).x * 0.5 + noise(vec3(height / 23, globe.yz * 60), 0).x * 0.5;
        vec3 stone = mix(vec3(0.17, 0.12, 0.10), vec3(0.33, 0.22, 0.16), layer * 0.5 + 0.5);
        albedo = mix(dust, stone, rock);
        float ice = smoothstep(0.80, 0.88, abs(globe.y) + broad * 0.06 + height * 1.5e-5) * (1 - rock * 0.8);
        ice = max(ice, smoothstep(4800, 5600, height + broad * 900) * (1 - rock));
        albedo = mix(albedo, vec3(0.72, 0.76, 0.80), ice);
    } else {
        albedo = mix(vec3(0.11, 0.11, 0.115), vec3(0.24, 0.235, 0.225), smoothstep(-0.6, 0.6, broad + height * 2e-4));
        albedo = mix(albedo, vec3(0.27, 0.265, 0.26), rock * 0.6);
    }
    albedo *= (1 + 0.22 * mottle) * mix(1.04, 0.90, gravel) * mix(1, 0.82, pebble);

    float light = max(dot(n, p.sun), 0);
    // The globe's own shadow, so bumps on the night side stay dark.
    vec3 sunny, sky, high;
    bool airy = light_at(from_camera, sunny, sky, high);
    if (!airy) light *= smoothstep(-0.02, 0.03, dot(up, p.sun)), sunny = vec3(1, 0.98, 0.95), sky = vec3(0.0006);
    // Little comes from the sky without air: light thrown back by the ground around, and stars.
    vec3 around = sky * (0.5 + 0.5 * dot(n, up)) + 0.06 * sunny * max(dot(up, p.sun), 0) * (0.5 + 0.5 * slope);
    if (light > 0 && p.radius == pc.frame.map_radius) light *= over_mountains(up, height, pixel);
    float far = length(from_camera);
    vec2 open = past_things(from_camera, up, p.sun, pixel, -1);
    if (far < 400) open *= vec2(light > 0 ? past_ship(from_camera, up, pixel) : 1, under_ship(from_camera));
    if (far < 70) open = min(open, past_stones(from_camera, up, p.sun, pixel));
    light *= open.x;
    around *= open.y;
    vec3 left, air = through_air(from_camera / far, far, far < 5000 ? 5 : far < 50000 ? 9 : 14, left);
    color = vec4(albedo * (light * sunny + around) * left + air, 1);
}
