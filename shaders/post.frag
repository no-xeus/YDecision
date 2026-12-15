#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
#include "sets.glsl"

layout(location = 0) in vec2 ndc;
layout(location = 0) out vec4 color;

vec3 film(vec3 x) {
    return clamp(x * (2.51 * x + 0.03) / (x * (2.43 * x + 0.59) + 0.14), 0, 1);
}

vec3 grade(vec3 source, vec4 controls) {
    vec3 neutral = film(source);
    if (controls.x <= 0) return neutral;
    const vec3 luma = vec3(.2126, .7152, .0722);
    float y = dot(source, luma);
    // Raise exposure only in the toe. Black space remains black.
    float shadows = 1.0 / (1.0 + 12.0 * y);
    vec3 c = source * (1.0 + controls.w * 1.9 * shadows * shadows);
    // Cool skylight in shade, warm sunlit midtones, neutral white highlights.
    float lit = smoothstep(.025, .42, y);
    float balance = mix(-.12, .055, lit) + controls.y * .28;
    c *= exp2(vec3(.82, -.04, -1.0) * balance);
    // Ease bright channels into white before the film curve clips them.
    vec3 excess = max(c - .68, 0);
    c = film(min(c, .68) + excess / (1 + .55 * excess));
    float grey = dot(c, luma);
    c = mix(vec3(grey), c, controls.z);
    return clamp(mix(neutral, c, controls.x), 0, 1);
}

void main() {
    vec3 hdr = texelFetch(scene_tex, ivec2(gl_FragCoord.xy), 0).rgb * pc.frame.exposure * pc.frame.eye.used_to;
    int mode = pc.suit.mode;
    vec3 c = grade(clamp(hdr, 0, 1024), pc.frame.grade);
    if (mode != 0 && mode != 9) {
        vec3 raw = texelFetch(scene_tex, ivec2(gl_FragCoord.xy), 0).rgb;
        c = (mode >= 3 && mode <= 7) || mode == 17 ? clamp(raw, 0, 1) : film(clamp(raw * pc.frame.exposure, 0, 1024));
    }
    c = mix(12.92 * c, 1.055 * pow(c, vec3(1 / 2.4)) - 0.055, greaterThan(c, vec3(0.0031308)));
    float n = float(hash(ivec3(gl_FragCoord.xy, 7)) & 255u) / 255 - 0.5;
    color = vec4(c + n / 255, 1);
}
