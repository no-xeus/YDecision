#include "../shaders/flora_hash.h"
#include "relief_stamps.h"
#include "terrain.h"
#include "vegetation.h"
#include <chrono>
#include <map>
#include <cstdio>
#include <stdexcept>
using namespace terrain;
using glm::dvec3;
void require(bool ok) {
    if (!ok) throw std::runtime_error("geometry invariant");
}

int main() {
    require(FLORA_CORNERS[2]==840 && FLORA_BASE[2]+FLORA_CAP[2]==FLORA_BASE[3]);
    Error flat{},rough{.4,.6};
    require(flat.threshold(90,.4,1200)==90);
    require(flat.threshold(800,5,1200)==480);
    require(rough.threshold(800,5,1200)==800);
    require(rough.threshold(800,5,300)<800);
    World world;
    auto b=world.bodies[0];
    {
        Streamer stream(world,64,2);
        for(int i=0;i<100;++i) {
            stream.collect(4);
            stream.select({b.pos+direction(i%6,i%2 ? .93 : -.93,.2)*b.radius,{}});
            require(stream.resident()<=64 && stream.pending()<=Streamer::MAX_QUEUE+Streamer::MAX_BUSY);
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        require(stream.resident()>=12);
    }
    {
        Vegetation trees(world,nullptr);
        auto at=[&](double u){
            auto d=glm::normalize(dvec3(-.32873920789164+u,-.751945,-.57140987930712));
            return b.pos+d*(b.radius+b.height(d));
        };
        auto first=trees.near(at(0),25);
        require(!first.empty());
        trees.fell(first.front());
        first.erase(first.begin());
        for (int i=1;i<=30;++i) {
            trees.near(at(i*.0002),60);
            require(trees.cells_known()<=Vegetation::capacity);
        }
        require(trees.cells_known()==Vegetation::capacity);
        auto back=trees.near(at(0),25);
        require(back.size()==first.size());
        for (size_t i=0;i<back.size();++i) require(back[i].cell==first[i].cell && back[i].root==first[i].root);
        trees.forget();
        require(!trees.cells_known());
    }
    auto field=std::make_shared<Geology>();
    auto axis=glm::normalize(dvec3(1,1,1));
    field->add(b,{axis,{0,0,1},48,-3,Geology::Profile::Sculpt,7});
    auto authored=b;
    authored.geology=field;
    require(std::abs(authored.height(axis)-b.height(axis)+3)<1e-8);
    require(authored.height(-axis)==b.height(-axis));
    require(field->offset(axis*b.radius+dvec3(100,0,0))==0);
    {
        relief::Batch batch{};
        const auto east=glm::normalize(glm::cross(dvec3(0,1,0),axis));
        const auto north=glm::cross(axis,east);
        auto select=[&](dvec3 mid,double width){
            relief::project(batch,*field,4096,b.radius,mid,east,north,width/b.radius,1024);
            return batch.count;
        };
        require(select(axis,2000)==1 && batch.items[0].grid==4096);
        require(select(-axis,2000)==0);
        require(select(axis,32000)==0);
        require(select(glm::normalize(axis*b.radius+east*4000.),2000)==0);
        require(select(glm::normalize(axis*b.radius+east*2010.),2000)==1);
    }
    // Compare every duplicate cube edge vertex, including all eight
    // corners, on both ends of a morph. Keep bank and wear bits in the test.
    for (unsigned level:{0u,2u}) {
        using Pair=std::pair<uint32_t,uint32_t>;
        std::map<std::array<int,3>,Pair> edges;
        unsigned duplicates=0,mismatch=0, side=1u<<level;
        for (uint8_t face=0;face<6;++face)
            for (unsigned y=0;y<side;++y) for (unsigned x=0;x<side;++x) {
                if (x && y && x+1<side && y+1<side) continue;
                auto patch=build(authored,{0,face,uint8_t(level),x,y});
                for (unsigned i=0;i<=N;++i) for (unsigned j=0;j<=N;++j) {
                    unsigned u=x*N+i,v=y*N+j;
                    if (u && v && u<side*N && v<side*N) continue;
                    auto d=glm::ivec3(glm::round(1e6*direction(face,2.*u/(side*N)-1,2.*v/(side*N)-1)));
                    auto& vertex=patch.verts[j*(N+1)+i];
                    Pair normals{vertex.normal,vertex.parent_normal};
                    auto [it,inserted]=edges.emplace(std::array{d.x,d.y,d.z},normals);
                    duplicates+=!inserted;
                    mismatch+=it->second!=normals;
                }
            }
        printf("L%u seam mismatches %u / %u\n",level,mismatch,duplicates);
        require(duplicates>=12*side*N && mismatch==0);
    }
    Geology raw,wet,replay;
    Body dry=b; dry.rivers.reset();
    Geology::Stamp g{{1,0,0},{0,1,0},128,60,Geology::Profile::Gorge,8};
    raw.add(dry,g);
    g.erosion=16;
    wet.add(dry,g);
    replay.add(dry,g);
    double mass=0,change=0;
    for (int i=-128;i<=128;++i) for (int j=-128;j<=128;++j) {
        dvec3 p(b.radius,i,j);
        require(wet.offset(p)==replay.offset(p));
        double diff=wet.offset(p)-raw.offset(p);
        mass+=diff;
        change+=std::abs(diff);
    }
    require(change>100 && std::abs(mass)<.01);
    printf("transport L1 %.4f residual %.7f\n",change,mass);
    Geology beds;
    beds.add(dry,{{1,0,0},{0,1,0},128,60,Geology::Profile::Strata,81});
    for (double sign:{-1.,1.}) {
        auto at=[&](double x){return beds.offset({b.radius,0,sign*x});};
        require(std::abs(at(0))<1 && at(52)>40 && at(128)==0);
        double steep=0;
        for (int i=1;i<60;++i) steep=std::max(steep,at(i)-at(i-1));
        require(steep>3);
        printf("bedded wall maximum rise %.3f m/m\n",steep);
    }
    auto runoff=beds;
    Geology::Stamp rain{{1,0,0},{0,1,0},128,1.5,Geology::Profile::Watershed,0,32};
    runoff.add(dry,rain);
    Geology natural;
    natural.add(dry,rain);
    auto layers=runoff.layers();
    const auto& delta=layers.back().grid;
    require(natural.layers().front().grid!=delta);
    double balance=0, moved=0, peak=0;
    for (size_t i=0;i<delta.size();++i) {
        double d=delta[i];
        if (i%257==0 || i%257==256 || i/257==0 || i/257==256) require(d==0);
        peak=std::max(peak,std::abs(d));
        balance+=d;
        moved+=std::max(0.,d);
    }
    printf("watershed gain %.3f m3 balance %.8f m3 peak %.4f m\n",moved,balance,peak);
    require(moved>500 && std::abs(balance)<.001 && peak<=1.5);
    Geology dunes;
    dunes.add(b,{{1,0,0},{0,1,0},210,7,Geology::Profile::Dune,73,16});
    require(dunes.offset({b.radius,0,0})==0);
    require(std::abs(dunes.offset({b.radius,20,0}))>.1);
    Geology soil;
    soil.add(b,{{1,0,0},{0,1,0},26,.095,Geology::Profile::Soil,52,16});
    double variation=0;
    for (int i=0;i<60;++i) {
        double h=soil.offset({b.radius,i*.375,0});
        require(std::abs(h)<.10);
        variation+=std::abs(h);
    }
    require(variation>.1);
    auto level=max_level(b);
    double worst=0, chord=0;
    auto start=std::chrono::steady_clock::now();
    for (int face=0;face<6;++face) for (double t : {-.96,-.3,0.,.8}) {
        auto d=direction(face,t,.1);
        auto key=under(0,d,level);
        auto mesh=build(b,key);
        require(mesh.verts.size()==VERTS);
        for (int y=0;y<N;y+=4) for(int x=0;x<N;x+=4) {
            auto a=y*(N+1)+x;
            auto p=mesh.centre+dvec3(mesh.verts[a].pos);
            auto error=[&](dvec3 q){return std::abs(glm::length(q)-b.radius-b.height(glm::normalize(q)));};
            worst=std::max(worst,error(p));
            chord=std::max(chord,error(mesh.centre+.5*(dvec3(mesh.verts[a].pos)+dvec3(mesh.verts[a+N+2].pos))));
        }
    }
    printf("{\"level\":%d,\"pitch_m\":%.6f,\"vertex_m\":%.9f,\"midpoint_m\":%.9f,\"patch_probe_ms\":%.3f}\n",
           level,range(b,level)/DETAIL/N,worst,chord,std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count()/24);
    require(worst<.00001 && chord<.2);
}
