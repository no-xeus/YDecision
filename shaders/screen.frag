#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"

struct Quad {
    vec3 centre;
    float brightness;
    vec3 right;
    uint tile;
    vec3 up;
    uint combiner;
    vec2 extent;
    vec2 pad;
};
layout(set = 2, binding = 0) uniform sampler2D screen_atlas;
layout(set = 2, binding = 1, scalar) readonly buffer Quads { Quad q[]; } quads;

layout(location = 0) in vec2 uv;
layout(location = 1) flat in uint instance;
layout(location = 0) out vec4 color;

void main() {
    Quad s = quads.q[instance];
    vec4 t = texture(screen_atlas, uv);
    if (s.combiner != 0u) {
        // Collimated symbology on the combiner: light added to what is seen through it, nothing taken away.
        color = vec4(t.rgb * t.a * s.brightness, 0);
        return;
    }
    // A lit panel: its pixels' light, over a black matrix that keeps a faint sheen.
    color = vec4(t.rgb * s.brightness + vec3(0.002), 1);
}
