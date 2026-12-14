#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
#include "sets.glsl"
layout(location = 0) in vec2 ndc;
layout(location = 0) out vec4 color;

// Brings the clouds to full size. Of the four nearest values those count that were looked up at about the same depth, so
// clouds do not bleed over the edge of what stands before them.
void main() {
    ivec2 size = textureSize(cloud_tex, 0);
    float depth = texelFetch(depth_tex, ivec2(gl_FragCoord.xy), 0).r;
    vec2 at = (gl_FragCoord.xy - 0.5) * 0.5, f = fract(at);
    ivec2 i = ivec2(floor(at));
    vec4 sum = vec4(0);
    float all = 0;
    for (int k = 0; k < 4; ++k) {
        ivec2 o = ivec2(k & 1, k >> 1), q = clamp(i + o, ivec2(0), size - 1);
        float d = texelFetch(depth_tex, min(q * 2, textureSize(depth_tex, 0) - 1), 0).r;
        float alike = 1 / (0.001 + abs(d - depth) / max(max(d, depth), 1e-12));
        float w = mix(1 - f.x, f.x, float(o.x)) * mix(1 - f.y, f.y, float(o.y)) * alike + 1e-5;
        sum += texelFetch(cloud_tex, q, 0) * w;
        all += w;
    }
    color = sum / all;
}
