#include "suit.h"
#include "hull.h"
#include <cstring>
#include <stdexcept>

using glm::dvec3;
using glm::mat4;
using glm::vec3;
using glm::vec4;

// As in shaders/common.glsl.
struct SuitData {
    VkDeviceAddress vertices;
    vec3 at;
    float near_arms;
    vec4 rot;
    vec3 across, along, sun, middle;
    float reach;
    int32_t self;
    uint32_t shown;
    float bend[8];
    glm::mat4x3 bone[BONES];
};
static_assert(sizeof(SuitData) == 136 + BONES * 48);
constexpr VkDeviceSize VERTEX = 32;

Suit::Suit(Gpu& gpu) : gpu_(gpu) {
    const auto f = suit_file();
    uint32_t head[4] = {};
    if (f.size() > 16) memcpy(head, f.data(), sizeof head);
    const size_t bones = 16 + PIECES * 8, start = bones + BONES * 28 + 24;
    if (head[0] != 0x54495553 || head[1] != PIECES || f.size() != start + head[2] * VERTEX + head[3] * 4) throw std::runtime_error("models/suit.mesh does not fit this program");
    for (uint32_t i = 0; i < PIECES; ++i) {
        uint32_t h[2];
        memcpy(h, f.data() + 16 + i * 8, 8);
        first_[i] = h[0], count_[i] = h[1];
    }
    for (size_t b = 0; b < BONES; ++b) {
        float v[7];
        memcpy(v, f.data() + bones + b * 28, 28);
        from_rest_[b] = glm::inverse(glm::translate(mat4(1), vec3(v[0], v[1], v[2])) * glm::mat4_cast(glm::normalize(glm::quat(v[6], v[3], v[4], v[5]))));
    }
    vertices_ = gpu.make_buffer(head[2] * VERTEX, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, true);
    index_ = gpu.make_buffer(head[3] * 4, VK_BUFFER_USAGE_INDEX_BUFFER_BIT, true);
    memcpy(vertices_.mapped, f.data() + start, head[2] * VERTEX);
    memcpy(index_.mapped, f.data() + start + head[2] * VERTEX, head[3] * 4);
    for (Buffer& b : frames_) b = gpu.make_buffer(sizeof(SuitData), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, true);
    map = gpu.make_image(Hull::DEPTH, {MAP, MAP}, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, VK_SAMPLE_COUNT_1_BIT, VK_IMAGE_ASPECT_DEPTH_BIT);
}

Suit::~Suit() {
    gpu_.drop(map);
    gpu_.drop(vertices_);
    gpu_.drop(index_);
    for (Buffer& b : frames_) gpu_.drop(b);
}

VkDeviceAddress Suit::update(const Pose* pose, const Camera& cam, int self) {
    SuitData d{};
    d.vertices = vertices_.address;
    d.self = self;
    shown_ = pose && pose->shown && glm::length(pose->at - cam.pos) < 2000;
    if (shown_) {
        own_ = pose->own, pack_ = pose->pack;
        d.shown = 1;
        d.at = vec3(pose->at - cam.pos);
        d.near_arms = pose->near_arms;
        d.rot = vec4(pose->rot.x, pose->rot.y, pose->rot.z, pose->rot.w);
        const dvec3 sun = glm::normalize(-pose->at), x = glm::normalize(glm::cross(sun, std::abs(sun.y) < 0.9 ? dvec3(0, 1, 0) : dvec3(1, 0, 0)));
        d.sun = vec3(sun);
        d.across = vec3(x);
        d.along = vec3(glm::cross(sun, x));
        d.middle = vec3(pose->at + pose->rot * dvec3(pose->bones.pos[Pelvis]) - cam.pos);
        d.reach = 1.25f;
        for (size_t i = 0; i < 8; ++i) d.bend[i] = pose->bend[i];
        for (size_t b = 0; b < BONES; ++b) d.bone[b] = glm::mat4x3(glm::translate(mat4(1), pose->bones.pos[b]) * glm::mat4_cast(pose->bones.rot[b]) * from_rest_[b]);
    }
    memcpy(frames_[gpu_.frame].mapped, &d, sizeof d);
    return frames_[gpu_.frame].address;
}

void Suit::draw(VkCommandBuffer cmd, bool helmet) const {
    if (!shown_) return;
    vkCmdBindIndexBuffer(cmd, index_.buffer, 0, VK_INDEX_TYPE_UINT32);
    for (int p : {Body, Helmet, Pack})
        if ((p != Helmet || helmet) && (p != Pack || pack_)) vkCmdDrawIndexed(cmd, count_[p], 1, first_[p], 0, 0);
}
void Suit::draw(VkCommandBuffer cmd) const { draw(cmd, !own_); }

void Suit::shade(VkCommandBuffer cmd, VkPipeline p) {
    gpu_.shadow_map(cmd, map, MAP, [&] {
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, p);
        draw(cmd, true);
    });
}
