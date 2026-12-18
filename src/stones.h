#pragma once
// Loose stones on the ground around the camera. Which stone lies where follows from the place alone, so one finds them again.
// They are only to look at, and low enough to step over.
#include "camera.h"
#include "gpu.h"

struct Site;

class Stones {
public:
    static constexpr int ACROSS = 128;       // places along each side of the square around the camera, at most one stone each
    struct Seen {                            // what the shaders need, see shaders/stones.glsl
        VkDeviceAddress at = 0;              // 0: no stones
        glm::vec3 across{0}, along{0};       // places per metre
        glm::vec2 zero{0};                   // the camera's place
    };
    Stones(Gpu& gpu, const World& world);
    ~Stones();
    Seen update(const Camera& cam, const Site* site, double snow);
    void draw(VkCommandBuffer cmd) const;    // with the pipeline for stones bound

private:
    struct Place {
        int64_t x = -1, y = -1;
        glm::dvec3 pos{0};                   // from the middle of the body
        float size = 0;
        uint32_t seed = 0;
    };
    Gpu& gpu_;
    const World& world_;
    std::vector<Place> places_;
    std::shared_ptr<const Scars> scars_;
    int body_ = -1, face_ = -1;
    Buffer buffer_[Gpu::FRAMES];
    std::vector<std::pair<uint32_t, bool>> drawn_;   // place, near
};
