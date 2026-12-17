#pragma once
// Pictures on physical surfaces: a ship's multifunction displays and head-up combiner (craft/panel.h displays), drawn as
// emissive quads where the definition puts them, in the world, so the pilot's eye, the chase camera and every other view
// see the same screen. The pictures are painted on the CPU (src/cockpit_displays.h) and copied into one atlas of 512 x
// 512 tiles when they change. A screen covers what is behind it; a combiner only adds its light (premultiplied, alpha 0).
// Not ImGui: these are part of the scene, depth tested, and lit pages dim by the screen's brightness.
#include "camera.h"
#include "gpu.h"

#include <cstdint>
#include <span>
#include <vector>

struct ScreenView {
    const uint32_t* px = nullptr;       // RGBA8 sRGB, row 0 at the top; null or blank: not drawn
    int w = 0, h = 0;                   // at most TILE each
    uint64_t version = 0;               // copied again only when it changes
    glm::dvec3 centre{0}, right{0}, up{0};   // world, half extents (right: towards +u, up: towards row 0)
    bool combiner = false;              // adds light only (head-up)
    float brightness = 1;               // its light, in the scene's units (1: a white page lit like sunlit paper)
};

class Screens {
public:
    static constexpr uint32_t TILE = 512, ACROSS = 4, DOWN = 2, MOST = ACROSS * DOWN;
    Screens(Gpu& gpu, std::span<const VkDescriptorSetLayout> scene_sets, uint32_t push_bytes, VkShaderStageFlags push_stages);
    ~Screens();
    Screens(const Screens&) = delete;
    Screens& operator=(const Screens&) = delete;

    // Before the frame's drawing: copies what changed and lays out this frame's quads.
    void update(VkCommandBuffer cmd, std::span<const ScreenView> views, const Camera& cam);
    void draw(VkCommandBuffer cmd, VkPipeline pipe) const;   // inside the scene's rendering
    VkPipelineLayout layout = VK_NULL_HANDLE;
    struct Stats { uint32_t drawn = 0, uploaded = 0; } stats;

private:
    Gpu& gpu_;
    VkDescriptorSetLayout set_layout_ = VK_NULL_HANDLE;
    VkDescriptorPool pool_ = VK_NULL_HANDLE;
    VkDescriptorSet sets_[Gpu::FRAMES]{};
    VkSampler sampler_ = VK_NULL_HANDLE;
    Image atlas_;
    bool fresh_ = true;                 // the atlas still in its first layout
    Buffer staging_[Gpu::FRAMES], quads_[Gpu::FRAMES];
    struct Tile { const uint32_t* px = nullptr; uint64_t version = ~0ull; };
    Tile tiles_[MOST];
    uint32_t drawn_ = 0;
    int drawn_frame_ = 0;
};
