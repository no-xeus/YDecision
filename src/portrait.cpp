#include "commands.h"
#include "portrait.h"
#include "hull.h"
#include "sky.h"
#include <algorithm>
#include <cstddef>
#include <cstring>
#include <stdexcept>

asm(".section .rodata\n.balign 16\nportrait_bin:\n.incbin \"" PORTRAIT_BIN "\"\nportrait_bin_end:\n.previous\n");
extern "C" const unsigned char portrait_bin[], portrait_bin_end[];

using glm::vec2;
using glm::vec3;
using glm::vec4;

// As in shaders/common.glsl.
struct PortraitData {
    VkDeviceAddress vertices, eyes, strands, points;
    vec3 low;
    float box;
    vec3 middle;
    float reach;
    vec4 ball[2];
    vec4 mood;
    vec3 hair;
    float morph;
    vec2 gaze;
    float fewer;
    uint32_t group[5][4];
};
static_assert(offsetof(PortraitData, group) == 140 && sizeof(PortraitData) == 224);
static constexpr const char* KINDS[] = {"scalp", "brow", "stubble", "fuzz", "lash"};   // as the shaders number them
constexpr size_t VERTEX = 60;

Portrait::Portrait(Gpu& gpu) : gpu_(gpu) {
    const unsigned char *p = portrait_bin, *end = portrait_bin_end;
    auto take = [&](void* to, size_t n) {
        if (size_t(end - p) < n) throw std::runtime_error("models/portrait.bin is cut short");
        memcpy(to, p, n);
        p += n;
    };
    uint32_t h[8];
    take(h, sizeof h);
    if (h[0] != 0x54525059 || (h[7] >> 16) != std::size(KINDS) || (h[7] & 65535) != PICTURES) throw std::runtime_error("models/portrait.bin does not fit this program");
    vec3 tone;
    take(&tone, sizeof tone);
    take(&low_, sizeof low_);
    take(&box_, 4);
    take(balls_, sizeof balls_);
    take(&morph_, 4);
    std::vector<Group> found(h[7] >> 16);
    take(found.data(), found.size() * sizeof(Group));
    for (const char* k : KINDS)
        for (const Group& g : found)
            if (!strncmp(g.name, k, sizeof g.name)) groups_.push_back(g);
    if (groups_.size() != std::size(KINDS)) throw std::runtime_error("models/portrait.bin lacks a kind of hair");
    uint32_t pic[PICTURES][4];
    take(pic, sizeof pic);
    auto buffer = [&](size_t n, VkBufferUsageFlags more) {
        Buffer b = gpu.make_buffer(n, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT | more, true);
        take(b.mapped, n);
        return b;
    };
    vertices_ = buffer(h[1] * VERTEX, 0);
    indices_ = buffer(h[2] * 4, VK_BUFFER_USAGE_INDEX_BUFFER_BIT);
    eyes_ = buffer(h[3] * 16, 0);
    eye_indices_ = buffer(h[4] * 4, VK_BUFFER_USAGE_INDEX_BUFFER_BIT);
    strands_ = buffer(h[5] * 8, 0);
    points_ = buffer(h[6] * 8, 0);
    index_count_ = h[2];
    eye_index_count_ = h[4];
    for (uint32_t i = 0; i < PICTURES; ++i) {
        if (size_t(end - p) < pic[i][3]) throw std::runtime_error("models/portrait.bin is cut short");
        pictures[i] = gpu.make_picture(VkFormat(pic[i][0]), pic[i][1], pic[i][2], {p, pic[i][3]});
        p += pic[i][3];
    }
    file_bytes_ = size_t(portrait_bin_end - portrait_bin);
    const VkImageUsageFlags use = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    head_map = gpu.make_image(Hull::DEPTH, {MAP, MAP}, use, VK_SAMPLE_COUNT_1_BIT, VK_IMAGE_ASPECT_DEPTH_BIT);
    hair_map = gpu.make_image(Hull::DEPTH, {HAIR_MAP, HAIR_MAP}, use, VK_SAMPLE_COUNT_1_BIT, VK_IMAGE_ASPECT_DEPTH_BIT);
    for (Buffer& b : frames_) b = gpu.make_buffer(sizeof(PortraitData), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, true);
}

Portrait::~Portrait() {
    for (Image* i : {&head_map, &hair_map}) gpu_.drop(*i);
    for (Image& i : pictures) gpu_.drop(i);
    for (Buffer* b : {&vertices_, &indices_, &eyes_, &eye_indices_, &strands_, &points_}) gpu_.drop(*b);
    for (Buffer& b : frames_) gpu_.drop(b);
}

