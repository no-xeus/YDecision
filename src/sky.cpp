#include "commands.h"
#include "sky.h"
#include "relief_stamps.h"
#include "sites.h"
#include <algorithm>
#include <chrono>
#include <cstring>

using glm::dvec3;
using glm::vec3;

static const uint32_t TABLES[] =
#include "tables.comp.inc"
    ;
static const uint32_t METER[] =
#include "meter.comp.inc"
    ;
static const uint32_t PUFFS[] =
#include "puffs.comp.inc"
    ;
static const uint32_t CLOUDS[] =
#include "clouds.comp.inc"
    ;
static const uint32_t RELIEF[] =
#include "relief.comp.inc"
    ;

// Both as in shaders/common.glsl.
struct AirData {
    vec3 centre;
    float radius;
    vec3 blue;
    float thins;
    vec3 haze;
    float haze_thins;
    vec3 ozone;
    float top;
    vec3 sun;
    float high, low;
    uint32_t layer;
    float cloudy, cloud_low, cloud_high;
};
static_assert(sizeof(AirData) == 100);
struct FrameData {
    uint32_t airs;
    float exposure, time, dt;
    uint32_t count, fresh;
    glm::vec2 size;
    VkDeviceAddress eye;
    uint32_t at_once, maps, make;
    vec3 map_centre;
    float map_radius, map_high;
    vec3 old_right, old_up, old_back, moved;
    VkDeviceAddress stones;
    vec3 stone_across, stone_along;
    glm::vec2 stone_zero;
    uint32_t has_stones;
    AirData air[4];
    Sky::Relief map[Sky::MAPS];
    CameraGrade grade;
    glm::vec4 site_right, site_forward;
    uint32_t surface;
    float site_height;
    uint32_t overlay;
    glm::vec4 wind;
    glm::vec4 pushers[8];
    VkDeviceAddress flora;
    uint32_t has_flora;
    Sky::PropShadow props;
    glm::vec4 weather, ocean, waves;
    Weather::CloudMap coverage;
    relief::Batch stamps;
};
static_assert(offsetof(FrameData, flora) == 1176 && offsetof(FrameData, props) == 1188 && sizeof(Sky::PropShadow) == 56);
// Frame.weather onwards in shaders/common.glsl (scalar layout): after the assets' shadow map.
static_assert(offsetof(FrameData, weather) == 1244 && offsetof(FrameData, coverage) == 1292 && sizeof(Weather::CloudMap) == 2197 * 4);
static_assert(offsetof(FrameData, stamps) == 1292 + 2197 * 4);
static_assert(offsetof(FrameData, grade) == 972 && offsetof(FrameData, surface) == 1020);
static_assert(offsetof(FrameData, stones) == 120 && offsetof(FrameData, air) == 164 && sizeof(Sky::Relief) == 68);

static constexpr VkImageUsageFlags BOTH = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT;
static constexpr uint32_t SEEN = 25, MADE = 12;
static constexpr VkFormat LIGHT = VK_FORMAT_R16G16B16A16_SFLOAT;

