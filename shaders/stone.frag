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
layout(location = 1) in vec3 ball;
layout(location = 2) flat in uint instance;
layout(location = 0) out vec4 color;

void main() {
    Stone s = pc.frame.stones.s[instance];
    vec3 up = pc.ground.xyz, n, v = normalize(ball), shape = stone_shape(s.seed);
    mat3 axes = stone_axes(s.seed, up);
    stone_face(s.seed, v, n);
    // Worn edges, rough faces.
    vec3 g = v * 1.7 + float(s.seed & 63u) * 0.37;
    vec3 rough = textureLod(puff_tex, g * 0.23, 0).gba - textureLod(puff_tex, g.yzx * 0.31 + 0.4, 0).bag;
    n = normalize(axes * normalize(mix(n, v, 0.22) / shape + rough * 0.35));
    ReliefData m = pc.frame.map[0];
    float tone = float(s.seed >> 8 & 255u) / 255;
    vec3 albedo = m.kind == 0 ? mix(vec3(0.17, 0.11, 0.085), vec3(0.36, 0.25, 0.18), tone) : mix(vec3(0.10), vec3(0.25, 0.245, 0.235), tone);
    albedo *= 0.85 + 0.5 * textureLod(puff_tex, g * 0.5, 0).b;

    float pixel = length(from_camera) * pc.up.w * 2 / pc.back.w;
    vec3 sun = m.sun, sunny, sky, high;
    float light = max(dot(n, sun), 0);
    if (!light_at(from_camera, sunny, sky, high)) light *= smoothstep(-0.02, 0.03, dot(up, sun)), sunny = vec3(1, 0.98, 0.95), sky = vec3(0.0006);
    vec3 at = from_camera - pc.frame.map_centre;
    float foot = dot(from_camera, up) + pc.frame.map_high;
    if (light > 0) light *= over_mountains(normalize(at), foot, pixel);
    vec2 open = past_things(from_camera, up, sun, pixel, -1) * vec2(light > 0 ? past_ship(from_camera, up, pixel) : 1, under_ship(from_camera));
    float low = clamp(dot(from_camera - s.pos, up) / s.size * 0.6 + 0.7, 0.3, 1);
    vec3 around = sky * (0.5 + 0.5 * dot(n, up)) + 0.14 * sunny * max(dot(up, sun), 0) * (0.5 - 0.5 * dot(n, up)) + 0.03 * sunny * max(dot(up, sun), 0);
    color = vec4(albedo * (light * open.x * sunny + around * open.y * low), 1);
}
