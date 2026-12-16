#pragma once
// Assets made by the authoring tools (.yda, see Documentation/AssetAuthoring.md) on the card: read in groups from coarse
// to fine on threads of their own, kept within a budget of device memory, drawn instanced with the LOD each needs.
//
// A frame: update() takes what the readers have finished, decides what each asset may keep, records the copies into the
// frame's own commands (nothing waits for the card), and lays out this frame's instances and indirect draws. draw() then
// draws them inside the scene pass. Positions reach the card from the camera, worked out in doubles here.
#include "camera.h"
#include "gpu.h"
#include "yda_stream.h"
#include <array>
#include <memory>
#include <unordered_map>

struct Prop {                       // an asset placed in the world
    uint32_t asset = 0;             // from Assets::add
    uint32_t id = 0;                // stable while it exists: its LOD fades are kept by it
    glm::dvec3 pos{0};              // of its pivot, world
    glm::dquat rot{1, 0, 0, 0};
    float scale = 1;
};

class Assets {
public:
    Assets(Gpu& gpu, std::span<const VkDescriptorSetLayout> scene_sets, uint32_t push_bytes, VkShaderStageFlags push_stages);
    ~Assets();

    // A file to draw from. Its first group is read at once in the background; nothing waits. Same path, same number.
    uint32_t add(const std::string& path);
    const yda::Facts* facts(uint32_t asset) const;   // once its first group is read
    const yda::Header* header(uint32_t asset) const;
    bool ready(uint32_t asset) const;                // drawable
    uint32_t resident(uint32_t asset) const;         // groups on the card
    std::string error(uint32_t asset) const;         // why it cannot be drawn, if it cannot
    std::pair<double, double> latency(uint32_t asset) const;   // ms from add() to drawable, and to every group; 0 not yet

    // Before the scene pass, with the frame's commands. The screen and the camera's field of view set what is needed.
    // `shades`: where each prop's shadow box is among the things that throw shadows, so it does not shade itself.
    void update(VkCommandBuffer cmd, std::span<const Prop> props, const Camera& cam, VkExtent2D screen, const std::unordered_map<uint32_t, int>& shades);
    // Inside the scene pass: closed and open (kit) pipelines, both made with `layout`.
    void draw(VkCommandBuffer cmd, VkPipeline closed, VkPipeline open) const;

    VkPipelineLayout layout = VK_NULL_HANDLE;        // the scene's sets, then set 2: textures and this frame's data
    uint64_t budget = 512ull << 20;                  // device bytes for meshes and textures
    uint64_t upload_per_frame = 24ull << 20;         // bytes copied to the card in one frame at most
    uint32_t mode = 0;                               // 0 lit, 1 albedo, 2 normals, 3 LOD, 4 material ranges, 5 texture level, 6 as the CPU preview
    int preview_level = -1;                          // mode 6: the texture level the CPU preview samples, -1 any
    static constexpr uint32_t MODES = 7;

    struct Stats {
        size_t assets = 0, props = 0, visible = 0, culled = 0, fading = 0;
        size_t draws = 0, calls = 0, triangles = 0;  // indirect draws, vkCmd draw calls, triangles drawn
        uint64_t resident = 0, wanted = 0;           // bytes on the card, and what the assets in view would take
        uint64_t uploaded = 0, read = 0;             // bytes this frame; bytes read from files ever
        size_t reading = 0, waiting = 0, evicted = 0, refused = 0;   // groups in flight, ready to copy, evicted ever, damaged ever
        double cpu_ms = 0;                           // of update()
        double first_ms = 0, full_ms = 0;            // latest asset: from add to drawable, and to all groups it wants
        uint64_t images = 0, arena_vertices = 0, arena_indices = 0;  // texture bytes, arena bytes in use
    } stats;

private:
    struct Mesh {
        bool on = false;
        uint64_t vbytes = 0, ibytes = 0, voff = 0, ioff = 0, roff = 0;
        uint32_t indices = 0, ranges = 0, triangles = 0;
    };
    struct Textures;                                 // one albedo, normal and ORM, shared by assets with the same sheets
    struct Entry {
        std::string path;
        enum class State { Head, Open, Bad } state = State::Head;
        std::string error;
        std::vector<uint8_t> head;                   // group 0, kept: header, table, metadata, collision
        std::optional<yda::Asset> file;
        yda::Facts facts;
        bool open_sided = false;                     // kit pieces are sheets, seen from both sides
        std::array<Mesh, yda::limit::LODS> meshes{};
        std::shared_ptr<Textures> textures;
        uint32_t resident = 0, target = 0, want = 0;
        float priority = 0;
        double nearest = 1e30, want_since = 0, last_seen = -1e9;
        uint64_t ticket = 0;                         // a read in flight, 0 for none
        uint32_t reading = 0;                        // its group
        std::vector<uint8_t> arrived;                // a whole group, waiting to be copied
        uint32_t arrived_group = 0;
        double asked = 0, first_at = 0, full_at = 0;
        uint64_t mesh_cost[yda::limit::LODS] = {}, texture_cost[yda::limit::LODS] = {};
    };
    struct Fade { uint32_t lod = 0, from = 0; double since = -1e9, seen = 0; };
    struct Retired { uint64_t frame; Image image; uint64_t voff, vbytes, ioff, ibytes, roff, rcount; };

    void receive();
    void open_head(Entry& e, std::vector<uint8_t> bytes);
    bool upload(VkCommandBuffer cmd, Entry& e, uint32_t group, std::span<const uint8_t> bytes, uint64_t base, uint64_t& staged);
    void evict(Entry& e, uint32_t keep);
    void shrink_textures(VkCommandBuffer cmd, Textures& t);
    void retire(const Image& i);
    void free_mesh(Mesh& m);
    void write_slots();

    Gpu& gpu_;
    yda::Reader reader_{2};
    std::vector<Entry> entries_;
    std::unordered_map<std::string, uint32_t> by_path_;
    std::vector<std::weak_ptr<Textures>> sheets_;
    std::unordered_map<uint32_t, Fade> fades_;
    std::vector<Retired> retired_;
    std::vector<uint32_t> free_sets_;                // texture set slots: three descriptors each
    uint64_t frame_ = 0;
    double now_ = 0;

    VkDescriptorSetLayout set_layout_ = VK_NULL_HANDLE;
    VkDescriptorPool pool_ = VK_NULL_HANDLE;
    VkDescriptorSet sets_[Gpu::FRAMES]{};
    VkSampler sampler_ = VK_NULL_HANDLE;
    std::vector<VkImageView> slot_views_;            // what each texture descriptor should show
    std::vector<VkImageView> written_[Gpu::FRAMES];  // and what each frame's set shows
    Image blank_[1];                                 // what an empty slot shows

    Buffer vertices_, indices_, ranges_;
    yda::Arena vertex_arena_, index_arena_, range_arena_;
    Buffer staging_[Gpu::FRAMES], instances_[Gpu::FRAMES], commands_[Gpu::FRAMES], frame_data_[Gpu::FRAMES];
    uint32_t closed_draws_ = 0, open_draws_ = 0;
    int drawn_frame_ = 0;
};
