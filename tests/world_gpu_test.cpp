// Exercise the actual relief functions and packed biome decoding on Vulkan.
#include "gpu.h"
#include "relief_stamps.h"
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
    glm::vec4 woody;
    uint32_t ticket, fine, parent, mask, leafMismatch;
    glm::vec2 tangent;
    float offset;
    glm::vec3 socket;
    float reach, split, frond, crown;
    uint32_t grass, detail;
};
static_assert(sizeof(Sample)==152);

int main() {
    Gpu gpu(nullptr,{64,64},false,true);
    World world;
    constexpr uint32_t count = 20480;
    auto buffer = gpu.make_buffer(80+sizeof(relief::Batch)+sizeof(Sample)*count,
        VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,true);
    auto* draws = static_cast<VkDrawIndirectCommand*>(buffer.mapped);
    constexpr unsigned free_slots = 1024;
    for (unsigned k=0; k<4; ++k)
        draws[k] = {FLORA_CORNERS[k],FLORA_CAP[k]-free_slots,0,FLORA_BASE[k]};
    draws[4] = {3*GRASS_FINE,0,0,FLORA_PLANTS};
    auto* batch = reinterpret_cast<relief::Batch*>(draws+5);
    auto* samples = reinterpret_cast<Sample*>(batch+1);
    std::vector<double> reference(count);
    auto body=world.bodies.front();
    // Tilt the map and overlap rotated grids across three cube faces.
    using glm::dvec3;
    auto up=glm::normalize(dvec3(1,1,1));
    auto east=glm::normalize(glm::cross(dvec3(0,1,0),up)), north=glm::cross(up,east);
    Geology field;
    field.add(body,{-up,east,100,10,Geology::Profile::Sculpt,1});
    field.add(body,{up,north,540,135,Geology::Profile::Glacial,81,16});
    field.add(body,{up*body.radius+east*180.,east+north,210,7,Geology::Profile::Dune,73,16});
    field.add(body,{up,east,26,.095,Geology::Profile::Soil,52,16});
    auto grids = gpu.make_buffer(field.count()*relief::gridBytes,
        VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,true);
    relief::pack(grids.mapped,field);
    relief::project(*batch,field,grids.address,body.radius,up,east,north,2000./body.radius,1024);
    std::vector<double> offsets(count);
    auto key=terrain::under(0,glm::normalize(glm::dvec3(1,2,3)),terrain::max_level(body));
    auto centre=glm::normalize(terrain::build(body,key).centre)*body.radius;
    auto scars=std::make_shared<Scars>();
    scars->marks.push_back({centre,12.,3,false,true});
    scars->index();
    body.scars=scars;
    const auto patch=terrain::build(body,key);
    std::vector<unsigned> masks(count);
    for (uint32_t i=0; i<count; ++i) {
        const double y = 2*(i+.5)/count-1, r = sqrt(1-y*y), t = 2.39996323*i;
        const glm::dvec3 d(r*cos(t),y,r*sin(t));
        const auto& b = world.bodies[i%5==3];
        const float spacing[] = {0, 4, 125, -1, 0};
        const Biomes pair{Biome(i%14),Biome(i/14%14),double(i/196%16)/30};
        const double radius = i%5==4 ? PlanetProfile::trial(32500e3).radius : b.radius;
        samples[i] = {glm::vec3(radius*d),spacing[i%5],terrain::pack_surface(pair,double(i%16)/15)};
        samples[i].tangent=glm::vec2((i%160+.5)/80.-1,(i/160+.5)/64.-1)*float(600./body.radius);
        auto uv=glm::dvec2(samples[i].tangent);
        offsets[i]=field.offset(glm::normalize(up+east*uv.x+north*uv.y)*body.radius);
        auto& vertex=patch.verts[i%((terrain::N+1)*(terrain::N+1))];
        samples[i].fine=vertex.normal;
        samples[i].parent=vertex.parent_normal;
        auto at=glm::normalize(patch.centre+glm::dvec3(vertex.pos))*body.radius;
        masks[i]=scars->sample(at).cover;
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
    unsigned errors = batch->count!=3, leafErrors = 0;
    double maxOffset=0, meanOffset=0;
    unsigned woodyErrors=0, frondPixels=0, crownPixels=0;
    double maxMiss=0;
    unsigned claims[4][free_slots]{}, detailClaims[FLORA_DETAIL]{}, grassErrors=0;
    if (draws[4].instanceCount!=FLORA_DETAIL || draws[4].firstInstance!=FLORA_PLANTS ||
        draws[4].vertexCount!=3*GRASS_FINE || draws[4].firstVertex) ++grassErrors;
    for (unsigned k=0; k<4; ++k)
        if (draws[k].instanceCount != FLORA_CAP[k] || draws[k].firstInstance != FLORA_BASE[k] ||
            draws[k].vertexCount != FLORA_CORNERS[k] || draws[k].firstVertex != 0) ++errors;
    for (uint32_t i=0; i<count; ++i) {
        const auto& s = samples[i];
        double delta=std::abs(s.offset-offsets[i]);
        if (!(delta < .002)) ++errors;
        maxOffset=std::max(maxOffset,delta);
        meanOffset+=delta/count;
        if (s.leafMismatch) ++leafErrors;
        // Reconstruct the line segment at the socket height independently
        // of the GPU branch generator. Check tip/fork and mask bounds too.
        constexpr double heights[] = {.55,.92,.62,.18};
        double h=heights[i%4], t=s.socket.y/h;
        double ring=std::floor(t*3);
        double lateral=h*glm::mix(ring*ring,(ring+1)*(ring+1),t*3-ring)/9.;
        double miss=glm::length(glm::dvec2(s.socket.x,s.socket.z)-glm::dvec2(.14,-.08)*lateral);
        maxMiss=std::max(maxMiss,miss);
        if (!(t>0 && t<1 && miss<1e-6 && s.reach>.02 && s.reach<1 &&
              s.split>.01 && s.split<.6 && s.frond>=0 && s.frond<2 && s.crown>=0 && s.crown<2))
            ++woodyErrors;
        frondPixels+=s.frond>0;
        crownPixels+=s.crown>0;
        if (s.grass!=grass_kind(s.surface&15u,(s.surface>>12)&15u,i/16u%16u,s.seed>>24)) ++grassErrors;
        if (s.detail<FLORA_DETAIL) ++detailClaims[s.detail];
        if (s.mask!=masks[i]) ++errors;
        auto limit = FLORA_CAP[i%4];
        if (s.ticket < limit-free_slots) ++errors;
        else if (s.ticket < limit) ++claims[i%4][s.ticket-(limit-free_slots)];
        auto c = Ecology::community(s.surface);
        double error = std::abs(reference[i]-s.height);
        worst[i%5] = std::max(worst[i%5],error);
        sum[i%5] += error;
        if (!(error < (i%5==4 ? 1.0 : .2) && s.seed == flora_hash(i%6,i,7*i,i%2) &&
              glm::length(c.woody-s.woody)<1e-5 && glm::length(c.soft-s.soft)<1e-5 && glm::length(c.hard-s.hard)<1e-5 &&
              std::abs(c.trees-s.extra.y)<1e-5 && std::abs(s.extra.x-double(i%16)/15)<1e-5)) ++errors;
    }
    for (auto writes : detailClaims) if (writes!=1) ++grassErrors;
    printf("grass selection and %u detail slots, %u errors\n",FLORA_DETAIL,grassErrors);
    errors+=grassErrors;
    for (auto& partition : claims)
        for (auto writes : partition) if (writes != 1) ++errors;
    for (int j=0; j<5; ++j) printf("group %d mean %.6f max %.6f m\n",j,sum[j]*5/count,worst[j]);
    printf("stamp displacement mean %.9f max %.9f m across %u points\n",meanOffset,maxOffset,count);
    // Detect a solid quad or a missing layer without freezing artistic variation.
    if (frondPixels<count/5 || frondPixels>count/2 || crownPixels<count/4 || crownPixels>count*2/3)
        ++woodyErrors;
    printf("branch socket max miss %.9f plant heights, frond %u crown %u of %u UVs, %u errors\n",
           maxMiss,frondPixels,crownPixels,count,woodyErrors);
    errors += leafErrors+woodyErrors;
    printf("%u differing UVs on 160x128 grid, four woody kinds\n",leafErrors);
    printf("%u errors across %u samples on %s\n",errors,count,gpu.name.c_str());
    vkDestroyPipeline(gpu.device,pipeline,nullptr);
    vkDestroyPipelineLayout(gpu.device,layout,nullptr);
    vkDestroyShaderModule(gpu.device,module,nullptr);
    gpu.drop(grids);
    gpu.drop(buffer);
    return errors || Gpu::complaints;
}
