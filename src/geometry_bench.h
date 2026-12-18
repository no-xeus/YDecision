#pragma once
#include "geology.h"
#include "commands.h"
#include "renderer.h"
#include "travel.h"
#include <fstream>
#include <iomanip>

// Order and absolute views are part of the before/after contract.
namespace survey {
struct Site {
    const char* name;
    int spot;
    double turn;
};
constexpr Site sites[] = {{"forest",8,0},{"alpine",11,1.3},{"canyon",13,0},{"arch",12,0},
                          {"dunes",10,0},{"snow",11,0},{"cave",9,0},{"recovery",8,2},{"damage",9,2}};
constexpr double altitude[] = {550000,8000,90,1.65,.55};
constexpr double pitch[] = {1.53,1.22,.55,.13,.67};

inline Camera view(const Body& base, const Camera& origin, double turn, int i) {
    auto up = glm::normalize(origin.pos-base.pos);
    return camera_at(base,up,altitude[i],glm::angleAxis(turn,up)*origin.forward(),pitch[i]);
}

inline void device(const Gpu& gpu) {
    uint32_t count=0;
    vkEnumerateDeviceExtensionProperties(gpu.physical,nullptr,&count,nullptr);
    std::vector<VkExtensionProperties> exts(count);
    vkEnumerateDeviceExtensionProperties(gpu.physical,nullptr,&count,exts.data());
    for (auto& ext : exts) printf("extension %s\n",ext.extensionName);
}

inline void sample(std::ostream& log, int frame, const Camera& c, Renderer& r, Gpu& gpu, double cpu, double wall) {
    auto& s=r.stats;
    const auto& a=r.assets().stats;
    log << std::setprecision(17) << "{\"frame\":" << frame << ",\"eye\":[" << c.pos.x << ',' << c.pos.y << ',' << c.pos.z
        << "],\"rotation\":[" << c.rot.w << ',' << c.rot.x << ',' << c.rot.y << ',' << c.rot.z
        << "],\"fov\":" << c.fov << ",\"cpu_ms\":" << cpu << ",\"wall_ms\":" << wall << ",\"gpu_ms\":" << gpu.gpu_ms
        << ",\"patches\":" << s.patches << ",\"resident\":" << s.resident << ",\"missing\":" << s.missing
        << ",\"uploaded\":" << s.uploaded
        << ",\"build_ms\":" << s.build_ms << ",\"latency_ms\":" << s.latency_ms
        << ",\"staging_ms\":" << s.staging_ms << ",\"pending\":" << s.pending
        << ",\"admitted_ms\":" << s.admitted_ms << ",\"gpu_copy_ms\":" << gpu.pass_ms[5]
        << ",\"draw_calls\":" << commands::counts.draws << ",\"dispatches\":" << commands::counts.dispatches
        << ",\"stones\":" << s.stones << ",\"stone_calls\":" << s.stone_calls
        << ",\"asset_geometry_bytes\":" << a.arena_vertices+a.arena_indices
        << ",\"asset_pending\":" << a.reading+a.waiting << ",\"asset_refused\":" << a.refused
        << ",\"plants\":" << s.plants << ",\"grass_detail\":" << s.grass_detail << ",\"split_children\":" << s.splits << ",\"merged_parents\":" << s.merges
        << ",\"flora_patches\":" << s.flora_patches
        << ",\"vram_bytes\":" << gpu.budget().first << "}\n";
}
inline Prop passage(Assets& assets,const std::string& path,const Body& b,const Camera& c,double ahead) {
    auto up=glm::normalize(c.pos-b.pos);
    auto forward=glm::normalize(c.forward()-up*glm::dot(up,c.forward()));
    auto at=c.pos+forward*ahead;
    at-=up*b.altitude(at);
    return {assets.add(path),0x6a010001,at,glm::quatLookAt(forward,up)};
}
}
