// What a streamer of .yda assets needs besides the reader, without a graphics API: background reads of file ranges, an
// allocator for device memory ranges, the choice of how many groups each asset may keep inside a budget, and how fine
// an asset must be at a distance. src/assets.cpp puts these on the card; asset/tests/stream_test.cpp checks them alone.
#pragma once
#include "yda.h"
#include "yda_hash.h"
#include <array>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <initializer_list>
#include <map>
#include <mutex>
#include <thread>

namespace yda {

// A number of the metadata, found without a JSON library: `key` inside the object `object` ("" for the top level).
std::optional<double> meta_number(std::string_view json, std::string_view object, std::string_view key);
std::string meta_string(std::string_view json, std::string_view object, std::string_view key);
// The values of `field` in each object of the array `array`, in order: meta_numbers(m, "lods", "error_m").
std::vector<double> meta_numbers(std::string_view json, std::string_view array, std::string_view field);
// The strings of the array at a path of nested objects: meta_strings(m, {"content", "textures", "albedo"}).
std::vector<std::string> meta_strings(std::string_view json, std::initializer_list<std::string_view> path);

// An assembly manifest (.yds, asset/yda/assembly.py): where each instance of which file goes. Files are resolved
// against the manifest's folder; keys are stable across rebuilds. Positions are doubles, as world positions are.
struct Placement {
    std::string key, name, component, file;
    double pos[3] = {0, 0, 0}, rot[4] = {0, 0, 0, 1}, scale = 1;   // rot: x, y, z, w
};
struct Assembly {
    std::string id, build_key;
    std::vector<Placement> instances;
    std::vector<std::pair<std::string, std::string>> components;   // file, content digest
};
std::optional<Assembly> read_assembly(const std::string& path, std::string* error = nullptr);

// What the runtime keeps of an asset's metadata.
struct Facts {
    std::string id, mode;              // mode: atlas or trim
    double density = 0;                // texels per metre at mip 0
    double cull_m = 0;                 // under 4 pixels from here (1080p, 60 degrees)
    std::vector<double> error_m;       // per LOD, finest first
    std::vector<uint64_t> group_bytes; // payload bytes each group puts on the card: meshes and texture levels
    uint32_t lods = 0, groups = 0, mips[SLOTS] = {};
    uint32_t width = 0;                // of the albedo's level 0
    double detail_tile_m = 0;          // metres one detail tile covers; 0: no detail slot (asset/yda/detail.py)

    // Content digests from the metadata (tool 1.1 on), checked against the chunk table: one per mesh, texture level and
    // the collision. `content` is false for older files, which then share nothing.
    bool content = false;
    std::vector<Digest> mesh_digest;                 // per LOD
    std::array<std::vector<Digest>, SLOTS> level_digest; // per slot, level 0 first
    Digest collision_digest{}, asset_digest{};
    // What a texture set is: every level of every slot, its format and size, and which group brings which level. Two
    // assets with the same key show the same texels at every level, so they may share one set on the card.
    std::optional<Digest> texture_key;
};
Facts facts(const Asset& a);
// The digest a payload must have, if the metadata names one.
const Digest* expected(const Facts& f, const Chunk& c);
// Empty when every chunk of `group` inside `bytes` (which start at file offset `base`) matches its digest; else why not.
std::string check_group(const Facts& f, std::span<const Chunk> chunks, uint32_t group, std::span<const uint8_t> bytes, uint64_t base);

// Groups needed at a distance: enough for one pixel of geometric error and one texel per pixel, on a screen `screen_h`
// pixels tall with vertical field of view `fov_y`. 1..groups.
uint32_t groups_needed(const Facts& f, double distance, double fov_y, double screen_h, double pixels = 1.0);
// The coarsest LOD whose error projects to at most `pixels`, among LODs `finest`..lods-1.
uint32_t lod_for(const Facts& f, double distance, double fov_y, double screen_h, uint32_t finest, double pixels = 1.0);
// With groups 0..g-1 resident: the finest LOD and texture level there are.
inline uint32_t finest_lod_with(const Facts& f, uint32_t groups) { return f.lods - std::max(groups, 1u); }

// Reads byte ranges of files on threads of its own. Nothing waits: take() hands over what has finished.
class Reader {
public:
    explicit Reader(unsigned threads = 2);
    ~Reader();
    Reader(const Reader&) = delete;
    Reader& operator=(const Reader&) = delete;

