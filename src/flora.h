#pragma once
// Grass, shrubs and trees. Nothing about them is kept: each frame the card makes them again from the patches of ground being
// drawn (shaders/flora.comp) and draws them with five indirect calls (shaders/flora.vert). Which plant stands in which cell
// follows from the cell alone (shaders/flora_hash.h), so the processor can find the same trees later, for collision or for
// remembering one that was cut down.
#include "gpu.h"
#include "clearing.h"
#include <span>
#include "ecology.h"
#include "../shaders/flora_hash.h"
#include <glm/glm.hpp>
#include <vector>

class Flora {
public:
    struct Patch {                       // as FloraPatch in shaders/common.glsl
        glm::vec3 offset;
        float morph_from;
        glm::vec3 centre;
        float morph_to;
        uint32_t first, face_level, x, y;
        float productivity;
        uint32_t weather;   // soil wetness and snow, six and five bits. Bits 16..23 hold the woody bank cutoff
    };
    static_assert(sizeof(Patch) == 56);
    static constexpr uint32_t MOST = 2048;   // patches with plants in one frame
    static constexpr double RANGE = 1300;    // metres; further off the ground shows the colour of woods

    Flora(Gpu& gpu, VkPipelineLayout layout);
    ~Flora();
    VkImageView grass_view() const { return grass_.view; }
    // Before the frame's commands: where the shaders find this frame's plants, 0 for none.
    VkDeviceAddress prepare(const std::vector<Patch>& patches, const Ecology* ecology,
                            std::span<const Clearing> clearings, glm::dvec3 eye);
    void make(VkCommandBuffer cmd) const;    // the compute pass, and a barrier before the plants are drawn
    void draw(VkCommandBuffer cmd) const;    // with the pipeline for plants bound
    uint32_t patches() const { return count_; }
    // Checks only (yd --craft-bench): the plants' buffer readable by the processor, and the trees the last frame made,
    // as the shader wrote them (root from the camera, tall, kind). Call with the card idle.
    static inline bool readable = false;
    bool measure=false;
    uint32_t previous=0, previous_detail=0;
    struct Drawn { glm::vec3 pos; float size; uint32_t kind; };
    std::vector<Drawn> trees() const;

private:
    struct Head {                        // as FloraBlock
        uint32_t draws[5][4];
        VkDeviceAddress plants;
        uint32_t count, edits;
        VkDeviceAddress changes, blades;
        uint32_t detail[FLORA_DETAIL];
        uint32_t clearings, reserved;
        Clearing::Projected areas[Clearing::limit];
    };
    static_assert(sizeof(Head) == 120 + FLORA_DETAIL * 4 + 48 * Clearing::limit && sizeof(Ecology::Edit) == 16);
    Gpu& gpu_;
    Image grass_;
    Buffer blades_;
    VkPipeline make_ = VK_NULL_HANDLE;
    Buffer block_[Gpu::FRAMES], plants_[Gpu::FRAMES];
    Buffer changes_[Gpu::FRAMES];
    size_t capacity_[Gpu::FRAMES]{};
    uint32_t count_ = 0;
    bool submitted_[Gpu::FRAMES]{};
    int last_ = 0;
};
