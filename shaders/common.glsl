#extension GL_EXT_scalar_block_layout : require
#extension GL_EXT_buffer_reference : require
#extension GL_EXT_buffer_reference2 : require

struct Vertex {
    vec3 pos;
    float height;
    vec3 morph;
    uint normal, parent_normal;
};
struct Patch {
    vec3 offset;         // centre from the camera
    float morph_from;
    vec3 centre;         // centre from the middle of the body
    float morph_to;
    vec3 grain;          // centre within a repeating 1024 m cube, for detail finer than floats hold
    uint kind;           // 0 planet, 1 moon
    vec3 sun;            // direction
    float radius;
};
layout(buffer_reference, scalar) readonly buffer Vertices { Vertex v[]; };
layout(buffer_reference, scalar) readonly buffer Patches { Patch p[]; };

layout(push_constant, scalar) uniform Push {
    mat4 clip;           // from camera-centred world directions
    Vertices vertices;
    Patches patches;
    vec4 right, up, back;   // camera axes; w: tangent of half the width, of half the height, pixels high
    vec4 sun;            // direction from the camera; w: angular radius
    float exposure;
} pc;

uint hash(ivec3 p) {
    uvec3 q = uvec3(p) * uvec3(1597334673u, 3812015801u, 2798796415u);
    uint h = (q.x ^ q.y ^ q.z) * 1597334673u;
    h ^= h >> 15;
    h *= 2246822519u;
    return h ^ (h >> 13);
}