VkDeviceAddress Portrait::update(const Suit& suit, const Camera& cam) {
    worn_.clear();
    calls = triangles = 0;
    layout_ = suit.layout();
    suit_at_ = suit.offset();
    first_ = suit.count() ? suit.address(0) : 0;
    const Pose* near = nullptr;
    float best = 1e30f;
    // The finer shadow maps, expressions and eyes are those of the nearest one.
    for (size_t i = 0; i < suit.count(); ++i) {
        const Pose& pose = suit.pose(i);
        if (!pose.scanned || !suit.bare_head(i)) continue;
        const float far = float(glm::length(pose.at + pose.rot * glm::dvec3(pose.bones.pos[Head]) - cam.pos));
        worn_.push_back({suit.address(i), far, pose.wears[Hair] >= 0, pose.own});
        if (far < best) best = far, near = &pose;
    }
    Buffer& frame = frames_[gpu_.frame];
    PortraitData d{};
    if (near) {
        d.vertices = vertices_.address, d.eyes = eyes_.address, d.strands = strands_.address, d.points = points_.address;
        d.low = low_, d.box = box_, d.morph = morph_;
        d.ball[0] = balls_[0], d.ball[1] = balls_[1];
        const vec4 head = near->moved[Head] * vec4(0, 1.685f, .045f, 1);
        d.middle = vec3(near->at - cam.pos) + glm::quat(near->rot) * vec3(head);
        d.reach = .235f;
        d.mood = near->mood;
        d.gaze = near->gaze;
        d.hair = vec3(1.35f, 1.85f, 2.6f);
        // Further away fewer and wider hairs do the same.
        const float pixel = 2 * std::tan(float(cam.fov) / 2) * best / float(gpu_.size.height);
        d.fewer = fewer_ = glm::clamp(pixel / .00045f, 1.0f, 12.0f);
        for (size_t i = 0; i < groups_.size(); ++i) d.group[i][0] = groups_[i].first, d.group[i][1] = groups_[i].points, d.group[i][2] = groups_[i].start;
    }
    memcpy(frame.mapped, &d, sizeof d);
    return frame.address;   // never 0: shaders may look at it
}

void Portrait::address(VkCommandBuffer cmd, VkDeviceAddress suit) const { vkCmdPushConstants(cmd, layout_, Sky::STAGES, suit_at_, sizeof suit, &suit); }

void Portrait::corners(VkCommandBuffer cmd, VkPipeline skin, VkPipeline eyes) const {
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, skin);
    vkCmdBindIndexBuffer(cmd, indices_.buffer, 0, VK_INDEX_TYPE_UINT32);
    commands::indexed(cmd, index_count_, 1, 0, 0, 0);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, eyes);
    vkCmdBindIndexBuffer(cmd, eye_indices_.buffer, 0, VK_INDEX_TYPE_UINT32);
    for (uint32_t k = 0; k < 2; ++k) commands::indexed(cmd, eye_index_count_ / 2, 1, k * eye_index_count_ / 2, 0, k);
}

void Portrait::shade_all(VkCommandBuffer cmd, const Pipes& p) const {
    for (const Worn& w : worn_) {
        address(cmd, w.suit);
        corners(cmd, p.skin_all, p.eyes_all);
    }
}

void Portrait::shade(VkCommandBuffer cmd, const Pipes& p, const Suit& suit) const {
    const Worn* near = nullptr;
    for (const Worn& w : worn_)
        if (!near || w.far < near->far) near = &w;
    gpu_.shadow_map(cmd, head_map, MAP, [&] {
        if (!near) return;
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, p.suit_near);
        suit.draw_shadow(cmd);
        address(cmd, near->suit);
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, p.skin_near);
        vkCmdBindIndexBuffer(cmd, indices_.buffer, 0, VK_INDEX_TYPE_UINT32);
        commands::indexed(cmd, index_count_, 1, 0, 0, 0);
    });
    gpu_.shadow_map(cmd, hair_map, HAIR_MAP, [&] {
        if (!near || !near->hair) return;
        address(cmd, near->suit);
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, p.hair_near);
        const Group& g = groups_[0];
        commands::draw(cmd, uint32_t(float(g.count) / fewer_ * .5f) * (g.points - 1) * 6, 1, 0, 0);
    });
    if (first_) address(cmd, first_);
}

void Portrait::draw(VkCommandBuffer cmd, const Pipes& p) const {
    for (const Worn& w : worn_) {
        if (w.own) continue;   // seen with one's own eyes
        address(cmd, w.suit);
        corners(cmd, suit_wire ? p.wire : p.skin, p.eyes);
        calls += 3, triangles += (index_count_ + eye_index_count_) / 3;
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, p.hair);
        for (uint32_t i = 0; i < groups_.size(); ++i) {
            const Group& g = groups_[i];
            // Down and stubble are gone before one could tell.
            if ((i == 0 && !w.hair) || (i == 3 && w.far * fewer_ > 1.6f) || (i == 2 && fewer_ > 4)) continue;
            const uint32_t n = std::max(i == 4 ? g.count : uint32_t(float(g.count) / fewer_), 1u) * (g.points - 1) * 6;
            commands::draw(cmd, n, 1, 0, i);
            ++calls, triangles += n / 3;
        }
    }
    if (first_) address(cmd, first_);
}
