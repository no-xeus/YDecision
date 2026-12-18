// Assets from the authoring tools (.yda): their vertices, this frame's instances, and their textures. See src/assets.cpp.
#extension GL_EXT_nonuniform_qualifier : require
struct AssetVertex {     // 32 bytes, as asset/runtime/yda.h
    vec3 pos;            // metres, asset space
    uint normal;         // octahedral snorm16, as unpack()
    uint tangent;        // A2B10G10R10 snorm, w the bitangent's sign
    uint uv0, uv1;       // half floats
    uint colour;         // r occlusion, g convexity
};
struct AssetInstance {
    vec3 at;             // pivot from the camera
    float scale;
    vec4 rot;
    uint material;       // of the whole draw in the material view, else ~0
    uint lod;
    uint textures;       // first of four descriptors: albedo, normal, ORM, detail
    float fade;          // 0 whole; > 0 coming in, < 0 going out, by that share
    uint id;
    uint levels;         // finest texture level on the card
    int self;            // its own shadow box among the things, or -1
    float glow;          // > 0: inside a ship, lit by its cabin lamps at this strength instead of sun and sky; < 0: a glazed room, sun and sky plus its lamps
    float opacity;       // glazing: light from behind stopped at normal incidence; else 1
    float detail;        // metres one detail tile covers in asset space; 0: no detail slot (asset/yda/detail.py)
};
layout(buffer_reference, scalar) readonly buffer AssetVertices { AssetVertex v[]; };
layout(buffer_reference, scalar) readonly buffer AssetInstances { AssetInstance i[]; };
layout(set = 2, binding = 0) uniform sampler2D asset_tex[];
layout(set = 2, binding = 1, scalar) readonly buffer AssetFrame {
    AssetVertices vertices;
    AssetInstances instances;
    uvec2 ranges;        // address of the material ranges (end index, material), read by src/assets.cpp only
    uint mode;           // 0 lit, 1 albedo, 2 normals, 3 LOD, 4 material ranges, 5 texture level, 6 as the CPU preview
    int preview_level;   // mode 6: the level the preview samples
    float time;
} asset_frame;

vec4 unpack_tangent(uint p) {
    ivec4 q = ivec4(bitfieldExtract(int(p), 0, 10), bitfieldExtract(int(p), 10, 10), bitfieldExtract(int(p), 20, 10), bitfieldExtract(int(p), 30, 2));
    return max(vec4(q) / vec4(511, 511, 511, 1), vec4(-1));
}
