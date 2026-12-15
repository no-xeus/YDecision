#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
#include "light.glsl"
#include "head.glsl"
layout(constant_id = 0) const int SHADE = 0;
layout(location = 0) centroid out vec3 from_camera;
layout(location = 1) centroid out vec3 local;        // from the middle of the ball, metres, in the head's resting axes
layout(location = 2) centroid out float open;
layout(location = 3) flat out vec3 axis;    // where it looks, the same axes
layout(location = 4) flat out vec4 turn_out; // from those axes to the world
// How far the clear bulge stands out over the ball.
void main() {
    EyePoint e = pc.portrait.eyes.v[gl_VertexIndex];
    float ball = pc.portrait.ball[0].w, iris = pc.portrait.ball[1].w;
    vec2 g = pc.portrait.gaze;
    g.x += gl_InstanceIndex == 0 ? .06 : -.06;      // the line of sight runs a little inside the middle of the iris
    axis = normalize(vec3(tan(g.x), tan(g.y), 1));
    vec3 d = e.pos;
    float c = dot(d, axis), s = sqrt(max(1 - c * c, 0)) * ball;
    float out_ = ball, R = iris * 1.32, rim = iris * 1.08;
    if (c > 0 && s < rim) {
        // A smaller sphere through the edge of the iris.
        float base = sqrt(ball * ball - rim * rim), deep = sqrt(R * R - rim * rim), m = base - deep;
        float b_ = c * m;
        out_ = b_ + sqrt(max(b_ * b_ - m * m + R * R, 0));
    }
    local = d * out_;
    vec3 at = local + (gl_InstanceIndex == 0 ? pc.portrait.ball[0].xyz : pc.portrait.ball[1].xyz);
    mat4x3 m = pc.suit.bone[5];
    from_camera = pc.suit.at + turn(pc.suit.rot, m * vec4(at, 1));
    mat3 r = mat3(m);
    float w = sqrt(max(1 + r[0][0] + r[1][1] + r[2][2], 1e-4)) * .5;
    vec4 q = vec4((r[1][2] - r[2][1]) / (4 * w), (r[2][0] - r[0][2]) / (4 * w), (r[0][1] - r[1][0]) / (4 * w), w);
    vec4 p = pc.suit.rot;
    turn_out = normalize(vec4(p.w * q.xyz + q.w * p.xyz + cross(p.xyz, q.xyz), p.w * q.w - dot(p.xyz, q.xyz)));
    open = e.open;
    gl_Position = projected(from_camera, SHADE);
}
