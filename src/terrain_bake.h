#pragma once
#include <array>
#include <cstdint>
#include <filesystem>
#include <vector>
#include <cstddef>

namespace yd::terrain {
class Bake {
    using Vec = std::array<double,3>;
    Bake() = default;
    uint32_t side_{}, tile_{};
    uint64_t seed_{}, identity_{};
    bool matched_{};
    double circumference_m_{}, cell_{}, radius_{};
    Vec centre_{}, east_{}, north_{};
    std::vector<float> heights_, ground_, sea_temperature_, aridity_;
    std::vector<float> discharge_;
    std::vector<int32_t> receiver_;
    std::vector<uint8_t> water_;
    struct Reach { float x,y,dx,dy,half; };
    struct Node { float x0,y0,x1,y1,max_half; int begin,end,left,right; };
    std::vector<Reach> reaches_;
    std::vector<Node> tree_;
    std::vector<float> amplitude_;
    static Bake load_impl(const std::filesystem::path&,const std::filesystem::path&,
                          const std::filesystem::path&,uint64_t);
    int subdivide(int begin,int end);
    double closest(int node,double x,double y,double best) const;
    double field_tap(const std::vector<float>& field,int face,int i,int j) const;
    double tap(int face, int i, int j) const;
public:
    static Bake load(const std::filesystem::path& path, uint64_t max_field_bytes = 512ull << 20);
    // Older untagged tiles remain readable for diagnostics. Check parent_verified() before publishing.
    bool parent_verified() const {return matched_;}
    static Bake load_region(const std::filesystem::path& global, const std::filesystem::path& tile,
                            uint64_t max_field_bytes = 512ull << 20);
    // Opt in by supplying the matching city plan whose footprint is protected.
    static Bake load_detailed(const std::filesystem::path& global,const std::filesystem::path& tile,
                              const std::filesystem::path& city,uint64_t budget=512ull<<20);
    uint32_t side() const { return side_; }
    uint64_t identity() const { return identity_; }
    uint64_t seed() const { return seed_; }
    double circumference_m() const { return circumference_m_; }
    struct ClimateFields { double sea_temperature, aridity; };
    ClimateFields climate(double x,double y,double z) const;
    size_t cell_index(double x,double y,double z) const;
    std::array<double,3> cell_direction(int face,int i,int j) const;
    // Negative inside a channel. Blend the local and global networks at the tile boundary.
    double river_bank(double x,double y,double z,double global_m) const;
    size_t regional_reaches() const { return reaches_.size(); }
    const auto& receivers() const { return receiver_; }
    const auto& water_kind() const { return water_; }
    const auto& discharge() const { return discharge_; }
    const auto& global_ground() const { return heights_; }
    double cell_height_m(double x, double y, double z) const;
    double height_m(double x, double y, double z) const;
    // Benchmark upload. Six padded faces, then the optional tile. See terrain_bake.glsl.
    std::vector<float> shader_data(uint64_t budget = 512ull << 20) const;
    std::array<double,3> tile_direction(double u,double v) const;
    std::array<double,2> bounds_m() const;
};
}