Sky::Sky(Gpu& gpu, const World& world) : gpu_(gpu), world_(world) {
    for (size_t i = 0; i < world.bodies.size() && airy_.size() < 4; ++i)
        if (world.bodies[i].air.density > 0) airy_.push_back(int(i));
    const uint32_t layers = uint32_t(std::max<size_t>(airy_.size(), 1));

    auto set_layout = [&](VkDescriptorType type, uint32_t n, VkShaderStageFlags stages) {
        std::vector<VkDescriptorSetLayoutBinding> b(n);
        std::vector<VkDescriptorBindingFlags> flags(n, VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT);
        for (uint32_t i = 0; i < n; ++i) b[i] = {i, type, 1, stages, nullptr};
        VkDescriptorSetLayoutBindingFlagsCreateInfo fi{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO, nullptr, n, flags.data()};
        VkDescriptorSetLayoutCreateInfo ci{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, &fi, 0, n, b.data()};
        VkDescriptorSetLayout l;
        VK(vkCreateDescriptorSetLayout(gpu.device, &ci, nullptr, &l));
        return l;
    };
    seen_layout_ = set_layout(VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, SEEN, STAGES);
    made_layout_ = set_layout(VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, MADE, VK_SHADER_STAGE_COMPUTE_BIT);
    const VkDescriptorPoolSize ps[] = {{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, SEEN * Gpu::FRAMES}, {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, MADE * Gpu::FRAMES}};
    VkDescriptorPoolCreateInfo pci{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, nullptr, 0, 2 * Gpu::FRAMES, 2, ps};
    VK(vkCreateDescriptorPool(gpu.device, &pci, nullptr, &pool_));
    for (int i = 0; i < Gpu::FRAMES; ++i) {
        const VkDescriptorSetLayout l[] = {seen_layout_, made_layout_};
        VkDescriptorSet s[2];
        VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, nullptr, pool_, 2, l};
        VK(vkAllocateDescriptorSets(gpu.device, &ai, s));
        seen_[i] = s[0], made_[i] = s[1];
    }
    VkSamplerCreateInfo sci{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    sci.magFilter = sci.minFilter = VK_FILTER_LINEAR;
    sci.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
    sci.maxLod = VK_LOD_CLAMP_NONE;
    sci.addressModeU = sci.addressModeV = sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    VK(vkCreateSampler(gpu.device, &sci, nullptr, &smooth_));
    sci.addressModeU = sci.addressModeV = sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    VK(vkCreateSampler(gpu.device, &sci, nullptr, &repeat_));
    sci.addressModeU = sci.addressModeV = sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sci.anisotropyEnable = VK_TRUE, sci.maxAnisotropy = 8;
    VK(vkCreateSampler(gpu.device, &sci, nullptr, &fine_));

    const VkDescriptorSetLayout both[] = {seen_layout_, made_layout_};
    const VkPushConstantRange range{STAGES, 0, PUSH};
    VkPipelineLayoutCreateInfo plci{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, nullptr, 0, 2, both, 1, &range};
    VK(vkCreatePipelineLayout(gpu.device, &plci, nullptr, &layout));

    stampGrids_.resize(world.bodies.size());
    for (size_t i=0; i<world.bodies.size(); ++i) {
        const auto& b = world.bodies[i];
        if (b.kind != Kind::Planet || !b.geology || !b.geology->count()) continue;
        auto& grids = stampGrids_[i];
        grids = gpu.make_buffer(b.geology->count()*relief::gridBytes,
            VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, true);
        relief::pack(grids.mapped, *b.geology);
    }
    for (Buffer& b : frames_) b = gpu.make_buffer(sizeof(FrameData), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, true);
    eye_ = gpu.make_buffer(16, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, true);
    memset(eye_.mapped, 0, 16);

    sun_ = gpu.make_table(LIGHT, {256, 64, 1}, layers, BOTH, VK_IMAGE_VIEW_TYPE_2D_ARRAY);
    again_ = gpu.make_table(LIGHT, {32, 32, 1}, layers, BOTH, VK_IMAGE_VIEW_TYPE_2D_ARRAY);
    dome_ = gpu.make_table(LIGHT, {64, 32, 1}, layers, BOTH, VK_IMAGE_VIEW_TYPE_2D_ARRAY);
    // One more layer than maps: the new one is made there while the old one is still in use.
    high_ = gpu.make_table(VK_FORMAT_R32_SFLOAT, {MAP, MAP, 1}, MAPS + 1, BOTH, VK_IMAGE_VIEW_TYPE_2D_ARRAY);
    shade_ = gpu.make_table(VK_FORMAT_R32G32_SFLOAT, {MAP, MAP, 1}, MAPS + 1, BOTH, VK_IMAGE_VIEW_TYPE_2D_ARRAY);
    show(5, high_.view, smooth_);
    show(6, shade_.view, smooth_);
    store(3, high_.view);
    store(4, shade_.view);
    relief_[0] = compute(RELIEF, 0);
    relief_[1] = compute(RELIEF, 1);
    puff_ = gpu.make_table(VK_FORMAT_R8G8B8A8_UNORM, {128, 128, 128}, 1, BOTH, VK_IMAGE_VIEW_TYPE_3D);
    show(7, puff_.view, repeat_);
    store(5, puff_.view);
    puffs_ = compute(PUFFS);
    clouds_[0] = compute(CLOUDS, 0);
    clouds_[1] = compute(CLOUDS, 1);
    fresh_ = {&sun_, &again_, &dome_, &high_, &shade_, &puff_};
    show(2, sun_.view, smooth_);
    show(3, again_.view, smooth_);
    show(4, dome_.view, smooth_);
    store(0, sun_.view);
    store(1, again_.view);
    store(2, dome_.view);
    for (int i = 0; i < 3; ++i) tables_[i] = compute(TABLES, i);
    meter_ = compute(METER);
}

