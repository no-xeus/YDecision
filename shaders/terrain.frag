#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
#include "light.glsl"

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
    n = normalize(n - bump * (p.kind == 0 ? 0.05 : 0.04) * (1 + 2 * slope));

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
    albedo *= 1 + 0.22 * mottle;

    float light = max(dot(n, p.sun), 0);
    // The globe's own shadow, so bumps on the night side stay dark.
    light *= smoothstep(-0.02, 0.03, dot(up, p.sun));
    // Little comes from the sky without air: light thrown back by the ground around, and stars.
    float around = 0.06 * max(dot(up, p.sun), 0) * (0.5 + 0.5 * slope) + 0.0006;
    vec2 open = past_things(from_camera, up, p.sun, pixel, -1);
    light *= open.x;
    around *= open.y;
    color = vec4(albedo * (light * vec3(1.0, 0.96, 0.90) + around), 1);
}
