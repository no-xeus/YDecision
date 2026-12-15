#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
#include "light.glsl"
#include "head.glsl"
layout(constant_id = 0) const int SHADE = 0;
layout(location = 0) centroid out vec3 from_camera;
layout(location = 1) centroid out vec3 normal;
layout(location = 2) centroid out vec3 tangent;
layout(location = 3) centroid out vec2 uv;
layout(location = 4) centroid out vec4 stuff;    // openness, how thin, how bent, hair on it
layout(location = 5) centroid out float under;   // hair above keeps the sky away
layout(location = 6) flat out uint back;
layout(location = 7) noperspective out vec3 bary;
void main() {
    uint index = gl_VertexIndex;
    bary = vec3(index % 3u == 0u, index % 3u == 1u, index % 3u == 2u);
    FaceVertex v = pc.portrait.vertices.v[index];
    mat4x3 m = bones_of(v);
    vec4 w = unpackUnorm4x8(v.weights), x = unpackUnorm4x8(v.extra);
    vec3 n = normalize(mix(unpack(v.normal), unpack(v.blink_normal), clamp(shut(v), 0, 1)));
    from_camera = pc.suit.at + turn(pc.suit.rot, m * vec4(v.pos + moved(v), 1));
    normal = turn(pc.suit.rot, mat3(m) * n);
    tangent = turn(pc.suit.rot, mat3(m) * unpack(v.tangent));
    back = uint(x.w > .5);
    uv = vec2(v.uv.x - back, 1 - v.uv.y);
    stuff = vec4(w.z, w.w, x.x, x.y);
    under = x.z;
    gl_Position = projected(from_camera, SHADE);
}
