#pragma once
// The picture of the ship: the mesh that models/ship.py makes, its pieces where the simulation has them, and its shadow.
#include "camera.h"
#include "gpu.h"
#include "sim.h"

class Hull {
public:
    explicit Hull(Gpu& gpu);
    ~Hull();

    // Returns where the shaders find what belongs to this frame.
    VkDeviceAddress update(const ShipState& s, const Camera& cam, glm::dvec3 star);
    void shade(VkCommandBuffer cmd, VkPipeline p);   // draws the shadow map
    void draw(VkCommandBuffer cmd) const;            // all that is solid, with its pipeline bound
    void draw_glass(VkCommandBuffer cmd) const;

    static constexpr uint32_t MAP = 2048;
    static constexpr VkFormat DEPTH = VK_FORMAT_D32_SFLOAT;
    Image map;                                       // seen from the sun, larger is nearer to it

private:
    enum Piece { Body, Ramp, Door, Strut, Foot, Glass, PIECES };
    void draw(VkCommandBuffer cmd, Piece p, uint32_t place, uint32_t count = 1) const;
    Gpu& gpu_;
    Buffer vertices_, index_, frames_[Gpu::FRAMES];
    uint32_t first_[PIECES], count_[PIECES];
};
