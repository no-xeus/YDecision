#pragma once
// A head made from a scan instead of by rule: skin with pictures, eyes of their own, every hair a strand. models/portrait/ makes
// models/portrait.bin. It stands in for the face and hair of any Pose that asks for it; body and clothes stay with `Suit`.
#include "suit.h"

class Portrait {
public:
    explicit Portrait(Gpu& gpu);
    ~Portrait();

    // After Suit::update. Returns what the push constants need, 0 when nobody wears it.
    VkDeviceAddress update(const Suit& suit, const Camera& cam);
    struct Pipes {
        VkPipeline skin, eyes, hair;          // into the picture
        VkPipeline skin_all, eyes_all;        // into the shadow map of all people
        VkPipeline skin_near, hair_near, suit_near;   // into those of the head
        VkPipeline wire;
    };
    void shade_all(VkCommandBuffer cmd, const Pipes& p) const;   // inside the pass of Suit::shade
    void shade(VkCommandBuffer cmd, const Pipes& p, const Suit& suit) const;
    void draw(VkCommandBuffer cmd, const Pipes& p) const;        // leaves the push constants on the first person again

    static constexpr uint32_t MAP = 2048, HAIR_MAP = 1024, PICTURES = 7;
    Image head_map, hair_map;
    Image pictures[PICTURES];
    size_t bytes() const { return file_bytes_; }
    mutable size_t calls = 0, triangles = 0;
    bool suit_wire = false;                  // edges of the triangles instead of skin

private:
    void corners(VkCommandBuffer cmd, VkPipeline skin, VkPipeline eyes) const;
    void address(VkCommandBuffer cmd, VkDeviceAddress suit) const;
    struct Group {
        char name[16];
        uint32_t first, count, points, start;
    };
    struct Worn {
        VkDeviceAddress suit;
        float far;
        bool hair, own;
    };
    Gpu& gpu_;
    Buffer vertices_, indices_, eyes_, eye_indices_, strands_, points_, frames_[Gpu::FRAMES];
    uint32_t index_count_ = 0, eye_index_count_ = 0;
    std::vector<Group> groups_;
    std::vector<Worn> worn_;
    glm::vec3 low_;
    glm::vec4 balls_[2];
    float box_ = 0, morph_ = 0;
    float fewer_ = 1;
    VkDeviceAddress first_ = 0;
    VkPipelineLayout layout_{};
    uint32_t suit_at_ = 0;
    size_t file_bytes_ = 0;
};
