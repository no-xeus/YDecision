#pragma once
// Grass, shrubs and trees. Nothing about them is kept: each frame the card makes them again from the patches of ground being
// drawn (shaders/flora.comp) and draws them with four indirect calls (shaders/flora.vert). Which plant stands in which cell
// follows from the cell alone (shaders/flora_hash.h), so the processor can find the same trees later, for collision or for
// remembering one that was cut down.
#include "gpu.h"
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
    };
    static_assert(sizeof(Patch) == 48);
    static constexpr uint32_t MOST = 2048;   // patches with plants in one frame
    static constexpr double RANGE = 1300;    // metres; further off the ground shows the colour of woods

    Flora(Gpu& gpu, VkPipelineLayout layout);
    ~Flora();
    // Before the frame's commands: where the shaders find this frame's plants, 0 for none.
    VkDeviceAddress prepare(const std::vector<Patch>& patches);
    void make(VkCommandBuffer cmd) const;    // the compute pass, and a barrier before the plants are drawn
    void draw(VkCommandBuffer cmd) const;    // with the pipeline for plants bound
    uint32_t patches() const { return count_; }

private:
    struct Head {                        // as FloraBlock
        uint32_t draws[4][4];
        VkDeviceAddress plants;
        uint32_t count, spare;
    };
    static_assert(sizeof(Head) == 80);
    Gpu& gpu_;
    VkPipeline make_ = VK_NULL_HANDLE;
    Buffer block_[Gpu::FRAMES], plants_[Gpu::FRAMES];
    uint32_t count_ = 0;
};