    // Larger priorities are read first. Returns a ticket that comes back with the bytes. `check` runs on the reading
    // thread with the bytes; what it returns, if not empty, is the error and the bytes are dropped.
    using Check = std::function<std::string(std::span<const uint8_t>)>;
    uint64_t read(std::string path, uint64_t offset, uint64_t size, float priority = 0, Check check = {});
    struct Done {
        uint64_t ticket;
        std::vector<uint8_t> bytes;    // empty with an error
        std::string error;
        double ms;                     // from the request until the bytes were there
    };
    std::vector<Done> take();
    size_t waiting() const;            // requested and not yet taken
    uint64_t bytes_read() const { return bytes_read_; }

private:
    struct Job { uint64_t ticket; std::string path; uint64_t offset, size; float priority; double asked; Check check; };
    void work();
    mutable std::mutex m_;
    std::condition_variable wake_;
    std::vector<Job> jobs_;
    std::vector<Done> done_;
    std::vector<std::thread> threads_;
    uint64_t next_ = 1;
    size_t busy_ = 0;
    bool stop_ = false;
    std::atomic<uint64_t> bytes_read_{0};
};

// First fit in [0, size), merging free neighbours. For ranges of a device buffer.
class Arena {
public:
    explicit Arena(uint64_t size = 0) : size_(size) { if (size) free_[0] = size; }
    std::optional<uint64_t> take(uint64_t bytes, uint64_t align = 16);
    void give(uint64_t offset, uint64_t bytes);
    uint64_t size() const { return size_; }
    uint64_t used() const { return used_; }
    uint64_t largest_free() const;
    uint64_t free_bytes() const { return size_ - used_; }
    size_t pieces() const { return free_.size(); }
    // 1 - largest free piece / all that is free: 0 when the free space is one piece.
    double fragmentation() const { return free_bytes() ? 1.0 - double(largest_free()) / double(free_bytes()) : 0.0; }
    // Where a range taken at `offset` would go if it were moved down: the first free piece below it that holds it.
    std::optional<uint64_t> lower_home(uint64_t offset, uint64_t bytes, uint64_t align = 16) const;
    const std::map<uint64_t, uint64_t>& taken() const { return taken_; }

private:
    uint64_t size_, used_ = 0;
    std::map<uint64_t, uint64_t> free_;   // offset -> length
    std::map<uint64_t, uint64_t> taken_;  // offset -> length, to refuse a wrong give
};

// How many groups each asset may keep. Each wants `want` groups (0: not needed at all) and is worth `priority` (its
// projected size, say); `cost[g]` is what group g takes on the card. Group 0 of every wanted asset comes first, by
// priority; then one more group at a time round the assets, by priority, while the budget lasts. The result can be
// below what is resident now: that is eviction.
//
// Assets may share a texture set (`set`, the same number for all who share it; NO_SET for none). `shared[g]` is what
// group g adds to that set; it is paid once, by the first of its users to keep group g, and never again by the others.
// At most `max_sets` different sets are kept at all: an asset whose set would be one too many keeps nothing.
constexpr uint32_t NO_SET = ~0u;
struct Want {
    uint32_t want = 0;
    float priority = 0;
    std::span<const uint64_t> cost;
    uint32_t set = NO_SET;
    std::span<const uint64_t> shared;
};
std::vector<uint32_t> plan(std::span<const Want> wants, uint64_t budget, uint32_t max_sets = ~0u);
// What a plan takes on the card: each asset's own costs, and each set's once, for the most groups any user keeps.
uint64_t planned_bytes(std::span<const Want> wants, std::span<const uint32_t> keep);

}  // namespace yda
