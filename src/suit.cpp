#include "commands.h"
#include "suit.h"
#include "hull.h"
#include "sky.h"
#include <algorithm>
#include <cstddef>
#include <cstring>
asm(".section .rodata\n.balign 16\nstudio_probe:\n.incbin \"" YD_PROBE "\"\nstudio_probe_end:\n.previous\n");
extern "C" const unsigned char studio_probe[], studio_probe_end[];
#include <stdexcept>

using glm::dvec3;
using glm::vec3;
using glm::vec4;

// As in shaders/common.glsl; the bones follow it.
struct SuitData {
    VkDeviceAddress indices, environment;
    int mode;
    float rotation;
    VkDeviceAddress vertices;
    vec3 at;
    float near_arms;
    vec4 rot;
    vec3 across, along, sun, middle;
    float reach;
    int32_t self;
    uint32_t shown;
    vec3 tone;
    Dyes dyes;
    vec4 shape, features, finishing;
    vec4 limbs[10];  // five joint centres per side, garment clearance in w
    vec3 key;
};
constexpr size_t HEAD = offsetof(SuitData, key) + sizeof(vec3);   // without what C++ adds at the end
static_assert(HEAD == 404);

constexpr size_t LAYERS = 8 * 128 * 64 * 3 * sizeof(float);   // of one rig's surroundings

Suit::Suit(Gpu& gpu) : gpu_(gpu) {
    const BodyFile& f = body_file();
    vertices_ = gpu.make_buffer(f.vertices.size(), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, true);
    index_ = gpu.make_buffer(f.indices.size(), VK_BUFFER_USAGE_INDEX_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, true);
    memcpy(vertices_.mapped, f.vertices.data(), f.vertices.size());
    memcpy(index_.mapped, f.indices.data(), f.indices.size());
    const size_t bones = BONES + f.links.size() * 3;
    if (bones > 256) throw std::runtime_error("models/body.mesh has more moving parts than a vertex can name");
    stride_ = HEAD + bones * sizeof(glm::mat4x3);
    map = gpu.make_image(Hull::DEPTH, {MAP, MAP}, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, VK_SAMPLE_COUNT_1_BIT, VK_IMAGE_ASPECT_DEPTH_BIT);
}

Suit::~Suit() {
    gpu_.drop(probe);
    gpu_.drop(map);
    gpu_.drop(vertices_);
    gpu_.drop(index_);
    for (Buffer& b : frames_) gpu_.drop(b);
}

