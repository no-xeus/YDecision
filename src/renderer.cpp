#include "commands.h"
#include "geology.h"
#include "renderer.h"
#include "sites.h"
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
static const uint32_t FLORA_VERT[] =
#include "flora.vert.inc"
    ;
static const uint32_t FLORA_FRAG[] =
#include "flora.frag.inc"
    ;
static const uint32_t THING_VERT[] =
#include "thing.vert.inc"
    ;
static const uint32_t THING_FRAG[] =
#include "thing.frag.inc"
    ;
static const uint32_t ASSET_VERT[] =
#include "asset.vert.inc"
    ;
static const uint32_t ASSET_FRAG[] =
#include "asset.frag.inc"
    ;
static const uint32_t FULL_VERT[] =
#include "fullscreen.vert.inc"
    ;
static const uint32_t SHIP_VERT[] =
#include "ship.vert.inc"
    ;
static const uint32_t SHIP_FRAG[] =
#include "ship.frag.inc"
    ;
static const uint32_t SUIT_VERT[] =
#include "suit.vert.inc"
    ;
static const uint32_t SUIT_FRAG[] =
#include "suit.frag.inc"
    ;
static const uint32_t FACE_VERT[] =
#include "face.vert.inc"
    ;
static const uint32_t FACE_FRAG[] =
#include "face.frag.inc"
    ;
static const uint32_t EYE_VERT[] =
#include "eye.vert.inc"
    ;
static const uint32_t EYE_FRAG[] =
#include "eye.frag.inc"
    ;
static const uint32_t HAIR_VERT[] =
#include "hair.vert.inc"
    ;
static const uint32_t HAIR_FRAG[] =
#include "hair.frag.inc"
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
static const uint32_t WATER_FRAG[] =
#include "water.frag.inc"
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
    vec4 hydro;
};
static_assert(sizeof(Patch) == 80);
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
    VkDeviceAddress ship, frame, suit, portrait;
};
static_assert(offsetof(Push, exposure) == 144 && offsetof(Push, ground) == 160 && sizeof(Push) == Sky::PUSH);
constexpr size_t THING_CAPACITY = Sim::MOST + 2048 + 320;  // site geometry, player, effects and held objects
constexpr VkDeviceSize PATCH_BYTES = sizeof(terrain::Vertex) * terrain::VERTS;

