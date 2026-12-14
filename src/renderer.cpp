#include "renderer.h"
#include <algorithm>
#include <cstring>
#include <stdexcept>

using glm::dvec3;
using glm::vec3;
using glm::vec4;

static const uint32_t TERRAIN_VERT[] =
#include "terrain.vert.inc"
    ;
static const uint32_t TERRAIN_FRAG[] =
#include "terrain.frag.inc"
    ;
static const uint32_t THING_VERT[] =
#include "thing.vert.inc"
    ;
static const uint32_t THING_FRAG[] =
#include "thing.frag.inc"
    ;
static const uint32_t FULL_VERT[] =
#include "fullscreen.vert.inc"
    ;
static const uint32_t STONE_VERT[] =
#include "stone.vert.inc"
    ;
static const uint32_t STONE_FRAG[] =
#include "stone.frag.inc"
    ;
static const uint32_t CLOUDS_FRAG[] =
#include "clouds.frag.inc"
    ;
static const uint32_t SKY_FRAG[] =
#include "sky.frag.inc"
    ;
static const uint32_t POST_FRAG[] =
#include "post.frag.inc"
    ;

// Both as in shaders/common.glsl.
struct Patch {
    vec3 offset;
    float morph_from;
    vec3 centre;
    float morph_to;
    vec3 grain;
    uint32_t kind;
    vec3 sun;
    float radius;
};
static_assert(sizeof(Patch) == 64);
struct ThingData {
    vec3 pos;
    uint32_t kind;
    vec4 rot;
    vec3 half;
    float reach;
    vec3 color;
    float seed;
};
static_assert(sizeof(ThingData) == 64);
struct Push {
    glm::mat4 clip;
    VkDeviceAddress vertices, patches;
    vec4 right, up, back, sun;
    float exposure;
    uint32_t shades;
    VkDeviceAddress things;
    vec4 ground;
    vec4 ship_rot, ship_at;
    uint32_t hull_first, hull_count;
    VkDeviceAddress frame;
};
static_assert(offsetof(Push, exposure) == 144 && offsetof(Push, ground) == 160 && sizeof(Push) == Sky::PUSH);
constexpr VkDeviceSize PATCH_BYTES = sizeof(terrain::Vertex) * terrain::VERTS;

Renderer::Renderer(Gpu& gpu, const World& world) : gpu_(gpu), world_(world), streamer_(world, terrain::SLOTS), sky_(gpu, world), stones_(gpu, world) {
    const auto idx = terrain::indices();
    index_count_ = uint32_t(idx.size());
    vertices_ = gpu.make_buffer(PATCH_BYTES * terrain::SLOTS, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, false);
    index_ = gpu.make_buffer(idx.size() * 2, VK_BUFFER_USAGE_INDEX_BUFFER_BIT, true);
    memcpy(index_.mapped, idx.data(), idx.size() * 2);
    for (int i = 0; i < Gpu::FRAMES; ++i) {
        staging_[i] = gpu.make_buffer(PATCH_BYTES * UPLOADS, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, true);
        patches_[i] = gpu.make_buffer(sizeof(Patch) * terrain::SLOTS, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, true);
        things_[i] = gpu.make_buffer(sizeof(ThingData) * (Sim::MOST + 260), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, true);
    }

    terrain_vert_ = gpu.shader(TERRAIN_VERT);
    terrain_frag_ = gpu.shader(TERRAIN_FRAG);
    full_vert_ = gpu.shader(FULL_VERT);
    sky_frag_ = gpu.shader(SKY_FRAG);
    stone_vert_ = gpu.shader(STONE_VERT);
    stone_frag_ = gpu.shader(STONE_FRAG);
    clouds_frag_ = gpu.shader(CLOUDS_FRAG);
    post_frag_ = gpu.shader(POST_FRAG);
    thing_vert_ = gpu.shader(THING_VERT);
    thing_frag_ = gpu.shader(THING_FRAG);
    thing_pipe_ = pipeline(thing_vert_, thing_frag_, HDR, true, VK_COMPARE_OP_GREATER, true);
    terrain_pipe_ = pipeline(terrain_vert_, terrain_frag_, HDR, true, VK_COMPARE_OP_GREATER, true);
    stone_pipe_ = pipeline(stone_vert_, stone_frag_, HDR, true, VK_COMPARE_OP_GREATER, true);
    clear_pipe_ = pipeline(thing_vert_, thing_frag_, HDR, true, VK_COMPARE_OP_GREATER, false, Over::Dim);
    sky_pipe_ = pipeline(full_vert_, sky_frag_, HDR, true, VK_COMPARE_OP_GREATER_OR_EQUAL, false);
    clouds_pipe_ = pipeline(full_vert_, clouds_frag_, HDR, true, VK_COMPARE_OP_ALWAYS, false, Over::Keep);
}

