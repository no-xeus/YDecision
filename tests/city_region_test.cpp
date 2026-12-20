#include "city/city.h"
#include "tectonics/regional.h"
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <limits>

namespace fs=std::filesystem;
int main() try {
    auto dir=fs::temp_directory_path()/("yd-city-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    if(!fs::create_directory(dir)) throw std::runtime_error("temp directory");
    struct Cleanup {fs::path dir; ~Cleanup(){std::error_code ec;fs::remove_all(dir,ec);}} guard{dir};
    auto file=(dir/"region.ydr").string();
    tectonics::Region r;
    r.params.n=8;
    r.params.cell=50;
    r.ground.resize(64,42.f);
    r.base.resize(64);
    r.discharge.resize(64);
    r.sediment.resize(64);
    r.eroded.resize(64);
    r.receiver.resize(64,-1);
    r.water.resize(64);
    r.rock.resize(64);
    city::Region out;
    std::string error;
    auto save=[&] {if(!save_region(r,file)) throw std::runtime_error("write");};
    auto accept=[&] {save(); if(!city::load_region(file,out,error) || out.ground!=r.ground) throw std::runtime_error(error);};
    accept();
    r.parent_id=123;
    accept();
    int rejected=0;
    auto reject=[&]{
        if(city::load_region(file,out,error) || error.empty() || out.n!=8 || out.ground.size()!=64 || out.ground[0]!=42.f)
            throw std::runtime_error("invalid tile accepted or prior data lost");
        ++rejected;
    };
    auto corrupt=[&](std::streamoff pos,uint32_t val){
        save();
        std::fstream f(file,std::ios::in|std::ios::out|std::ios::binary);
        f.seekp(pos);
        f.write(reinterpret_cast<const char*>(&val),4);
        f.close();
        reject();
    };
    for(auto offset:{0,4,8,116,120,136,140}) corrupt(offset,0xffffffffu);
    for(auto size:{0,16,121,148,2000}) {save();fs::resize_file(file,size);reject();}
    save();std::ofstream(file,std::ios::binary|std::ios::app).put('x');reject();
    r.receiver[1]=64;save();reject();r.receiver[1]=-1;
    r.discharge[2]=-1;save();reject();r.discharge[2]=0;
    r.water[3]=6;save();reject();r.water[3]=0;
    r.ground[0]=std::numeric_limits<float>::quiet_NaN();save();reject();
    std::cout<<"accepted legacy and tagged tiles, rejected "<<rejected<<" damaged tiles\n";
} catch(const std::exception& e){ std::cerr<<e.what()<<"\n";return 1; }
