#pragma once
// The picture of the person: the mesh that models/body.py makes, bent the way `Figure` says, and its shadow.
#include "camera.h"
#include "figure.h"
#include "gpu.h"

// Lamps for looking at people: the surroundings come from models/studio.bin, the key light from here.
struct Rig {
    const char* name;
    glm::vec3 from, color;
};
inline constexpr Rig RIGS[] = {{"studio", {-.6f, .65f, 1}, {.94f, .94f, .94f}}, {"overcast", {-.25f, 1, .45f}, {.16f, .165f, .17f}},
                               {"indoor", {.45f, 1, .55f}, {.42f, .33f, .23f}}, {"night", {-1, .55f, .25f}, {.30f, .18f, .085f}}};

struct Studio {
    int mode = 0;
    float rotation = 0;
    int rig = 0;                                     // which light, see RIGS
    bool isolated() const { return mode && mode != 9; }
};

class Suit {
public:
    explicit Suit(Gpu& gpu);
    ~Suit();

    // Returns where the shaders find what belongs to this frame. self: place of the person among the things, or -1.
    VkDeviceAddress update(const Pose* player, std::span<const Pose* const> residents, const Camera& cam, int self, VkPipelineLayout layout, uint32_t offset, glm::dvec3 star);
    void shade(VkCommandBuffer cmd, VkPipeline p, const std::function<void()>& more);   // draws the shadow map; `more` adds to it
    void draw(VkCommandBuffer cmd) const;            // with its pipeline bound
    void draw_shadow(VkCommandBuffer cmd) const { draw(cmd, true); }

    // Who is there this frame, the player first. For src/portrait.
    size_t count() const { return visible_.size(); }
    const Pose& pose(size_t i) const { return *visible_[i].pose; }
    bool bare_head(size_t i) const;                  // no helmet over the face
    VkDeviceAddress address(size_t i) const { return frames_[gpu_.frame].address + i * stride_; }
    VkPipelineLayout layout() const { return layout_; }
    uint32_t offset() const { return offset_; }

    static constexpr uint32_t MAP = 2048;
    Studio studio;
    mutable size_t calls = 0, triangles = 0;
    Buffer probe{};
    Image map;                                       // seen from the sun, larger is nearer to it

private:
    void draw(VkCommandBuffer cmd, bool head) const;
    Gpu& gpu_;
    Buffer vertices_, index_, frames_[Gpu::FRAMES];
    struct Actor {
        const Pose* pose;
        uint32_t hides;
    };
    std::vector<Actor> visible_;
    size_t capacity_[Gpu::FRAMES]{};
    size_t stride_ = 0;
    VkPipelineLayout layout_{};
    uint32_t offset_ = 0;
};
