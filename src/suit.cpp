#include "suit.h"
#include "hull.h"
#include <cstddef>
#include <cstring>
#include <stdexcept>

using glm::dvec3;
using glm::vec3;
using glm::vec4;

// As in shaders/common.glsl; the bones follow it.
struct SuitData {
    VkDeviceAddress vertices;
    vec3 at;
    float near_arms;
    vec4 rot;
    vec3 across, along, sun, middle;
    float reach;
    int32_t self;
    uint32_t shown;
};
constexpr size_t HEAD = offsetof(SuitData, shown) + 4;   // without what C++ adds at the end
static_assert(HEAD == 100);

Suit::Suit(Gpu& gpu) : gpu_(gpu) {
    const BodyFile& f = body_file();
    vertices_ = gpu.make_buffer(f.vertices.size(), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, true);
    index_ = gpu.make_buffer(f.indices.size(), VK_BUFFER_USAGE_INDEX_BUFFER_BIT, true);
    memcpy(vertices_.mapped, f.vertices.data(), f.vertices.size());
    memcpy(index_.mapped, f.indices.data(), f.indices.size());
    const size_t bones = BONES + f.links.size() * 3;
    if (bones > 256) throw std::runtime_error("models/body.mesh has more moving parts than a vertex can name");
    for (Buffer& b : frames_) b = gpu.make_buffer(HEAD + bones * sizeof(glm::mat4x3), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, true);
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
        own_ = pose->own, wears_ = pose->wears;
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
        std::vector<glm::mat4x3> bone(pose->moved.begin(), pose->moved.end());
        memcpy(static_cast<char*>(frames_[gpu_.frame].mapped) + HEAD, bone.data(), bone.size() * sizeof bone[0]);
    }
    memcpy(frames_[gpu_.frame].mapped, &d, HEAD);
    return frames_[gpu_.frame].address;
}

void Suit::draw(VkCommandBuffer cmd, bool helmet) const {
    if (!shown_) return;
    vkCmdBindIndexBuffer(cmd, index_.buffer, 0, VK_INDEX_TYPE_UINT32);
    int number = 0;
    const std::vector<Part>& parts = body_file().parts;
    for (size_t i = 0; i < parts.size(); ++i) {
        number = i && parts[i - 1].slot == parts[i].slot ? number + 1 : 0;
        if (number == wears_[parts[i].slot] && (helmet || parts[i].slot != Helmet)) vkCmdDrawIndexed(cmd, parts[i].count, 1, parts[i].first, 0, 0);
    }
}
void Suit::draw(VkCommandBuffer cmd) const { draw(cmd, !own_); }

void Suit::shade(VkCommandBuffer cmd, VkPipeline p) {
    gpu_.shadow_map(cmd, map, MAP, [&] {
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, p);
        draw(cmd, true);
    });
}
