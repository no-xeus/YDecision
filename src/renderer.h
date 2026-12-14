#pragma once
// Draws the world as a camera sees it: ground, then sky, then the curve from light to screen colours.
#include "camera.h"
#include "gpu.h"
#include "terrain.h"

class Renderer {
public:
    Renderer(Gpu& gpu, const World& world);
    ~Renderer();

    // Draws one frame; `overlay` records on top of the finished picture. False when there was nothing to draw to.
    template <class F> bool draw(const Camera& cam, F&& overlay) {
        VkCommandBuffer cmd = start(cam);
        if (!cmd) return false;
        overlay(cmd);
        finish(cmd);
        return true;
    }

    float exposure = 1.7f;
    struct Stats {
        size_t patches = 0, missing = 0, resident = 0, uploaded = 0;
    } stats;

private:
    VkCommandBuffer start(const Camera& cam);
    void finish(VkCommandBuffer cmd);
    void resize();
    VkPipeline pipeline(VkShaderModule vert, VkShaderModule frag, VkFormat color, bool scene, VkCompareOp depth, bool write);

    static constexpr size_t UPLOADS = 64;         // patches handed over in one frame
    static constexpr VkFormat HDR = VK_FORMAT_R16G16B16A16_SFLOAT, DEPTH = VK_FORMAT_D32_SFLOAT;
    static constexpr VkSampleCountFlagBits SAMPLES = VK_SAMPLE_COUNT_4_BIT;

    Gpu& gpu_;
    const World& world_;
    terrain::Streamer streamer_;
    Buffer vertices_, index_;
    Buffer staging_[Gpu::FRAMES], patches_[Gpu::FRAMES];
    uint32_t index_count_ = 0;
    Image color_, resolved_, depth_;
    uint32_t generation_ = UINT32_MAX;
    VkFormat post_format_ = VK_FORMAT_UNDEFINED;
    VkDescriptorSetLayout set_layout_;
    VkDescriptorPool pool_;
    VkDescriptorSet set_;
    VkSampler sampler_;
    VkPipelineLayout layout_;
    VkShaderModule terrain_vert_, terrain_frag_, full_vert_, sky_frag_, post_frag_;
    VkPipeline terrain_pipe_, sky_pipe_, post_pipe_ = VK_NULL_HANDLE;
};