Renderer::~Renderer() {
    vkDeviceWaitIdle(gpu_.device);
    for (VkPipeline p : {terrain_pipe_, thing_pipe_, clear_pipe_, sky_pipe_, stone_pipe_, clouds_pipe_, post_pipe_}) vkDestroyPipeline(gpu_.device, p, nullptr);
    for (VkShaderModule m : {terrain_vert_, terrain_frag_, full_vert_, stone_vert_, stone_frag_, sky_frag_, clouds_frag_, post_frag_, thing_vert_, thing_frag_}) vkDestroyShaderModule(gpu_.device, m, nullptr);
    for (Image* i : {&color_, &resolved_, &depth_, &seen_depth_}) gpu_.drop(*i);
    for (Buffer& b : staging_) gpu_.drop(b);
    for (Buffer& b : patches_) gpu_.drop(b);
    for (Buffer& b : things_) gpu_.drop(b);
    gpu_.drop(vertices_);
    gpu_.drop(index_);
}

VkPipeline Renderer::pipeline(VkShaderModule vert, VkShaderModule frag, VkFormat color, bool scene, VkCompareOp depth, bool write, Over over) {
    VkPipelineShaderStageCreateInfo st[2] = {{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT, vert, "main", nullptr},
                                             {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_FRAGMENT_BIT, frag, "main", nullptr}};
    VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO, nullptr, 0, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, VK_FALSE};
    VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO, nullptr, 0, 1, nullptr, 1, nullptr};
    VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    rs.polygonMode = VK_POLYGON_MODE_FILL;
    rs.cullMode = write || over == Over::Dim ? VK_CULL_MODE_BACK_BIT : VK_CULL_MODE_NONE;
    rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    rs.lineWidth = 1;
    VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    ms.rasterizationSamples = scene ? SAMPLES : VK_SAMPLE_COUNT_1_BIT;
    VkPipelineDepthStencilStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    ds.depthTestEnable = scene;
    ds.depthWriteEnable = write;
    ds.depthCompareOp = depth;
    VkPipelineColorBlendAttachmentState at{};
    at.colorWriteMask = 15;
    if (over != Over::None) {   // glass dims what is behind it, flames only add; clouds say what they let through
        at.blendEnable = VK_TRUE;
        at.srcColorBlendFactor = at.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        at.dstColorBlendFactor = at.dstAlphaBlendFactor = over == Over::Dim ? VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA : VK_BLEND_FACTOR_SRC_ALPHA;
    }
    VkPipelineColorBlendStateCreateInfo cb{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    cb.attachmentCount = 1;
    cb.pAttachments = &at;
    const VkDynamicState dyn[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dy{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO, nullptr, 0, 2, dyn};
    VkPipelineRenderingCreateInfo rc{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
    rc.colorAttachmentCount = 1;
    rc.pColorAttachmentFormats = &color;
    rc.depthAttachmentFormat = scene ? DEPTH : VK_FORMAT_UNDEFINED;
    VkGraphicsPipelineCreateInfo ci{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, &rc};
    ci.stageCount = 2;
    ci.pStages = st;
    ci.pVertexInputState = &vi;
    ci.pInputAssemblyState = &ia;
    ci.pViewportState = &vp;
    ci.pRasterizationState = &rs;
    ci.pMultisampleState = &ms;
    ci.pDepthStencilState = &ds;
    ci.pColorBlendState = &cb;
    ci.pDynamicState = &dy;
    ci.layout = sky_.layout;
    VkPipeline p;
    VK(vkCreateGraphicsPipelines(gpu_.device, VK_NULL_HANDLE, 1, &ci, nullptr, &p));
    return p;
}

void Renderer::resize() {
    vkDeviceWaitIdle(gpu_.device);
    for (Image* i : {&color_, &resolved_, &depth_, &seen_depth_}) gpu_.drop(*i);
    color_ = gpu_.make_image(HDR, gpu_.size, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT, SAMPLES, VK_IMAGE_ASPECT_COLOR_BIT);
    depth_ = gpu_.make_image(DEPTH, gpu_.size, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, SAMPLES, VK_IMAGE_ASPECT_DEPTH_BIT);
    seen_depth_ = gpu_.make_image(DEPTH, gpu_.size, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, VK_SAMPLE_COUNT_1_BIT, VK_IMAGE_ASPECT_DEPTH_BIT);
    resolved_ = gpu_.make_image(HDR, gpu_.size, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, VK_SAMPLE_COUNT_1_BIT, VK_IMAGE_ASPECT_COLOR_BIT);
    sky_.resize(resolved_.view, seen_depth_.view);
    if (post_format_ != gpu_.format) {
        if (post_pipe_) vkDestroyPipeline(gpu_.device, post_pipe_, nullptr);
        post_pipe_ = pipeline(full_vert_, post_frag_, gpu_.format, false, VK_COMPARE_OP_ALWAYS, false);
        post_format_ = gpu_.format;
    }
    generation_ = gpu_.generation;
}

// Nearest first: those throw shadows. The person comes before all and is not drawn itself.
Renderer::Shown Renderer::put_things(const Scene& scene, void* to) const {
    constexpr size_t SHADES = 48;
    auto* out = static_cast<ThingData*>(to);
    Shown shown;
    auto put = [&](const ThingData& d) {
        out[shown.kinds.size()] = d;
        shown.kinds.push_back(d.kind);
    };
    auto far = [&](const dvec3& p) { return glm::length(p - scene.cam.pos); };
    if (scene.person) {
        const Person& p = *scene.person;
        const glm::dquat stand(dvec3(0, 1, 0), p.up);
        put({vec3(p.feet + p.up * (Sim::TALL / 2) - scene.cam.pos), 2, vec4(stand.x, stand.y, stand.z, stand.w),
                    vec3(Sim::WIDE, Sim::TALL / 2, Sim::WIDE), float(Sim::TALL / 2), vec3(0), 0});
    }
    auto put_thing = [&](const Thing& t) {
        const float reach = t.kind == Thing::Ball ? t.half.x : glm::length(t.half);
        put({vec3(t.pos - scene.cam.pos), t.kind, vec4(t.rot.x, t.rot.y, t.rot.z, t.rot.w), t.half, reach, t.color, float(t.id)});
    };
    const bool ship_near = !scene.ship.empty() && far(scene.at.pos) < 60e3;
    shown.hull_first = uint32_t(shown.kinds.size());
    if (ship_near)
        for (const Thing& t : scene.ship)
            if (t.kind == Thing::Hull) put_thing(t);
    shown.hull_count = uint32_t(shown.kinds.size()) - shown.hull_first;
    std::vector<std::pair<double, const Thing*>> order;
    for (const Thing& t : scene.things)
        if (const double d = far(t.pos); d < 20e3) order.push_back({d, &t});
    std::sort(order.begin(), order.end());
    for (auto& [d, t] : order) put_thing(*t);
    shown.shades = uint32_t(std::min(shown.kinds.size(), SHADES + shown.hull_count));
    if (ship_near)
        for (const Thing& t : scene.ship)
            if (t.kind == Thing::Lamp) put_thing(t);
    auto clear = [](const Thing& t) { return t.kind == Thing::Glass || t.kind == Thing::Flame; };
    for (const Thing& t : scene.extra)
        if (!clear(t)) put_thing(t);
    shown.clear_first = uint32_t(shown.kinds.size());
    if (ship_near)
        for (const Thing& t : scene.ship)
            if (clear(t)) put_thing(t);
    for (const Thing& t : scene.extra)
        if (clear(t)) put_thing(t);
    return shown;
}

VkCommandBuffer Renderer::start(const Scene& scene) {
    const Camera& cam = scene.cam;
    VkCommandBuffer cmd = gpu_.begin();
    if (!cmd) return cmd;
    if (generation_ != gpu_.generation) resize();
    const int f = gpu_.frame;

    // New patches.
    const auto fresh = streamer_.collect(UPLOADS);
    stats.uploaded = fresh.size();
    if (!fresh.empty()) {
        std::vector<VkBufferCopy> copies;
        for (size_t i = 0; i < fresh.size(); ++i) {
            memcpy(static_cast<char*>(staging_[f].mapped) + i * PATCH_BYTES, fresh[i].second.verts.data(), PATCH_BYTES);
            copies.push_back({i * PATCH_BYTES, fresh[i].first * PATCH_BYTES, PATCH_BYTES});
        }
        vkCmdCopyBuffer(cmd, staging_[f].buffer, vertices_.buffer, uint32_t(copies.size()), copies.data());
        VkMemoryBarrier2 mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER_2, nullptr, VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
                            VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_READ_BIT};
        VkDependencyInfo d{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
        d.memoryBarrierCount = 1;
        d.pMemoryBarriers = &mb;
        vkCmdPipelineBarrier2(cmd, &d);
    }

    // The camera sits at zero; only directions and differences reach the card, so floats are enough.
    const double ty = std::tan(cam.fov / 2), tx = ty * gpu_.size.width / gpu_.size.height;
    const dvec3 right = cam.rot * dvec3(1, 0, 0), up = cam.rot * dvec3(0, 1, 0), back = cam.rot * dvec3(0, 0, 1);
    terrain::View view;
    view.pos = cam.pos;
    view.planes[0] = glm::normalize(right - back * tx);
    view.planes[1] = glm::normalize(-right - back * tx);
    view.planes[2] = glm::normalize(up - back * ty);
    view.planes[3] = glm::normalize(-up - back * ty);

    auto draws = streamer_.select(view);
    std::sort(draws.begin(), draws.end(), [&](const terrain::Draw& a, const terrain::Draw& c) {
        return glm::length(a.centre + world_.bodies[a.key.body].pos - cam.pos) < glm::length(c.centre + world_.bodies[c.key.body].pos - cam.pos);
    });
    stats.patches = draws.size();
    stats.missing = streamer_.missing();
    stats.resident = streamer_.resident();
    Patch* out = static_cast<Patch*>(patches_[f].mapped);
    for (size_t i = 0; i < draws.size(); ++i) {
        const terrain::Draw& d = draws[i];
        const Body& b = world_.bodies[d.key.body];
        Patch p;
        p.offset = vec3(d.centre - (cam.pos - b.pos));
        p.centre = vec3(d.centre);
        p.grain = vec3(d.centre - glm::floor(d.centre / 1024.0) * 1024.0);
        const double to = d.key.level ? terrain::range(b, d.key.level - 1) : 1e30;
        p.morph_to = float(to);
        p.morph_from = float(to * terrain::MORPH_FROM);
        p.kind = b.kind == Kind::Moon;
        p.sun = vec3(glm::normalize(-b.pos));
        p.radius = float(b.radius);
        out[i] = p;
    }

    // Depth runs from 1 at 10 cm to 0 at infinity, which keeps floats precise from a boot to a moon.
    const double near = 0.1;
    Push push{};
    for (int i = 0; i < 3; ++i)
        push.clip[i] = vec4(right[i] / tx, -up[i] / ty, 0, -back[i]);
    push.clip[3] = vec4(0, 0, near, 0);
    push.vertices = vertices_.address;
    push.patches = patches_[f].address;
    push.right = vec4(vec3(right), tx);
    push.up = vec4(vec3(up), ty);
    push.back = vec4(vec3(back), gpu_.size.height);
    const double sun = glm::length(cam.pos);
    push.sun = vec4(vec3(-cam.pos / sun), std::asin(std::min(world_.sun_radius / sun, 1.0)));
    push.exposure = exposure;
    const Shown shown = put_things(scene, things_[f].mapped);
    push.shades = shown.shades;
    push.hull_first = shown.hull_first;
    push.hull_count = shown.hull_count;
    push.ship_rot = vec4(scene.at.rot.x, scene.at.rot.y, scene.at.rot.z, scene.at.rot.w);
    push.ship_at = vec4(vec3(scene.at.pos - cam.pos), shown.hull_count ? 1 : 0);
    push.things = things_[f].address;
    const Body& near_body = world_.nearest(cam.pos);
    const dvec3 ground_up = glm::normalize(cam.pos - near_body.pos);
    // Behind the body's edge the sun is gone; the edge lies lower the higher one is.
    const double edge = -std::sqrt(std::max(0.0, 1 - std::pow(near_body.radius / glm::length(cam.pos - near_body.pos), 2)));
    const double rise = glm::dot(ground_up, -cam.pos / sun);
    push.ground = vec4(vec3(ground_up), glm::smoothstep(edge - 0.02, edge + 0.03, rise));
    push.frame = sky_.start(cmd, cam, exposure, stones_.update(cam));
    vkCmdPushConstants(cmd, sky_.layout, Sky::STAGES, 0, sizeof push, &push);
    sky_.bind(cmd);
    sky_.tables(cmd);
    sky_.relief(cmd);

    const VkPipelineStageFlags2 COLOR = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
    const VkPipelineStageFlags2 Z = VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT;
    const VkAccessFlags2 CW = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT;
    const VkAccessFlags2 ZW = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    const VkImageLayout ATTACH = VK_IMAGE_LAYOUT_ATTACHMENT_OPTIMAL, NEW = VK_IMAGE_LAYOUT_UNDEFINED;
    gpu_.barrier(cmd, color_.image, NEW, ATTACH, COLOR, CW, COLOR, CW);
    gpu_.barrier(cmd, resolved_.image, NEW, ATTACH, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT | COLOR, CW, COLOR, CW);
    gpu_.barrier(cmd, depth_.image, NEW, ATTACH, Z, ZW, Z, ZW, VK_IMAGE_ASPECT_DEPTH_BIT);
    gpu_.barrier(cmd, seen_depth_.image, NEW, ATTACH, COLOR | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT | Z, CW | ZW, COLOR | Z, CW | ZW, VK_IMAGE_ASPECT_DEPTH_BIT);

    VkRenderingAttachmentInfo ca{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    ca.imageView = color_.view;
    ca.imageLayout = ATTACH;
    ca.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    ca.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    VkRenderingAttachmentInfo da{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    da.imageView = depth_.view;
    da.imageLayout = ATTACH;
    da.resolveMode = VK_RESOLVE_MODE_SAMPLE_ZERO_BIT;
    da.resolveImageView = seen_depth_.view;
    da.resolveImageLayout = ATTACH;
    da.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    da.storeOp = VK_ATTACHMENT_STORE_OP_STORE;   // clears to 0, infinitely far
    VkRenderingInfo ri{VK_STRUCTURE_TYPE_RENDERING_INFO};
    ri.renderArea = {{0, 0}, gpu_.size};
    ri.layerCount = 1;
    ri.colorAttachmentCount = 1;
    ri.pColorAttachments = &ca;
    ri.pDepthAttachment = &da;
    const VkViewport vp{0, 0, float(gpu_.size.width), float(gpu_.size.height), 0, 1};
    const VkRect2D sc{{0, 0}, gpu_.size};
    vkCmdSetViewport(cmd, 0, 1, &vp);
    vkCmdSetScissor(cmd, 0, 1, &sc);
    vkCmdBeginRendering(cmd, &ri);
    // What is near goes first, so nothing is worked out for ground that it hides.
    // Boxes are 6 squares and balls many, so each gets a call of its own.
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, thing_pipe_);
    auto draw_thing = [&](uint32_t i) {
        const uint32_t k = shown.kinds[i];
        if (k != Thing::Shade) vkCmdDraw(cmd, k == Thing::Ball || k == Thing::Flame ? 48 * 24 * 6 : 6 * 6, 1, 0, i);
    };
    for (uint32_t i = 0; i < shown.clear_first; ++i) draw_thing(i);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, terrain_pipe_);
    vkCmdBindIndexBuffer(cmd, index_.buffer, 0, VK_INDEX_TYPE_UINT16);
    for (uint32_t i = 0; i < draws.size(); ++i)
        vkCmdDrawIndexed(cmd, index_count_, 1, 0, int32_t(draws[i].slot * terrain::VERTS), i);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, stone_pipe_);
    stones_.draw(cmd);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, sky_pipe_);
    vkCmdDraw(cmd, 3, 1, 0, 0);
    vkCmdEndRendering(cmd);

    // Clouds, as far as nothing stands before them; then what one sees through: glass, flames, the beam.
    const VkPipelineStageFlags2 READS = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
    gpu_.barrier(cmd, seen_depth_.image, ATTACH, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, COLOR | Z, CW | ZW, READS, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
                 VK_IMAGE_ASPECT_DEPTH_BIT);
    sky_.clouds(cmd);
    gpu_.barrier(cmd, color_.image, ATTACH, ATTACH, COLOR, CW, COLOR, CW | VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT);
    gpu_.barrier(cmd, depth_.image, ATTACH, ATTACH, Z, ZW, Z, ZW, VK_IMAGE_ASPECT_DEPTH_BIT);
    ca.loadOp = da.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    ca.storeOp = da.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    ca.resolveMode = VK_RESOLVE_MODE_AVERAGE_BIT;
    ca.resolveImageView = resolved_.view;
    ca.resolveImageLayout = ATTACH;
    da.resolveMode = VK_RESOLVE_MODE_NONE;
    vkCmdBeginRendering(cmd, &ri);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, clouds_pipe_);
    vkCmdDraw(cmd, 3, 1, 0, 0);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, clear_pipe_);
    for (uint32_t i = shown.clear_first; i < shown.kinds.size(); ++i) draw_thing(i);
    vkCmdEndRendering(cmd);

    gpu_.barrier(cmd, resolved_.image, ATTACH, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, COLOR, CW,
                 VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    sky_.meter(cmd);
    gpu_.barrier(cmd, gpu_.target(), NEW, ATTACH, COLOR, 0, COLOR, CW);
    VkRenderingAttachmentInfo ta{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    ta.imageView = gpu_.target_view();
    ta.imageLayout = ATTACH;
    ta.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    ta.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    ri.pColorAttachments = &ta;
    ri.pDepthAttachment = nullptr;
    vkCmdBeginRendering(cmd, &ri);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, post_pipe_);
    vkCmdDraw(cmd, 3, 1, 0, 0);
    return cmd;
}

void Renderer::finish(VkCommandBuffer cmd) {
    vkCmdEndRendering(cmd);
    gpu_.barrier(cmd, gpu_.target(), VK_IMAGE_LAYOUT_ATTACHMENT_OPTIMAL, gpu_.final_layout(), VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                 VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_MEMORY_READ_BIT);
    gpu_.end();
}
