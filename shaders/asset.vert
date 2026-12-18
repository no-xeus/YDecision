#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
#include "light.glsl"
#include "asset.glsl"
layout(constant_id = 0) const int SHADE = 0;   // 1: seen from the sun, for the assets' shadow map
layout(location = 0) out vec3 from_camera;
layout(location = 1) out vec3 normal;
layout(location = 2) out vec4 tangent;
layout(location = 3) out vec2 uv;
layout(location = 4) out vec2 colour;
layout(location = 5) flat out uint instance;
layout(location = 6) out vec3 asset_pos;      // asset space, for the detail slot's triplanar projection
layout(location = 7) out vec3 asset_normal;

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
    asset_pos = v.pos;
    asset_normal = unpack(v.normal);
    if (SHADE == 0) {
        gl_Position = pc.clip * vec4(from_camera, 1);
    } else {
        vec3 d = from_camera - pc.frame.props_middle;
        gl_Position = vec4(vec3(dot(d, pc.frame.props_across), dot(d, pc.frame.props_along), dot(d, pc.frame.props_sun) * 0.5) / pc.frame.props_reach + vec3(0, 0, 0.5), 1);
    }
}
