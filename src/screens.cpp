#include "screens.h"

#include <cstring>

namespace {
struct QuadData {        // shaders/screen.vert
    glm::vec3 centre;    // from the camera
    float brightness;
    glm::vec3 right;
    uint32_t tile;
    glm::vec3 up;
    uint32_t combiner;
    glm::vec2 extent;    // share of the tile the picture covers
    glm::vec2 pad;
};
static_assert(sizeof(QuadData) == 64);
constexpr VkDeviceSize TILE_BYTES = VkDeviceSize(Screens::TILE) * Screens::TILE * 4;
}  // namespace

Screens::Screens(Gpu& gpu, std::span<const VkDescriptorSetLayout> scene_sets, uint32_t push_bytes, VkShaderStageFlags push_stages) : gpu_(gpu) {
    const VkShaderStageFlags both = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    const VkDescriptorSetLayoutBinding b[2] = {{0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
                                               {1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, both, nullptr}};
    VkDescriptorSetLayoutCreateInfo ci{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, nullptr, 0, 2, b};
    VK(vkCreateDescriptorSetLayout(gpu.device, &ci, nullptr, &set_layout_));
    std::vector<VkDescriptorSetLayout> all(scene_sets.begin(), scene_sets.end());
    all.push_back(set_layout_);
    const VkPushConstantRange range{push_stages, 0, push_bytes};
    VkPipelineLayoutCreateInfo plci{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, nullptr, 0, uint32_t(all.size()), all.data(), 1, &range};
    VK(vkCreatePipelineLayout(gpu.device, &plci, nullptr, &layout));
    const VkDescriptorPoolSize ps[] = {{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, Gpu::FRAMES}, {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, Gpu::FRAMES}};
    VkDescriptorPoolCreateInfo pci{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, nullptr, 0, Gpu::FRAMES, 2, ps};
    VK(vkCreateDescriptorPool(gpu.device, &pci, nullptr, &pool_));
    VkSamplerCreateInfo sci{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    sci.magFilter = sci.minFilter = VK_FILTER_LINEAR;
    sci.addressModeU = sci.addressModeV = sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    VK(vkCreateSampler(gpu.device, &sci, nullptr, &sampler_));
    atlas_ = gpu.make_image(VK_FORMAT_R8G8B8A8_SRGB, {TILE * ACROSS, TILE * DOWN}, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                            VK_SAMPLE_COUNT_1_BIT, VK_IMAGE_ASPECT_COLOR_BIT);
    for (int f = 0; f < Gpu::FRAMES; ++f) {
        staging_[f] = gpu.make_buffer(TILE_BYTES * MOST, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, true);
        quads_[f] = gpu.make_buffer(sizeof(QuadData) * MOST, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true);
        VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, nullptr, pool_, 1, &set_layout_};
        VK(vkAllocateDescriptorSets(gpu.device, &ai, &sets_[f]));
        const VkDescriptorImageInfo ii{sampler_, atlas_.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        const VkDescriptorBufferInfo bi{quads_[f].buffer, 0, sizeof(QuadData) * MOST};
        const VkWriteDescriptorSet w[2] = {{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, sets_[f], 0, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &ii, nullptr, nullptr},
                                           {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, sets_[f], 1, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, nullptr, &bi, nullptr}};
        vkUpdateDescriptorSets(gpu.device, 2, w, 0, nullptr);
    }
}

Screens::~Screens() {
    vkDeviceWaitIdle(gpu_.device);
    gpu_.drop(atlas_);
    for (int f = 0; f < Gpu::FRAMES; ++f) gpu_.drop(staging_[f]), gpu_.drop(quads_[f]);
    vkDestroySampler(gpu_.device, sampler_, nullptr);
    vkDestroyDescriptorPool(gpu_.device, pool_, nullptr);
    vkDestroyPipelineLayout(gpu_.device, layout, nullptr);
    vkDestroyDescriptorSetLayout(gpu_.device, set_layout_, nullptr);
}

void Screens::update(VkCommandBuffer cmd, std::span<const ScreenView> views, const Camera& cam) {
    const int f = gpu_.frame;
    stats = {};
    std::vector<VkBufferImageCopy> copies;
    auto* q = static_cast<QuadData*>(quads_[f].mapped);
    auto* staging = static_cast<uint8_t*>(staging_[f].mapped);
    uint32_t n = 0;
    for (const ScreenView& v : views) {
        if (n >= MOST) break;
        if (!v.px || v.w <= 0 || v.h <= 0 || v.w > int(TILE) || v.h > int(TILE)) continue;
        const uint32_t t = n;
        if (tiles_[t].px != v.px || tiles_[t].version != v.version) {
            std::memcpy(staging + TILE_BYTES * t, v.px, size_t(v.w) * v.h * 4);
            VkBufferImageCopy c{};
            c.bufferOffset = TILE_BYTES * t;
            c.bufferRowLength = uint32_t(v.w);
            c.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
            c.imageOffset = {int32_t((t % ACROSS) * TILE), int32_t((t / ACROSS) * TILE), 0};
            c.imageExtent = {uint32_t(v.w), uint32_t(v.h), 1};
            copies.push_back(c);
            tiles_[t] = {v.px, v.version};
        }
        q[n++] = {glm::vec3(v.centre - cam.pos), v.brightness, glm::vec3(v.right), t, glm::vec3(v.up), v.combiner ? 1u : 0u,
                  glm::vec2(float(v.w) / TILE, float(v.h) / TILE), glm::vec2(0)};
    }
    if (!copies.empty() || fresh_) {
        const VkImageLayout was = fresh_ ? VK_IMAGE_LAYOUT_UNDEFINED : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        gpu_.barrier(cmd, atlas_.image, was, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, 0,
                     VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
        if (fresh_) {   // nothing in it yet: clear, so tiles not written read as nothing
            const VkClearColorValue zero{};
            const VkImageSubresourceRange all{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
            vkCmdClearColorImage(cmd, atlas_.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &zero, 1, &all);
        }
        if (!copies.empty())
            vkCmdCopyBufferToImage(cmd, staging_[f].buffer, atlas_.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, uint32_t(copies.size()), copies.data());
        gpu_.barrier(cmd, atlas_.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_2_COPY_BIT,
                     VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
        fresh_ = false;
    }
    // A tile copied in an earlier frame came from that frame's staging; with two frames in flight it is already done.
    drawn_ = n, drawn_frame_ = f;
    stats.drawn = n, stats.uploaded = uint32_t(copies.size());
}

void Screens::draw(VkCommandBuffer cmd, VkPipeline pipe) const {
    if (!drawn_) return;
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 2, 1, &sets_[drawn_frame_], 0, nullptr);
    vkCmdDraw(cmd, 6, drawn_, 0, 0);
}
