// CPU-only coupling check. Does not replace the original simulation suites.
#include "terrain_bake.h"
#include "ecology.h"
#include "rivers.h"
#include <cmath>
#include <iostream>
#include <numbers>
#include <sstream>
#include <stdexcept>

static std::string archive(const Ecology& e) {std::ostringstream out;e.save(out);return out.str();}
int main(int argc,char** argv) try {
    using yd::terrain::Bake;
    if(argc!=3 && argc!=4) throw std::invalid_argument("expected terrain.ydt capital_region.ydr [city.ydcity]");
    auto terrain=std::make_shared<const Bake>(argc==4?Bake::load_detailed(argv[1],argv[2],argv[3]):Bake::load_region(argv[1],argv[2]));
    Body body{};
    body.kind=Kind::Planet;
    body.radius=terrain->circumference_m()/(2*std::numbers::pi);
    body=body.with_benchmark_ground(terrain);
    const auto& r=*body.rivers;
    if(r.segments().empty()) throw std::runtime_error("missing rivers");
    for(int k=0;k<int(r.down.size());++k){
        auto d=r.centre(k);
        if(r.cell(d)!=k) throw std::runtime_error("grid inverse");
        auto c=body.climate(d);
        if(!(c.moisture>=0 && c.moisture<=1 && std::isfinite(c.temperature) && c.height==body.height(d)))
            throw std::runtime_error("climate");
        if(r.river[k] && r.down[k]>=0 && terrain->river_bank(d.x,d.y,d.z,-1)==-1 && !(c.river<0)) throw std::runtime_error("river centre");
    }
    auto centre=terrain->tile_direction(.5,.5);
    glm::dvec3 d(centre[0],centre[1],centre[2]);
    Ecology a(body.radius);
    a.weather.emplace(body);
    auto& w=*a.weather;
    w.pollute(d,1000);
    auto initial=w.inventory();
    constexpr uint64_t hour=3600000000ull;
    for(int i=0;i<3200;++i){
        a.advance(hour,4);
        auto water=w.water(d,i*3600.);
        if(!std::isfinite(water.surface) || !(water.depth>=0)) throw std::runtime_error("water");
    }
    auto final=w.inventory();
    std::cout<<"tagged "<<terrain->parent_verified()<<" cells "<<r.down.size()<<" river segments "<<r.segments().size()
             <<" regional reaches "<<terrain->regional_reaches()<<" regions "<<w.regions()<<" hours "<<w.hour<<" relative water change "<<final.x/initial.x-1
             <<" toxin delta "<<final.y-initial.y<<" mg\n";
    if(w.hour!=3200 || !(std::abs(final.x/initial.x-1)<1e-11) || !(std::abs(final.y-initial.y)<.01))
        throw std::runtime_error("conservation");
    Ecology b(body.radius);
    b.weather.emplace(body);
    auto snapshot=archive(a);
    if(!snapshot.starts_with("YDBAKE 1 ")) throw std::runtime_error("missing terrain identity");
    auto before=archive(b);
    std::istringstream wrong("YDBAKE 1 "+std::to_string(terrain->identity()^1)+"\n"+snapshot.substr(snapshot.find('\n')+1));
    if(b.load(wrong) || archive(b)!=before) throw std::runtime_error("mixed terrain archive");
    std::istringstream untagged(snapshot.substr(snapshot.find('\n')+1));
    if(b.load(untagged) || archive(b)!=before) throw std::runtime_error("legacy archive accepted on bake");
    std::istringstream saved(snapshot);
    if(!b.load(saved)) throw std::runtime_error("reload");
    for(int i=0;i<200;++i){a.advance(hour,4); b.advance(hour,4);}
    if(archive(a)!=archive(b)) throw std::runtime_error("weather replay");
    Ecology populated(body.radius);
    populated.weather.emplace(body);
    auto& place=*populated.weather;
    populated.civilisation.found(place,place.direction(place.landRegion(d)));
    for(int i=0;i<400;++i) populated.advance(hour,4);
    Ecology recovered(body.radius);
    recovered.weather.emplace(body);
    std::istringstream history(archive(populated));
    if(!recovered.load(history)) throw std::runtime_error("civilisation reload");
    for(int i=0;i<100;++i){populated.advance(hour,4);recovered.advance(hour,4);}
    if(archive(populated)!=archive(recovered)) throw std::runtime_error("civilisation replay");
    std::cout<<"200h weather and 100h civilisation replays identical\n";
} catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}
