#include "commands.h"
#include "flora.h"
#include <algorithm>
#include <cstring>
#include <stdexcept>

asm(".section .rodata\n.balign 16\ngrass_bin:\n.incbin \"" GRASS_BIN "\"\ngrass_bin_end:\n.previous\n");
extern "C" const unsigned char grass_bin[], grass_bin_end[];

static const uint32_t FLORA_COMP[] =
#include "flora.comp.inc"
    ;

static constexpr uint32_t PLANT_BYTES = 36;   // Plant in shaders/common.glsl

Flora::Flora(Gpu& gpu, VkPipelineLayout layout) : gpu_(gpu) {
    // models/grass/pack.py stores two sets of nine root-local meshes then the BC7 atlas.
    constexpr size_t bytes = 9 * (GRASS_COARSE + GRASS_FINE) * 32;
    const size_t size = size_t(grass_bin_end - grass_bin);
    const uint32_t header[] = {0x32474459, 9, GRASS_COARSE, GRASS_FINE};
    if (size != sizeof(header) + bytes + 5592064 || memcmp(grass_bin, header, sizeof(header)))
        throw std::runtime_error("Invalid models/grass/grass.bin (check Git LFS)");
    auto data = grass_bin + sizeof(header);
    blades_ = gpu.make_buffer(bytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, true);
    memcpy(blades_.mapped, data, bytes);
    grass_ = gpu.make_picture(VK_FORMAT_BC7_SRGB_BLOCK, 2048, 7, {data + bytes, size - sizeof(header) - bytes});
    for (int i = 0; i < Gpu::FRAMES; ++i) {
        block_[i] = gpu.make_buffer(sizeof(Head) + sizeof(Patch) * MOST,
                                    VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, true);
        plants_[i] = gpu.make_buffer(VkDeviceSize(PLANT_BYTES) * FLORA_PLANTS, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, readable);
    }
    const VkShaderModule m = gpu.shader(FLORA_COMP);
    VkComputePipelineCreateInfo ci{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
    ci.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_COMPUTE_BIT, m, "main", nullptr};
    ci.layout = layout;
    VK(vkCreateComputePipelines(gpu.device, VK_NULL_HANDLE, 1, &ci, nullptr, &make_));
    vkDestroyShaderModule(gpu.device, m, nullptr);
}

Flora::~Flora() {
    vkDestroyPipeline(gpu_.device, make_, nullptr);
    gpu_.drop(grass_);
    gpu_.drop(blades_);
    for (Buffer& b : block_) gpu_.drop(b);
    for (Buffer& b : changes_) gpu_.drop(b);
    for (Buffer& b : plants_) gpu_.drop(b);
}

VkDeviceAddress Flora::prepare(const std::vector<Patch>& patches, const Ecology* ecology,
                               std::span<const Clearing> clearings, glm::dvec3 eye) {
    count_ = uint32_t(std::min<size_t>(patches.size(), MOST));
    last_ = gpu_.frame;
    // begin() has waited on this slot. Read only the coherent indirect
    // counters in survey mode, never the device-local instance array.
    previous=previous_detail=0;
    if (measure && submitted_[last_]) {
        auto head=static_cast<const Head*>(block_[last_].mapped);
        previous_detail=std::min(head->draws[4][1],FLORA_DETAIL);
        for (int k=0;k<4;++k) previous+=std::min(head->draws[k][1],FLORA_CAP[k]);
    }
    submitted_[last_]=count_!=0;
    if (!count_) return 0;
    // The card has finished with this frame's buffer: Gpu::begin waited for it.
    auto* head = static_cast<Head*>(block_[gpu_.frame].mapped);
    for (int k = 0; k < 4; ++k) {
        head->draws[k][0] = FLORA_CORNERS[k];
        head->draws[k][1] = 0;   // counted up by the compute pass
        head->draws[k][2] = 0;
        head->draws[k][3] = FLORA_BASE[k];
    }
    head->draws[4][0] = 3*GRASS_FINE;
    head->draws[4][1] = head->draws[4][2] = 0;
    head->draws[4][3] = FLORA_PLANTS;   // distinguish detail indices in flora.vert
    head->plants = plants_[gpu_.frame].address;
    head->count = count_;
    const auto edits = ecology ? ecology->edits() : std::vector<Ecology::Edit>{};
    Buffer& buffer = changes_[gpu_.frame];
    auto& capacity = capacity_[gpu_.frame];
    if (edits.size() > capacity) {
        gpu_.drop(buffer);
        capacity = std::max(edits.size(), 2 * capacity);
        buffer = gpu_.make_buffer(capacity * sizeof(Ecology::Edit),
            VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, true);
    }
    if (!edits.empty()) memcpy(buffer.mapped, edits.data(), edits.size() * sizeof(Ecology::Edit));
    head->edits = uint32_t(edits.size());
    head->changes = buffer.address;
    head->blades = blades_.address;
    if (clearings.size()>Clearing::limit) throw std::invalid_argument("flora clearing capacity");
    head->clearings=0;
    for (const auto& area:clearings)
        if (glm::length(area.centre-eye)<RANGE+64)
            head->areas[head->clearings++]=area.project(eye);
    memcpy(reinterpret_cast<char*>(head) + sizeof(Head), patches.data(), sizeof(Patch) * count_);
    return block_[gpu_.frame].address;
}

void Flora::make(VkCommandBuffer cmd) const {
    if (!count_) return;
    gpu_.mark(cmd, 1, false);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, make_);
    commands::dispatch(cmd, count_, 2, 1);
    VkMemoryBarrier2 mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER_2, nullptr, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                        VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT | VK_ACCESS_2_SHADER_STORAGE_READ_BIT,
                        VK_PIPELINE_STAGE_2_DRAW_INDIRECT_BIT | VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT,
                        VK_ACCESS_2_INDIRECT_COMMAND_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_READ_BIT};
    VkDependencyInfo d{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
    d.memoryBarrierCount = 1;
    d.pMemoryBarriers = &mb;
    vkCmdPipelineBarrier2(cmd, &d);
    gpu_.mark(cmd, 1, true);
}

void Flora::draw(VkCommandBuffer cmd) const {
    if (!count_) return;
    gpu_.mark(cmd, 2, false);
    for (uint32_t k = 0; k < 5; ++k) commands::indirect(cmd, block_[gpu_.frame].buffer, k * 16, 1, 16);
    gpu_.mark(cmd, 2, true);
}

std::vector<Flora::Drawn> Flora::trees() const {
    std::vector<Drawn> out;
    if (!readable || !count_ || !plants_[last_].mapped) return out;
    const auto* head = static_cast<const Head*>(block_[last_].mapped);
    const auto* bytes = static_cast<const char*>(plants_[last_].mapped);
    for (int k = 2; k < 4; ++k)   // trees near, far (shrubs among them)
        for (uint32_t i = 0; i < std::min(head->draws[k][1], FLORA_CAP[k]); ++i) {
            const char* p = bytes + size_t(FLORA_BASE[k] + i) * PLANT_BYTES;
            Drawn d;
            memcpy(&d.pos, p, 12), memcpy(&d.size, p + 12, 4);
            uint32_t look;
            memcpy(&look, p + 32, 4);
            d.kind = look & 15u;
            out.push_back(d);
        }
    return out;
}