VkDeviceAddress Suit::update(const Pose* player, std::span<const Pose* const> residents, const Camera& cam, int self,
                             VkPipelineLayout layout, uint32_t offset, glm::dvec3 star) {
    layout_ = layout;
    offset_ = offset;
    visible_.clear();
    dvec3 low(1e30), high(-1e30);
    auto add = [&](const Pose* p) {
        if (!p || !p->shown || glm::length(p->at - cam.pos) >= 2000) return;
        const dvec3 centre = p->at + p->rot * dvec3(p->bones.pos[Pelvis]);
        low = glm::min(low, centre);
        high = glm::max(high, centre);
        visible_.push_back({p, body_file().hides(p->wears)});
    };
    add(player);
    for (const Pose* p : residents) add(p);

    // Only the current frame's fence has signalled. Grow its buffer independently.
    Buffer& frame = frames_[gpu_.frame];
    size_t& capacity = capacity_[gpu_.frame];
    if (capacity < std::max(size_t(1), visible_.size())) {
        if (capacity) gpu_.drop(frame);
        capacity = std::max(size_t(4), visible_.size() * 2);
        frame = gpu_.make_buffer(stride_ * capacity, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, true);
    }
    auto* out = static_cast<char*>(frame.mapped);
    SuitData d{};
    calls = triangles = 0;
    if (studio.isolated() && !probe.buffer) {
        constexpr size_t bytes = std::size(RIGS) * LAYERS;
        if (studio_probe_end - studio_probe != bytes) throw std::runtime_error("Invalid studio probe");
        probe = gpu_.make_buffer(bytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, true);
        memcpy(probe.mapped,studio_probe,bytes);
    }
    const Rig& rig = RIGS[size_t(studio.rig)];
    d.environment = probe.address ? probe.address + size_t(studio.rig) * LAYERS : 0;
    d.key = rig.color;
    d.indices = index_.address;
    d.mode = studio.mode;
    d.rotation = studio.rotation;
    d.vertices = vertices_.address;
    if (visible_.empty()) {
        memcpy(out, &d, HEAD);
        return frame.address;
    }

    // One light projection covers the group, including shadows cast onto each other.
    const dvec3 centre = (low + high) * 0.5;
    const dvec3 sun = studio.isolated()
        ? visible_.front().pose->rot * glm::angleAxis(double(studio.rotation), dvec3(0,1,0)) * glm::normalize(dvec3(rig.from))
        : glm::normalize(star-centre);
    const dvec3 x = glm::normalize(glm::cross(sun, std::abs(sun.y) < 0.9 ? dvec3(0, 1, 0) : dvec3(1, 0, 0)));
    d.sun = vec3(sun);
    d.across = vec3(x);
    d.along = vec3(glm::cross(sun, x));
    d.middle = vec3(centre - cam.pos);
    d.reach = 1.25f + float(glm::length(high - low) * 0.5);
    d.shown = 1;
    for (const Actor& actor : visible_) {
        const Pose& pose = *actor.pose;
        d.self = actor.pose == player ? self : -1;
        d.tone = pose.tone;
        d.dyes = pose.dyes;
        d.features = pose.features;
        d.finishing = pose.finishing;
        d.shape = BUILD_SHAPES[size_t(pose.build)];
        for (int side = 0; side < 2; ++side) {
            d.limbs[5 * side] = vec4(pose.bones.pos[side ? ThighR : ThighL], .139f * d.shape.z);
            d.limbs[5 * side + 1] = vec4(pose.bones.pos[side ? CalfR : CalfL], .104f);
            d.limbs[5 * side + 2] = vec4(pose.bones.pos[side ? UpperArmR : UpperArmL], .115f);
            d.limbs[5 * side + 3] = vec4(pose.bones.pos[side ? LowerArmR : LowerArmL], .098f);
            d.limbs[5 * side + 4] = vec4(pose.bones.pos[side ? HandR : HandL], .063f);
        }
        d.at = vec3(pose.at - cam.pos);
        d.near_arms = pose.near_arms;
        d.rot = vec4(pose.rot.x, pose.rot.y, pose.rot.z, pose.rot.w);
        memcpy(out, &d, HEAD);
        if (HEAD + pose.moved.size() * sizeof(glm::mat4x3) != stride_) throw std::runtime_error("incomplete character pose");
        for (size_t i = 0; i < pose.moved.size(); ++i) {
            const glm::mat4x3 bone(pose.moved[i]);
            memcpy(out + HEAD + i * sizeof bone, &bone, sizeof bone);
        }
        out += stride_;
    }
    return frame.address;
}

void Suit::draw(VkCommandBuffer cmd, bool shadow) const {
    if (visible_.empty()) return;
    vkCmdBindIndexBuffer(cmd, index_.buffer, 0, VK_INDEX_TYPE_UINT32);
    // Draw the first actor last so subsequent terrain passes see the original address.
    for (size_t i = visible_.size(); i-- > 0;) {
        const auto& [pose, hides] = visible_[i];
        const VkDeviceAddress address = frames_[gpu_.frame].address + i * stride_;
        vkCmdPushConstants(cmd, layout_, Sky::STAGES, offset_, sizeof address, &address);
        for (const Part& p : body_file().parts) {
            if (!pose->visible(p, hides, shadow)) continue;
            if (pose->scanned && (p.slot == Face || p.slot == Hair)) continue;   // src/portrait draws those
            // The first instance selects the garment and its source fabric in suit.vert.
            uint32_t fabric = p.slot == Face || p.slot == Hair ? 8 : 0;
            if (p.slot >= Top && p.slot <= Wrap) {
                fabric = p.slot == Wrap ? 3 : p.slot >= Trousers ? 2 : 1;
                if (body_file().kinds[p.slot][p.kind] == "uniform") fabric += 4;
            }
            ++calls;
            triangles += p.count / 3;
            if (studio.mode == 3 && !shadow) commands::draw(cmd, p.count, 1, p.first, fabric);
            else commands::indexed(cmd, p.count, 1, p.first, 0, fabric);
        }
    }
}
void Suit::draw(VkCommandBuffer cmd) const { draw(cmd, false); }

bool Suit::bare_head(size_t i) const {
    const auto& [pose, hides] = visible_[i];
    for (const Part& p : body_file().parts)
        if (p.slot == Face && pose->visible(p, hides, true)) return true;
    return false;
}

void Suit::shade(VkCommandBuffer cmd, VkPipeline p, const std::function<void()>& more) {
    gpu_.shadow_map(cmd, map, MAP, [&] {
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, p);
        draw(cmd, true);
        more();
    });
}
