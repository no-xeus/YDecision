#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
// A ship's screen or head-up combiner (src/screens.h): a quad where the definition puts it, its picture from the atlas.

struct Quad {
    vec3 centre;         // from the camera
    float brightness;
    vec3 right;          // half extents, world axes
    uint tile;
    vec3 up;
    uint combiner;
    vec2 extent;
    vec2 pad;
};
layout(set = 2, binding = 1, scalar) readonly buffer Quads { Quad q[]; } quads;

layout(location = 0) out vec2 uv;
layout(location = 1) flat out uint instance;

void main() {
    Quad s = quads.q[gl_InstanceIndex];
    vec2 c = vec2[6](vec2(0, 0), vec2(1, 0), vec2(1, 1), vec2(0, 0), vec2(1, 1), vec2(0, 1))[gl_VertexIndex];
    // Lifted a little towards the eye off the surface it lies on, so the surface does not show through.
    vec3 n = normalize(cross(s.right, s.up));
    if (dot(n, s.centre) > 0) n = -n;
    vec3 p = s.centre + s.right * (c.x * 2 - 1) + s.up * (1 - c.y * 2) + n * 0.0015;
    uv = (vec2(s.tile % 4u, s.tile / 4u) + c * s.extent) / vec2(4, 2);
    instance = gl_InstanceIndex;
    gl_Position = pc.clip * vec4(p, 1);
}