Renderer::Renderer(Gpu& gpu, const World& world) : gpu_(gpu), world_(world), streamer_(world, terrain::SLOTS), sky_(gpu, world), flora_(gpu, sky_.layout), stones_(gpu, world), hull_(gpu), suit_(gpu), portrait_(gpu),
      assets_(gpu, sky_.set_layouts(), Sky::PUSH, Sky::STAGES) {
    sky_.show_grass(flora_.grass_view());
    sky_.show_ship(hull_.map.view);
    sky_.show_suit(suit_.map.view);
    sky_.show_portrait(0, portrait_.head_map.view);
    sky_.show_portrait(1, portrait_.hair_map.view);
    for (uint32_t i = 0; i < Portrait::PICTURES; ++i) sky_.show_portrait(2 + i, portrait_.pictures[i].view);
    const auto idx = terrain::indices();
    index_count_ = uint32_t(idx.size());
    vertices_ = gpu.make_buffer(PATCH_BYTES * terrain::SLOTS, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, false);
    index_ = gpu.make_buffer(idx.size() * 2, VK_BUFFER_USAGE_INDEX_BUFFER_BIT, true);
    memcpy(index_.mapped, idx.data(), idx.size() * 2);
    for (int i = 0; i < Gpu::FRAMES; ++i) {
        staging_[i] = gpu.make_buffer(PATCH_BYTES * UPLOADS, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, true);
        patches_[i] = gpu.make_buffer(sizeof(Patch) * terrain::SLOTS, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, true);
        things_[i] = gpu.make_buffer(sizeof(ThingData) * THING_CAPACITY, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, true);
    }

    flora_vert_ = gpu.shader(FLORA_VERT);
    flora_frag_ = gpu.shader(FLORA_FRAG);
    flora_pipe_ = pipeline(flora_vert_, flora_frag_, HDR, true, VK_COMPARE_OP_GREATER, true, Over::None, 0, true);
    terrain_vert_ = gpu.shader(TERRAIN_VERT);
    terrain_frag_ = gpu.shader(TERRAIN_FRAG);
    full_vert_ = gpu.shader(FULL_VERT);
    water_frag_ = gpu.shader(WATER_FRAG);
    sky_frag_ = gpu.shader(SKY_FRAG);
    ship_vert_ = gpu.shader(SHIP_VERT);
    ship_frag_ = gpu.shader(SHIP_FRAG);
    suit_vert_ = gpu.shader(SUIT_VERT);
    suit_frag_ = gpu.shader(SUIT_FRAG);
    stone_vert_ = gpu.shader(STONE_VERT);
    stone_frag_ = gpu.shader(STONE_FRAG);
    clouds_frag_ = gpu.shader(CLOUDS_FRAG);
    post_frag_ = gpu.shader(POST_FRAG);
    thing_vert_ = gpu.shader(THING_VERT);
    thing_frag_ = gpu.shader(THING_FRAG);
    thing_pipe_ = pipeline(thing_vert_, thing_frag_, HDR, true, VK_COMPARE_OP_GREATER, true);
    terrain_pipe_ = pipeline(terrain_vert_, terrain_frag_, HDR, true, VK_COMPARE_OP_GREATER, true);
    ship_pipe_ = pipeline(ship_vert_, ship_frag_, HDR, true, VK_COMPARE_OP_GREATER, true);
    glass_pipe_ = pipeline(ship_vert_, ship_frag_, HDR, true, VK_COMPARE_OP_GREATER, false, Over::Pane, 1);
    shade_pipe_ = pipeline(ship_vert_, VK_NULL_HANDLE, VK_FORMAT_UNDEFINED, true, VK_COMPARE_OP_GREATER, true, Over::None, 1);
    suit_pipe_ = pipeline(suit_vert_, suit_frag_, HDR, true, VK_COMPARE_OP_GREATER, true, Over::None, 0, true);   // cloth has an inner side
    suit_shade_pipe_ = pipeline(suit_vert_, VK_NULL_HANDLE, VK_FORMAT_UNDEFINED, true, VK_COMPARE_OP_GREATER, true, Over::None, 1);
    face_vert_ = gpu.shader(FACE_VERT), face_frag_ = gpu.shader(FACE_FRAG);
    eye_vert_ = gpu.shader(EYE_VERT), eye_frag_ = gpu.shader(EYE_FRAG);
    hair_vert_ = gpu.shader(HAIR_VERT), hair_frag_ = gpu.shader(HAIR_FRAG);
    auto lit = [&](VkShaderModule v, VkShaderModule f, bool wire = false) { return pipeline(v, f, HDR, true, VK_COMPARE_OP_GREATER, true, Over::None, 0, true, wire); };
    auto dark = [&](VkShaderModule v, int part) { return pipeline(v, VK_NULL_HANDLE, VK_FORMAT_UNDEFINED, true, VK_COMPARE_OP_GREATER, true, Over::None, part); };
    head_ = {lit(face_vert_, face_frag_), lit(eye_vert_, eye_frag_), lit(hair_vert_, hair_frag_), dark(face_vert_, 1), dark(eye_vert_, 1),
             dark(face_vert_, 2), dark(hair_vert_, 2), dark(suit_vert_, 2), lit(face_vert_, face_frag_, true)};
    stone_pipe_ = pipeline(stone_vert_, stone_frag_, HDR, true, VK_COMPARE_OP_GREATER, true);
    asset_vert_ = gpu.shader(ASSET_VERT), asset_frag_ = gpu.shader(ASSET_FRAG);
    asset_closed_ = pipeline(asset_vert_, asset_frag_, HDR, true, VK_COMPARE_OP_GREATER, true, Over::None, 0, false, false, assets_.layout);
    asset_open_ = pipeline(asset_vert_, asset_frag_, HDR, true, VK_COMPARE_OP_GREATER, true, Over::None, 1, true, false, assets_.layout);   // kit sheets
    asset_shade_ = pipeline(asset_vert_, VK_NULL_HANDLE, VK_FORMAT_UNDEFINED, true, VK_COMPARE_OP_GREATER, true, Over::None, 1, false, false, assets_.layout);   // the assets' shadow map
    sky_.show_props(assets_.map.view);
    clear_pipe_ = pipeline(thing_vert_, thing_frag_, HDR, true, VK_COMPARE_OP_GREATER, false, Over::Dim);
    water_pipe_ = pipeline(full_vert_, water_frag_, HDR, true, VK_COMPARE_OP_GREATER, true, Over::None, 0, true);
    sky_pipe_ = pipeline(full_vert_, sky_frag_, HDR, true, VK_COMPARE_OP_GREATER_OR_EQUAL, false);
    clouds_pipe_ = pipeline(full_vert_, clouds_frag_, HDR, true, VK_COMPARE_OP_ALWAYS, false, Over::Keep);
}

