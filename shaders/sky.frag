#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
#include "sets.glsl"
#include "air.glsl"

layout(location = 0) in vec2 ndc;
layout(location = 0) out vec4 color;

// Stars stay points of one pixel and a half at every zoom.
vec3 stars(vec3 d, float pixel, float cells, float share, float bright) {
    vec3 a = abs(d);
    int axis = a.x > a.y && a.x > a.z ? 0 : a.y > a.z ? 1 : 2;
    float m = d[axis];
    vec2 uv = (axis == 0 ? d.yz : axis == 1 ? d.zx : d.xy) / abs(m);
    vec2 q = uv * cells;
    ivec2 cell = ivec2(floor(q));
    uint h = hash(ivec3(cell, axis * 2 + (m > 0 ? 1 : 0) + int(cells) * 8));
    if (float(h & 1023u) / 1023 > share) return vec3(0);
    vec2 at = vec2(cell) + 0.2 + 0.6 * vec2(h >> 10 & 255u, h >> 18 & 255u) / 255;
    vec3 dir = vec3(0);
    vec2 s = at / cells * abs(m);
    dir = axis == 0 ? vec3(m, s) : axis == 1 ? vec3(s.y, m, s.x) : vec3(s, m);
    float r = length(normalize(dir) - d) / pixel;
    float size = fract(float(h) * 1.6180339e-5);
    float lum = bright * (0.06 + pow(size, 12));
    vec3 tint = mix(vec3(1, 0.78, 0.6), vec3(0.7, 0.82, 1), fract(size * 37));
    return tint * lum * exp(-r * r * 1.4);
}

void main() {
    vec3 d = normalize(pc.right.xyz * ndc.x * pc.right.w - pc.up.xyz * ndc.y * pc.up.w - pc.back.xyz);
    float pixel = 2 * pc.up.w / pc.back.w;
    vec3 left, air = through_air(d, 1e30, 24, left);
    // Stars are no match for a bright sky.
    vec3 c = (stars(d, pixel, 40, 0.16, 0.5) + stars(d, pixel, 130, 0.13, 0.07)) * exp(-dot(air, vec3(150)));
    float off = length(d - pc.sun.xyz);   // radians, near enough close to the sun
    float edge = smoothstep(pc.sun.w + pixel, pc.sun.w - pixel, off);
    float limb = sqrt(max(1 - pow(min(off / pc.sun.w, 1), 2), 0));
    c += edge * vec3(1, 0.94, 0.84) * 300 * (0.5 + 0.5 * limb);
    float x = off / pc.sun.w;
    c += vec3(1, 0.9, 0.75) * (0.5 / (1 + x * x * 0.5) + 0.02 / (1 + x * 0.3));   // glare in the eye
    color = vec4(min(c * left + air, vec3(2000)), 1);
}
