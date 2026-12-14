#pragma once
// The picture of the person: the mesh that models/suit.py makes, bent the way `Figure` says, and its shadow.
#include "camera.h"
#include "figure.h"
#include "gpu.h"

class Suit {
public:
    explicit Suit(Gpu& gpu);
    ~Suit();

    // Returns where the shaders find what belongs to this frame. self: place of the person among the things, or -1.
    VkDeviceAddress update(const Pose* pose, const Camera& cam, int self);
    void shade(VkCommandBuffer cmd, VkPipeline p);   // draws the shadow map
    void draw(VkCommandBuffer cmd) const;            // with its pipeline bound

    static constexpr uint32_t MAP = 1024;
    Image map;                                       // seen from the sun, larger is nearer to it

private:
    enum Piece { Body, Helmet, Pack, PIECES };
    void draw(VkCommandBuffer cmd, bool helmet) const;
    Gpu& gpu_;
    Buffer vertices_, index_, frames_[Gpu::FRAMES];
    uint32_t first_[PIECES], count_[PIECES];
    std::array<glm::mat4, BONES> from_rest_;
    bool shown_ = false, own_ = false, pack_ = true;
};
