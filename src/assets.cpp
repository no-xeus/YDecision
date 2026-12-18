#include "assets.h"
#include <algorithm>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <stdexcept>

using glm::dvec3;
using glm::vec3;
using glm::vec4;

namespace {
constexpr uint32_t PER = yda::SLOTS;                           // albedo, normal, ORM, detail (an empty detail stays blank)
constexpr uint32_t SETS = 256, SLOTS = SETS * PER;             // texture sets, shared where the sheets are the same
constexpr uint64_t VERTEX_ARENA = 96ull << 20, INDEX_ARENA = 48ull << 20, RANGES = 1 << 16;
constexpr uint64_t STAGING = 32ull << 20;                      // per frame; the largest level that can stream (4096 px BC7 is 16 MiB)
constexpr uint32_t INSTANCES = 1 << 18, DRAWS = 1 << 13;
constexpr double FADE_S = 0.3;                                 // a LOD change crosses over this long
constexpr double LINGER_S = 2.0;                               // what is wanted less stays this long first
constexpr uint64_t HEAD_READ = 64 << 10;

// As in shaders/asset.glsl.
struct InstanceData {
    vec3 at;              // pivot from the camera
    float scale;
    vec4 rot;
    uint32_t material;    // of the whole draw, in the material view; else ~0
    uint32_t lod;
    uint32_t textures;    // first of its four descriptors
    float fade;           // 0 whole; > 0 coming in, < 0 going out, by that share
    uint32_t id;          // of the prop, to find its own shadow box among the things
    uint32_t levels;      // finest texture level on the card, for mode 5
    int32_t self;         // its own shadow box among the things, or -1
    float glow;           // > 0: inside a ship, lit by its cabin lamps at this strength instead of sun and sky
    float opacity;        // glazing: share of the light from behind it stopped at normal incidence; else 1
    float detail;         // metres one detail tile covers in asset space; 0: no detail slot
};
static_assert(sizeof(InstanceData) == 72);
struct FrameData {
    VkDeviceAddress vertices, instances, ranges;
    uint32_t mode;
    int32_t preview_level;
    float time;
    uint32_t pad;
};
static_assert(sizeof(FrameData) == 40);

double seconds() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
constexpr uint32_t NO_SLOT = ~0u;
}  // namespace

// One albedo, normal, ORM and (where the file has one) detail map on the card. Assets whose metadata gives the same texture key (every level of every
// slot, see yda::Facts) share one; an asset without content digests has one of its own. A set holds descriptor slots
// only while some level of it is on the card.
struct Assets::Textures {
    yda::Digest key{};
    bool shareable = false;
    uint32_t number = 0;                  // for the plan: who shares with whom
    uint32_t set = NO_SLOT;               // descriptors PER * set .. + PER - 1, while on the card
    Image image[PER];
    uint32_t top[PER] = {99, 99, 99, 99}; // file level held as the image's level 0; 99: none
    uint32_t mips[PER] = {}, width[PER] = {}, format[PER] = {};
    std::vector<uint64_t> cost;           // what each group adds to it on the card
};

