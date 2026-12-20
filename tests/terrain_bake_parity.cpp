// Benchmark only. A CLI fixture exporter allows testing the same GLSL under software OpenGL.
#include "terrain.h"
#include "terrain_bake.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <limits>
#include <numbers>
#include <stdexcept>
#ifndef YD_EXPORT_PROBES
#include "gpu.h"
static const uint32_t shader[] =
#include "terrain_bake.comp.inc"
;
static void dispatch(std::vector<float>& data, uint32_t count) {
    Gpu gpu(nullptr,{64,64},false,true);
    const size_t bytes=data.size()*sizeof(float);
    auto buffer=gpu.make_buffer(bytes,VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,true);
    std::memcpy(buffer.mapped,data.data(),bytes);
    auto module=gpu.shader(shader);
    VkPushConstantRange range{VK_SHADER_STAGE_COMPUTE_BIT,0,sizeof(buffer.address)};
    VkPipelineLayoutCreateInfo info{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    info.pushConstantRangeCount=1;
    info.pPushConstantRanges=&range;
    VkPipelineLayout layout;
    VK(vkCreatePipelineLayout(gpu.device,&info,nullptr,&layout));
    VkComputePipelineCreateInfo ci{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
    ci.layout=layout;
    ci.stage={VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,nullptr,0,VK_SHADER_STAGE_COMPUTE_BIT,module,"main",nullptr};
    VkPipeline pipeline;
    VK(vkCreateComputePipelines(gpu.device,VK_NULL_HANDLE,1,&ci,nullptr,&pipeline));
    auto cmd=gpu.begin();
    vkCmdBindPipeline(cmd,VK_PIPELINE_BIND_POINT_COMPUTE,pipeline);
    vkCmdPushConstants(cmd,layout,range.stageFlags,0,range.size,&buffer.address);
    vkCmdDispatch(cmd,count/64,1,1);
    VkMemoryBarrier barrier{VK_STRUCTURE_TYPE_MEMORY_BARRIER,nullptr,VK_ACCESS_SHADER_WRITE_BIT,VK_ACCESS_HOST_READ_BIT};
    vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,VK_PIPELINE_STAGE_HOST_BIT,0,1,&barrier,0,nullptr,0,nullptr);
    gpu.end();
    VK(vkDeviceWaitIdle(gpu.device));
    std::memcpy(data.data(),buffer.mapped,bytes);
    std::printf("Vulkan device %s\n",gpu.name.c_str());
    vkDestroyPipeline(gpu.device,pipeline,nullptr);
    vkDestroyPipelineLayout(gpu.device,layout,nullptr);
    vkDestroyShaderModule(gpu.device,module,nullptr);
    gpu.drop(buffer);
    if(Gpu::complaints) throw std::runtime_error("validation messages");
}
#endif

int main(int argc,char** argv) try {
    if(argc!=3 && argc!=4) throw std::runtime_error("expected terrain.ydt and capital_region.ydr [city.ydcity] from one bake");
    using yd::terrain::Bake;
    auto bake=std::make_shared<const Bake>(argc==4?Bake::load_detailed(argv[1],argv[2],argv[3]):Bake::load_region(argv[1],argv[2]));
    Body b{};
    b.kind=Kind::Planet;
    b.radius=bake->circumference_m()/(2*std::numbers::pi);
    b=b.with_benchmark_ground(bake);
    std::printf("parent height identity: %s\n",bake->parent_verified()?"verified":"legacy untagged");
    std::vector<float> data=bake->shader_data();
    const size_t first=data.size();
    std::vector<double> ref;
    auto push=[&](glm::dvec3 d){
        d=glm::normalize(d);
        glm::vec3 hi(d),lo(d-glm::dvec3(hi));
        ref.push_back(b.height(d));
        data.insert(data.end(),{hi.x,hi.y,hi.z,float(ref.back()),lo.x,lo.y,lo.z,std::numeric_limits<float>::quiet_NaN()});
    };
    for(int i=0;i<20480;++i){
        double y=2*(i+.5)/20480-1,r=std::sqrt(1-y*y),t=2.399963229728653*i;
        push({r*std::cos(t),y,r*std::sin(t)});
    }
    for(int k=0;k<3;++k) for(int a:{-1,1}) for(int c:{-1,1})
        for(int i=0;i<256;++i) for(double offset:{-1e-6,1e-6}){
            glm::dvec3 d{};
            d[k]=i*2./255-1; d[(k+1)%3]=a*(1+offset); d[(k+2)%3]=c;
            push(d);
        }
    auto local=[&](double u,double v){
        auto d=bake->tile_direction(u,v);
        return glm::dvec3(d[0],d[1],d[2]);
    };
    for(int i=0;i<128;++i) for(int j=0;j<128;++j) push(local((i+.5)/128,(j+.5)/128));
    for(int i=0;i<256;++i) for(double off:{-1e-7,1e-7,.002,.015625})
        for(double edge:{off,1-off}){
            push(local(i/255.,edge)); push(local(edge,i/255.));
        }
    const auto indices=terrain::indices();
    constexpr unsigned W=terrain::N+1;
    size_t boundary=0;
    terrain::surface_triangles([&](uint32_t i,uint32_t j,uint32_t k){
        const unsigned cell=unsigned(boundary/6), a=(cell/terrain::N)*W+cell%terrain::N;
        bool first=boundary%6==0;
        if(i!=a || j!=a+(first?1:W+1) || k!=a+(first?W+1:W) || k>=W*W ||
           indices.at(boundary)!=i || indices.at(boundary+1)!=j || indices.at(boundary+2)!=k)
            throw std::runtime_error("topology mismatch");
        boundary+=3;
    });
    if(boundary!=terrain::N*terrain::N*6 || indices.size()!=boundary+24*terrain::N)
        throw std::runtime_error("skirt range mismatch");
    double worst=0,radial=0,interp=0;
    size_t triangles=0;
    size_t tested=0;
    std::vector<glm::dvec3> sites={local(.5,.5),local(.01,.4),local(1.,.8),glm::normalize(glm::dvec3(1,1,1))};
    if(data[20]>0) {
        const int n=int(data[1]);
        auto end=data.begin()+first, begin=end-size_t(n)*n;
        const auto peak=std::max_element(begin,end)-begin;
        if(begin[peak]<=0) throw std::runtime_error("no active detail");
        sites.push_back(local((peak%n+.5)/n,(peak/n+.5)/n));
    }
    for(auto d:sites){
        auto key=terrain::under(0,d,terrain::max_level(b));
        auto mesh=terrain::build(b,key);
        terrain::surface_triangles([&](uint32_t i,uint32_t j,uint32_t k){
            glm::dvec3 a(mesh.verts[i].pos), u=glm::dvec3(mesh.verts[j].pos)-a, v=glm::dvec3(mesh.verts[k].pos)-a;
            auto p=mesh.centre+a+(u+v)/3.;
            auto normal=glm::cross(u,v);
            if(!(glm::dot(normal,p)>0)) throw std::runtime_error("inverted triangle");
            double delta=std::abs(glm::length(p)-b.radius-b.height(glm::normalize(p)));
            if(!std::isfinite(delta)) throw std::runtime_error("nonfinite triangle");
            interp=std::max(interp,delta);
            ++triangles;
        });
        for(int i=0;i<(terrain::N+1)*(terrain::N+1);++i){
            auto p=mesh.centre+glm::dvec3(mesh.verts[i].pos);
            double h=b.height(glm::normalize(p));
            double dh=std::abs(h-mesh.verts[i].height), dr=std::abs(glm::length(p)-b.radius-h);
            if(!std::isfinite(dh+dr)) throw std::runtime_error("nonfinite vertex");
            worst=std::max(worst,dh);
            radial=std::max(radial,dr);
            ++tested;
        }
    }
    std::printf("surface triangles %zu centroid interpolation max %.9g m\n",triangles,interp);
    std::printf("mesh vertices %zu height max %.9g m radial max %.9g m\n",tested,worst,radial);
    if(worst>.001 || radial>.001) throw std::runtime_error("mesh mismatch");
    if(ref.size()!=47104 || data.size()!=first+ref.size()*8) throw std::runtime_error("invalid probe count");
#ifdef YD_EXPORT_PROBES
    std::ofstream out("probes.bin",std::ios::binary);
    out.write(reinterpret_cast<const char*>(data.data()),std::streamsize(data.size()*sizeof(float)));
    out.close();
    if(!out) throw std::runtime_error("probe export failed");
#else
    dispatch(data,uint32_t(ref.size()));
    int bad=0;
    size_t begin=0;
    for(size_t end:{20480,26624,43008,47104}){
        double sum=0,mx=0;
        for(size_t i=begin;i<end;++i){
            double error=std::abs(ref[i]-data[first+i*8+7]);
            if(!(error<=.2)) ++bad;
            sum+=error; mx=std::max(mx,error);
        }
        std::printf("probes %zu..%zu mean %.9g max %.9g m\n",begin,end-1,sum/(end-begin),mx);
        begin=end;
    }
    return bad?1:0;
#endif
} catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 2;}