Renderer::~Renderer() {
    vkDeviceWaitIdle(gpu_.device);
    for (VkPipeline p : {flora_pipe_, terrain_pipe_, thing_pipe_, clear_pipe_, water_pipe_, sky_pipe_, stone_pipe_, ship_pipe_, glass_pipe_, shade_pipe_, suit_pipe_, suit_shade_pipe_, clouds_pipe_, post_pipe_, head_.skin, head_.eyes, head_.hair, head_.skin_all, head_.eyes_all, head_.skin_near, head_.hair_near, head_.suit_near, head_.wire, asset_closed_, asset_open_, asset_shade_}) vkDestroyPipeline(gpu_.device, p, nullptr);
    for (VkShaderModule m : {flora_vert_, flora_frag_, terrain_vert_, terrain_frag_, ship_vert_, ship_frag_, suit_vert_, suit_frag_, full_vert_, stone_vert_, stone_frag_, water_frag_, sky_frag_, clouds_frag_, post_frag_, thing_vert_, thing_frag_, face_vert_, face_frag_, eye_vert_, eye_frag_, hair_vert_, hair_frag_, asset_vert_, asset_frag_}) vkDestroyShaderModule(gpu_.device, m, nullptr);
    for (Image* i : {&color_, &resolved_, &depth_, &seen_depth_}) gpu_.drop(*i);
    for (Buffer& b : staging_) gpu_.drop(b);
    for (Buffer& b : patches_) gpu_.drop(b);
    for (Buffer& b : things_) gpu_.drop(b);
    gpu_.drop(vertices_);
    gpu_.drop(index_);
}

