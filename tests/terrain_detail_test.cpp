// Whole-tile P1 acceptance on a tagged terrain, matching city and deterministic seed.
#include "terrain_bake.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <stdexcept>

int main(int argc,char** argv) try {
    using yd::terrain::Bake;
    if(argc!=4 && argc!=5) throw std::invalid_argument("terrain.ydt region.ydr city.ydcity [samples.bin]");
    auto base=Bake::load_region(argv[1],argv[2]);
    auto fine=Bake::load_detailed(argv[1],argv[2],argv[3]);
    if(fine.identity()==base.identity()) throw std::runtime_error("missing revision");
    auto pack=fine.shader_data();
    int n=int(pack[1]),s=int(pack[0])+2;
    double dx=pack[20],extent=dx*n;
    size_t start=24+6*s*s+size_t(n)*n;
    if(start+size_t(n)*n!=pack.size()) throw std::runtime_error("layout");
    std::ofstream out;
    if(argc==5) out.open(argv[4],std::ios::binary);
    double peak=0,ss=0;
    int changed=0,bank=0,sea=0,edge=0;
    size_t at=0;
    auto sample=[&](double x,double y){
        auto d=base.tile_direction(x/n,y/n);
        double h=base.height_m(d[0],d[1],d[2]),a=fine.height_m(d[0],d[1],d[2]);
        double delta=a-h;
        if(!std::isfinite(delta)||std::abs(delta)>1.150001) throw std::runtime_error("unbounded displacement");
        if(h<=1.) { ++sea; if(h!=a) throw std::runtime_error("sea level changed"); }
        if(base.river_bank(d[0],d[1],d[2],1e9)<=0.){
            ++bank; if(std::abs(delta)>1e-9) throw std::runtime_error("riverbed changed");
        }
        if(x<=1 || y<=1 || x>=n-1 || y>=n-1){
            ++edge; if(std::abs(delta)>1e-9) throw std::runtime_error("edge changed");
        }
        return std::array<double,3>{h,a,delta};
    };
    for(int j=0;j<n;++j) for(int i=0;i<n;++i){
        auto v=sample(i+.5,j+.5);
        double change=std::abs(v[2]);
        if(change>pack[start+size_t(j)*n+i]+1e-8) throw std::runtime_error("local cap");
        if(change>peak) {peak=change;at=size_t(j)*n+i;}
        changed+=change>1e-8;
        ss+=change*change;
        if(argc==5) out.write(reinterpret_cast<const char*>(&v[2]),sizeof(double));
    }
    for(int k=0;k<50000;++k) sample(std::fmod(k*.61803398875,1.)*n,std::fmod(k*.41421356237,1.)*n);
    if(!changed || !bank || !sea || !edge) throw std::runtime_error("insufficient fixture coverage");
    std::printf("tile %d samples %d changed %d peak %.9f m RMS %.9f m\n",n,n*n,changed,peak,std::sqrt(ss/(n*n)));
    std::printf("protected checks (overlap allowed) river %d near/below sea %d edge %d\n",bank,sea,edge);
    double x=(at%n+.5)*dx,y=(at/n+.5)*dx;
    std::printf("peak centre east %.2f north %.2f of %.0f m\n",x,y,extent);
    if(argc==5){
        for(int i=-512;i<=512;++i) {
            auto v=sample((x+i*.25)/dx,y/dx);
            out.write(reinterpret_cast<const char*>(v.data()),sizeof(double)*3);
        }
        out.close();
        if(!out) throw std::runtime_error("output write");
    }
} catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
