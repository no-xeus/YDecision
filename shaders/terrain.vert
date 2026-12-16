#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
#include "biome.glsl"
#include "scars.glsl"

layout(location = 0) out vec3 from_camera;
layout(location = 1) out vec3 from_centre;
layout(location = 2) out vec3 grain;
layout(location = 3) out vec3 normal;
layout(location = 4) out float height;
layout(location = 5) flat out uint instance;
layout(location = 6) out vec4 soft;      // shares of the ground materials, see biome.glsl
layout(location = 7) out vec4 hard;
layout(location = 8) out vec2 extra;     // moisture, trees
layout(location = 9) flat out uint biome;
layout(location = 10) out float channel;

layout(location = 11) out vec2 scar;
void main() {
    Vertex v = pc.vertices.v[gl_VertexIndex];
    uint patchIndex = gl_InstanceIndex % 4096u;
    Patch p = pc.patches.p[patchIndex];
    float away = length(p.offset + v.pos);
    float t = clamp((away - p.morph_from) / (p.morph_to - p.morph_from), 0, 1);
    vec3 at = v.pos + v.morph * t;
    from_camera = p.offset + at;
    from_centre = p.centre + at;
    grain = p.grain + at;
    normal = mix(unpack(v.normal), unpack(v.parent_normal), t);
    height = v.height;
    uint mask = scarMask(v.normal,v.parent_normal);
    scar = vec2(mask & 15u, mask>>4)/15.;
    instance = patchIndex;
    channel = -1;
    if (gl_InstanceIndex >= 4096) {
        float bank = float((v.normal&15u) | ((v.normal>>12)&240u))*.25-16;
        channel = p.hydro.x*clamp((3*p.hydro.x-bank)/6,0,1);
        from_camera += normalize(from_centre)*channel;
    }
    vec4 s0, h0, s1, h1;
    vec2 e0, e1;
    cover(v.surface & 0xffffu, s0, h0, e0);
    cover(v.surface >> 16, s1, h1, e1);
    soft = mix(s0, s1, t), hard = mix(h0, h1, t), extra = mix(e0, e1, t);
    biome = v.surface & 15u;
    gl_Position = pc.clip * vec4(from_camera, 1);
}
