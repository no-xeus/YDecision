#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
#include "light.glsl"
#include "head.glsl"
// Each hair is a ribbon that faces whoever looks. There is no buffer of triangles: the number of a corner says which hair and
// point it is, the instance says which kind of hair.
layout(constant_id = 0) const int SHADE = 0;
layout(location = 0) out vec3 from_camera;
layout(location = 1) out vec3 along;
layout(location = 2) out vec3 skin;          // out of the head at the root
layout(location = 3) out vec4 stuff;         // place along it, openness, across it, share of the ribbon it fills
layout(location = 4) flat out uint seed;
layout(location = 5) flat out uint kind;
vec3 place(uint i, out vec2 rest) {
    uint a = pc.portrait.points.p[i * 2], b = pc.portrait.points.p[i * 2 + 1];
    rest = vec2(b >> 16 & 255u, b >> 24) / 255;
    return pc.portrait.low + vec3(a & 65535u, a >> 16, b & 65535u) / 65535 * pc.portrait.box;
}
void main() {
    kind = gl_InstanceIndex;
    uvec4 g = pc.portrait.group[kind];
    uint parts = g.y - 1, n = gl_VertexIndex / (parts * 6), left = gl_VertexIndex % (parts * 6), corner = left % 6;
    uint i = left / 6 + (corner == 2 || corner == 4 || corner == 5 ? 1 : 0);
    float across = corner == 1 || corner == 3 || corner == 4 ? 1 : -1;
    Strand s = pc.portrait.strands.s[g.x + n];
    FaceVertex v = pc.portrait.vertices.v[s.root];
    mat4x3 m = kind == 0 ? pc.suit.bone[5] : bones_of(v);
    vec3 off = kind == 0 ? vec3(0) : moved(v);
    uint p0 = g.z + n * g.y;
    vec2 rest, no;
    vec3 p = place(p0 + i, rest), a = place(p0 + (i == 0 ? 0 : i - 1), no), b = place(p0 + min(i + 1, parts), no);
    seed = s.seed;
    from_camera = pc.suit.at + turn(pc.suit.rot, m * vec4(p + off, 1));
    along = normalize(turn(pc.suit.rot, mat3(m) * (b - a)));
    skin = normalize(turn(pc.suit.rot, mat3(m) * unpack(v.normal)));
    float far = length(from_camera);
    // Thinner than a pixel, a hair is drawn as wide as one and lets the rest show through.
    float real = rest.x * .0001 * pc.portrait.fewer;
    float least = SHADE == 0 ? far * pc.up.w / pc.back.w * .85 : pc.portrait.reach / 1024 * .8;
    float wide = max(real, least);
    vec3 look = SHADE == 0 ? -from_camera / far : pc.suit.sun;
    vec3 side = cross(along, look);
    float l = length(side);
    from_camera += l > 1e-4 ? side / l * across * wide : vec3(0);
    stuff = vec4(float(i) / parts, rest.y, across, real / wide);
    gl_Position = projected(from_camera, SHADE);
}