Assets::Assets(Gpu& gpu, std::span<const VkDescriptorSetLayout> scene_sets, uint32_t push_bytes, VkShaderStageFlags push_stages)
    : gpu_(gpu), vertex_arena_(VERTEX_ARENA), index_arena_(INDEX_ARENA), range_arena_(RANGES) {
    const VkShaderStageFlags both = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    const VkDescriptorSetLayoutBinding b[2] = {{0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, SLOTS, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
                                               {1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, both, nullptr}};
    const VkDescriptorBindingFlags flags[2] = {VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT, 0};
    VkDescriptorSetLayoutBindingFlagsCreateInfo fi{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO, nullptr, 2, flags};
    VkDescriptorSetLayoutCreateInfo ci{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, &fi, 0, 2, b};
    VK(vkCreateDescriptorSetLayout(gpu.device, &ci, nullptr, &set_layout_));
    std::vector<VkDescriptorSetLayout> all(scene_sets.begin(), scene_sets.end());
    if (all.size() != 2) throw std::runtime_error("assets expect the scene's two descriptor sets");
    all.push_back(set_layout_);
    const VkPushConstantRange range{push_stages, 0, push_bytes};   // the same as the scene's, so its push constants stay
    VkPipelineLayoutCreateInfo plci{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, nullptr, 0, uint32_t(all.size()), all.data(), 1, &range};
    VK(vkCreatePipelineLayout(gpu.device, &plci, nullptr, &layout));
    const VkDescriptorPoolSize ps[] = {{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, SLOTS * Gpu::FRAMES}, {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, Gpu::FRAMES}};
    VkDescriptorPoolCreateInfo pci{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, nullptr, 0, Gpu::FRAMES, 2, ps};
    VK(vkCreateDescriptorPool(gpu.device, &pci, nullptr, &pool_));
    for (auto& s : sets_) {
        VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, nullptr, pool_, 1, &set_layout_};
        VK(vkAllocateDescriptorSets(gpu.device, &ai, &s));
    }
    VkSamplerCreateInfo sci{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    sci.magFilter = sci.minFilter = VK_FILTER_LINEAR;
    sci.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
    sci.maxLod = VK_LOD_CLAMP_NONE;
    sci.addressModeU = sci.addressModeV = sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;   // trim sheets repeat along u
    sci.anisotropyEnable = VK_TRUE, sci.maxAnisotropy = 8;
    VK(vkCreateSampler(gpu.device, &sci, nullptr, &sampler_));

    const VkBufferUsageFlags dst = VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;
    vertices_ = gpu.make_buffer(VERTEX_ARENA, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | dst, false);
    indices_ = gpu.make_buffer(INDEX_ARENA, VK_BUFFER_USAGE_INDEX_BUFFER_BIT | dst, false);
    ranges_ = gpu.make_buffer(RANGES * 8, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, true);
    for (int f = 0; f < Gpu::FRAMES; ++f) {
        staging_[f] = gpu.make_buffer(STAGING, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, true);
        instances_[f] = gpu.make_buffer(INSTANCES * sizeof(InstanceData), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, true);
        commands_[f] = gpu.make_buffer(DRAWS * sizeof(VkDrawIndexedIndirectCommand), VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT, true);
        frame_data_[f] = gpu.make_buffer(sizeof(FrameData), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true);
    }
    const uint8_t zero[16] = {};
    blank_[0] = gpu.make_picture(VK_FORMAT_BC7_UNORM_BLOCK, 4, 1, zero);
    map = gpu.make_image(SHADOW_DEPTH, {SHADOW_MAP, SHADOW_MAP}, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, VK_SAMPLE_COUNT_1_BIT, VK_IMAGE_ASPECT_DEPTH_BIT);
    slot_views_.assign(SLOTS, VK_NULL_HANDLE);
    for (auto& w : written_) w.assign(SLOTS, VK_NULL_HANDLE);
    for (int f = 0; f < Gpu::FRAMES; ++f) {
        std::vector<VkDescriptorImageInfo> ii(SLOTS, {sampler_, blank_[0].view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL});
        const VkDescriptorBufferInfo bi{frame_data_[f].buffer, 0, sizeof(FrameData)};
        const VkWriteDescriptorSet w[2] = {
            {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, sets_[f], 0, 0, SLOTS, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, ii.data(), nullptr, nullptr},
            {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, sets_[f], 1, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, nullptr, &bi, nullptr}};
        vkUpdateDescriptorSets(gpu.device, 2, w, 0, nullptr);
    }
    for (uint32_t s = SETS; s-- > 0;) free_sets_.push_back(s);
}

Assets::~Assets() {
    vkDeviceWaitIdle(gpu_.device);
    for (auto& w : sheets_)
        if (auto t = w.lock())
            for (Image& i : t->image) gpu_.drop(i);
    for (Entry& e : entries_) e.textures.reset();
    for (Retired& r : retired_) gpu_.drop(r.image);
    gpu_.drop(blank_[0]);
    gpu_.drop(map);
    for (Buffer* b : {&vertices_, &indices_, &ranges_}) gpu_.drop(*b);
    for (int f = 0; f < Gpu::FRAMES; ++f)
        for (Buffer* b : {&staging_[f], &instances_[f], &commands_[f], &frame_data_[f]}) gpu_.drop(*b);
    vkDestroySampler(gpu_.device, sampler_, nullptr);
    vkDestroyDescriptorPool(gpu_.device, pool_, nullptr);
    vkDestroyPipelineLayout(gpu_.device, layout, nullptr);
    vkDestroyDescriptorSetLayout(gpu_.device, set_layout_, nullptr);
}

uint32_t Assets::add(const std::string& path) {
    if (auto it = by_path_.find(path); it != by_path_.end()) return it->second;
    const uint32_t id = uint32_t(entries_.size());
    Entry& e = entries_.emplace_back();
    e.path = path;
    e.asked = seconds();
    by_path_[path] = id;
    std::error_code ec;
    const uint64_t size = std::filesystem::file_size(path, ec);
    if (ec || size < sizeof(yda::Header)) {
        e.state = Entry::State::Bad;
        e.error = ec ? "cannot read " + path : "too short to be a .yda file";
        return id;
    }
    e.ticket = reader_.read(path, 0, std::min(size, HEAD_READ), 1e9f);
    tickets_[e.ticket] = id;
    return id;
}

void Assets::forget(uint32_t a) {
    if (a < entries_.size() && entries_[a].state == Entry::State::Open) sleep(entries_[a]);
}

// Off the card and out of memory, but still known: its facts stay for culling and planning.
void Assets::sleep(Entry& e) {
    evict(e, 0);
    if (e.textures) {
        Textures& t = *e.textures;
        bool others = false;
        for (const Entry& o : entries_) others |= &o != &e && o.textures.get() == &t && o.resident > 0;
        if (!others) {
            for (uint32_t s = 0; s < PER; ++s) {
                retire(t.image[s]);
                t.image[s] = {};
                t.top[s] = 99;
            }
            release_set(t);
        }
    }
    if (e.ticket) tickets_.erase(e.ticket), e.ticket = 0;
    e.file.reset();
    std::vector<uint8_t>().swap(e.head);
    e.arrived.clear();
    e.state = Entry::State::Dormant;
    e.want = e.target = 0;
}

void Assets::release_set(Textures& t) {
    if (t.set == NO_SLOT) return;
    for (uint32_t s = 0; s < PER; ++s) slot_views_[t.set * PER + s] = VK_NULL_HANDLE;
    // Frames still in flight may name it; it is handed out again only after they are done.
    retired_.push_back({frame_ + Gpu::FRAMES, {}, 0, 0, 0, 0, 0, 0, t.set});
    t.set = NO_SLOT;
    ++stats.sets_given;
}

bool Assets::limit_arenas(uint64_t vb, uint64_t ib) {
    if (vertex_arena_.used() || index_arena_.used()) return false;
    vertex_arena_ = yda::Arena(std::min(vb, VERTEX_ARENA));
    index_arena_ = yda::Arena(std::min(ib, INDEX_ARENA));
    return true;
}

bool Assets::limit_sets(uint32_t n) {
    if (free_sets_.size() != SETS) return false;
    free_sets_.clear();
    for (uint32_t s = std::min(n, SETS); s-- > 0;) free_sets_.push_back(s);
    set_cap_ = std::min(n, SETS);
    return true;
}

bool Assets::shares_textures(uint32_t a, uint32_t b) const {
    return a < entries_.size() && b < entries_.size() && entries_[a].textures && entries_[a].textures == entries_[b].textures;
}

const yda::Facts* Assets::facts(uint32_t a) const { return a < entries_.size() && entries_[a].file ? &entries_[a].facts : nullptr; }
const yda::Header* Assets::header(uint32_t a) const { return a < entries_.size() && entries_[a].file ? &entries_[a].file->header() : nullptr; }
bool Assets::ready(uint32_t a) const { return a < entries_.size() && entries_[a].resident > 0; }
uint32_t Assets::resident(uint32_t a) const { return a < entries_.size() ? entries_[a].resident : 0; }
std::string Assets::error(uint32_t a) const { return a < entries_.size() ? entries_[a].error : "no such asset"; }
std::pair<double, double> Assets::latency(uint32_t a) const {
    if (a >= entries_.size()) return {0, 0};
    const Entry& e = entries_[a];
    const double from = e.needed_at > 0 ? e.needed_at : e.asked;
    return {e.first_at > 0 ? (e.first_at - from) * 1e3 : 0, e.full_at > 0 ? (e.full_at - from) * 1e3 : 0};
}

// ---- reading

void Assets::open_head(Entry& e, std::vector<uint8_t> b) {
    std::error_code ec;
    const uint64_t size = std::filesystem::file_size(e.path, ec);
    // How much of the start is group 0: the header says how long the table is, the table where group 0 ends.
    uint64_t need = sizeof(yda::Header);
    if (b.size() >= sizeof(yda::Header)) {
        yda::Header h;
        memcpy(&h, b.data(), sizeof h);
        if (h.chunks > yda::limit::CHUNKS) need = 0;
        else {
            need = sizeof h + uint64_t(h.chunks) * sizeof(yda::Chunk);
            if (b.size() >= need)
                for (uint32_t i = 0; i < h.chunks; ++i) {
                    yda::Chunk c;
                    memcpy(&c, b.data() + sizeof h + i * sizeof c, sizeof c);
                    if (c.group == 0 && c.offset <= yda::limit::FILE) need = std::max(need, c.offset + c.size);
                }
        }
    }
    if (need > b.size() && need <= size && !ec) {   // read the rest of group 0
        e.ticket = reader_.read(e.path, 0, need, 1e9f);
        tickets_[e.ticket] = uint32_t(&e - entries_.data());
        return;
    }
    e.head = std::move(b);
    std::string why;
    e.file = yda::Asset::open(e.head, &why);
    if (e.file && !e.file->verify(&why)) e.file.reset();
    yda::Facts facts;
    if (e.file) {
        facts = yda::facts(*e.file);
        // Group 0 is all here: every payload in it must match its digest.
        why = yda::check_group(facts, e.file->chunks(), 0, e.head, 0);
        if (!why.empty()) e.file.reset(), ++stats.mismatched;
    }
    if (!e.file) {
        e.state = Entry::State::Bad;
        e.error = why;
        ++stats.refused;
        return;
    }
    const bool same = e.opened_once && facts.content && e.facts.content && facts.asset_digest == e.facts.asset_digest;
    e.state = Entry::State::Open;
    e.facts = std::move(facts);
    e.header = e.file->header();
    e.open_sided = yda::meta_string(e.file->meta(), "", "class") == "kit";
    // Glazing (recipe "surface": {"kind": "glazing", ...}): drawn see-through after the opaque scene, throws no shadow.
    e.glazed = yda::meta_string(e.file->meta(), "surface", "kind") == "glazing";
    e.opacity = e.glazed ? float(std::clamp(yda::meta_number(e.file->meta(), "surface", "opacity").value_or(0.08), 0.0, 1.0)) : 1.f;
    if (!e.opened_once || !same) {
        // First opened, or the file changed while it was let go: costs and texture set anew.
        std::fill(std::begin(e.mesh_cost), std::end(e.mesh_cost), 0);
        std::fill(std::begin(e.texture_cost), std::end(e.texture_cost), 0);
        for (const yda::Chunk& c : e.file->chunks()) {
            if (c.type == yda::MESH) e.mesh_cost[c.group] += uint64_t(c.p0) * sizeof(yda::Vertex) + uint64_t(c.p1) * 4;
            if (c.type == yda::TEXM) e.texture_cost[c.group] += c.size;
        }
        e.evicted.assign(e.facts.groups, false);
        e.textures.reset();
        if (e.facts.texture_key)
            for (auto& w : sheets_)
                if (auto t = w.lock(); t && t->shareable && t->key == *e.facts.texture_key) e.textures = t;
        if (!e.textures) {
            auto t = std::make_shared<Textures>();
            t->shareable = bool(e.facts.texture_key);
            if (t->shareable) t->key = *e.facts.texture_key;
            t->number = next_sheet_++;
            for (uint32_t s = 0; s < PER; ++s)
                if (const yda::Chunk* c = e.file->find(yda::TEXM, s, 0)) t->mips[s] = uint32_t(e.file->mips(s)), t->width[s] = c->p1, t->format[s] = c->p0;
            t->cost.assign(e.texture_cost, e.texture_cost + e.facts.groups);
            e.textures = t;
            std::erase_if(sheets_, [](const auto& w) { return w.expired(); });
            sheets_.push_back(t);
        }
    }
    e.opened_once = true;
}

void Assets::receive() {
    for (auto& d : reader_.take()) {
        const auto it = tickets_.find(d.ticket);
        if (it == tickets_.end()) continue;   // its asset was let go meanwhile
        Entry& e = entries_[it->second];
        tickets_.erase(it);
        if (e.ticket != d.ticket) continue;
        e.ticket = 0;
        stats.read += d.bytes.size();
        if (!d.error.empty()) {
            if (d.error.find("content digest") != std::string::npos) ++stats.mismatched, ++stats.refused;
            evict(e, 0);
            e.state = Entry::State::Bad;
            e.error = d.error;
            continue;
        }
        if (e.state == Entry::State::Head) open_head(e, std::move(d.bytes));
        else if (e.resident == e.reading && e.target > e.reading) e.arrived = std::move(d.bytes), e.arrived_group = e.reading;
    }
}

// ---- the card

void Assets::retire(const Image& i) {
    if (i.image) retired_.push_back({frame_ + Gpu::FRAMES, i, 0, 0, 0, 0, 0, 0});
}

void Assets::free_mesh(Mesh& m) {
    if (!m.on) return;
    retired_.push_back({frame_ + Gpu::FRAMES, {}, m.voff, m.vbytes, m.ioff, m.ibytes, m.roff, m.ranges});
    m = {};
}

// Against fragmentation: meshes high in an arena move down into free pieces below them, copied on the card, while the
// old ranges wait out the frames that may still draw from them. Runs when an upload found room in total but not in
// one piece, at most relocate_per_frame bytes a frame.
void Assets::relocate(VkCommandBuffer cmd) {
    struct Where { Mesh* mesh; Entry* entry; };
    std::map<uint64_t, Where> by_v, by_i;
    for (Entry& e : entries_)
        for (uint32_t l = 0; l < yda::limit::LODS; ++l)
            if (e.meshes[l].on) by_v[e.meshes[l].voff] = {&e.meshes[l], &e}, by_i[e.meshes[l].ioff] = {&e.meshes[l], &e};
    uint64_t moved = 0;
    std::vector<VkBufferCopy> vc, ic;
    auto pass = [&](yda::Arena& arena, std::map<uint64_t, Where>& by, bool vertices, std::vector<VkBufferCopy>& copies) {
        for (auto it = by.rbegin(); it != by.rend() && moved < relocate_per_frame; ++it) {
            Mesh& m = *it->second.mesh;
            const uint64_t off = vertices ? m.voff : m.ioff, bytes = vertices ? m.vbytes : m.ibytes, align = vertices ? 32 : 4;
            if (!arena.lower_home(off, bytes, align)) continue;
            const auto to = arena.take(bytes, align);
            if (!to || *to >= off) {
                if (to) arena.give(*to, bytes);
                continue;
            }
            copies.push_back({off, *to, bytes});
            Retired r{frame_ + Gpu::FRAMES, {}};
            if (vertices) r.voff = off, r.vbytes = bytes, m.voff = *to;
            else r.ioff = off, r.ibytes = bytes, m.ioff = *to;
            retired_.push_back(r);
            moved += bytes;
            ++stats.moves;
        }
    };
    pass(vertex_arena_, by_v, true, vc);
    pass(index_arena_, by_i, false, ic);
    if (vc.empty() && ic.empty()) return;
    // Earlier frames' copies into the arenas are done with before these read them.
    const VkMemoryBarrier2 mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER_2, nullptr, VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
                              VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_READ_BIT | VK_ACCESS_2_TRANSFER_WRITE_BIT};
    VkDependencyInfo d{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
    d.memoryBarrierCount = 1;
    d.pMemoryBarriers = &mb;
    vkCmdPipelineBarrier2(cmd, &d);
    if (!vc.empty()) vkCmdCopyBuffer(cmd, vertices_.buffer, vertices_.buffer, uint32_t(vc.size()), vc.data());
    if (!ic.empty()) vkCmdCopyBuffer(cmd, indices_.buffer, indices_.buffer, uint32_t(ic.size()), ic.data());
    stats.moved += moved;
}

// Group `group` of an asset, in `bytes` that start at file offset `base`: checked, then copied through this frame's
// staging buffer. False when there is no room now; the asset is marked damaged when a payload is wrong.
bool Assets::upload(VkCommandBuffer cmd, Entry& e, uint32_t group, std::span<const uint8_t> bytes, uint64_t base, uint64_t& staged) {
    const yda::Asset& a = *e.file;
    auto payload = [&](const yda::Chunk& c) -> std::span<const uint8_t> {
        if (c.offset < base || c.offset + c.size > base + bytes.size()) return {};
        return bytes.subspan(size_t(c.offset - base), c.size);
    };
    auto damaged = [&](const std::string& why) {
        e.state = Entry::State::Bad;
        e.error = why;
        ++stats.refused;
        return false;
    };
    // Check everything first, and see that it fits.
    std::optional<yda::MeshView> mesh;
    const yda::Chunk* mesh_chunk = nullptr;
    std::vector<std::pair<const yda::Chunk*, std::span<const uint8_t>>> levels;
    uint64_t need = 0;
    for (const yda::Chunk& c : a.chunks()) {
        if (c.group != group) continue;
        const auto p = payload(c);
        if (p.size() != c.size) return damaged("group read short");
        std::string why;
        if (c.type == yda::MESH) {
            mesh = yda::read_mesh(p, c, a.materials(), a.header(), &why);
            if (!mesh) return damaged(why);
            mesh_chunk = &c;
            need += uint64_t(mesh->vertex_count) * 32 + uint64_t(mesh->index_count) * 4 + 16;
        } else if (c.type == yda::TEXM) {
            if (!yda::read_texture(p, c, &why)) return damaged(why);
            if (c.level < e.textures->top[c.index]) levels.push_back({&c, p}), need += c.size + 16;
        }
    }
    if (need > STAGING) return damaged("a group larger than the staging buffer");
    if (staged + need > STAGING) return false;
    Textures& t = *e.textures;
    if (t.set == NO_SLOT) {   // the set's first level on the card: it needs its descriptors
        if (free_sets_.empty()) return ++stats.deferred, false;
        t.set = free_sets_.back();
        free_sets_.pop_back();
        ++stats.sets_taken;
    }
    Mesh m;
    if (mesh) {
        const uint64_t vb = uint64_t(mesh->vertex_count) * 32, ib = uint64_t(mesh->index_count) * 4;
        const auto v = vertex_arena_.take(vb, 32);
        const auto i = v ? index_arena_.take(ib, 4) : std::nullopt;
        const auto r = i ? range_arena_.take(mesh->ranges.size(), 1) : std::nullopt;
        if (!r) {
            if (v) vertex_arena_.give(*v, vb);
            if (i) index_arena_.give(*i, ib);
            // Full, or room in all but not in one piece: eviction makes room, relocation makes it one piece.
            if (vertex_arena_.free_bytes() >= vb && index_arena_.free_bytes() >= ib) cramped_ = true;
            if (group == 0 && e.resident == 0) {
                bool others = false;
                for (const Entry& o : entries_) others |= o.textures.get() == &t && o.resident > 0;
                if (!others && t.top[0] == 99 && t.top[1] == 99 && t.top[2] == 99) release_set(t);
            }
            return ++stats.deferred, false;
        }
        m = {true, uint64_t(mesh->vertex_count) * 32, uint64_t(mesh->index_count) * 4, *v, *i, *r, mesh->index_count, uint32_t(mesh->ranges.size()), mesh->index_count / 3};
    }

    auto* stage = static_cast<uint8_t*>(staging_[gpu_.frame].mapped);
    std::vector<VkBufferCopy> vcopy, icopy;
    if (mesh) {
        memcpy(stage + staged, mesh->vertices, m.vbytes);
        vcopy.push_back({staged, m.voff, m.vbytes});
        staged += m.vbytes;
        auto* idx = reinterpret_cast<uint32_t*>(stage + staged);
        for (uint32_t k = 0; k < mesh->index_count; ++k) idx[k] = mesh->index(k);
        icopy.push_back({staged, m.ioff, m.ibytes});
        staged = (staged + m.ibytes + 15) / 16 * 16;
        // Material ranges: where each ends, and its material. The buffer is the CPU's and nothing reads these entries yet.
        auto* rg = static_cast<uint32_t*>(ranges_.mapped) + m.roff * 2;
        for (size_t k = 0; k < mesh->ranges.size(); ++k) rg[2 * k] = mesh->ranges[k].first + mesh->ranges[k].count, rg[2 * k + 1] = mesh->ranges[k].material;
        e.meshes[mesh_chunk->index] = m;
    }
    if (!vcopy.empty()) vkCmdCopyBuffer(cmd, staging_[gpu_.frame].buffer, vertices_.buffer, uint32_t(vcopy.size()), vcopy.data());
    if (!icopy.empty()) vkCmdCopyBuffer(cmd, staging_[gpu_.frame].buffer, indices_.buffer, uint32_t(icopy.size()), icopy.data());

    // Texture levels: each slot gets a new image from its finest new level down, with the old levels copied across.
    for (uint32_t s = 0; s < PER; ++s) {
        uint32_t lo = 99;
        for (auto& [c, p] : levels)
            if (c->index == s) lo = std::min<uint32_t>(lo, c->level);
        if (lo == 99) continue;
        const uint32_t old_top = t.top[s], count = t.mips[s] - lo;
        uint32_t covered = 0;   // the new levels must join on to the old ones, or reach the smallest
        for (auto& [c, p] : levels) covered += c->index == s;
        if (covered != std::min(old_top, t.mips[s]) - lo) continue;
        const uint32_t side = std::max(t.width[s] >> lo, 1u);
        Image fresh = gpu_.make_levels(VkFormat(t.format[s]), side, count);
        gpu_.barrier(cmd, fresh.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_2_NONE, 0,
                     VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
        if (old_top != 99) {
            Image& old = t.image[s];
            const uint32_t keep = t.mips[s] - old_top;
            gpu_.barrier(cmd, old.image, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                         VK_ACCESS_2_SHADER_SAMPLED_READ_BIT, VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
            std::vector<VkImageCopy> ic;
            for (uint32_t l = 0; l < keep; ++l) {
                const uint32_t w = std::max(t.width[s] >> (old_top + l), 1u);
                ic.push_back({{VK_IMAGE_ASPECT_COLOR_BIT, l, 0, 1}, {}, {VK_IMAGE_ASPECT_COLOR_BIT, old_top - lo + l, 0, 1}, {}, {w, w, 1}});
            }
            vkCmdCopyImage(cmd, old.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, fresh.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, uint32_t(ic.size()), ic.data());
            retire(old);
        }
        std::vector<VkBufferImageCopy> bc;
        for (auto& [c, p] : levels) {
            if (c->index != s) continue;
            memcpy(stage + staged, p.data(), p.size());
            bc.push_back({staged, 0, 0, {VK_IMAGE_ASPECT_COLOR_BIT, c->level - lo, 0, 1}, {}, {c->p1, c->p1, 1}});
            staged = (staged + p.size() + 15) / 16 * 16;
        }
        vkCmdCopyBufferToImage(cmd, staging_[gpu_.frame].buffer, fresh.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, uint32_t(bc.size()), bc.data());
        gpu_.barrier(cmd, fresh.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_2_COPY_BIT,
                     VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
        t.image[s] = fresh;
        t.top[s] = lo;
        slot_views_[t.set * PER + s] = fresh.view;
    }
    stats.uploaded += need;
    if (group < e.evicted.size() && e.evicted[group]) ++stats.restores, e.evicted[group] = false;
    return true;
}

// Down to `keep` groups: finer meshes go, and the sheets shrink to what their users still hold.
void Assets::evict(Entry& e, uint32_t keep) {
    const uint32_t lods = e.facts.lods;
    for (uint32_t g = keep; g < e.resident; ++g) {
        free_mesh(e.meshes[lods - 1 - g]);
        if (g < e.evicted.size()) e.evicted[g] = true;
    }
    if (keep < e.resident) stats.evicted += e.resident - keep;
    e.resident = std::min(e.resident, keep);
    e.arrived.clear();
}

void Assets::shrink_textures(VkCommandBuffer cmd, Textures& t) {
    // The finest level any user still holds; with none the images go.
    uint32_t need = 99;
    for (const Entry& e : entries_)
        if (e.textures.get() == &t && e.resident > 0) need = std::min(need, e.facts.lods - e.resident);
    bool any = false;
    for (uint32_t s = 0; s < PER; ++s) {
        if (t.top[s] == 99 || need <= t.top[s]) continue;
        any = true;
        Image old = t.image[s];
        t.image[s] = {};
        slot_views_[t.set * PER + s] = VK_NULL_HANDLE;
        if (need < t.mips[s]) {
            // A smaller image with the coarser levels, copied on the card.
            const uint32_t count = t.mips[s] - need, side = std::max(t.width[s] >> need, 1u);
            Image small = gpu_.make_levels(VkFormat(t.format[s]), side, count);
            gpu_.barrier(cmd, small.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_2_NONE, 0,
                         VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
            gpu_.barrier(cmd, old.image, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                         VK_ACCESS_2_SHADER_SAMPLED_READ_BIT, VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
            std::vector<VkImageCopy> ic;
            for (uint32_t l = 0; l < count; ++l) {
                const uint32_t w = std::max(side >> l, 1u);
                ic.push_back({{VK_IMAGE_ASPECT_COLOR_BIT, need - t.top[s] + l, 0, 1}, {}, {VK_IMAGE_ASPECT_COLOR_BIT, l, 0, 1}, {}, {w, w, 1}});
            }
            vkCmdCopyImage(cmd, old.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, small.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, uint32_t(ic.size()), ic.data());
            gpu_.barrier(cmd, small.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_2_COPY_BIT,
                         VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
            t.image[s] = small;
            slot_views_[t.set * PER + s] = small.view;
        }
        t.top[s] = need < t.mips[s] ? need : 99;
        retire(old);
    }
    if (any) ++stats.shrinks;
    if (need == 99) release_set(t);
}

void Assets::write_slots() {
    auto& w = written_[gpu_.frame];
    std::vector<VkDescriptorImageInfo> ii;
    std::vector<VkWriteDescriptorSet> ws;
    ii.reserve(SLOTS);
    for (uint32_t s = 0; s < SLOTS; ++s) {
        if (w[s] == slot_views_[s]) continue;
        w[s] = slot_views_[s];
        ii.push_back({sampler_, w[s] ? w[s] : blank_[0].view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL});
        ws.push_back({VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, sets_[gpu_.frame], 0, s, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &ii.back(), nullptr, nullptr});
    }
    if (!ws.empty()) vkUpdateDescriptorSets(gpu_.device, uint32_t(ws.size()), ws.data(), 0, nullptr);
}

void Assets::update(VkCommandBuffer cmd, std::span<const Prop> props, const Camera& cam, VkExtent2D screen, const std::unordered_map<uint32_t, int>& shades) {
    const double t0 = seconds();
    now_ = t0;
    ++frame_;
    const int f = gpu_.frame;
    stats.uploaded = 0;
    // What the card has finished with.
    std::erase_if(retired_, [&](Retired& r) {
        if (r.frame > frame_) return false;
        gpu_.drop(r.image);
        if (r.vbytes) vertex_arena_.give(r.voff, r.vbytes);
        if (r.ibytes) index_arena_.give(r.ioff, r.ibytes);
        if (r.rcount) range_arena_.give(r.roff, r.rcount);
        if (r.set != NO_SLOT) free_sets_.push_back(r.set);
        return true;
    });
    receive();

    // ---- what each asset needs, from where its props are
    const double H = screen.height, fov = cam.fov, ty = std::tan(fov / 2), tx = ty * screen.width / std::max(screen.height, 1u);
    const double screen_scale = (H / 1080) * (std::tan(glm::radians(30.0)) / ty);   // cull distances are for 1080p and 60 degrees
    const dvec3 right = cam.rot * dvec3(1, 0, 0), up = cam.rot * dvec3(0, 1, 0), back = cam.rot * dvec3(0, 0, 1);
    const dvec3 planes[4] = {glm::normalize(right - back * tx), glm::normalize(-right - back * tx), glm::normalize(up - back * ty), glm::normalize(-up - back * ty)};
    for (Entry& e : entries_) e.nearest = 1e30, e.priority = 0;
    struct Seen { const Prop* p; double distance; };
    std::vector<Seen> seen;
    seen.reserve(props.size());
    stats.culled = 0;
    for (const Prop& p : props) {
        if (p.asset >= entries_.size()) continue;
        Entry& e = entries_[p.asset];
        if (e.state != Entry::State::Open && e.state != Entry::State::Dormant) continue;
        const yda::Header& h = e.header;
        const dvec3 mid = dvec3((h.bounds_min[0] + h.bounds_max[0]) / 2, (h.bounds_min[1] + h.bounds_max[1]) / 2, (h.bounds_min[2] + h.bounds_max[2]) / 2);
        const dvec3 c = p.pos + p.rot * (mid * double(p.scale)) - cam.pos;
        const double r = h.radius * p.scale, d = glm::length(c);
        if (p.hold) {   // residency only: as if just out of view, never drawn
            e.nearest = std::min(e.nearest, std::max(d - r, 0.05) / p.scale * 2);
            e.priority = std::max(e.priority, float(r / std::max(d, 0.1) * 0.1));
            if (e.resident == 0 && now_ - e.last_seen > 0.5) e.needed_at = now_, e.first_at = e.full_at = 0;
            e.last_seen = now_;
            continue;
        }
        if (d - r > e.facts.cull_m * p.scale * screen_scale) {
            ++stats.culled;
            continue;
        }
        const double near = std::max(d - r, 0.05) / p.scale;
        bool in_view = glm::dot(c, -back) > -r;
        for (const dvec3& n : planes) in_view &= glm::dot(c, n) > -r;
        // Out of view still counts, a little, so turning round finds it ready.
        e.nearest = std::min(e.nearest, in_view ? near : near * 2);
        e.priority = std::max(e.priority, float(r / std::max(d, 0.1) * (in_view ? 1 : 0.25)));
        // Needed again after nothing of it was on the card: from here on its latency counts.
        if (e.resident == 0 && now_ - e.last_seen > 0.5) e.needed_at = now_, e.first_at = e.full_at = 0;
        e.last_seen = now_;
        if (in_view) seen.push_back({&p, near});
        else ++stats.culled;
    }

    // ---- the life of each: let go of what nobody has needed for a while, and wake what is needed again
    uint64_t heads = 0;
    for (Entry& e : entries_) {
        if (e.state == Entry::State::Dormant && e.nearest < 1e29 && e.ticket == 0) {
            // Read and checked again from the start; open_head keeps its texture set if the content is the same.
            std::error_code ec;
            const uint64_t size = std::filesystem::file_size(e.path, ec);
            if (ec || size < sizeof(yda::Header)) {
                e.state = Entry::State::Bad;
                e.error = "cannot read " + e.path;
                continue;
            }
            e.state = Entry::State::Head;
            e.asked = now_, e.first_at = e.full_at = 0;
            e.ticket = reader_.read(e.path, 0, std::min(size, HEAD_READ), 1e9f);
            tickets_[e.ticket] = uint32_t(&e - entries_.data());
        }
        if (e.state == Entry::State::Open) {
            if (e.resident == 0 && e.ticket == 0 && e.nearest > 1e29 && now_ - std::max(e.last_seen, e.asked) > idle_s) sleep(e);
            else heads += e.head.size();
        }
    }
    if (heads > head_budget) {
        // The least recently needed of those with nothing on the card go first.
        std::vector<Entry*> idle;
        for (Entry& e : entries_)
            if (e.state == Entry::State::Open && e.resident == 0 && e.ticket == 0 && e.nearest > 1e29) idle.push_back(&e);
        std::sort(idle.begin(), idle.end(), [](const Entry* a, const Entry* b) { return a->last_seen < b->last_seen; });
        for (Entry* e : idle) {
            if (heads <= head_budget) break;
            heads -= e->head.size();
            sleep(*e);
        }
    }

    // ---- what each may keep, inside the budget. A shared texture set is paid for once, by whoever keeps it finest.
    std::vector<yda::Want> wants(entries_.size());
    for (size_t i = 0; i < entries_.size(); ++i) {
        Entry& e = entries_[i];
        if (e.state != Entry::State::Open) continue;
        const uint32_t now_want = e.nearest < 1e29 ? yda::groups_needed(e.facts, e.nearest, fov, H) : 0;
        // More at once; less only once it has been less for a while.
        if (now_want >= e.want) e.want = now_want, e.want_since = now_;
        else if (now_ - e.want_since > LINGER_S) e.want = now_want, e.want_since = now_;
        wants[i] = {e.want, e.priority, {e.mesh_cost, e.facts.groups}, e.textures->number, e.textures->cost};
    }
    std::vector<uint32_t> asked(entries_.size());
    for (size_t i = 0; i < entries_.size(); ++i) asked[i] = wants[i].want;
    stats.wanted = yda::planned_bytes(wants, asked);
    const auto keep = yda::plan(wants, budget, set_cap_);
    for (size_t i = 0; i < entries_.size(); ++i) {
        Entry& e = entries_[i];
        if (e.state != Entry::State::Open) continue;
        e.target = keep[i];
        if (e.target < e.resident) {
            evict(e, e.target);
            if (e.textures) shrink_textures(cmd, *e.textures);
        }
    }

    // ---- room in one piece, if uploads lacked it
    if (cramped_) {
        cramped_ = false;
        relocate(cmd);
    }

    // ---- reads and copies: the most important first, as much as this frame may take
    std::vector<size_t> order;
    for (size_t i = 0; i < entries_.size(); ++i)
        if (entries_[i].state == Entry::State::Open) order.push_back(i);
    std::sort(order.begin(), order.end(), [&](size_t a, size_t b) { return entries_[a].priority > entries_[b].priority; });
    uint64_t staged = 0;
    bool copied = false;
    for (size_t i : order) {
        Entry& e = entries_[i];
        if (e.resident >= e.target) continue;
        if (staged >= upload_per_frame) break;
        bool done = false;
        if (e.resident == 0) done = upload(cmd, e, 0, e.head, 0, staged);
        else if (!e.arrived.empty() && e.arrived_group == e.resident) {
            const auto g = e.file->groups()[e.resident];
            done = upload(cmd, e, e.resident, e.arrived, g.offset, staged);
            if (done) e.arrived.clear();
        }
        if (!done) continue;
        copied = true;
        const double from = e.needed_at > 0 ? e.needed_at : e.asked;
        if (e.resident++ == 0 && e.first_at == 0) e.first_at = now_, stats.first_ms = (now_ - from) * 1e3;
        if (e.resident >= e.want && e.full_at == 0) e.full_at = now_, stats.full_ms = (now_ - from) * 1e3;
    }
    for (size_t i : order) {
        Entry& e = entries_[i];
        if (e.state == Entry::State::Open && e.resident > 0 && e.resident < e.target && e.ticket == 0 && e.arrived.empty()) {
            const auto g = e.file->groups()[e.resident];
            e.reading = e.resident;
            // Each payload is checked against its digest on the reading thread, before it comes near the card.
            yda::Reader::Check check;
            if (e.facts.content) {
                std::vector<yda::Chunk> chunks;
                for (const yda::Chunk& c : e.file->chunks())
                    if (c.group == e.resident) chunks.push_back(c);
                check = [facts = std::make_shared<const yda::Facts>(e.facts), chunks = std::move(chunks), group = e.resident, base = g.offset](std::span<const uint8_t> b) {
                    return yda::check_group(*facts, chunks, group, b, base);
                };
            }
            e.ticket = reader_.read(e.path, g.offset, g.size, e.priority, std::move(check));
            tickets_[e.ticket] = uint32_t(i);
        }
    }
    if (copied) {
        const VkMemoryBarrier2 mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER_2, nullptr, VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
                                  VK_PIPELINE_STAGE_2_INDEX_INPUT_BIT | VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT, VK_ACCESS_2_INDEX_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_READ_BIT};
        VkDependencyInfo d{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
        d.memoryBarrierCount = 1;
        d.pMemoryBarriers = &mb;
        vkCmdPipelineBarrier2(cmd, &d);
    }
    write_slots();

    // ---- instances: one LOD each, two while it crosses over; grouped by asset and LOD into indirect draws
    struct Item { uint64_t key; InstanceData d; };
    std::vector<Item> items;
    items.reserve(seen.size() + 64);
    stats.fading = 0;
    for (const Seen& s : seen) {
        const Prop& p = *s.p;
        Entry& e = entries_[p.asset];
        if (e.resident == 0 || !e.textures) continue;
        const uint32_t finest = yda::finest_lod_with(e.facts, e.resident);
        Fade& fd = fades_[p.id ^ (p.asset << 24)];
        uint32_t want = yda::lod_for(e.facts, s.distance, fov, H, finest);
        // Coarser only once it is clearly far enough, so standing still at a switch does not flicker.
        if (fd.seen >= now_ - 1 && want > fd.lod && yda::lod_for(e.facts, s.distance / 1.12, fov, H, finest) <= fd.lod) want = fd.lod;
        if (fd.seen < now_ - 1) fd = {want, want, -1e9, now_};
        else if (fd.lod < finest || !e.meshes[fd.lod].on) fd.lod = want, fd.since = -1e9;
        else if (want != fd.lod) fd.from = fd.lod, fd.lod = want, fd.since = now_;
        fd.seen = now_;
        const double t = (now_ - fd.since) / FADE_S;
        const bool crossing = t < 1 && fd.from != fd.lod && e.meshes[fd.from].on;
        const vec3 at = vec3(p.pos - cam.pos);
        const vec4 rot(float(p.rot.x), float(p.rot.y), float(p.rot.z), float(p.rot.w));
        const Textures& tx_ = *e.textures;
        const uint32_t levels = std::min({tx_.top[0], tx_.top[1], tx_.top[2]});
        const auto own = shades.find(p.id);
        auto put = [&](uint32_t lod, float fade) {
            const Mesh& m = e.meshes[lod];
            if (!m.on) return;
            const uint64_t pass = e.glazed ? 2 : e.open_sided ? 1 : 0;   // drawn in this order: closed, open, glazed
            const uint64_t key = pass << 62 | uint64_t(p.asset) << 24 | lod << 16 | 0xffff;
            const InstanceData d{at, p.scale, rot, 0xffffffffu, lod, tx_.set * PER, fade, p.id, levels, own == shades.end() ? -1 : own->second, p.glow, e.opacity, float(e.facts.detail_tile_m)};
            if (mode != 4) {
                items.push_back({key, d});
                return;
            }
            // Material view: a draw for each material range, which the instance names.
            const auto* rg = static_cast<const uint32_t*>(ranges_.mapped) + m.roff * 2;
            for (uint32_t k = 0; k < m.ranges; ++k) {
                InstanceData x = d;
                x.material = rg[2 * k + 1];
                items.push_back({(key & ~uint64_t(0xffff)) | k, x});
            }
        };
        if (crossing) {
            put(fd.lod, float(std::max(t, 1e-3)));
            put(fd.from, -float(std::max(t, 1e-3)));
            ++stats.fading;
        } else {
            put(fd.lod, 0);
        }
    }
    if (fades_.size() > 4 * props.size() + 1024) std::erase_if(fades_, [&](const auto& kv) { return kv.second.seen < now_ - 5; });
    std::sort(items.begin(), items.end(), [](const Item& a, const Item& b) { return a.key < b.key; });
    if (items.size() > INSTANCES) items.resize(INSTANCES);
    auto* inst = static_cast<InstanceData*>(instances_[f].mapped);
    auto* cmds = static_cast<VkDrawIndexedIndirectCommand*>(commands_[f].mapped);
    uint32_t n = 0;
    closed_draws_ = open_draws_ = glazed_draws_ = 0;
    stats.triangles = 0;
    for (size_t i = 0; i < items.size() && n < DRAWS;) {
        size_t j = i;
        while (j < items.size() && items[j].key == items[i].key) inst[j] = items[j].d, ++j;
        const uint64_t key = items[i].key;
        const Entry& e = entries_[(key >> 24) & 0xffffff];
        const Mesh& m = e.meshes[(key >> 16) & 0xff];
        uint32_t first = uint32_t(m.ioff / 4), count = m.indices;
        if ((key & 0xffff) != 0xffff) {   // one material range
            const auto* rg = static_cast<const uint32_t*>(ranges_.mapped) + m.roff * 2;
            const uint32_t k = uint32_t(key & 0xffff), start = k ? rg[2 * (k - 1)] : 0;
            first += start, count = rg[2 * k] - start;
        }
        cmds[n++] = {count, uint32_t(j - i), first, int32_t(m.voff / 32), uint32_t(i)};
        const uint64_t pass = items[i].key >> 62;
        (pass == 2 ? glazed_draws_ : pass == 1 ? open_draws_ : closed_draws_)++;
        stats.triangles += size_t(count / 3) * (j - i);
        i = j;
    }
    // ---- the shadow map's casters: every prop within it, in view or not, at the LOD its distance asks for
    shadow_draws_ = 0, shadow_first_ = n;
    stats.casters = stats.casters_unseen = stats.shadow_triangles = 0;
    if (shadow.reach > 0) {
        std::unordered_map<uint32_t, uint32_t> seen_ids;
        for (const Seen& s : seen) seen_ids[s.p->id] = 1;
        std::vector<Item> cast;
        for (const Prop& p : props) {
            if (p.asset >= entries_.size() || p.hold) continue;
            Entry& e = entries_[p.asset];
            if (e.resident == 0 || !e.textures || (e.state != Entry::State::Open && e.state != Entry::State::Dormant)) continue;
            if (e.glazed) continue;   // clear glazing lets the sun through
            const double r = e.header.radius * p.scale;
            const dvec3 d = p.pos - shadow.middle;
            if (std::abs(glm::dot(d, shadow.across)) > shadow.reach + r || std::abs(glm::dot(d, shadow.along)) > shadow.reach + r ||
                std::abs(glm::dot(d, shadow.sun)) > shadow.reach + r)
                continue;
            const uint32_t finest = yda::finest_lod_with(e.facts, e.resident);
            const double near = std::max(glm::length(p.pos - cam.pos) - r, 0.05) / p.scale;
            uint32_t lod = yda::lod_for(e.facts, near, fov, H, finest);
            while (lod + 1 < e.facts.lods && !e.meshes[lod].on) ++lod;
            if (!e.meshes[lod].on) continue;
            const InstanceData dd{vec3(p.pos - cam.pos), p.scale, vec4(float(p.rot.x), float(p.rot.y), float(p.rot.z), float(p.rot.w)), 0xffffffffu, lod,
                                  e.textures->set * PER, 0, p.id, 0, -1, 0.f, 1.f, 0.f};
            cast.push_back({uint64_t(p.asset) << 24 | uint64_t(lod) << 16, dd});
            ++stats.casters;
            stats.casters_unseen += !seen_ids.count(p.id);
        }
        std::sort(cast.begin(), cast.end(), [](const Item& a, const Item& b) { return a.key < b.key; });
        size_t base = std::min(items.size(), size_t(INSTANCES));
        for (size_t i = 0; i < cast.size() && n < DRAWS && base < INSTANCES;) {
            size_t j = i;
            while (j < cast.size() && cast[j].key == cast[i].key && base + (j - i) < INSTANCES) inst[base + (j - i)] = cast[j].d, ++j;
            const Entry& e = entries_[(cast[i].key >> 24) & 0xffffff];
            const Mesh& m = e.meshes[(cast[i].key >> 16) & 0xff];
            cmds[n++] = {m.indices, uint32_t(j - i), uint32_t(m.ioff / 4), int32_t(m.voff / 32), uint32_t(base)};
            stats.shadow_triangles += size_t(m.indices / 3) * (j - i);
            ++shadow_draws_;
            base += j - i;
            i = j;
        }
    }
    stats.shadow_draws = shadow_draws_;
    FrameData fd{vertices_.address, instances_[f].address, ranges_.address, mode, preview_level, float(std::fmod(now_, 1000.0)), 0};
    memcpy(frame_data_[f].mapped, &fd, sizeof fd);
    drawn_frame_ = f;

    stats.assets = entries_.size();
    stats.props = props.size();
    stats.visible = seen.size();
    stats.draws = closed_draws_ + open_draws_ + glazed_draws_;
    stats.glazed_draws = glazed_draws_;
    stats.calls = (closed_draws_ > 0) + (open_draws_ > 0) + (glazed_draws_ > 0);
    stats.reading = 0, stats.waiting = 0, stats.images = 0, stats.open = 0, stats.dormant = 0, stats.heads = 0, stats.shared = 0;
    std::unordered_map<const Textures*, size_t> users;
    for (const Entry& e : entries_) {
        stats.reading += e.ticket != 0, stats.waiting += !e.arrived.empty();
        stats.open += e.state == Entry::State::Open, stats.dormant += e.state == Entry::State::Dormant;
        stats.heads += e.head.size();
        if (e.textures && e.resident > 0) ++users[e.textures.get()];
    }
    for (const auto& [t, n] : users) stats.shared += n - 1;
    stats.texture_sets = 0, stats.sets = set_cap_ - free_sets_.size();
    for (auto& w : sheets_)
        if (auto t = w.lock()) {
            ++stats.texture_sets;
            for (const Image& i : t->image) stats.images += i.sampled;
        }
    stats.retiring = 0;
    for (const Retired& r : retired_) stats.retiring += r.image.sampled + r.vbytes + r.ibytes;
    stats.vertex_fragmentation = vertex_arena_.fragmentation();
    stats.index_fragmentation = index_arena_.fragmentation();
    stats.arena_vertices = vertex_arena_.used();
    stats.arena_indices = index_arena_.used();
    stats.resident = stats.images + stats.arena_vertices + stats.arena_indices;
    stats.cpu_ms = (seconds() - t0) * 1e3;
}

void Assets::shade(VkCommandBuffer cmd, VkPipeline depth) {
    gpu_.shadow_map(cmd, map, SHADOW_MAP, [&] {
        if (!depth || shadow_draws_ == 0) return;   // an empty map hides nothing
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 2, 1, &sets_[drawn_frame_], 0, nullptr);
        vkCmdBindIndexBuffer(cmd, indices_.buffer, 0, VK_INDEX_TYPE_UINT32);
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, depth);
        constexpr uint32_t STRIDE = sizeof(VkDrawIndexedIndirectCommand);
        vkCmdDrawIndexedIndirect(cmd, commands_[drawn_frame_].buffer, shadow_first_ * STRIDE, shadow_draws_, STRIDE);
    });
}

void Assets::draw(VkCommandBuffer cmd, VkPipeline closed, VkPipeline open) const {
    if (closed_draws_ + open_draws_ == 0) return;
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 2, 1, &sets_[drawn_frame_], 0, nullptr);
    vkCmdBindIndexBuffer(cmd, indices_.buffer, 0, VK_INDEX_TYPE_UINT32);
    constexpr uint32_t STRIDE = sizeof(VkDrawIndexedIndirectCommand);
    if (closed_draws_) {
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, closed);
        vkCmdDrawIndexedIndirect(cmd, commands_[drawn_frame_].buffer, 0, closed_draws_, STRIDE);
    }
    if (open_draws_) {
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, open);
        vkCmdDrawIndexedIndirect(cmd, commands_[drawn_frame_].buffer, closed_draws_ * STRIDE, open_draws_, STRIDE);
    }
}

void Assets::draw_glazed(VkCommandBuffer cmd, VkPipeline glazed) const {
    if (glazed_draws_ == 0) return;
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 2, 1, &sets_[drawn_frame_], 0, nullptr);
    vkCmdBindIndexBuffer(cmd, indices_.buffer, 0, VK_INDEX_TYPE_UINT32);
    constexpr uint32_t STRIDE = sizeof(VkDrawIndexedIndirectCommand);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, glazed);
    vkCmdDrawIndexedIndirect(cmd, commands_[drawn_frame_].buffer, (closed_draws_ + open_draws_) * STRIDE, glazed_draws_, STRIDE);
}