Sky::~Sky() {
    vkDeviceWaitIdle(gpu_.device);
    for (VkPipeline p : tables_) vkDestroyPipeline(gpu_.device, p, nullptr);
    for (VkPipeline p : relief_) vkDestroyPipeline(gpu_.device, p, nullptr);
    for (VkPipeline p : clouds_) vkDestroyPipeline(gpu_.device, p, nullptr);
    vkDestroyPipeline(gpu_.device, puffs_, nullptr);
    drop_clouds();
    vkDestroyPipeline(gpu_.device, meter_, nullptr);
    for (Image* i : {&sun_, &again_, &dome_, &high_, &shade_, &puff_}) gpu_.drop(*i);
    for (Buffer& b : frames_) gpu_.drop(b);
    for (Buffer& b : stampGrids_) if (b.buffer) gpu_.drop(b);
    gpu_.drop(eye_);
    vkDestroyPipelineLayout(gpu_.device, layout, nullptr);
    vkDestroySampler(gpu_.device, smooth_, nullptr);
    vkDestroySampler(gpu_.device, repeat_, nullptr);
    vkDestroySampler(gpu_.device, fine_, nullptr);
    vkDestroyDescriptorPool(gpu_.device, pool_, nullptr);
    vkDestroyDescriptorSetLayout(gpu_.device, seen_layout_, nullptr);
    vkDestroyDescriptorSetLayout(gpu_.device, made_layout_, nullptr);
}

VkPipeline Sky::compute(std::span<const uint32_t> code, int part) {
    const VkShaderModule m = gpu_.shader(code);
    const VkSpecializationMapEntry e{0, 0, 4};
    const VkSpecializationInfo s{1, &e, 4, &part};
    VkComputePipelineCreateInfo ci{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
    ci.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_COMPUTE_BIT, m, "main", &s};
    ci.layout = layout;
    VkPipeline p;
    VK(vkCreateComputePipelines(gpu_.device, VK_NULL_HANDLE, 1, &ci, nullptr, &p));
    vkDestroyShaderModule(gpu_.device, m, nullptr);
    return p;
}

void Sky::show(uint32_t binding, VkImageView view, VkSampler s, int set) {
    // The finished picture and its depth change their use; all else stays general.
    const VkImageLayout l = binding < 2 || binding >= 12 ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_GENERAL;
    const VkDescriptorImageInfo ii{s, view, l};
    for (int i = 0; i < Gpu::FRAMES; ++i) {
        if (set >= 0 && set != i) continue;
        const VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, seen_[i], binding, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &ii, nullptr, nullptr};
        vkUpdateDescriptorSets(gpu_.device, 1, &w, 0, nullptr);
    }
}
void Sky::store(uint32_t binding, VkImageView view, int set) {
    const VkDescriptorImageInfo ii{VK_NULL_HANDLE, view, VK_IMAGE_LAYOUT_GENERAL};
    for (int i = 0; i < Gpu::FRAMES; ++i) {
        if (set >= 0 && set != i) continue;
        const VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, made_[i], binding, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &ii, nullptr, nullptr};
        vkUpdateDescriptorSets(gpu_.device, 1, &w, 0, nullptr);
    }
}

