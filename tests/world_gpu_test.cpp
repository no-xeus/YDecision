// Exercise the actual relief functions and packed biome decoding on Vulkan.
#include "gpu.h"
#include "ecology.h"
#include "terrain.h"
#include "../shaders/flora_hash.h"
#include <cstdio>
#include <algorithm>

static const uint32_t shader[] =
#include "parity.comp.inc"
;
struct Sample {
    glm::vec3 point;
    float spacing;
    uint32_t surface;
    float height;
    uint32_t seed;
    glm::vec4 soft, hard;
    glm::vec2 extra;
};
static_assert(sizeof(Sample)==68);

int main() {
    Gpu gpu(nullptr,{64,64},false,true);
    World world;
    constexpr uint32_t count = 20480;
    auto buffer = gpu.make_buffer(sizeof(Sample)*count,
        VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,true);
    auto* samples = static_cast<Sample*>(buffer.mapped);
    std::vector<double> reference(count);
    for (uint32_t i=0; i<count; ++i) {
        const double y = 2*(i+.5)/count-1, r = sqrt(1-y*y), t = 2.39996323*i;
        const glm::dvec3 d(r*cos(t),y,r*sin(t));
        const auto& b = world.bodies[i%5==3];
        const float spacing[] = {0, 4, 125, -1, 0};
        const Biomes pair{Biome(i%14),Biome(i/14%14),double(i/196%16)/30};
        const double radius = i%5==4 ? PlanetProfile::trial(32500e3).radius : b.radius;
        samples[i] = {glm::vec3(radius*d),spacing[i%5],terrain::pack_surface(pair,double(i%16)/15)};
        reference[i] = b.kind==Kind::Moon ? b.height(d) : planet::height(d*radius,spacing[i%5]);
    }
    auto module = gpu.shader(shader);
    VkPushConstantRange range{VK_SHADER_STAGE_COMPUTE_BIT,0,sizeof(buffer.address)};
    VkPipelineLayoutCreateInfo info{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    info.pushConstantRangeCount = 1;
    info.pPushConstantRanges = &range;
    VkPipelineLayout layout;
    VK(vkCreatePipelineLayout(gpu.device,&info,nullptr,&layout));
    VkComputePipelineCreateInfo ci{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
    ci.layout = layout;
    ci.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,nullptr,0,VK_SHADER_STAGE_COMPUTE_BIT,module,"main",nullptr};
    VkPipeline pipeline;
    VK(vkCreateComputePipelines(gpu.device,VK_NULL_HANDLE,1,&ci,nullptr,&pipeline));
    auto cmd = gpu.begin();
    vkCmdBindPipeline(cmd,VK_PIPELINE_BIND_POINT_COMPUTE,pipeline);
    vkCmdPushConstants(cmd,layout,range.stageFlags,0,range.size,&buffer.address);
    vkCmdDispatch(cmd,count/64,1,1);
    VkMemoryBarrier barrier{VK_STRUCTURE_TYPE_MEMORY_BARRIER,nullptr,VK_ACCESS_SHADER_WRITE_BIT,VK_ACCESS_HOST_READ_BIT};
    vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,VK_PIPELINE_STAGE_HOST_BIT,0,1,&barrier,0,nullptr,0,nullptr);
    gpu.end();
    VK(vkDeviceWaitIdle(gpu.device));
    double worst[5]{}, sum[5]{};
    unsigned errors = 0;
    for (uint32_t i=0; i<count; ++i) {
        const auto& s = samples[i];
        auto c = Ecology::community(s.surface);
        double error = std::abs(reference[i]-s.height);
        worst[i%5] = std::max(worst[i%5],error);
        sum[i%5] += error;
        if (!(error < (i%5==4 ? 1.0 : .2) && s.seed == flora_hash(i%6,i,7*i,i%2) &&
              glm::length(c.soft-s.soft)<1e-5 && glm::length(c.hard-s.hard)<1e-5 &&
              std::abs(c.trees-s.extra.y)<1e-5 && std::abs(s.extra.x-double(i%16)/15)<1e-5)) ++errors;
    }
    for (int j=0; j<5; ++j) printf("group %d mean %.6f max %.6f m\n",j,sum[j]*5/count,worst[j]);
    printf("%u errors across %u samples on %s\n",errors,count,gpu.name.c_str());
    vkDestroyPipeline(gpu.device,pipeline,nullptr);
    vkDestroyPipelineLayout(gpu.device,layout,nullptr);
    vkDestroyShaderModule(gpu.device,module,nullptr);
    gpu.drop(buffer);
    return errors || Gpu::complaints;
}
