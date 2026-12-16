#include "yda_stream.h"
#include <algorithm>
#include <chrono>
#include <cmath>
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
    for (uint32_t s = 0; s < 3; ++s) f.mips[s] = uint32_t(std::max(a.mips(s), 0));
    if (const Chunk* c = a.find(TEXM, ALBEDO, 0)) f.width = c->p1;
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

uint64_t Reader::read(std::string path, uint64_t offset, uint64_t size, float priority) {
    std::lock_guard l(m_);
    const uint64_t t = next_++;
    jobs_.push_back({t, std::move(path), offset, size, priority, now_ms()});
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
                else bytes_read_ += j.size;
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

uint64_t Arena::largest_free() const {
    uint64_t best = 0;
    for (const auto& [o, l] : free_) best = std::max(best, l);
    return best;
}

std::vector<uint32_t> plan(std::span<const Want> wants, uint64_t budget) {
    std::vector<uint32_t> keep(wants.size(), 0);
    std::vector<size_t> order(wants.size());
    std::iota(order.begin(), order.end(), size_t(0));
    std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) { return wants[a].priority > wants[b].priority; });
    uint64_t used = 0;
    auto cost = [&](size_t i, uint32_t g) { return g < wants[i].cost.size() ? wants[i].cost[g] : UINT64_MAX / 4; };
    for (size_t i : order)
        if (wants[i].want > 0 && used + cost(i, 0) <= budget) used += cost(i, 0), keep[i] = 1;
    for (bool more = true; more;) {
        more = false;
        for (size_t i : order) {
            const uint32_t g = keep[i];
            if (g == 0 || g >= wants[i].want || g >= wants[i].cost.size()) continue;
            if (used + cost(i, g) > budget) continue;
            used += cost(i, g), keep[i] = g + 1, more = true;
        }
    }
    return keep;
}

}  // namespace yda
