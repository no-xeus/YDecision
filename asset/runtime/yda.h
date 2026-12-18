// Reads .yda assets written by asset/yda/export.py (the layout is described there and in Documentation/AssetAuthoring.md).
// No graphics API and no allocation of asset data: views point into the caller's bytes. The bytes may be only the start
// of the file; group 0 alone is a complete, drawable asset, and each further group adds the next finer LOD and mip.
//
// Nothing is trusted. open() checks the header and the whole chunk table (bounds, overflow, overlap, order, duplicates,
// groups, texture ladders); every payload is checked in full the first time it is read (indices, material ranges, texture
// sizes, collision), and a payload that fails is never handed out. A streamer that reads groups into buffers of its own
// uses the free functions read_mesh(), read_texture() and read_collision(), which make the same checks.
#pragma once
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace yda {

constexpr uint32_t fourcc(const char (&s)[5]) { return uint32_t(s[0]) | uint32_t(s[1]) << 8 | uint32_t(s[2]) << 16 | uint32_t(s[3]) << 24; }
constexpr uint32_t MAGIC = fourcc("YDA1"), VERSION = 1;
constexpr uint32_t META = fourcc("META"), COLL = fourcc("COLL"), MESH = fourcc("MESH"), TEXM = fourcc("TEXM");
// BC7 sRGB (a: detail weight), BC5, BC7 (r occlusion, g roughness, b metal), BC7 detail (asset/yda/detail.py: a tiling
// map of tilt, roughness and albedo ratios; only in files whose META texture.detail gives its tile_m)
enum Slot : uint32_t { ALBEDO = 0, NORMAL = 1, ORM = 2, DETAIL = 3 };
constexpr uint32_t SLOTS = 4;
constexpr uint32_t SLOT_FORMAT[SLOTS] = {146, 141, 145, 145};   // VK_FORMAT_BC7_SRGB_BLOCK, BC5_UNORM_BLOCK, BC7_UNORM_BLOCK

// What the reader accepts at most. Larger values are refused as damage, not allocated.
namespace limit {
constexpr uint32_t CHUNKS = 4096, LODS = 16, RANGES = 1024, SHAPES = 4096, TEXTURE = 16384, MATERIALS = 256;
constexpr uint32_t VERTICES = 1u << 24, INDICES = 3u << 24, POINTS = 1u << 16, TRIANGLES = 1u << 20;
constexpr uint64_t FILE = 1ull << 34;   // 16 GiB
constexpr float EXTENT = 200;           // metres from the asset origin, as the SCALE check
}  // namespace limit

struct Header {
    uint32_t magic, version, chunks, flags;
    float bounds_min[3], bounds_max[3], radius;
    uint32_t lods, textures, groups, reserved[2];
};
struct Chunk {
    uint32_t type;
    uint16_t group, index, level, reserved;
    uint32_t p0, p1, size;
    uint64_t offset;
};
struct Vertex {                 // 32 bytes, as the GPU reads it
    float position[3];          // metres, asset space (+y up); the engine places assets in double precision
    uint32_t normal;            // octahedral, snorm16 x | y << 16 (unpack() in shaders/common.glsl)
    uint32_t tangent;           // A2B10G10R10 snorm: xyz, w = bitangent sign
    uint16_t uv0[2], uv1[2];    // half floats: material UVs, lightmap UVs
    uint8_t colour[4];          // r ambient occlusion, g convexity
};
struct Range { uint32_t material, first, count; };
static_assert(sizeof(Header) == 64 && sizeof(Chunk) == 32 && sizeof(Vertex) == 32 && sizeof(Range) == 12);

struct MeshView {
    uint32_t vertex_count, index_count;
    bool index16;
    float error_m, distance_m;  // geometric error against LOD 0; camera distance from which it is used (1080p, 60 degrees, 1 px)
    std::span<const Range> ranges;
    const Vertex* vertices;
    const void* indices;
    uint32_t index(uint32_t i) const { return index16 ? static_cast<const uint16_t*>(indices)[i] : static_cast<const uint32_t*>(indices)[i]; }
};
struct TextureView {
    uint32_t slot, level, format, width;  // format is the VkFormat value
    std::span<const uint8_t> blocks;
};
struct Group { uint64_t offset, size; };

// A collision proxy, in asset space. Boxes are oriented; hulls are convex point sets with their triangles; a mesh is a
// static triangle soup.
struct Shape {
    enum Type : uint32_t { Box = 0, Hull = 1, Mesh = 2 } type;
    float centre[3], half[3], rot[4];      // box only; rot is x, y, z, w
    std::span<const float> points;         // hull and mesh: x, y, z per point
    std::span<const uint32_t> triangles;   // three point indices each
};

void unpack_normal(uint32_t packed, float out[3]);
void unpack_tangent(uint32_t packed, float out[4]);
float half_to_float(uint16_t h);
uint64_t texture_bytes(uint32_t width);   // BC blocks of 16 bytes for 4x4 texels, one square level

// Check one payload in full and give a view of it. `materials` bounds the material ranges (0: unknown, then
// limit::MATERIALS); positions must lie near the header's bounds.
std::optional<MeshView> read_mesh(std::span<const uint8_t> payload, const Chunk& c, uint32_t materials, const Header& h, std::string* error = nullptr);
std::optional<TextureView> read_texture(std::span<const uint8_t> payload, const Chunk& c, std::string* error = nullptr);
std::optional<std::vector<Shape>> read_collision(std::span<const uint8_t> payload, std::string* error = nullptr);

class Asset {
public:
    // Reads the header and chunk table from the first bytes of a file. Fails on anything inconsistent. The bytes must be
    // 4-byte aligned, as those of std::vector are.
    static std::optional<Asset> open(std::span<const uint8_t> bytes, std::string* error = nullptr);
    // More of the same file has arrived (a longer prefix of the same bytes, possibly at a new address). A shorter or
    // misaligned span is refused and the old one kept.
    bool extend(std::span<const uint8_t> bytes);

    const Header& header() const { return header_; }
    std::span<const Chunk> chunks() const { return chunks_; }
    std::vector<Group> groups() const;              // byte ranges in streaming order, coarse to fine
    uint64_t bytes_for(uint32_t group) const;        // length of the prefix holding groups 0..group
    bool loaded(const Chunk& c) const { return c.offset + c.size <= bytes_.size(); }
    int finest_lod() const;                          // finest LOD whose mesh is loaded and sound, -1 for none
    uint32_t materials() const { return materials_; }   // entries in the metadata's material list, 0 if unknown
    const Chunk* find(uint32_t type, uint32_t index, uint32_t level) const;

    std::optional<MeshView> mesh(uint32_t lod) const;
    std::optional<TextureView> texture(uint32_t slot, uint32_t level) const;
    int finest_mip(uint32_t slot) const;             // smallest level number loaded, -1 for none
    int mips(uint32_t slot) const;                   // levels in the file, loaded or not
    std::string_view meta() const;                   // JSON
    std::span<const uint8_t> collision() const;      // COLL payload, once it has been checked (see export.py)
    std::optional<std::vector<Shape>> shapes() const;

    // Checks every payload that is loaded; the first problem goes to `error`.
    bool verify(std::string* error = nullptr) const;

    // The LOD to draw at `distance` metres: the coarsest whose error projects to at most `pixels` on a screen
    // `screen_h` pixels tall with vertical field of view `fov_y` radians, among those loaded.
    uint32_t select_lod(double distance, double fov_y, double screen_h, double pixels = 1.0) const;

private:
    bool sound(size_t chunk, std::string* error = nullptr) const;   // loaded and its payload checked
    std::span<const uint8_t> payload(const Chunk& c) const { return bytes_.subspan(size_t(c.offset), c.size); }
    std::span<const uint8_t> bytes_;
    Header header_{};
    std::vector<Chunk> chunks_;
    uint32_t materials_ = 0;
    mutable std::vector<int8_t> checked_;            // per chunk: 0 not yet, 1 sound, -1 damaged
};

// Entries in the "materials" array of the metadata JSON, or 0 when there is none to be found.
uint32_t count_materials(std::string_view meta);

}  // namespace yda
