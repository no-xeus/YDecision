#pragma once
// Draws the world as a camera sees it: ground, then sky, then the curve from light to screen colours.
#include "camera.h"
#include "gpu.h"
#include "sim.h"
#include "sky.h"
#include "terrain.h"

struct Scene {
    Camera cam;
    std::vector<Thing> things;
    const Person* person = nullptr;   // only throws a shadow so far
    std::vector<Thing> ship;          // as Sim::ship_parts gives them
    ShipState at;                     // and where it is
    std::vector<Thing> extra;         // the gun in one's hand and its beam: no shadows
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

    float exposure = 1;                  // on top of what the eye does by itself
    void hurry() { sky_.at_once = true; }   // for single pictures
    struct Stats {
        size_t patches = 0, missing = 0, resident = 0, uploaded = 0;
    } stats;

private:
    VkCommandBuffer start(const Scene& scene);
    struct Shown {
        std::vector<uint32_t> kinds;   // as they lie in the buffer
        uint32_t shades, hull_first = 0, hull_count = 0, clear_first = 0;   // what one sees through comes last
    };
    Shown put_things(const Scene& scene, void* out) const;
    void finish(VkCommandBuffer cmd);
    void resize();
    enum class Over { None, Dim, Keep };   // how a picture is laid over what is there
    VkPipeline pipeline(VkShaderModule vert, VkShaderModule frag, VkFormat color, bool scene, VkCompareOp depth, bool write, Over over = Over::None);

    static constexpr size_t UPLOADS = 64;         // patches handed over in one frame
    static constexpr VkFormat HDR = VK_FORMAT_R16G16B16A16_SFLOAT, DEPTH = VK_FORMAT_D32_SFLOAT;
    static constexpr VkSampleCountFlagBits SAMPLES = VK_SAMPLE_COUNT_4_BIT;

    Gpu& gpu_;
    const World& world_;
    terrain::Streamer streamer_;
    Sky sky_;
    Stones stones_;
    Buffer vertices_, index_;
    Buffer staging_[Gpu::FRAMES], patches_[Gpu::FRAMES], things_[Gpu::FRAMES];
    uint32_t index_count_ = 0;
    Image color_, resolved_, depth_, seen_depth_;
    uint32_t generation_ = UINT32_MAX;
    VkFormat post_format_ = VK_FORMAT_UNDEFINED;
    VkShaderModule terrain_vert_, terrain_frag_, full_vert_, sky_frag_, stone_vert_, stone_frag_, clouds_frag_, post_frag_, thing_vert_, thing_frag_;
    VkPipeline terrain_pipe_, thing_pipe_, clear_pipe_, sky_pipe_, stone_pipe_, clouds_pipe_, post_pipe_ = VK_NULL_HANDLE;
};
