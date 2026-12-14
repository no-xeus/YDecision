#include "hull.h"
#include <cstring>
#include <stdexcept>

using glm::dquat;
using glm::dvec3;
using glm::vec3;
using glm::vec4;

// The file becomes part of the program.
asm(".section .rodata\n.balign 16\nship_mesh:\n.incbin \"" SHIP_MESH "\"\nship_mesh_end:\n.previous\n");
extern "C" const unsigned char ship_mesh[], ship_mesh_end[];

// As in shaders/common.glsl.
struct PieceData {
    vec3 at;
    float stretch;
    vec4 rot;
};
struct ShipData {
    VkDeviceAddress vertices;
    vec3 across, along, sun, middle;
    float reach, burn;
    PieceData piece[11];   // body, ramp, door, four struts, four feet
};
static_assert(sizeof(ShipData) == 64 + 11 * 32);
constexpr VkDeviceSize VERTEX = 20;

Hull::Hull(Gpu& gpu) : gpu_(gpu) {
    uint32_t head[4];
    memcpy(head, ship_mesh, sizeof head);
    const size_t bytes = size_t(ship_mesh_end - ship_mesh), start = 16 + PIECES * 8;
    if (head[0] != 0x50494853 || head[1] != PIECES || bytes != start + head[2] * VERTEX + head[3] * 4) throw std::runtime_error("models/ship.mesh does not fit this program");
    for (uint32_t i = 0; i < PIECES; ++i) {
        uint32_t h[2];
        memcpy(h, ship_mesh + 16 + i * 8, 8);
        first_[i] = h[0], count_[i] = h[1];
    }
    vertices_ = gpu.make_buffer(head[2] * VERTEX, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, true);
    index_ = gpu.make_buffer(head[3] * 4, VK_BUFFER_USAGE_INDEX_BUFFER_BIT, true);
    memcpy(vertices_.mapped, ship_mesh + start, head[2] * VERTEX);
    memcpy(index_.mapped, ship_mesh + start + head[2] * VERTEX, head[3] * 4);
    for (Buffer& b : frames_) b = gpu.make_buffer(sizeof(ShipData), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, true);
    map = gpu.make_image(DEPTH, {MAP, MAP}, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, VK_SAMPLE_COUNT_1_BIT, VK_IMAGE_ASPECT_DEPTH_BIT);
}

Hull::~Hull() {
    gpu_.drop(map);
    gpu_.drop(vertices_);
    gpu_.drop(index_);
    for (Buffer& b : frames_) gpu_.drop(b);
}

VkDeviceAddress Hull::update(const ShipState& s, const Camera& cam) {
    ShipData d{};
    d.vertices = vertices_.address;
    const dvec3 sun = s.mass > 0 ? glm::normalize(-s.pos) : dvec3(0, 1, 0), x = glm::normalize(glm::cross(sun, std::abs(sun.y) < 0.9 ? dvec3(0, 1, 0) : dvec3(1, 0, 0)));
    d.sun = vec3(sun);
    d.across = vec3(x);
    d.along = vec3(glm::cross(sun, x));
    d.middle = vec3(s.pos + s.rot * dvec3(0, 0.9, -0.3) - cam.pos);
    d.reach = 10.8f;
    d.burn = float(s.burn);
    auto put = [&](int i, const dvec3& at, const dquat& rot = {1, 0, 0, 0}, double stretch = 1) {
        d.piece[i] = {vec3(at), float(stretch), vec4(rot.x, rot.y, rot.z, rot.w)};
    };
    put(0, dvec3(0));
    const ship::Part ramp = ship::ramp(s.ramp_angle), door = ship::door(s.door);
    put(1, ramp.at, dquat(ramp.rot));
    put(2, door.at);
    for (int i = 0; i < ship::LEGS; ++i) {
        // Drawn in, the foot lies flat in the belly.
        const dvec3 foot = ship::LEG_AT[i] - dvec3(0, std::max(s.leg[i], 0.36), 0);
        put(3 + i, dvec3(foot.x, -0.2, foot.z), {1, 0, 0, 0}, -0.2 - foot.y - 0.06);
        put(3 + ship::LEGS + i, foot);
    }
    memcpy(frames_[gpu_.frame].mapped, &d, sizeof d);
    return frames_[gpu_.frame].address;
}

void Hull::draw(VkCommandBuffer cmd, Piece p, uint32_t place, uint32_t count) const { vkCmdDrawIndexed(cmd, count_[p], count, first_[p], 0, place); }

void Hull::draw(VkCommandBuffer cmd) const {
    vkCmdBindIndexBuffer(cmd, index_.buffer, 0, VK_INDEX_TYPE_UINT32);
    draw(cmd, Body, 0);
    draw(cmd, Ramp, 1);
    draw(cmd, Door, 2);
    draw(cmd, Strut, 3, ship::LEGS);
    draw(cmd, Foot, 3 + ship::LEGS, ship::LEGS);
}
void Hull::draw_glass(VkCommandBuffer cmd) const {
    vkCmdBindIndexBuffer(cmd, index_.buffer, 0, VK_INDEX_TYPE_UINT32);
    draw(cmd, Glass, 0);
}

void Hull::shade(VkCommandBuffer cmd, VkPipeline p) {
    const VkPipelineStageFlags2 Z = VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT;
    gpu_.barrier(cmd, map.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, 0, Z,
                 VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT, VK_IMAGE_ASPECT_DEPTH_BIT);
    VkRenderingAttachmentInfo da{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    da.imageView = map.view;
    da.imageLayout = VK_IMAGE_LAYOUT_ATTACHMENT_OPTIMAL;
    da.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;   // to 0, nothing in the way
    da.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    VkRenderingInfo ri{VK_STRUCTURE_TYPE_RENDERING_INFO};
    ri.renderArea = {{0, 0}, {MAP, MAP}};
    ri.layerCount = 1;
    ri.pDepthAttachment = &da;
    const VkViewport vp{0, 0, float(MAP), float(MAP), 0, 1};
    vkCmdSetViewport(cmd, 0, 1, &vp);
    vkCmdSetScissor(cmd, 0, 1, &ri.renderArea);
    vkCmdBeginRendering(cmd, &ri);
    if (p) {   // without a ship the map only has to be empty
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, p);
        draw(cmd);
    }
    vkCmdEndRendering(cmd);
    gpu_.barrier(cmd, map.image, VK_IMAGE_LAYOUT_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, Z, VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
                 VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT, VK_IMAGE_ASPECT_DEPTH_BIT);
}
