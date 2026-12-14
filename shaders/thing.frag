#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
#include "light.glsl"

layout(location = 0) in vec3 from_camera;
layout(location = 1) in vec3 normal_in;
layout(location = 2) in vec3 local;
layout(location = 3) flat in uint instance;
layout(location = 0) out vec4 color;

void main() {
    Thing t = pc.things.t[instance];
    vec3 n = normalize(normal_in), sun = pc.sun.xyz;
    float pixel = max(length(dFdx(from_camera)), length(dFdy(from_camera)));
    vec3 albedo = t.color;
    if (t.kind == 4) {
        color = vec4(t.color * 2, 1);
        return;
    }
    vec3 eye = normalize(from_camera);
    if (t.kind == 6) {
        // Brightest where one looks through the middle, and fading along its length.
        float core = pow(abs(dot(n, eye)), 3), tail = clamp(0.5 - local.z / t.half_size.z * 0.5, 0, 1);
        color = vec4(t.color * core * tail * tail * 2.5, 0);
        return;
    }
    if (t.kind == 5) {
        float rim = pow(1 - abs(dot(n, eye)), 4);
        color = vec4(t.color * 0.01 * (1 + 4 * rim) * (pc.ground.w + 0.1), 0.05 + 0.25 * rim);
        return;
    }
    if (t.kind == 3) {
        // Plates with thin gaps.
        vec3 a = abs(turn_back(t.rot, n));
        vec2 q = a.x > 0.5 ? local.zy : a.y > 0.5 ? local.zx : local.xy;
        vec2 g = abs(fract(q / vec2(1.2, 0.8) + 0.5) - 0.5) * vec2(1.2, 0.8);
        float gap = smoothstep(0.006 + pixel, 0.006, min(g.x, g.y)) * clamp(0.012 / pixel, 0, 1);
        float tone = float(hash(ivec3(floor(q / vec2(1.2, 0.8) + 0.5), int(instance))) & 255u) / 255;
        albedo *= (0.94 + 0.1 * tone) * (1 - 0.55 * gap);
    } else if (t.kind == 0) {
        // A frame around each face of a crate, and a groove beside it.
        vec3 edge = t.half_size - abs(local), a = abs(turn_back(t.rot, n));
        float e = a.x > 0.5 ? min(edge.y, edge.z) : a.y > 0.5 ? min(edge.x, edge.z) : min(edge.x, edge.y);
        float w = min(t.half_size.x, min(t.half_size.y, t.half_size.z)) * 0.2;
        float panel = smoothstep(-pixel, pixel, e - w), groove = panel * smoothstep(w * 1.2 + pixel, w * 1.2 - pixel, e);
        albedo = mix(albedo * 1.15, albedo * 0.7, panel) * (1 - 0.6 * groove);
    } else {
        // Two colours, so one sees it roll.
        vec3 s = local;
        float m = min(min(abs(s.x), abs(s.y)), abs(s.z));
        float flip = sign(s.x * s.y * s.z) * smoothstep(0, pixel * 1.5, m);
        albedo *= 0.75 + 0.35 * flip;
    }
    vec3 up = normalize(pc.ground.xyz);
    vec2 open = past_things(from_camera, n, sun, pixel, int(instance));
    float day = pc.ground.w;                         // none behind the planet
    float light = max(dot(n, sun), 0) * open.x * day;
    // From below comes what the lit ground throws back.
    float around = (0.10 * (0.5 - 0.5 * dot(n, up)) * max(dot(up, sun), 0) + 0.03) * open.y * day + 0.0006;
    vec4 lamps = in_ship(from_camera, n);
    around *= lamps.w;
    color = vec4(albedo * (lamps.rgb + light * vec3(1.0, 0.96, 0.90) + around * vec3(1, 0.9, 0.8)), 1);
}
