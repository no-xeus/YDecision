#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"

layout(location = 0) out vec3 from_camera;
layout(location = 1) out vec3 from_centre;
layout(location = 2) out vec3 grain;
layout(location = 3) out vec3 normal;
layout(location = 4) out float height;
layout(location = 5) flat out uint instance;

vec3 unpack(uint n) {
    vec2 e = unpackSnorm2x16(n);
    vec3 v = vec3(e, 1 - abs(e.x) - abs(e.y));
    if (v.z < 0) v.xy = (1 - abs(v.yx)) * vec2(v.x >= 0 ? 1 : -1, v.y >= 0 ? 1 : -1);
    return normalize(v);
}

void main() {
    Vertex v = pc.vertices.v[gl_VertexIndex];
    Patch p = pc.patches.p[gl_InstanceIndex];
    float away = length(p.offset + v.pos);
    float t = clamp((away - p.morph_from) / (p.morph_to - p.morph_from), 0, 1);
    vec3 at = v.pos + v.morph * t;
    from_camera = p.offset + at;
    from_centre = p.centre + at;
    grain = p.grain + at;
    normal = mix(unpack(v.normal), unpack(v.parent_normal), t);
    height = v.height;
    instance = gl_InstanceIndex;
    gl_Position = pc.clip * vec4(from_camera, 1);
}
