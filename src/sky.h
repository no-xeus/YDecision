#pragma once
// What is worked out on the card beside the triangles: light in the air, shadows of mountains, clouds, and the eye that gets
// used to bright and dark. Owns the tables and pictures this needs, and the layout all shaders share.
#include "camera.h"
#include "weather.h"
#include "gpu.h"
#include "stones.h"
#include <array>

struct CameraGrade {
    float strength = .85f;
    float warmth = .18f;
    float saturation = 1.04f;
    float shadows = .38f;
};

class Sky {
public:
    Sky(Gpu& gpu, const World& world);
    ~Sky();

    // New sizes, and the finished picture and its depth, which the shaders read.
    void resize(VkImageView scene, VkImageView depth);
    void show_ship(VkImageView map) { show(12, map, smooth_); }   // its shadow, see hull.h
    void show_suit(VkImageView map) { show(13, map, smooth_); }   // the person's, see suit.h
    void show_portrait(uint32_t which, VkImageView view) { show(16 + which, view, which < 2 ? smooth_ : fine_); }   // see portrait.h
    // Before anything is drawn. Returns where the shaders find what belongs to this frame.
    VkDeviceAddress start(VkCommandBuffer cmd, const Camera& cam, float exposure, const CameraGrade& grade, const Site* site, const Stones::Seen& stones, glm::dvec3 star);
    void tables(VkCommandBuffer cmd);    // only does something the first time; needs the push constants
    void relief(VkCommandBuffer cmd);    // shadows of mountains around, a map at a time
    void clouds(VkCommandBuffer cmd);    // once the depth of what stands before them is known
    void meter(VkCommandBuffer cmd);     // after the picture is drawn
    void bind(VkCommandBuffer cmd);

    bool at_once = false;                // the eye needs no time to get used to the light
    uint32_t overlay = 0;                // debug views of the ground, see Frame.overlay in shaders/common.glsl
    const Weather::CloudMap* coverage = nullptr;
    glm::vec4 weather{0}, ocean{0}, waves{0};
    glm::vec4 rain_at{0};                // the camera in the falling rain's own frame, modulo 512 m, world axes
    glm::vec4 rain_fall{0};              // xyz: velocity of the drops, m/s, world axes; w: drop radius, m
    glm::vec4 wind{0};                   // from the camera's world axes, m/s; w gusts
    std::array<glm::vec4, 8> pushers{};  // from the camera; w radius
    VkDeviceAddress flora = 0;           // plants of this frame, see flora.h; 0: none
    struct PropShadow {                  // as Frame.props_* in shaders/common.glsl
        glm::vec3 across{0};
        float reach = 0;
        glm::vec3 along{0};
        uint32_t on = 0;
        glm::vec3 sun{0}, middle{0};
    } props;                             // the assets' shadow map this frame, see assets.h
    void show_props(VkImageView map) { show(14, map, smooth_); }
    VkPipelineLayout layout;
    std::array<VkDescriptorSetLayout, 2> set_layouts() const { return {seen_layout_, made_layout_}; }   // sets 0 and 1 of `layout`
    static constexpr VkShaderStageFlags STAGES = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT | VK_SHADER_STAGE_COMPUTE_BIT;
    static constexpr uint32_t PUSH = 240;

    static constexpr int MAPS = 6;
    static constexpr uint32_t MAP = 1024;
    struct Relief {                      // as in shaders/common.glsl
        glm::vec3 mid;
        float half_wide;
        glm::vec3 east;
        float radius;
        glm::vec3 north;
        uint32_t layer;
        glm::vec3 sun;
        uint32_t kind;
        float top;
    };

private:
    void drop_clouds();
    void plan_relief(const Camera& cam, glm::dvec3 star);
    VkPipeline compute(std::span<const uint32_t> code, int part = 0);
    void show(uint32_t binding, VkImageView view, VkSampler s, int set = -1);   // -1: in all sets
    void store(uint32_t binding, VkImageView view, int set = -1);
    void wait(VkCommandBuffer cmd);      // what was computed may be read

    Gpu& gpu_;
    const World& world_;
    VkDescriptorSetLayout seen_layout_, made_layout_;
    VkDescriptorPool pool_;
    VkDescriptorSet seen_[Gpu::FRAMES], made_[Gpu::FRAMES];
    VkSampler smooth_, repeat_, fine_;
    Buffer frames_[Gpu::FRAMES], eye_;
    std::vector<int> airy_;              // bodies with air
    std::vector<Image*> fresh_;          // not yet in their layout
    Image sun_, again_, dome_;
    Image puff_, now_, now_far_, cloud_[2], cloud_far_[2];
    VkPipeline puffs_, clouds_[2];
    Image high_, shade_;
    std::array<Relief, MAPS> maps_{};    // the good ones, finest first
    int good_ = 0, make_ = -1, spare_ = 0, map_body_ = 0;
    VkPipeline tables_[3], relief_[2], meter_;
    bool ready_ = false;
    uint32_t count_ = 0;
    double last_ = 0;
    glm::dvec3 was_at_{0};
    glm::dquat was_rot_{1, 0, 0, 0};
};
