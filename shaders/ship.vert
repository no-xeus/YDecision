#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
#include "light.glsl"
layout(constant_id = 0) const int SHADE = 0;   // 1: seen from the sun, for the shadow
layout(location = 0) out vec3 from_camera;
layout(location = 1) out vec3 normal;
layout(location = 2) out vec3 local;           // on the piece
layout(location = 3) out vec3 local_normal;
layout(location = 4) out float open;
layout(location = 5) flat out uint kind;       // material, and 256 inside

vec3 unpack(uint n) {
    vec2 e = unpackSnorm2x16(n);
    vec3 v = vec3(e, 1 - abs(e.x) - abs(e.y));
    if (v.z < 0) v.xy = (1 - abs(v.yx)) * vec2(v.x >= 0 ? 1 : -1, v.y >= 0 ? 1 : -1);
    return normalize(v);
}

void main() {
    ShipVertex v = pc.ship.vertices.v[gl_VertexIndex];
    Piece p = pc.ship.piece[gl_InstanceIndex];
    local = v.pos;
    local_normal = unpack(v.normal);
    from_camera = pc.ship_at.xyz + turn(pc.ship_rot, p.at + turn(p.rot, v.pos * vec3(1, p.stretch, 1)));
    normal = turn(pc.ship_rot, turn(p.rot, local_normal));
    open = float(v.look >> 8 & 255u) / 255;
    kind = (v.look & 255u) | (v.look >> 16 & 1u) << 8;
    if (SHADE == 0) {
        gl_Position = pc.clip * vec4(from_camera, 1);
    } else {
        vec3 d = from_camera - pc.ship.middle;
        gl_Position = vec4(vec3(dot(d, pc.ship.across), dot(d, pc.ship.along), dot(d, pc.ship.sun) * 0.5) / pc.ship.reach + vec3(0, 0, 0.5), 1);
    }
}