VkPipeline Renderer::pipeline(VkShaderModule vert, VkShaderModule frag, VkFormat color, bool scene, VkCompareOp depth, bool write, Over over, int part, bool thin, bool wire, VkPipelineLayout layout) {
    // Without a fragment shader only depth is drawn, for shadows.
    const VkSpecializationMapEntry se{0, 0, 4};
    const VkSpecializationInfo si{1, &se, 4, &part};
    VkPipelineShaderStageCreateInfo st[2] = {{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT, vert, "main", frag ? nullptr : &si},
                                             {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_FRAGMENT_BIT, frag, "main", &si}};
    VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO, nullptr, 0, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, VK_FALSE};
    VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO, nullptr, 0, 1, nullptr, 1, nullptr};
    VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    rs.polygonMode = wire ? VK_POLYGON_MODE_LINE : VK_POLYGON_MODE_FILL;
    rs.cullMode = !frag || thin ? VK_CULL_MODE_NONE : write || over == Over::Dim ? VK_CULL_MODE_BACK_BIT : VK_CULL_MODE_NONE;
    rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    rs.lineWidth = 1;
    VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    ms.rasterizationSamples = scene && frag ? SAMPLES : VK_SAMPLE_COUNT_1_BIT;
    VkPipelineDepthStencilStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    ds.depthTestEnable = scene;
    ds.depthWriteEnable = write;
    ds.depthCompareOp = depth;
    VkPipelineColorBlendAttachmentState at{};
    at.colorWriteMask = 15;
    if (over != Over::None) {   // glass dims what is behind it, flames only add; clouds say what they let through
        at.blendEnable = VK_TRUE;
        at.srcColorBlendFactor = at.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        at.dstColorBlendFactor = at.dstAlphaBlendFactor = over != Over::Keep ? VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA : VK_BLEND_FACTOR_SRC_ALPHA;
    }
    VkPipelineColorBlendStateCreateInfo cb{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    cb.attachmentCount = frag ? 1 : 0;
    cb.pAttachments = &at;
    const VkDynamicState dyn[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dy{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO, nullptr, 0, 2, dyn};
    VkPipelineRenderingCreateInfo rc{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
    rc.colorAttachmentCount = frag ? 1 : 0;
    rc.pColorAttachmentFormats = &color;
    rc.depthAttachmentFormat = scene ? DEPTH : VK_FORMAT_UNDEFINED;
    VkGraphicsPipelineCreateInfo ci{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, &rc};
    ci.stageCount = frag ? 2 : 1;
    ci.pStages = st;
    ci.pVertexInputState = &vi;
    ci.pInputAssemblyState = &ia;
    ci.pViewportState = &vp;
    ci.pRasterizationState = &rs;
    ci.pMultisampleState = &ms;
    ci.pDepthStencilState = &ds;
    ci.pColorBlendState = &cb;
    ci.pDynamicState = &dy;
    ci.layout = layout ? layout : sky_.layout;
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
        if (shown.kinds.size() >= THING_CAPACITY) throw std::runtime_error("scene exceeds thing buffer");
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
        put({vec3(t.pos - scene.cam.pos), t.kind, vec4(t.rot.x, t.rot.y, t.rot.z, t.rot.w), t.half, reach, t.color, t.in_hand ? -1.0f : float(t.id)});
    };
    std::vector<std::pair<double, const Thing*>> order;
    for (const Thing& t : scene.things)
        if (const double d = far(t.pos); d < 20e3) order.push_back({d, &t});
    std::sort(order.begin(), order.end());
    // Reserve shadow slots for broad roofs and decks even when a nearby
    // fence would otherwise consume the entire ray budget.
    if (scene.site && scene.site->surface == Site::Surface::Rail && order.size() > SHADES) {
        auto score = [](const auto& entry) {
            const auto h = entry.second->half;
            double area = h.x*h.y + h.y*h.z + h.z*h.x;
            return (entry.first+6.) / std::sqrt(.25+area);
        };
        std::partial_sort(order.begin(),order.begin()+32,order.end(),
                          [&](const auto& a,const auto& b) { return score(a)<score(b); });
        std::sort(order.begin()+32,order.end());
    }
    for (auto& [d, t] : order) put_thing(*t);
    shown.shades = uint32_t(std::min(shown.kinds.size(), SHADES));
    auto clear = [](const Thing& t) { return t.kind == Thing::Flame; };
    for (const Thing& t : scene.extra)
        if (!clear(t)) put_thing(t);
    if (scene.site) {
        auto& planet=world_.bodies.front();
        for (auto patch : scene.site->crops) {
            if (planet.scars) {
                auto up=glm::normalize(patch.pos-planet.pos);
                auto ground=planet.scars->sample(up*planet.radius);
                if ((ground.cover&15)>5) continue;
                patch.pos-=up*ground.depth;
            }
            put_thing(patch);
        }
    }
    shown.clear_first = uint32_t(shown.kinds.size());
    if (far(scene.ship.pos) < 60e3)
        for (const Thing& t : scene.flames) put_thing(t);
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

    commands::counts={};
    stats.stones=stats.stone_calls=0;
    // New patches.
    const auto fresh = streamer_.collect(std::min(UPLOADS,upload_budget));
    auto stamp=std::chrono::steady_clock::now();
    stats.uploaded = fresh.size();
    stats.build_ms=stats.latency_ms=0;
    for (auto& entry:fresh) {
        stats.build_ms+=entry.second.build_ms;
        stats.latency_ms=std::max(stats.latency_ms,entry.second.latency_ms);
    }
    if (!fresh.empty()) {
        std::vector<VkBufferCopy> copies;
        for (size_t i = 0; i < fresh.size(); ++i) {
            memcpy(static_cast<char*>(staging_[f].mapped) + i * PATCH_BYTES, fresh[i].second.verts.data(), PATCH_BYTES);
            copies.push_back({i * PATCH_BYTES, fresh[i].first * PATCH_BYTES, PATCH_BYTES});
        }
        VkMemoryBarrier2 prior{VK_STRUCTURE_TYPE_MEMORY_BARRIER_2, nullptr,
            VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_READ_BIT,
            VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT};
        VkDependencyInfo reuse{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
        reuse.memoryBarrierCount = 1;
        reuse.pMemoryBarriers = &prior;
        if (flora_.measure) gpu_.mark(cmd,5,false);
        vkCmdPipelineBarrier2(cmd, &reuse);
        vkCmdCopyBuffer(cmd, staging_[f].buffer, vertices_.buffer, uint32_t(copies.size()), copies.data());
        VkMemoryBarrier2 mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER_2, nullptr, VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
                            VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_READ_BIT};
        VkDependencyInfo d{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
        d.memoryBarrierCount = 1;
        d.pMemoryBarriers = &mb;
        vkCmdPipelineBarrier2(cmd, &d);
        if (flora_.measure) gpu_.mark(cmd,5,true);
    }
    const auto staged=std::chrono::steady_clock::now();
    stats.admitted_ms=0;
    for (const auto& entry:fresh)
        stats.admitted_ms=std::max(stats.admitted_ms,std::chrono::duration<double,std::milli>(staged-entry.second.requested).count());

    stats.staging_ms=std::chrono::duration<double,std::milli>(staged-stamp).count();
    // The camera sits at zero; only directions and differences reach the card, so floats are enough.
    const double ty = std::tan(cam.fov / 2), tx = ty * gpu_.size.width / gpu_.size.height;
    const dvec3 right = cam.rot * dvec3(1, 0, 0), up = cam.rot * dvec3(0, 1, 0), back = cam.rot * dvec3(0, 0, 1);
    terrain::View view;
    view.pos = cam.pos;
    view.focal = gpu_.size.height/(2*ty)*(.85/pixel_budget);
    view.planes[0] = glm::normalize(right - back * tx);
    view.planes[1] = glm::normalize(-right - back * tx);
    view.planes[2] = glm::normalize(up - back * ty);
    view.planes[3] = glm::normalize(-up - back * ty);

    auto draws = streamer_.select(view);
    std::sort(draws.begin(), draws.end(), [&](const terrain::Draw& a, const terrain::Draw& c) {
        return glm::length(a.centre + world_.bodies[a.key.body].pos - cam.pos) < glm::length(c.centre + world_.bodies[c.key.body].pos - cam.pos);
    });
    stats.pending=streamer_.pending();
    if (flora_.measure) {
        stats.splits=stats.merges=0;
        for (auto& d:draws) {
            auto k=d.key;
            for (int i=0;i<4;++i)
                if (last_draws_.contains(k.child(i).id())) { ++stats.merges; break; }
            if (k.level) {
                --k.level;
                k.x/=2;
                k.y/=2;
                stats.splits+=last_draws_.contains(k.id());
            }
        }
        last_draws_.clear();
        for (auto& d:draws) last_draws_.insert(d.key.id());
    }
    stats.patches = draws.size();
    stats.missing = streamer_.missing();
    stats.resident = streamer_.resident();
    std::vector<Flora::Patch> plants;
    plants.reserve(std::min(draws.size(), size_t(Flora::MOST)));
    const Weather* weather = scene.ecology && scene.ecology->weather ? &*scene.ecology->weather : nullptr;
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
        p.sun = vec3(glm::normalize(scene.star-b.pos));
        p.radius = float(b.radius);
        p.hydro = vec4(0);
        if (weather && !p.kind) {
            auto state = weather->sample(d.centre);
            p.hydro = vec4(Weather::stage(state.discharge), std::min(1.,state.soil*.009+state.rain*.4),
                           std::min(1.,state.snow*.1), state.toxin);
        }
        out[i] = p;
        const uint32_t shift = uint32_t(std::max(0., std::round(std::log2(b.radius / PlanetProfile::legacy_radius))));
        if (!scene.studio.isolated() && overlay == 0 && b.kind == Kind::Planet &&
            plants.size() < Flora::MOST && d.key.level <= FLORA_GRASS_LEVEL + shift &&
            d.key.level + 7 >= FLORA_TREE_LEVEL + shift &&
            glm::length(d.centre - (cam.pos - b.pos)) <= Flora::RANGE + 2 * to / terrain::DETAIL) {
            plants.push_back({p.offset, p.morph_from, p.centre, p.morph_to,
                              d.slot * terrain::VERTS, uint32_t(d.key.face) | (uint32_t(d.key.level) << 8) | (shift << 16), d.key.x, d.key.y,
                              (b.geology ? b.geology->density : 1.f) * (scene.ecology ? float(Ecology::productivity(scene.ecology->sample(d.centre))) : 1.f),
                              uint32_t(p.hydro.y*63+.5f) | (uint32_t(p.hydro.z*31+.5f) << 6) |
                              (b.geology ? b.geology->woody_bank<<16 : 0u)});
        }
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
    const double sun = glm::length(scene.star-cam.pos);
    push.sun = vec4(vec3((scene.star-cam.pos) / sun), std::asin(std::min(world_.sun_radius / sun, 1.0)));
    push.exposure = exposure;
    const Shown shown = put_things(scene, things_[f].mapped);
    push.shades = shown.shades;
    {
        // Each asset's own shadow box, so that it does not shade itself.
        std::unordered_map<uint32_t, int> own;
        const auto* td = static_cast<const ThingData*>(things_[f].mapped);
        for (uint32_t i = 0; i < shown.shades; ++i)
            if (shown.kinds[i] == Thing::Proxy) own[uint32_t(td[i].seed)] = int(i);
        // The assets' shadow map: 64 m square, a little ahead of the camera, snapped to its texels so edges stay still.
        const dvec3 sun_dir = -cam.pos / sun, x = glm::normalize(glm::cross(sun_dir, std::abs(sun_dir.y) < 0.9 ? dvec3(0, 1, 0) : dvec3(1, 0, 0)));
        const dvec3 y = glm::cross(sun_dir, x), up_here = glm::normalize(cam.pos - world_.nearest(cam.pos).pos);
        dvec3 ahead = cam.forward() - up_here * glm::dot(cam.forward(), up_here);
        ahead = glm::length(ahead) > 1e-3 ? glm::normalize(ahead) : dvec3(0);
        Assets::Shadow& sh = assets_.shadow;
        sh = {};
        if (!scene.props.empty() && assets_.mesh_shadows) {
            const double reach = 32, texel = 2 * reach / Assets::SHADOW_MAP;
            dvec3 m = cam.pos + ahead * reach * 0.35;
            const double a = glm::dot(m, x), b = glm::dot(m, y);
            m += x * (std::floor(a / texel) * texel - a) + y * (std::floor(b / texel) * texel - b);
            sh = {m, sun_dir, x, y, reach};
        }
        assets_.update(cmd, scene.props, cam, gpu_.size, own);
        sky_.props = {};
        if (assets_.shadow_on())
            sky_.props = {vec3(sh.across), float(sh.reach), vec3(sh.along), 1u, vec3(sh.sun), vec3(sh.middle - cam.pos)};
    }
    const ShipState& ship = scene.ship;
    const bool ship_near = ship.mass > 0 && glm::length(ship.pos - cam.pos) < 60e3;
    push.ship = hull_.update(ship, cam, scene.star);
    push.ship_rot = vec4(ship.rot.x, ship.rot.y, ship.rot.z, ship.rot.w);
    push.ship_at = vec4(vec3(ship.pos - cam.pos), ship_near ? 1 : 0);
    suit_.studio = scene.studio;
    push.suit = suit_.update(scene.body, scene.residents, cam, scene.person ? 0 : -1, sky_.layout, offsetof(Push, suit), scene.star);
    push.portrait = portrait_.update(suit_, cam);
    portrait_.suit_wire = scene.studio.mode == 3;
    push.things = things_[f].address;
    const Body& near_body = world_.nearest(cam.pos);
    const dvec3 ground_up = glm::normalize(cam.pos - near_body.pos);
    // Behind the body's edge the sun is gone; the edge lies lower the higher one is.
    const double edge = -std::sqrt(std::max(0.0, 1 - std::pow(near_body.radius / glm::length(cam.pos - near_body.pos), 2)));
    const double rise = glm::dot(ground_up, (scene.star-cam.pos) / sun);
    push.ground = vec4(vec3(ground_up), glm::smoothstep(edge - 0.02, edge + 0.03, rise));
    sky_.overlay = overlay;
    const auto& planet=world_.bodies.front();
    const auto& areas=scene.trial_clearings.empty() && planet.geology ?
                      planet.geology->clearings : scene.trial_clearings;
    sky_.flora = flora_.prepare(plants, scene.ecology, areas, cam.pos-planet.pos);
    last_eye_ = cam.pos;
    stats.plants=flora_.previous;
    stats.grass_detail=flora_.previous_detail;
    stats.flora_patches = flora_.patches();
    sky_.coverage = weather ? &weather->clouds() : nullptr;
    sky_.wind = sky_.weather = sky_.ocean = sky_.waves = vec4(0);
    double snow=0;
    if (weather && near_body.kind == Kind::Planet) {
        auto s = weather->sample(ground_up);
        snow=s.snow*.1;
        double time = double(scene.ecology->clock.elapsed_us)*1e-6;
        double height = glm::length(cam.pos-near_body.pos)-near_body.radius;
        double tide = near_body.sea + weather->profile.tide_m*std::sin(6.283185307179586*time/36000);
        auto water = weather->water(ground_up,time);
        sky_.wind = vec4(vec3(s.wind),s.storm);
        sky_.weather = vec4(s.cloud,s.rain,near_body.climate(ground_up).temperature+s.anomaly,s.humidity);
        sky_.ocean = vec4(near_body.radius+tide,height-tide,std::min(.85,.035*glm::length(s.wind)),
                          std::remainder(glm::dot(ground_up*near_body.radius,dvec3(.31,.17,.23))-1.4*time,6.283185307179586));
        double flash = s.storm*std::exp(-20*std::fmod(time,17.3));
        sky_.waves = vec4(std::max(0.,water.surface-height),std::fmod(time,3600.),flash,
                          1-glm::smoothstep(6000.,10000.,height));
    }
    sky_.pushers.fill(vec4(0));
    if (scene.person && scene.person->on_ground && !scene.person->aboard)
        sky_.pushers[0] = vec4(vec3(scene.person->feet - cam.pos), .65f);
    push.frame = sky_.start(cmd, cam, exposure, grade, scene.site, stones_.update(cam, scene.site, snow), scene.star);
    vkCmdPushConstants(cmd, sky_.layout, Sky::STAGES, 0, sizeof push, &push);
    sky_.bind(cmd);
    sky_.tables(cmd);
    sky_.relief(cmd);
    flora_.make(cmd);
    hull_.shade(cmd, ship_near ? shade_pipe_ : VK_NULL_HANDLE);
    assets_.shade(cmd, asset_shade_);
    suit_.shade(cmd, suit_shade_pipe_, [&] { portrait_.shade_all(cmd, head_); });
    portrait_.shade(cmd, head_, suit_);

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
    const bool isolated = scene.studio.isolated();
    if (isolated) ca.clearValue.color = {{.115f,.12f,.13f,1}};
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
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, suit_pipe_);
    suit_.draw(cmd);
    portrait_.draw(cmd, head_);
    gpu_.mark(cmd, 4, false);
    assets_.draw(cmd, asset_closed_, asset_open_);
    gpu_.mark(cmd, 4, true);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, thing_pipe_);
    auto draw_thing = [&](uint32_t i) {
        const uint32_t k = shown.kinds[i];
        if (k != Thing::Shade && k != Thing::Proxy) commands::draw(cmd, k == Thing::Ball || k == Thing::Flame ? 48 * 24 * 6 : 6 * 6, 1, 0, i);
    };
    if (!isolated) {
        uint32_t first_crop = shown.clear_first;
        while (first_crop && shown.kinds[first_crop-1] == Thing::Crop) --first_crop;
        for (uint32_t i = 0; i < first_crop; ++i) draw_thing(i);
        if (first_crop < shown.clear_first)
            commands::draw(cmd, 4 * 10 * 5 * 6, shown.clear_first-first_crop, 0, first_crop);
        if (ship_near) {
            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, ship_pipe_);
            hull_.draw(cmd);
        }
        if (sky_.flora) {
            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, flora_pipe_);
            flora_.draw(cmd);
        }
        gpu_.mark(cmd, 0, false);
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, terrain_pipe_);
        vkCmdBindIndexBuffer(cmd, index_.buffer, 0, VK_INDEX_TYPE_UINT16);
        for (uint32_t i = 0; i < draws.size(); ++i)
            commands::indexed(cmd, index_count_, 1, 0, int32_t(draws[i].slot * terrain::VERTS), i);
        gpu_.mark(cmd, 0, true);
        gpu_.mark(cmd, 3, false);
        if (sky_.ocean.x > 0) {
            for (uint32_t i = 0; i < draws.size(); ++i)
                if (draws[i].channel && out[i].hydro.x > .001f)
                    commands::indexed(cmd, index_count_, 1, 0, int32_t(draws[i].slot * terrain::VERTS), i + terrain::SLOTS);
            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, water_pipe_);
            commands::draw(cmd, 3, 1, 0, 0);
        }
        gpu_.mark(cmd, 3, true);
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, stone_pipe_);
        stats.stones=stones_.instances();
        stats.stone_calls=stones_.calls();
        stones_.draw(cmd);
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, sky_pipe_);
        commands::draw(cmd, 3, 1, 0, 0);
    }
    vkCmdEndRendering(cmd);

    // Clouds, as far as nothing stands before them; then what one sees through: glass, flames, the beam.
    const VkPipelineStageFlags2 READS = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
    gpu_.barrier(cmd, seen_depth_.image, ATTACH, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, COLOR | Z, CW | ZW, READS, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
                 VK_IMAGE_ASPECT_DEPTH_BIT);
    if (!isolated) sky_.clouds(cmd);
    gpu_.barrier(cmd, color_.image, ATTACH, ATTACH, COLOR, CW, COLOR, CW | VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT);
    gpu_.barrier(cmd, depth_.image, ATTACH, ATTACH, Z, ZW, Z, ZW, VK_IMAGE_ASPECT_DEPTH_BIT);
    ca.loadOp = da.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    ca.storeOp = da.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    ca.resolveMode = VK_RESOLVE_MODE_AVERAGE_BIT;
    ca.resolveImageView = resolved_.view;
    ca.resolveImageLayout = ATTACH;
    da.resolveMode = VK_RESOLVE_MODE_NONE;
    vkCmdBeginRendering(cmd, &ri);
    if (!isolated) {
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, clouds_pipe_);
        commands::draw(cmd, 3, 1, 0, 0);
    }
    if (ship_near) {
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, glass_pipe_);
        hull_.draw_glass(cmd);
    }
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
    commands::draw(cmd, 3, 1, 0, 0);
    return cmd;
}

void Renderer::finish(VkCommandBuffer cmd) {
    vkCmdEndRendering(cmd);
    gpu_.barrier(cmd, gpu_.target(), VK_IMAGE_LAYOUT_ATTACHMENT_OPTIMAL, gpu_.final_layout(), VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                 VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_MEMORY_READ_BIT);
    gpu_.end();
}

std::vector<Renderer::DrawnTree> Renderer::trees_drawn() {
    vkDeviceWaitIdle(gpu_.device);
    std::vector<DrawnTree> out;
    for (const auto& t : flora_.trees()) out.push_back({last_eye_ + glm::dvec3(t.pos), t.size, t.kind});
    return out;
}