void Sky::wait(VkCommandBuffer cmd) {
    VkMemoryBarrier2 mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER_2, nullptr, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
                        VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT,
                        VK_ACCESS_2_SHADER_SAMPLED_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT};
    VkDependencyInfo d{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
    d.memoryBarrierCount = 1;
    d.pMemoryBarriers = &mb;
    vkCmdPipelineBarrier2(cmd, &d);
}

void Sky::resize(VkImageView scene, VkImageView depth) {
    show(0, scene, smooth_);
    show(1, depth, smooth_);
    drop_clouds();
    const VkExtent3D half{(gpu_.size.width + 1) / 2, (gpu_.size.height + 1) / 2, 1};
    auto make = [&](VkFormat f) { return gpu_.make_table(f, half, 1, BOTH, VK_IMAGE_VIEW_TYPE_2D); };
    now_ = make(LIGHT);
    now_far_ = make(VK_FORMAT_R32_SFLOAT);
    store(6, now_.view);
    store(7, now_far_.view);
    fresh_.push_back(&now_);
    fresh_.push_back(&now_far_);
    static_assert(Gpu::FRAMES == 2);   // each frame reads what the other one left
    for (int i = 0; i < 2; ++i) {
        cloud_[i] = make(LIGHT);
        cloud_far_[i] = make(VK_FORMAT_R32_SFLOAT);
        fresh_.push_back(&cloud_[i]);
        fresh_.push_back(&cloud_far_[i]);
    }
    for (int i = 0; i < 2; ++i) {
        store(8, cloud_[i].view, i);
        store(9, cloud_far_[i].view, i);
        show(8, cloud_[i].view, smooth_, i);
        show(9, cloud_[1 - i].view, smooth_, i);
        show(10, cloud_far_[i].view, smooth_, i);
        show(11, cloud_far_[1 - i].view, smooth_, i);
    }
    count_ = 0;
}

void Sky::drop_clouds() {
    for (Image* i : {&now_, &now_far_, &cloud_[0], &cloud_[1], &cloud_far_[0], &cloud_far_[1]}) gpu_.drop(*i);
}

void Sky::clouds(VkCommandBuffer cmd) {
    for (VkPipeline p : clouds_) {
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, p);
        commands::dispatch(cmd, (gpu_.size.width / 2 + 8) / 8, (gpu_.size.height / 2 + 8) / 8, 1);
        wait(cmd);
    }
}

void Sky::bind(VkCommandBuffer cmd) {
    const VkDescriptorSet s[] = {seen_[gpu_.frame], made_[gpu_.frame]};
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, 2, s, 0, nullptr);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, layout, 0, 2, s, 0, nullptr);
}

