#pragma once
// The ground of a body as six quadtrees of square patches. A patch near the camera is replaced by four of half the size.
// Patches are made by worker threads; until all four are there the larger one stays, so there are never holes.
#include "world.h"
#include <atomic>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <unordered_set>

namespace terrain {

constexpr int N = 64;                                       // squares along a patch
constexpr int VERTS = (N + 1) * (N + 1) + 4 * (N + 1);      // with a skirt that hides gaps while loading
constexpr double DETAIL = 2.6;                              // split when nearer than this many patch lengths
constexpr double MORPH_FROM = 0.85;                         // share of that distance where changing over begins
// A larger patch must not yet change where it touches a smaller one, or they gap. A patch is at most 1.5 lengths across.
static_assert(2 * MORPH_FROM * DETAIL > DETAIL + 1.5);
constexpr uint32_t SLOTS = 4096;                            // patches kept, about 735 MB on the graphics card

struct Key {
    uint8_t body = 0, face = 0, level = 0;
    uint32_t x = 0, y = 0;
    uint64_t id() const { return uint64_t(body) << 56 | uint64_t(face) << 53 | uint64_t(level) << 48 | uint64_t(x) << 24 | y; }
    Key child(int i) const { return {body, face, uint8_t(level + 1), x * 2 + (i & 1), y * 2 + (i >> 1)}; }
};

// Laid out as the shader reads it.
struct Vertex {
    glm::vec3 pos;         // from the patch's centre
    float height;
    glm::vec3 morph;       // to the place this vertex has on the parent patch
    uint32_t normal, parent_normal;
    // What covers the ground, here and at its place on the parent patch, 16 bits each: biome a, biome b, share of b in
    // sixteenths of a half, moisture in sixteenths. See pack_surface and shaders/terrain.vert.
    uint32_t surface;
};
static_assert(sizeof(Vertex) == 40);
uint32_t pack_surface(const Biomes& b, double moisture);

struct Mesh {
    bool channel = false;
    Key key;
    std::vector<Vertex> verts;
    glm::dvec3 centre;     // from the body's centre; vertices count from here
    double reach;          // radius of the sphere around centre that holds the patch
};

glm::dvec3 direction(int face, double u, double v);         // u, v in -1..1
Key under(int body, const glm::dvec3& dir, int level);   // the patch that holds a direction
double range(const Body& b, int level);                     // a patch of this level splits when nearer than this
int max_level(const Body& b);
Mesh build(const Body& b, Key key);
// Surface only. The renderer appends its skirts after this exact sequence.
template<class Emit> void surface_triangles(Emit emit) {
    for (uint32_t j=0;j<N;++j) for (uint32_t i=0;i<N;++i) {
        const uint32_t a=j*(N+1)+i;
        emit(a,a+1,a+N+2);
        emit(a,a+N+2,a+N+1);
    }
}
std::vector<uint16_t> indices();

struct Draw {
    uint32_t slot;
    Key key;
    glm::dvec3 centre;
    bool channel;
};

struct View {
    glm::dvec3 pos;                // world
    glm::dvec3 planes[4];          // inward normals of the sides of the picture, through the camera
};

class Streamer {
public:
    Streamer(const World& world, uint32_t slots, int threads = 0);
    ~Streamer();

    // Finished patches to hand to the graphics card before drawing, each with its slot.
    std::vector<std::pair<uint32_t, Mesh>> collect(size_t most);
    // Patches to draw now. Also decides what the workers do next.
    std::vector<Draw> select(const View& view);
    size_t missing() const { return missing_; }   // patches this view still waits for
    size_t resident() const { return nodes_.size(); }
    size_t staging_limit() const { return staging_limit_; }
    size_t staging_count() { std::lock_guard l(lock_); return busy_.size(); }

private:
    struct Node {
        Key key;
        uint32_t slot;
        glm::dvec3 centre;
        double reach;
        uint64_t used;
        bool channel;
    };
    struct Wish {
        double order;   // smaller first
        Key key;
    };
    void work();
    void visit(Node& n, const View& view, const glm::dvec3& local, std::vector<Draw>& out);
    bool free_some();

    const World& source_;
    World world_; // worker snapshots are taken under lock_
    std::unordered_set<uint64_t> dirty_;
    std::unordered_map<uint64_t, Node> nodes_;
    std::vector<uint32_t> free_;
    std::vector<Wish> wishes_;
    glm::dvec3 last_eye_{0}, ahead_{0};
    double lead_ = 0;
    uint64_t frame_ = 0;
    size_t missing_ = 0;

    // An offline bake switch retires old slots for the same grace period as eviction.
    struct Retired { uint32_t slot; uint64_t frame; };
    std::deque<Retired> retired_;
    const size_t staging_limit_;
    uint64_t generation_ = 0;
    std::mutex lock_;
    std::condition_variable wake_;
    std::vector<Wish> queue_;                  // most urgent last
    std::unordered_set<uint64_t> busy_;        // being made, or made and not collected
    std::deque<Mesh> done_;
    bool stop_ = false;
    std::vector<std::thread> threads_;
};

}   // namespace terrain
