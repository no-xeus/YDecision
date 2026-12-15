// Reads .yda assets written by asset/yda/export.py (the layout is described there and in Documentation/AssetAuthoring.md).
// No graphics API and no allocation of asset data: views point into the caller's bytes. The bytes may be only the start
// of the file; group 0 alone is a complete, drawable asset, and each further group adds the next finer LOD and mip.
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
enum Slot : uint32_t { ALBEDO = 0, NORMAL = 1, ORM = 2 };   // BC7 sRGB, BC5, BC7 (r occlusion, g roughness, b metal)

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

void unpack_normal(uint32_t packed, float out[3]);
void unpack_tangent(uint32_t packed, float out[4]);
float half_to_float(uint16_t h);

class Asset {
public:
    // Reads the header and chunk table from the first bytes of a file. Fails on anything inconsistent.
    static std::optional<Asset> open(std::span<const uint8_t> bytes, std::string* error = nullptr);
    // More of the same file has arrived (a longer prefix of the same bytes, possibly at a new address).
    void extend(std::span<const uint8_t> bytes) { bytes_ = bytes; }

    const Header& header() const { return header_; }
    std::span<const Chunk> chunks() const { return chunks_; }
    std::vector<Group> groups() const;              // byte ranges in streaming order, coarse to fine
    uint64_t bytes_for(uint32_t group) const;        // length of the prefix holding groups 0..group
    bool loaded(const Chunk& c) const { return c.offset + c.size <= bytes_.size(); }
    int finest_lod() const;                          // finest LOD whose mesh is loaded, -1 for none

    std::optional<MeshView> mesh(uint32_t lod) const;
    std::optional<TextureView> texture(uint32_t slot, uint32_t level) const;
    int finest_mip(uint32_t slot) const;             // smallest level number loaded, -1 for none
    std::string_view meta() const;                   // JSON
    std::span<const uint8_t> collision() const;      // COLL payload (see export.py)

    // The LOD to draw at `distance` metres: the coarsest whose error projects to at most `pixels` on a screen
    // `screen_h` pixels tall with vertical field of view `fov_y` radians, among those loaded.
    uint32_t select_lod(double distance, double fov_y, double screen_h, double pixels = 1.0) const;

private:
    std::span<const uint8_t> bytes_;
    Header header_{};
    std::vector<Chunk> chunks_;
    const Chunk* find(uint32_t type, uint32_t index, uint32_t level) const;
};

}  // namespace yda
