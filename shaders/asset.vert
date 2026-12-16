#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
#include "light.glsl"
#include "asset.glsl"
layout(location = 0) out vec3 from_camera;
layout(location = 1) out vec3 normal;
layout(location = 2) out vec4 tangent;
layout(location = 3) out vec2 uv;
layout(location = 4) out vec2 colour;
layout(location = 5) flat out uint instance;

void main() {
    AssetInstance a = asset_frame.instances.i[gl_InstanceIndex];
    AssetVertex v = asset_frame.vertices.v[gl_VertexIndex];
    from_camera = a.at + turn(a.rot, v.pos * a.scale);
    normal = turn(a.rot, unpack(v.normal));
    vec4 t = unpack_tangent(v.tangent);
    tangent = vec4(turn(a.rot, t.xyz), t.w < 0 ? -1 : 1);
    uv = unpackHalf2x16(v.uv0);
    colour = unpackUnorm4x8(v.colour).rg;
    instance = gl_InstanceIndex;
    gl_Position = pc.clip * vec4(from_camera, 1);
}
