#pragma once
// Draws the world as a camera sees it: ground, then sky, then the curve from light to screen colours.
#include "assets.h"
#include "camera.h"
#include "gpu.h"
#include "flora.h"
#include "hull.h"
#include "portrait.h"
#include "sim.h"
#include "sky.h"
#include "suit.h"
#include "terrain.h"

struct Scene {
    Camera cam;
    std::vector<Thing> things;
    const Person* person = nullptr;   // keeps the light of the sky from what is close
    std::vector<Thing> flames;        // of the ship
    ShipState ship;                   // mass 0: there is none
    std::vector<Thing> extra;         // the gun in one's hand and its beam: no shadows
    const Pose* body = nullptr;       // of the person
    std::vector<const Pose*> residents;
    const Site* site = nullptr;
    Studio studio{};
    const Ecology* ecology = nullptr;
    glm::dvec3 star{0};  // apparent light position in the static body frame
    std::vector<Clearing> trial_clearings;
    std::vector<Prop> props;          // assets placed in the world; their shadow boxes come among the things, as Proxy
};

class Renderer {
public:
    Renderer(Gpu& gpu, const World& world);
    ~Renderer();

    // Draws one frame; `overlay` records on top of the finished picture. False when there was nothing to draw to.
    template <class F> bool draw(const Scene& scene, F&& overlay) {
        VkCommandBuffer cmd = start(scene);
        if (!cmd) return false;
        overlay(cmd);
        finish(cmd);
        return true;
    }

    const Suit& character() const { return suit_; }
    const Portrait& portrait() const { return portrait_; }
    Assets& assets() { return assets_; }
    CameraGrade grade;
    float exposure = 1;                  // on top of what the eye does by itself
    uint32_t overlay = 0;                // F2: 0 none, 1 biomes, 2 moisture and trees, 3 detail against pixel size
    void replay_time(double seconds) { sky_.replay_time=seconds; }
    void hurry() { sky_.at_once = true; }   // for single pictures
    // Checks only (Flora::readable before the renderer is made): the trees the last frame drew, world, with tall and kind.
    struct DrawnTree { glm::dvec3 root; double size; uint32_t kind; };
    std::vector<DrawnTree> trees_drawn();
    size_t upload_budget=64;
    double pixel_budget=.85;
    void measure_geometry() { flora_.measure=true; }
    struct Stats {
        double build_ms=0, latency_ms=0, staging_ms=0, admitted_ms=0;
        uint32_t stones=0,stone_calls=0;
        size_t pending=0, plants=0, grass_detail=0, splits=0, merges=0;
        size_t patches = 0, missing = 0, resident = 0, uploaded = 0, flora_patches = 0;
    } stats;

private:
    VkCommandBuffer start(const Scene& scene);
    struct Shown {
        std::vector<uint32_t> kinds;   // as they lie in the buffer
        uint32_t shades, clear_first = 0;   // what one sees through comes last
    };
    Shown put_things(const Scene& scene, void* out) const;
    void finish(VkCommandBuffer cmd);
    void resize();
    enum class Over { None, Dim, Pane, Keep };   // how a picture is laid over what is there
    VkPipeline pipeline(VkShaderModule vert, VkShaderModule frag, VkFormat color, bool scene, VkCompareOp depth, bool write, Over over = Over::None, int part = 0, bool thin = false, bool wire = false, VkPipelineLayout layout = VK_NULL_HANDLE);

    static constexpr size_t UPLOADS = 64;         // patches handed over in one frame
    static constexpr VkFormat HDR = VK_FORMAT_R16G16B16A16_SFLOAT, DEPTH = VK_FORMAT_D32_SFLOAT;
    static constexpr VkSampleCountFlagBits SAMPLES = VK_SAMPLE_COUNT_4_BIT;

    Gpu& gpu_;
    const World& world_;
    terrain::Streamer streamer_;
    std::unordered_set<uint64_t> last_draws_;
    Sky sky_;
    Flora flora_;
    glm::dvec3 last_eye_{0};
    Stones stones_;
    Hull hull_;
    Suit suit_;
    Portrait portrait_;
    Portrait::Pipes head_{};
    Assets assets_;
    VkShaderModule asset_vert_, asset_frag_;
    VkPipeline asset_closed_, asset_open_, asset_shade_;
    VkShaderModule face_vert_, face_frag_, eye_vert_, eye_frag_, hair_vert_, hair_frag_;
    Buffer vertices_, index_;
    Buffer staging_[Gpu::FRAMES], patches_[Gpu::FRAMES], things_[Gpu::FRAMES];
    uint32_t index_count_ = 0;
    Image color_, resolved_, depth_, seen_depth_;
    uint32_t generation_ = UINT32_MAX;
    VkFormat post_format_ = VK_FORMAT_UNDEFINED;
    VkShaderModule terrain_vert_, terrain_frag_, full_vert_, water_frag_, sky_frag_, stone_vert_, stone_frag_, clouds_frag_, post_frag_, thing_vert_, thing_frag_, ship_vert_, ship_frag_, suit_vert_, suit_frag_;
    VkShaderModule flora_vert_, flora_frag_;
    VkPipeline flora_pipe_;
    VkPipeline terrain_pipe_, thing_pipe_, clear_pipe_, water_pipe_, sky_pipe_, ship_pipe_, shade_pipe_, glass_pipe_, suit_pipe_, suit_shade_pipe_, stone_pipe_, clouds_pipe_, post_pipe_ = VK_NULL_HANDLE;
};
