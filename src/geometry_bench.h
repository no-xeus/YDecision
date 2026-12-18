#pragma once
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
    log << std::setprecision(17) << "{\"frame\":" << frame << ",\"eye\":[" << c.pos.x << ',' << c.pos.y << ',' << c.pos.z
        << "],\"cpu_ms\":" << cpu << ",\"wall_ms\":" << wall << ",\"gpu_ms\":" << gpu.gpu_ms
        << ",\"patches\":" << s.patches << ",\"resident\":" << s.resident << ",\"missing\":" << s.missing
        << ",\"uploaded\":" << s.uploaded << ",\"flora_patches\":" << s.flora_patches
        << ",\"vram_bytes\":" << gpu.budget().first << "}\n";
}
}
