#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
#include "sets.glsl"

layout(location = 0) in vec2 ndc;
layout(location = 0) out vec4 color;

void main() {
    vec3 c = texelFetch(scene_tex, ivec2(gl_FragCoord.xy), 0).rgb * pc.frame.exposure * pc.frame.eye.used_to;
    // Filmic curve (Narkowicz's fit of ACES), then sRGB.
    c = clamp(c * (2.51 * c + 0.03) / (c * (2.43 * c + 0.59) + 0.14), 0, 1);
    c = mix(12.92 * c, 1.055 * pow(c, vec3(1 / 2.4)) - 0.055, greaterThan(c, vec3(0.0031308)));
    // Less than one step of noise, so dark gradients do not band.
    float n = float(hash(ivec3(gl_FragCoord.xy, 7)) & 255u) / 255 - 0.5;
    color = vec4(c + n / 255, 1);
}