VkDeviceAddress Sky::start(VkCommandBuffer cmd, const Camera& cam, float exposure, const CameraGrade& grade, const Site* site, const Stones::Seen& stones, glm::dvec3 star) {
    for (Image* i : fresh_)
        gpu_.barrier(cmd, i->image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL, VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT, 0,
                     VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT);
    fresh_.clear();

    const double now = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    FrameData& d = *static_cast<FrameData*>(frames_[gpu_.frame].mapped);
    d.airs = uint32_t(airy_.size());
    d.exposure = exposure;
    d.grade = grade;
    d.surface = site ? uint32_t(site->surface) : 0;
    d.overlay = overlay;
    if (coverage) d.coverage = *coverage;
    d.weather = weather; d.ocean = ocean; d.waves = waves;
    d.wind = wind;
    for (size_t i = 0; i < pushers.size(); ++i) d.pushers[i] = pushers[i];
    d.flora = flora;
    d.has_flora = flora != 0;
    d.props = props;
    if (site) {
        const auto offset = site->local(cam.pos);
        d.site_height = float(glm::dot(cam.pos-site->centre,glm::cross(site->right,site->forward)));
        d.site_right = glm::vec4(site->right, offset.x);
        d.site_forward = glm::vec4(site->forward, offset.y);
    }
    d.dt = float(std::clamp(now - last_, 0.0, 0.1));
    d.time = float(std::fmod(now, 36000.0));
    d.count = count_;
    d.fresh = count_ == 0 || glm::length(cam.pos - was_at_) > std::max(2e3, glm::length(cam.vel) * 0.5 + world_.nearest(cam.pos).altitude(cam.pos) * 0.5);
    d.size = {gpu_.size.width, gpu_.size.height};
    d.eye = eye_.address;
    d.stones = stones.at;
    d.stone_across = stones.across;
    d.stone_along = stones.along;
    d.stone_zero = stones.zero;
    d.has_stones = stones.at != 0;
    if (replay_time>=0) {
        d.time=float(replay_time);
        d.dt=1.f/60.f;
    }
    d.at_once = at_once;
    // The nearest first: what lies behind it is seen through it.
    std::vector<int> order = airy_;
    std::sort(order.begin(), order.end(), [&](int a, int b) { return glm::length(world_.bodies[size_t(a)].pos - cam.pos) < glm::length(world_.bodies[size_t(b)].pos - cam.pos); });
    for (size_t i = 0; i < order.size(); ++i) {
        const Body& b = world_.bodies[size_t(order[i])];
        AirData a{};
        a.centre = vec3(b.pos - cam.pos);
        a.radius = float(b.radius);
        a.blue = vec3(b.air.blue);
        a.thins = float(b.air.thins);
        a.haze = vec3(b.air.haze);
        a.haze_thins = float(b.air.haze_thins);
        a.ozone = vec3(b.air.ozone);
        a.top = float(b.air.top);
        a.sun = vec3(glm::normalize(star-b.pos));
        a.high = float(glm::length(cam.pos - b.pos) - b.radius);
        a.low = float(b.low - 500);
        a.layer = uint32_t(std::find(airy_.begin(), airy_.end(), order[i]) - airy_.begin());
        a.cloudy = float(b.air.cloudy);
        a.cloud_low = float(b.air.cloud_low);
        a.cloud_high = float(b.air.cloud_high);
        d.air[i] = a;
    }
    if (good_ && glm::length(maps_[0].sun-vec3(glm::normalize(star-world_.nearest(cam.pos).pos))) > .01f)
        d.fresh = 1;
    plan_relief(cam,star);
    const Body& b = world_.bodies[size_t(map_body_)];
    d.maps = uint32_t(good_);
    d.make = uint32_t(std::max(make_, 0));
    d.stamps.count = 0;
    const auto& grids = stampGrids_[size_t(map_body_)];
    if (make_ >= 0 && grids.buffer) {
        const auto& m = maps_[d.make];
        relief::project(d.stamps, *b.geology, grids.address, b.radius, m.mid, m.east, m.north, m.half_wide, MAP);
    }
    d.map_centre = vec3(b.pos - cam.pos);
    d.map_radius = float(b.radius);
    d.map_high = float(glm::length(cam.pos - b.pos) - b.radius);
    for (int i = 0; i < MAPS; ++i) d.map[i] = maps_[size_t(i)];
    d.old_right = vec3(was_rot_ * dvec3(1, 0, 0));
    d.old_up = vec3(was_rot_ * dvec3(0, 1, 0));
    d.old_back = vec3(was_rot_ * dvec3(0, 0, 1));
    d.moved = vec3(cam.pos - was_at_);
    was_rot_ = cam.rot;
    last_ = now;
    was_at_ = cam.pos;
    ++count_;
    return frames_[gpu_.frame].address;
}

