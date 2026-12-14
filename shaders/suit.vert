#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
#include "light.glsl"
layout(constant_id = 0) const int SHADE = 0;   // 1: seen from the sun, for the shadow
layout(location = 0) out vec3 from_camera;
layout(location = 1) out vec3 normal;
layout(location = 2) out vec3 local;           // on the resting body
layout(location = 3) out vec3 local_normal;
layout(location = 4) out vec3 fold;            // how deep, metres along the limb, how far the joint is bent
layout(location = 5) out float open;
layout(location = 6) flat out uint what;

void main() {
    SuitVertex v = pc.suit.vertices.v[gl_VertexIndex];
    vec4 w = unpackUnorm4x8(v.weights);
    w /= w.x + w.y + w.z + w.w;
    mat4x3 m = mat4x3(0);
    float arms = 0;
    for (int i = 0; i < 4; ++i) {
        uint b = v.bones >> (8 * i) & 255u;
        m += pc.suit.bone[b] * w[i];
        if (b >= 7u && b <= 9u || b >= 11u && b <= 13u) arms += w[i];
    }
    local = v.pos;
    local_normal = unpack(v.normal);
    vec3 n = normalize(mat3(m) * local_normal), p = m * vec4(v.pos, 1);
    uint j = v.look >> 24 & 7u;
    float bend = pc.suit.bend[j];
    fold = vec3(float(v.look >> 16 & 255u) / 255 * bend, v.way, bend);
    p += n * (0.010 * fold.x * sin(v.way * 190));   // cloth that has no room stands up in rolls
    from_camera = pc.suit.at + turn(pc.suit.rot, p);
    normal = turn(pc.suit.rot, n);
    open = float(v.look >> 8 & 255u) / 255 * (1 - 0.35 * fold.x * (0.5 - 0.5 * sin(v.way * 190)));
    what = v.look & 255u;
    if (SHADE == 0) {
        gl_Position = in_hand(pc.clip * vec4(from_camera, 1), pc.suit.near_arms * arms);
    } else {
        vec3 d = from_camera - pc.suit.middle;
        gl_Position = vec4(vec3(dot(d, pc.suit.across), dot(d, pc.suit.along), dot(d, pc.suit.sun) * 0.5) / pc.suit.reach + vec3(0, 0, 0.5), 1);
    }
}
