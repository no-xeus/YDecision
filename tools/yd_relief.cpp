// CPU-only route inspection against the same double placements as the preview.
#include "geometry_recipe.h"
#include "terrain.h"
#include <charconv>
#include <cstdio>

namespace {
int integer(const char* arg,int lo,int hi) {
    std::string_view s=arg;
    int n=0;
    auto end=s.data()+s.size();
    auto result=std::from_chars(s.data(),end,n);
    if (result.ec!=std::errc{} || result.ptr!=end || n<lo || n>hi)
        throw std::invalid_argument("route length or sample count outside limits");
    return n;
}

std::string inspect(int argc,char** argv) {
    if (argc!=5) throw std::invalid_argument("usage yd-relief region.json geometry_directory metres samples");
    const int metres=integer(argv[3],1,10000), samples=integer(argv[4],2,1025);
    auto text=craft::json::read_file(argv[1]);
    if (!text) throw std::invalid_argument("cannot read recipe");
    World world;
    auto& b=world.bodies.front();
    auto config=survey::recipe(b,{},*text);
    if (!config.region) throw std::invalid_argument("expected yd-relief/2");
    const auto& region=*config.region;
    std::vector<Fixed> rocks;
    for (auto& f:region.formations) {
        auto path=std::string(argv[2])+"/"+f.mesh+".yda";
        auto shape=load_proxy(path);
        if (!shape || shape->movable) throw std::invalid_argument("missing static proxy "+path);
        rocks.push_back({shape,f.position(b),f.rotation()});
    }
    Weather weather(b);
    craft::json::Writer out;
    int level=terrain::max_level(b);
    out.begin_object().field("format","yd-transect/1").field("finest_level",level)
        .field("nominal_pitch_m",terrain::range(b,level)/terrain::DETAIL/terrain::N)
        .field("pixels",config.pixels).field("uploads",int(config.uploads))
        .field("density",double(b.geology->density)).key("samples").begin_array();
    for (int i=0;i<samples;++i) {
        double s=double(i)*metres/(samples-1);
        auto d=region.camera.at(b.radius,{0,s}).up;
        auto key=terrain::under(0,d,level);
        double h=b.height(d);
        auto ground=d*(b.radius+h);
        double ceiling=64,top=0;
        bool cleared=false;
        for (auto& footprint:b.geology->clearings) cleared|=footprint.contains(ground);
        for (auto& rock:rocks) {
            auto inv=glm::conjugate(rock.rot);
            auto origin=inv*(ground-(rock.pos-b.pos));
            if (glm::length(origin)>rock.proxy->reach()+64) continue;
            auto ray=inv*d*64.;
            ceiling=std::min(ceiling,64.*proxy_ray(*rock.proxy,origin,ray));
            top=std::max(top,64.*(1-proxy_ray(*rock.proxy,origin+ray,-ray)));
        }
        out.begin_object().field("s_m",s).field("height_m",h)
            .field("offset_m",b.geology->offset(d*b.radius))
            .field("water_m",weather.water(d,0).depth).field("biome",biome_name(b.biomes(d).a))
            .field("face",int(key.face)).field("x",int(key.x)).field("y",int(key.y))
            .field("cleared",cleared).key("first_rock_m");
        if (ceiling<64) out.value(ceiling); else out.null();
        out.key("top_rock_m");
        if (top>0) out.value(top); else out.null();
        out.end_object();
    }
    return out.end_array().end_object().str();
}
}

int main(int argc,char** argv) {
    try {
        puts(inspect(argc,argv).c_str());
        return 0;
    } catch (const std::exception& e) {
        std::string error=e.what();
        if (!error.starts_with("{"))
            error=craft::json::Writer{}.begin_object().field("geometry_error",error).end_object().str();
        fprintf(stderr,"%s\n",error.c_str());
        return 1;
    }
}