void Sky::tables(VkCommandBuffer cmd) {
    if (ready_) return;
    ready_ = true;
    if (airy_.empty()) return;
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, puffs_);
    commands::dispatch(cmd, 32, 32, 32);
    const uint32_t layers = uint32_t(airy_.size());
    const uint32_t size[3][2] = {{32, 8}, {4, 4}, {8, 4}};
    for (int i = 0; i < 3; ++i) {
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, tables_[i]);
        commands::dispatch(cmd, size[i][0], size[i][1], layers);
        wait(cmd);
    }
}

// Rebuild one layer per frame when the camera moves or the apparent star
// shifts by about a tenth of its angular radius. Drop all layers on large jumps.
void Sky::plan_relief(const Camera& cam, glm::dvec3 star) {
    const Body& b = world_.nearest(cam.pos);
    const vec3 sunlight = vec3(glm::normalize(star-b.pos));

    const int index = int(&b - world_.bodies.data());
    if (index != map_body_ || (good_ && glm::length(maps_[0].sun-sunlight) > .01f)) {
        map_body_ = index;
        good_ = spare_ = 0;
    }
    const dvec3 up = glm::normalize(cam.pos - b.pos);
    const double high = std::max(glm::length(cam.pos - b.pos) - b.radius - b.high, 0.0);
    make_ = -1;
    // The widest first: the finer ones look up in it what stands further away.
    auto stale = [&](int i) {
        if (i < MAPS - good_) return true;
        const Relief& m = maps_[size_t(i - (MAPS - good_))];
        const double off = std::acos(std::min(glm::dot(glm::normalize(dvec3(m.mid)), up), 1.0));
        return off > 0.3 * m.half_wide || glm::length(m.sun-sunlight) > .0005f;
    };
    int pick = -1;
    if (good_ < MAPS) pick = MAPS - 1 - good_;
    else
        for (int i = MAPS - 1; i >= 0 && pick < 0; --i)
            if (stale(i) && high < maps_[size_t(i)].half_wide * b.radius * 8) pick = i;
    if (pick < 0) return;
    Relief m{};
    const dvec3 east = glm::normalize(glm::cross(std::abs(up.y) < 0.9 ? dvec3(0, 1, 0) : dvec3(1, 0, 0), up));
    m.mid = vec3(up);
    m.half_wide = float(2000.0 * std::pow(4.0, pick) / b.radius);
    if (pick == MAPS - 1) m.half_wide = std::max(m.half_wide, 1.6f);
    m.east = vec3(east);
    m.north = vec3(glm::cross(up, east));
    m.radius = float(b.radius);
    m.layer = uint32_t(spare_);
    m.sun = sunlight;
    m.kind = b.kind == Kind::Moon;
    m.top = float(b.high);
    if (good_ < MAPS) {
        for (int i = good_; i > 0; --i) maps_[size_t(i)] = maps_[size_t(i - 1)];
        maps_[0] = m;
        make_ = 0;
        ++good_;
        // Layers are handed out in order until all are in use.
        spare_ = good_;
    } else {
        const int old = int(maps_[size_t(pick)].layer);
        maps_[size_t(pick)] = m;
        make_ = pick;
        spare_ = old;
    }
}

void Sky::relief(VkCommandBuffer cmd) {
    if (make_ < 0) return;
    // A previous frame can still be sampling a layer being recycled.
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                         VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 0, nullptr);
    for (VkPipeline p : relief_) {
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, p);
        commands::dispatch(cmd, MAP / 8, MAP / 8, 1);
        wait(cmd);
    }
}

void Sky::meter(VkCommandBuffer cmd) {
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, meter_);
    commands::dispatch(cmd, 1, 1, 1);
    wait(cmd);
}
