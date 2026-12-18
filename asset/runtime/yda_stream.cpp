#include "yda_stream.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <iterator>
#include <cstdlib>
#include <fstream>
#include <numeric>

namespace yda {

namespace {
constexpr size_t NONE = std::string_view::npos;
size_t ws(std::string_view s, size_t i) {
    while (i < s.size() && (s[i] == ' ' || s[i] == '\n' || s[i] == '\r' || s[i] == '\t')) ++i;
    return i;
}
size_t skip_string(std::string_view s, size_t i) {   // at the opening quote; returns past the closing one
    for (++i; i < s.size(); ++i) {
        if (s[i] == '\\') ++i;
        else if (s[i] == '"') return i + 1;
    }
    return NONE;
}
size_t skip_value(std::string_view s, size_t i) {    // iterative, so deep nesting cannot overflow the stack
    i = ws(s, i);
    if (i >= s.size()) return NONE;
    if (s[i] == '"') return skip_string(s, i);
    if (s[i] != '{' && s[i] != '[') {
        while (i < s.size() && s[i] != ',' && s[i] != '}' && s[i] != ']' && s[i] != ' ' && s[i] != '\n') ++i;
        return i;
    }
    size_t depth = 0;
    for (; i < s.size(); ++i) {
        if (s[i] == '"') {
            i = skip_string(s, i);
            if (i == NONE) return NONE;
            --i;
        } else if (s[i] == '{' || s[i] == '[') ++depth;
        else if (s[i] == '}' || s[i] == ']') {
            if (--depth == 0) return i + 1;
        }
    }
    return NONE;
}
// Where the value of `key` starts in the object starting at `at`, or NONE.
size_t member(std::string_view s, size_t at, std::string_view key) {
    at = ws(s, at);
    if (at >= s.size() || s[at] != '{') return NONE;
    size_t i = ws(s, at + 1);
    while (i < s.size() && s[i] == '"') {
        const size_t end = skip_string(s, i);
        if (end == NONE) return NONE;
        const std::string_view name = s.substr(i + 1, end - i - 2);
        i = ws(s, end);
        if (i >= s.size() || s[i] != ':') return NONE;
        i = ws(s, i + 1);
        if (name == key) return i;
        i = skip_value(s, i);
        if (i == NONE) return NONE;
        i = ws(s, i);
        if (i < s.size() && s[i] == ',') i = ws(s, i + 1);
        else break;
    }
    return NONE;
}
std::optional<double> number_at(std::string_view s, size_t i) {
    if (i == NONE || i >= s.size()) return std::nullopt;
    const size_t end = skip_value(s, i);
    if (end == NONE || end - i > 40) return std::nullopt;
    const std::string text(s.substr(i, end - i));
    char* stop = nullptr;
    const double v = std::strtod(text.c_str(), &stop);
    if (stop == text.c_str() || *stop || !std::isfinite(v)) return std::nullopt;
    return v;
}
size_t object_of(std::string_view s, std::string_view object) { return object.empty() ? 0 : member(s, 0, object); }
double now_ms() { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
}  // namespace

std::optional<double> meta_number(std::string_view s, std::string_view object, std::string_view key) {
    const size_t o = object_of(s, object);
    return o == NONE ? std::nullopt : number_at(s, member(s, o, key));
}

std::string meta_string(std::string_view s, std::string_view object, std::string_view key) {
    const size_t o = object_of(s, object);
    const size_t v = o == NONE ? NONE : member(s, o, key);
    if (v == NONE || s[v] != '"') return {};
    const size_t end = skip_string(s, v);
    return end == NONE ? std::string() : std::string(s.substr(v + 1, end - v - 2));
}

std::vector<double> meta_numbers(std::string_view s, std::string_view array, std::string_view field) {
    std::vector<double> out;
    size_t i = member(s, 0, array);
    if (i == NONE || s[i] != '[') return out;
    i = ws(s, i + 1);
    while (i < s.size() && s[i] == '{' && out.size() < 1024) {
        const auto v = number_at(s, member(s, i, field));
        if (!v) return {};
        out.push_back(*v);
        i = skip_value(s, i);
        if (i == NONE) return {};
        i = ws(s, i);
        if (i < s.size() && s[i] == ',') i = ws(s, i + 1);
        else break;
    }
    return out;
}

std::vector<std::string> meta_strings(std::string_view s, std::initializer_list<std::string_view> path) {
    std::vector<std::string> out;
    size_t i = 0;
    for (std::string_view key : path) {
        i = member(s, i, key);
        if (i == NONE) return out;
    }
    i = ws(s, i);
    if (i >= s.size() || s[i] != '[') return out;
    i = ws(s, i + 1);
    while (i < s.size() && s[i] == '"' && out.size() < 4096) {
        const size_t end = skip_string(s, i);
        if (end == NONE) return {};
        out.emplace_back(s.substr(i + 1, end - i - 2));
        i = ws(s, end);
        if (i < s.size() && s[i] == ',') i = ws(s, i + 1);
        else break;
    }
    return out;
}

namespace {
// The digests at a path, all of them sound and `count` many, or nothing.
std::optional<std::vector<Digest>> digests(std::string_view m, std::initializer_list<std::string_view> path, size_t count) {
    const auto hexes = meta_strings(m, path);
    if (hexes.size() != count) return std::nullopt;
    std::vector<Digest> out;
    for (const auto& h : hexes) {
        const auto d = parse_hex(h);
        if (!d) return std::nullopt;
        out.push_back(*d);
    }
    return out;
}
void content_of(const Asset& a, Facts& f) {
    const std::string_view m = a.meta();
    auto meshes = digests(m, {"content", "meshes"}, f.lods);
    if (!meshes) return;
    const auto coll = parse_hex(meta_string(m, "content", "collision")), all = parse_hex(meta_string(m, "content", "asset"));
    if (!coll || !all) return;
    static constexpr std::string_view NAMES[SLOTS] = {"albedo", "normal", "orm", "detail"};
    std::array<std::vector<Digest>, SLOTS> levels;
    for (uint32_t s = 0; s < SLOTS; ++s) {
        const int mips = a.mips(s);
        if (mips <= 0) continue;
        auto d = digests(m, {"content", "textures", NAMES[s]}, size_t(mips));
        if (!d) return;
        levels[s] = std::move(*d);
    }
    f.content = true;
    f.mesh_digest = std::move(*meshes);
    f.level_digest = std::move(levels);
    f.collision_digest = *coll, f.asset_digest = *all;
    // The set's key: LOD count (which group brings which level), then per slot format, width and every level.
    Blake2b k(16);
    const char tag[] = "yda texture set 1";
    k.update(tag, sizeof tag);
    k.update(&f.lods, 4);
    for (uint32_t s = 0; s < SLOTS; ++s) {
        const Chunk* c = a.find(TEXM, s, 0);
        const uint32_t head[3] = {c ? c->p0 : 0, c ? c->p1 : 0, uint32_t(f.level_digest[s].size())};
        k.update(head, sizeof head);
        for (const Digest& d : f.level_digest[s]) k.update(d.data(), d.size());
    }
    f.texture_key = k.digest16();
}
}  // namespace

const Digest* expected(const Facts& f, const Chunk& c) {
    if (!f.content) return nullptr;
    if (c.type == MESH) return c.index < f.mesh_digest.size() ? &f.mesh_digest[c.index] : nullptr;
    if (c.type == TEXM) return c.index < SLOTS && c.level < f.level_digest[c.index].size() ? &f.level_digest[c.index][c.level] : nullptr;
    if (c.type == COLL) return &f.collision_digest;
    return nullptr;
}

std::string check_group(const Facts& f, std::span<const Chunk> chunks, uint32_t group, std::span<const uint8_t> bytes, uint64_t base) {
    if (!f.content) return {};
    for (const Chunk& c : chunks) {
        if (c.group != group) continue;
        const Digest* want = expected(f, c);
        if (!want) continue;
        if (c.offset < base || c.offset - base > bytes.size() || c.size > bytes.size() - (c.offset - base)) return "a chunk lies outside its group";
        if (digest(bytes.subspan(size_t(c.offset - base), c.size)) != *want) {
            const char* kind = c.type == MESH ? "mesh" : c.type == TEXM ? "texture level" : "collision";
            return std::string(kind) + " " + std::to_string(c.index) + "/" + std::to_string(c.level) + " does not match its content digest";
        }
    }
    return {};
}

std::optional<Assembly> read_assembly(const std::string& path, std::string* error) {
    auto fail = [&](const std::string& why) -> std::optional<Assembly> {
        if (error) *error = path + ": " + why;
        return std::nullopt;
    };
    std::ifstream f(path, std::ios::binary);
    if (!f) return fail("cannot open");
    std::string s((std::istreambuf_iterator<char>(f)), {});
    if (s.size() > (64u << 20)) return fail("too large for a manifest");
    if (meta_string(s, "", "format") != "yds1") return fail("not a yds1 manifest");
    Assembly a;
    a.id = meta_string(s, "", "id"), a.build_key = meta_string(s, "", "build_key");
    std::string folder = path.substr(0, path.find_last_of('/') == std::string::npos ? 0 : path.find_last_of('/') + 1);
    auto each = [&](std::string_view array, auto&& fn) {
        size_t i = member(s, 0, array);
        if (i == NONE || s[i] != '[') return false;
        i = ws(s, i + 1);
        while (i < s.size() && s[i] == '{') {
            const std::string_view obj = std::string_view(s).substr(i, skip_value(s, i) == NONE ? 0 : skip_value(s, i) - i);
            if (obj.empty() || !fn(obj)) return false;
            i = ws(s, i + obj.size());
            if (i < s.size() && s[i] == ',') i = ws(s, i + 1);
            else break;
        }
        return true;
    };
    const bool comps = each("components", [&](std::string_view o) {
        a.components.push_back({folder + meta_string(o, "", "file"), meta_string(o, "", "asset_digest")});
        return !a.components.back().first.empty();
    });
    const bool inst = each("instances", [&](std::string_view o) {
        Placement p;
        p.key = meta_string(o, "", "key"), p.name = meta_string(o, "", "name"), p.component = meta_string(o, "", "component");
        p.file = folder + meta_string(o, "", "file");
        const char* names[8] = {"px", "py", "pz", "qx", "qy", "qz", "qw", "s"};
        double v[8];
        for (int k = 0; k < 8; ++k) {
            const auto x = meta_number(o, "", names[k]);
            if (!x) return false;
            v[k] = *x;
        }
        for (int k = 0; k < 3; ++k) p.pos[k] = v[k];
        for (int k = 0; k < 4; ++k) p.rot[k] = v[3 + k];
        p.scale = v[7];
        const double qn = std::sqrt(v[3] * v[3] + v[4] * v[4] + v[5] * v[5] + v[6] * v[6]);
        if (p.key.empty() || std::abs(qn - 1) > 1e-3 || !(p.scale > 0) || p.file == folder) return false;
        a.instances.push_back(std::move(p));
        return true;
    });
    if (!comps || !inst || a.instances.empty()) return fail("components or instances missing or malformed");
    return a;
}

Facts facts(const Asset& a) {
    Facts f;
    const std::string_view m = a.meta();
    f.id = meta_string(m, "", "id");
    f.mode = meta_string(m, "texture", "mode");
    f.density = meta_number(m, "texture", "density").value_or(0);
    f.cull_m = meta_number(m, "", "cull_distance_m").value_or(1e9);
    f.lods = a.header().lods, f.groups = a.header().groups;
    f.error_m = meta_numbers(m, "lods", "error_m");
    if (f.error_m.size() != f.lods) {   // fall back on the meshes that are loaded
        f.error_m.assign(f.lods, 0);
        for (uint32_t l = 0; l < f.lods; ++l)
            if (auto v = a.mesh(l)) f.error_m[l] = v->error_m;
    }
    f.group_bytes.assign(f.groups, 0);
    for (const Chunk& c : a.chunks())
        if (c.type == MESH || c.type == TEXM) f.group_bytes[c.group] += c.size;
    for (uint32_t s = 0; s < SLOTS; ++s) f.mips[s] = uint32_t(std::max(a.mips(s), 0));
    f.detail_tile_m = f.mips[DETAIL] ? meta_number(m, "texture", "detail_tile_m").value_or(0) : 0;
    if (const Chunk* c = a.find(TEXM, ALBEDO, 0)) f.width = c->p1;
    content_of(a, f);
    return f;
}

uint32_t lod_for(const Facts& f, double distance, double fov_y, double screen_h, uint32_t finest, double pixels) {
    const double px_per_m = screen_h / (2 * std::max(distance, 1e-6) * std::tan(fov_y / 2));
    uint32_t pick = std::min(finest, f.lods ? f.lods - 1 : 0);
    for (uint32_t l = pick + 1; l < f.lods && l < f.error_m.size(); ++l) {
        if (f.error_m[l] * px_per_m > pixels) break;
        pick = l;
    }
    return pick;
}

uint32_t groups_needed(const Facts& f, double distance, double fov_y, double screen_h, double pixels) {
    if (f.groups == 0) return 0;
    const uint32_t lod = lod_for(f, distance, fov_y, screen_h, 0, pixels);
    uint32_t need = f.lods - lod;
    if (f.density > 0) {
        // Mip m has density / 2^m texels a metre; one per pixel is enough.
        const double px_per_m = screen_h / (2 * std::max(distance, 1e-6) * std::tan(fov_y / 2));
        const double m = std::floor(std::log2(std::max(f.density / std::max(px_per_m * pixels, 1e-9), 1.0)));
        const uint32_t mip = uint32_t(std::min(m, 15.0));
        // Level m comes with group lods-1-m, the small ones all in group 0.
        need = std::max(need, mip >= f.lods ? 1u : f.lods - mip);
    }
    return std::clamp(need, 1u, f.groups);
}

Reader::Reader(unsigned threads) {
    for (unsigned i = 0; i < std::max(threads, 1u); ++i) threads_.emplace_back([this] { work(); });
}

Reader::~Reader() {
    {
        std::lock_guard l(m_);
        stop_ = true;
    }
    wake_.notify_all();
    for (auto& t : threads_) t.join();
}

uint64_t Reader::read(std::string path, uint64_t offset, uint64_t size, float priority, Check check) {
    std::lock_guard l(m_);
    const uint64_t t = next_++;
    jobs_.push_back({t, std::move(path), offset, size, priority, now_ms(), std::move(check)});
    wake_.notify_one();
    return t;
}

std::vector<Reader::Done> Reader::take() {
    std::lock_guard l(m_);
    std::vector<Done> out;
    out.swap(done_);
    return out;
}

size_t Reader::waiting() const {
    std::lock_guard l(m_);
    return jobs_.size() + busy_ + done_.size();
}

void Reader::work() {
    for (;;) {
        Job j;
        {
            std::unique_lock l(m_);
            wake_.wait(l, [&] { return stop_ || !jobs_.empty(); });
            if (stop_) return;
            auto best = std::max_element(jobs_.begin(), jobs_.end(), [](const Job& a, const Job& b) {
                return a.priority < b.priority || (a.priority == b.priority && a.ticket > b.ticket);
            });
            j = std::move(*best);
            jobs_.erase(best);
            ++busy_;
        }
        Done d{j.ticket, {}, {}, 0};
        std::ifstream f(j.path, std::ios::binary);
        if (!f) d.error = "cannot open " + j.path;
        else if (j.size > limit::FILE) d.error = "read too large";
        else {
            f.seekg(0, std::ios::end);
            const uint64_t length = uint64_t(f.tellg());
            if (j.offset > length || j.size > length - j.offset) d.error = "range past the end of " + j.path;
            else {
                d.bytes.resize(size_t(j.size));
                f.seekg(std::streamoff(j.offset));
                f.read(reinterpret_cast<char*>(d.bytes.data()), std::streamsize(j.size));
                if (!f) d.error = "read failed: " + j.path, d.bytes.clear();
                else {
                    bytes_read_ += j.size;
                    if (j.check) {
                        d.error = j.check(d.bytes);
                        if (!d.error.empty()) d.bytes.clear();
                    }
                }
            }
        }
        d.ms = now_ms() - j.asked;
        std::lock_guard l(m_);
        --busy_;
        done_.push_back(std::move(d));
    }
}

std::optional<uint64_t> Arena::take(uint64_t bytes, uint64_t align) {
    if (bytes == 0 || align == 0 || (align & (align - 1))) return std::nullopt;
    for (auto it = free_.begin(); it != free_.end(); ++it) {
        const uint64_t start = (it->first + align - 1) / align * align, end = it->first + it->second;
        if (start + bytes > end) continue;
        const uint64_t at = it->first;
        free_.erase(it);
        if (start > at) free_[at] = start - at;
        if (start + bytes < end) free_[start + bytes] = end - start - bytes;
        taken_[start] = bytes;
        used_ += bytes;
        return start;
    }
    return std::nullopt;
}

void Arena::give(uint64_t offset, uint64_t bytes) {
    const auto t = taken_.find(offset);
    if (t == taken_.end() || t->second != bytes) return;   // not ours: a double free or a wrong size changes nothing
    taken_.erase(t);
    used_ -= bytes;
    auto next = free_.lower_bound(offset);
    uint64_t at = offset, len = bytes;
    if (next != free_.begin()) {
        auto prev = std::prev(next);
        if (prev->first + prev->second == at) at = prev->first, len += prev->second, free_.erase(prev);
    }
    if (next != free_.end() && at + len == next->first) len += next->second, free_.erase(next);
    free_[at] = len;
}

std::optional<uint64_t> Arena::lower_home(uint64_t offset, uint64_t bytes, uint64_t align) const {
    if (bytes == 0 || align == 0 || (align & (align - 1))) return std::nullopt;
    for (const auto& [at, len] : free_) {
        if (at >= offset) break;
        const uint64_t start = (at + align - 1) / align * align;
        if (start + bytes <= at + len && start + bytes <= offset) return start;
    }
    return std::nullopt;
}

uint64_t Arena::largest_free() const {
    uint64_t best = 0;
    for (const auto& [o, l] : free_) best = std::max(best, l);
    return best;
}

std::vector<uint32_t> plan(std::span<const Want> wants, uint64_t budget, uint32_t max_sets) {
    std::vector<uint32_t> keep(wants.size(), 0);
    std::vector<size_t> order(wants.size());
    std::iota(order.begin(), order.end(), size_t(0));
    std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) { return wants[a].priority > wants[b].priority; });
    uint64_t used = 0;
    std::map<uint32_t, uint32_t> reached;   // per set: groups its users keep at most
    uint32_t sets = 0;                      // different sets kept, those of their own included
    auto cost = [&](size_t i, uint32_t g) {
        const Want& w = wants[i];
        if (g >= w.cost.size()) return UINT64_MAX / 4;
        uint64_t c = w.cost[g];
        if (w.set != NO_SET) {
            const auto r = reached.find(w.set);
            if ((r == reached.end() || g >= r->second) && g < w.shared.size()) c += w.shared[g];
        }
        return c;
    };
    auto grant = [&](size_t i, uint32_t g) {
        used += cost(i, g);
        keep[i] = g + 1;
        if (wants[i].set != NO_SET) {
            uint32_t& r = reached[wants[i].set];
            r = std::max(r, g + 1);
        }
    };
    for (size_t i : order) {
        if (wants[i].want == 0 || used + cost(i, 0) > budget) continue;
        const bool fresh = wants[i].set == NO_SET || !reached.count(wants[i].set);
        if (fresh && sets >= max_sets) continue;
        sets += fresh;
        grant(i, 0);
    }
    for (bool more = true; more;) {
        more = false;
        for (size_t i : order) {
            const uint32_t g = keep[i];
            if (g == 0 || g >= wants[i].want || g >= wants[i].cost.size()) continue;
            if (used + cost(i, g) > budget) continue;
            grant(i, g), more = true;
        }
    }
    return keep;
}

uint64_t planned_bytes(std::span<const Want> wants, std::span<const uint32_t> keep) {
    uint64_t sum = 0;
    std::map<uint32_t, std::pair<uint32_t, size_t>> sets;   // set -> most groups, and a user that keeps them
    for (size_t i = 0; i < wants.size() && i < keep.size(); ++i) {
        for (uint32_t g = 0; g < keep[i] && g < wants[i].cost.size(); ++g) sum += wants[i].cost[g];
        if (wants[i].set == NO_SET || keep[i] == 0) continue;
        auto& s = sets[wants[i].set];
        if (keep[i] > s.first) s = {keep[i], i};
    }
    for (const auto& [set, most] : sets)
        for (uint32_t g = 0; g < most.first && g < wants[most.second].shared.size(); ++g) sum += wants[most.second].shared[g];
    return sum;
}

}  // namespace yda
