#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
#include "stones.glsl"
layout(location = 0) out vec3 from_camera;
layout(location = 1) out vec3 ball;
layout(location = 2) flat out uint instance;

void main() {
    Stone s = pc.frame.stones.s[gl_InstanceIndex];
    bool near = gl_VertexIndex < 6000;
    ivec2 size = near ? ivec2(20, 12) : ivec2(8, 5);
    int v = near ? gl_VertexIndex : gl_VertexIndex - 6000, q = v / 6;
    const ivec2 C[6] = ivec2[6](ivec2(0, 0), ivec2(1, 0), ivec2(1, 1), ivec2(0, 0), ivec2(1, 1), ivec2(0, 1));
    vec2 uv = vec2(ivec2(q % size.x, q / size.x) + C[v % 6]) / size;
    float a = uv.x * 6.2831853, b = uv.y * 3.14159265;
    ball = vec3(sin(b) * cos(a), cos(b), sin(b) * sin(a));
    vec3 n;
    vec3 p = ball * stone_face(s.seed, ball, n) * stone_shape(s.seed) * s.size;
    from_camera = s.pos + stone_axes(s.seed, pc.ground.xyz) * p;
    instance = gl_InstanceIndex;
    gl_Position = pc.clip * vec4(from_camera, 1);
}
