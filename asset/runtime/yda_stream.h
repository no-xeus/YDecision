// What a streamer of .yda assets needs besides the reader, without a graphics API: background reads of file ranges, an
// allocator for device memory ranges, the choice of how many groups each asset may keep inside a budget, and how fine
// an asset must be at a distance. src/assets.cpp puts these on the card; asset/tests/stream_test.cpp checks them alone.
#pragma once
#include "yda.h"
#include <atomic>
#include <condition_variable>
#include <deque>
#include <map>
#include <mutex>
#include <thread>

namespace yda {

// A number of the metadata, found without a JSON library: `key` inside the object `object` ("" for the top level).
std::optional<double> meta_number(std::string_view json, std::string_view object, std::string_view key);
std::string meta_string(std::string_view json, std::string_view object, std::string_view key);
// The values of `field` in each object of the array `array`, in order: meta_numbers(m, "lods", "error_m").
std::vector<double> meta_numbers(std::string_view json, std::string_view array, std::string_view field);

// What the runtime keeps of an asset's metadata.
struct Facts {
    std::string id, mode;              // mode: atlas or trim
    double density = 0;                // texels per metre at mip 0
    double cull_m = 0;                 // under 4 pixels from here (1080p, 60 degrees)
    std::vector<double> error_m;       // per LOD, finest first
    std::vector<uint64_t> group_bytes; // payload bytes each group puts on the card: meshes and texture levels
    uint32_t lods = 0, groups = 0, mips[3] = {};
    uint32_t width = 0;                // of the albedo's level 0
};
Facts facts(const Asset& a);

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

    // Larger priorities are read first. Returns a ticket that comes back with the bytes.
    uint64_t read(std::string path, uint64_t offset, uint64_t size, float priority = 0);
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
    struct Job { uint64_t ticket; std::string path; uint64_t offset, size; float priority; double asked; };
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
    size_t pieces() const { return free_.size(); }

private:
    uint64_t size_, used_ = 0;
    std::map<uint64_t, uint64_t> free_;   // offset -> length
    std::map<uint64_t, uint64_t> taken_;  // offset -> length, to refuse a wrong give
};

// How many groups each asset may keep. Each wants `want` groups (0: not needed at all) and is worth `priority` (its
// projected size, say); `cost[g]` is what group g takes on the card. Group 0 of every wanted asset comes first, by
// priority; then one more group at a time round the assets, by priority, while the budget lasts. The result can be
// below what is resident now: that is eviction.
struct Want {
    uint32_t want = 0;
    float priority = 0;
    std::span<const uint64_t> cost;
};
std::vector<uint32_t> plan(std::span<const Want> wants, uint64_t budget);

}  // namespace yda
