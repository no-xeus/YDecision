#include "terrain_bake.h"
#include "tectonics/output.h"
#include "tectonics/regional.h"
#include "world.h"
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <algorithm>
#include <chrono>
#include <numbers>

using yd::terrain::Bake;
namespace fs = std::filesystem;
#include <source_location>
void check(bool ok, std::source_location loc=std::source_location::current()) { if (!ok) throw std::runtime_error("failed terrain bake test line "+std::to_string(loc.line())); }
template<class F> void must_fail(F f) {
    try { f(); } catch (const std::exception&) { return; }
    throw std::runtime_error("expected rejection");
}
template<class... Fields> void resize_all(size_t n, Fields&... fields) { (fields.resize(n),...); }

int main() {
    auto dir=fs::temp_directory_path()/("yd-terrain-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    check(fs::create_directory(dir));
    struct Cleanup { fs::path p; ~Cleanup(){std::error_code ec; fs::remove_all(p,ec);} } cleanup{dir};
    auto path=(dir/"terrain.ydt").string(), tile=(dir/"capital.ydr").string();
    constexpr int n=32;
    tectonics::Params p;
    p.n=n;
    tectonics::Tectonics t(p);
    resize_all(6*n*n,t.plate,t.continental,t.elevation,t.thickness,t.crust_age,t.orogen_age,
               t.orogen,t.volcanic,t.uplift,t.boundary,t.rock_top,t.rock_base,t.cover,t.temperature,
               t.precipitation,t.wind_east,t.wind_north,t.ice,t.elevation_tectonic,t.receiver,
               t.discharge,t.eroded,t.sediment,t.lake,t.water_kind,t.water_level,t.coast,t.aridity);
    t.receiver.assign(6*n*n,-1);
    for (int i=0;i<6*n*n;++i) t.elevation[i]=i-3000;
    check(save_ydt(t,path));
    auto b=Bake::load(path);
    t.receiver[0]=1; t.receiver[1]=0;
    check(save_ydt(t,path));
    must_fail([&]{Bake::load(path);});
    t.receiver[0]=t.receiver[1]=-1;
    check(save_ydt(t,path));
    for (int j=0;j<n;++j) for(int i=0;i<n;++i) {
        double u=std::tan(((i+.5)*2/n-1)*std::atan(1.));
        double v=std::tan(((j+.5)*2/n-1)*std::atan(1.));
        double d[6][3]={{1,v,-u},{-1,v,u},{u,1,-v},{u,-1,v},{u,v,1},{-u,v,-1}};
        for(int f=0;f<6;++f)
            check(std::abs(b.height_m(d[f][0],d[f][1],d[f][2])-((f*n+j)*n+i-3000))<1e-8);
    }
    double worst=0;
    int pairs=0;
    for(int axis=0;axis<3;++axis) for(int a:{-1,1}) for(int c:{-1,1})
        for(int k=-256;k<=256;++k) {
            double d[3]{};
            d[axis]=k/256.;
            auto sample=[&](double e){
                d[(axis+1)%3]=a*(1+e);
                d[(axis+2)%3]=c*(1-e);
                return b.height_m(d[0],d[1],d[2]);
            };
            double left=sample(-1e-12), right=sample(1e-12);
            worst=std::max(worst,std::abs(left-right));
            ++pairs;
        }
    std::cout<<"seam pairs "<<pairs<<" worst metres "<<worst<<std::endl;
    check(worst<1e-5);
    tectonics::Region r;
    r.params.n=n;
    r.params.cell=50;
    r.radius=p.radius()*1000;
    r.centre={1,0,0}; r.east={0,0,1}; r.north={0,1,0};
    resize_all(n*n,r.ground,r.base,r.discharge,r.sediment,r.eroded,r.receiver,r.water,r.rock);
    for(int j=0;j<n;++j) for(int i=0;i<n;++i) r.ground[j*n+i]=5000+2*i+3*j;
    check(save_region(r,tile));
    auto local=Bake::load_region(path,tile);
    check(!local.parent_verified());
    must_fail([&]{local.shader_data(12);});
    auto q=[&](double i,double j){
        double y=(j-16)*50,z=(i-16)*50;
        return local.height_m(r.radius,y,z);
    };
    check(q(16,16)==5077.5 && std::abs(q(18.5,17.5)-5087)<1e-8);
    check(local.height_m(-1,0,0)==b.height_m(-1,0,0));
    check(std::abs(q(4,16)-0.5*(b.height_m(r.radius,0,-600)+5053.5))<1e-7);
    for(int k=0;k<=n;++k) for(double edge:{0.,32.}) {
        check(std::abs(q(edge-1e-7,k)-q(edge+1e-7,k))<1e-6);
        check(std::abs(q(k,edge-1e-7)-q(k,edge+1e-7))<1e-6);
    }
    must_fail([&]{Bake::load_region(path,tile,6*n*n*21);});
    // A 45 m wide channel crosses the centre of this 50 m raster.
    for(int j=1;j<n-1;++j){
        int k=j*n+16;
        r.receiver[k]=k-n;
        r.water[k]=5;
        r.discharge[k]=100;
    }
    check(save_region(r,tile));
    auto channel=Bake::load_region(path,tile);
    check(channel.regional_reaches()==30);
    check(std::abs(channel.river_bank(r.radius,0,25,1e9)+22.5)<1e-8);
    check(std::abs(channel.river_bank(r.radius,0,75,1e9)-27.5)<1e-8);
    check(channel.river_bank(-r.radius,0,0,500)==500);
    r.radius+=10;
    check(save_region(r,tile));
    must_fail([&]{Bake::load_region(path,tile);});
    r.radius-=10; r.north={0,-1,0};
    check(save_region(r,tile));
    must_fail([&]{Bake::load_region(path,tile);});
#ifndef YD_WRITER_ONLY
    Body body{};
    body.kind=Kind::Planet;
    body.radius=p.radius()*1000;
    auto shared=std::make_shared<const Bake>(std::move(local));
    auto copy=body.with_benchmark_ground(shared);
    check(!body.benchmark_ground && copy.height({1,0,0})==5077.5);
    check(copy.low==-3000 && copy.high==5155);
    body.radius+=1;
    must_fail([&]{body.with_benchmark_ground(shared);});

    // Same real generator fixture as the tectonics region test.
    p.seed=2;
    p.n=64;
    auto generated=tectonics::simulate(p);
    check(save_ydt(generated,path));
    must_fail([&]{Bake::load(path);});
    climate(generated);
    erode(generated);
    water(generated);
    check(save_ydt(generated,path));
    auto globe=Bake::load(path);
    for (size_t k=0;k<generated.grid.size();++k) {
        auto d=generated.grid.dir[k];
        check(std::abs(globe.height_m(d.x,d.y,d.z)-generated.elevation[k])<1e-6);
    }
    tectonics::RegionParams rp;
    rp.n=96;
    rp.cell=650;
    auto capital=build_region(generated,rp);
    check(save_region(capital,tile));
    auto combined=Bake::load_region(path,tile);
    check(combined.parent_verified());
    generated.params.seed++;
    check(save_ydt(generated,path));
    must_fail([&]{Bake::load_region(path,tile);});
    generated.params.seed--;
    generated.elevation[10]+=1;
    check(save_ydt(generated,path));
    must_fail([&]{Bake::load_region(path,tile);});
    for(int j=24;j<72;++j) for(int i=24;i<72;++i) {
        auto d=capital.direction((i+.5)*rp.cell,(j+.5)*rp.cell);
        check(std::abs(combined.height_m(d.x,d.y,d.z)-capital.ground[capital.at(i,j)])<1e-5);
    }
#endif
    std::cout<<"terrain bake ok\n";
}
