#include "terrain_identity.h"
#include "terrain_bake.h"
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <fstream>
#include <map>
#include <numbers>
#include <stdexcept>
#include <string>

namespace yd::terrain {
namespace {
static_assert(std::endian::native == std::endian::little && sizeof(float)==4 && sizeof(double)==8);
void require(bool ok, const std::string& message) {
    if (!ok) throw std::runtime_error("YDT: " + message);
}
template<class T> T read(std::istream& input) {
    T value{};
    input.read(reinterpret_cast<char*>(&value), sizeof value);
    return value;
}
struct TileFields {
    std::vector<float> discharge;
    std::vector<int32_t> receiver;
    std::vector<uint8_t> water,rock;
};
struct WorldFields {
    std::vector<float>& temperature;
    std::vector<float>& aridity;
    std::vector<float>& discharge;
    std::vector<int32_t>& receiver;
    std::vector<uint8_t>& water;
};
constexpr uint64_t global_bytes=4*5+1;
void read_fields(std::ifstream& in, std::streampos end, uint64_t cells,
                 std::map<std::string,int>& fields, const char* target, std::vector<float>& data, uint64_t* parent=nullptr, WorldFields* world=nullptr, TileFields* tile=nullptr) {
    const auto count = read<uint32_t>(in);
    if(parent && count==fields.size()+1) fields.emplace("parent_height",2);
    require(count==fields.size(), "incomplete field set");
    for (uint32_t i=0; i<count; ++i) {
        auto raw = read<std::array<char,16>>(in);
        auto zero = std::find(raw.begin(),raw.end(),0);
        require(zero!=raw.end() && std::all_of(zero,raw.end(),[](char c){return !c;}), "field name");
        std::string name(raw.begin(),zero);
        auto it = fields.find(name);
        require(it!=fields.end(), "unknown or duplicate field "+name);
        const auto type = read<uint32_t>(in);
        const auto entries=read<uint64_t>(in);
        if(parent && name=="parent_height"){
            require(type==2 && entries==8,"region parent descriptor");
            *parent=read<uint64_t>(in);
            require(*parent!=0,"empty parent identity");
            fields.erase(it);
            continue;
        }
        require(type==uint32_t(it->second) && entries==cells, "descriptor "+name);
        fields.erase(it);
        const std::streamoff bytes = cells*(type==2 ? 1 : type==3 ? 2 : 4);
        require(end-in.tellg()>=bytes, "truncated "+name);
        auto load=[&](auto& values){
            values.resize(cells);
            in.read(reinterpret_cast<char*>(values.data()),bytes);
        };
        auto floats=[&](auto& values,bool positive){
            load(values);
            for(float val:values)
                if(!std::isfinite(val) || (positive && val<0)) throw std::runtime_error("invalid "+name);
        };
        if(name==target) floats(data,false);
        else if(tile && name=="rock") load(tile->rock);
        else if(tile && name=="receiver") load(tile->receiver);
        else if(tile && name=="water") load(tile->water);
        else if(tile && name=="discharge") floats(tile->discharge,true);
        else if(world && name=="temperature") floats(world->temperature,false);
        else if(world && name=="aridity") floats(world->aridity,true);
        else if(world && name=="discharge") floats(world->discharge,true);
        else if(world && name=="receiver") load(world->receiver);
        else if(world && name=="water_kind") load(world->water);
        else in.seekg(bytes,std::ios::cur);
    }
    require(in.tellg()==end, "trailing bytes");
}
using V = std::array<double,3>;
double dot(const V& a,const V& b) { return a[0]*b[0]+a[1]*b[1]+a[2]*b[2]; }
struct UV { int face; double u,v; };
UV project(double x,double y,double z) {
    const double a=std::abs(x), b=std::abs(y), c=std::abs(z);
    if (!std::isfinite(a) || !std::isfinite(b) || !std::isfinite(c) || std::max({a,b,c})==0)
        throw std::invalid_argument("YDT: invalid direction");
    // Match tectonics::Grid::cell dominant-axis tie order and equiangular projection.
    int face;
    double u,v;
    if (a>=b && a>=c) { face=x>0?0:1; u=(x>0?-z:z)/a; v=y/a; }
    else if (b>=c) { face=y>0?2:3; u=x/b; v=(y>0?-z:z)/b; }
    else { face=z>0?4:5; u=(z>0?x:-x)/c; v=y/c; }
    return {face,u,v};
}
double coord(double t,int n) { return (std::atan(t)/(std::numbers::pi/4)+1)*0.5*n; }
}
Bake Bake::load(const std::filesystem::path& path, uint64_t budget) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    require(in.good(), "cannot open file");
    in.exceptions(std::ios::badbit | std::ios::failbit);
    const auto end = in.tellg();
    in.seekg(0);
    require(read<uint32_t>(in)==0x00544459, "magic");
    require(read<uint32_t>(in)==3, "version");
    Bake out;
    out.seed_ = read<uint64_t>(in);
    out.side_ = read<uint32_t>(in);
    require(out.side_>=2 && out.side_ <= 65535, "face size");
    const uint64_t cells = 6ull*out.side_*out.side_;
    require(cells <= budget/global_bytes && cells<=0x7fffffff, "field budget exceeded");
    out.circumference_m_ = read<double>(in)*1000;
    const double start = read<double>(in), step = read<double>(in);
    require(std::isfinite(out.circumference_m_) && out.circumference_m_>0 &&
            std::isfinite(start) && std::isfinite(step) && step>0, "invalid parameters");
    // The writer uses version 3 even for the plates-only command.
    std::map<std::string,int> fields{
        {"plate",3},{"continental",1},{"elevation",1},{"thickness",1},{"crust_age",1},
        {"orogen_age",1},{"orogen",1},{"volcanic",1},{"uplift",1},{"boundary",2},
        {"rock_top",2},{"rock_base",2},{"cover",1},{"temperature",1},{"precipitation",1},
        {"wind_east",1},{"wind_north",1},{"ice",2},{"elev_tectonic",1},{"receiver",4},
        {"discharge",1},{"eroded",1},{"sediment",1},{"lake",1},{"water_kind",2},
        {"water_level",1},{"coast",2},{"aridity",1}
    };
    WorldFields world{out.sea_temperature_,out.aridity_,out.discharge_,out.receiver_,out.water_};
    read_fields(in,end,cells,fields,"elevation",out.heights_,nullptr,&world);
    for(size_t i=0;i<cells;++i) {
        if(out.water_[i]>5 || out.receiver_[i]<-1 || out.receiver_[i]>=int(cells))
            throw std::runtime_error("invalid drainage cell");
        // Undo the T3 lapse rate at the source before applying it to the refined height.
        out.sea_temperature_[i]+=0.0065f*std::max(0.f,out.heights_[i]);
    }
    // Weather follows downstream links to a terminal cell. Validate before publishing.
    std::vector<unsigned char> state(cells);
    for(int i=0;i<int(cells);++i) {
        int k=i;
        while(k>=0 && !state[k]) {state[k]=1; k=out.receiver_[k];}
        if(k>=0 && state[k]==1) throw std::runtime_error("cyclic drainage");
        for(k=i;k>=0 && state[k]==1;k=out.receiver_[k]) state[k]=2;
    }
    out.identity_=ground_id(out.seed_,out.heights_);
    auto extend=[&](const auto& values) {
        for(auto byte:std::as_bytes(std::span(values)))
            out.identity_=(out.identity_^std::to_integer<uint8_t>(byte))*1099511628211ull;
    };
    extend(out.sea_temperature_); extend(out.aridity_); extend(out.receiver_);
    extend(out.discharge_); extend(out.water_);
    return out;
}

size_t Bake::cell_index(double x,double y,double z) const {
    auto [face,u,v]=project(x,y,z);
    auto index=[this](double t){return std::clamp(int(coord(t,side_)),0,int(side_)-1);};
    return (size_t(face)*side_+index(v))*side_+index(u);
}
double Bake::cell_height_m(double x,double y,double z) const {
    return heights_.at(cell_index(x,y,z));
}
std::array<double,3> Bake::cell_direction(int face,int i,int j) const {
    if(face<0 || face>5 || side_<2) throw std::invalid_argument("invalid grid");
    auto t=[&](int k){return std::tan(((k+.5)/side_*2-1)*(std::numbers::pi/4));};
    double u=t(i),v=t(j),l=std::sqrt(1+u*u+v*v);
    V d[6]={{1,v,-u},{-1,v,u},{u,1,-v},{u,-1,v},{u,v,1},{-u,v,-1}};
    for(auto& x:d[face]) x/=l;
    return d[face];
}

Bake Bake::load_region(const std::filesystem::path& global,const std::filesystem::path& tile,uint64_t budget) {
    return load_impl(global,tile,{},budget);
}

Bake Bake::load_detailed(const std::filesystem::path& global,const std::filesystem::path& tile,
                         const std::filesystem::path& city,uint64_t budget) {
    require(!city.empty(),"missing city footprint");
    return load_impl(global,tile,city,budget);
}

Bake Bake::load_impl(const std::filesystem::path& global,const std::filesystem::path& tile,
                    const std::filesystem::path& city,uint64_t budget) {
    auto out=load(global,budget);
    std::ifstream in(tile,std::ios::binary|std::ios::ate);
    require(in.good(),"cannot open region");
    in.exceptions(std::ios::badbit|std::ios::failbit);
    auto end=in.tellg();
    in.seekg(0);
    require(read<uint32_t>(in)==0x00524459 && read<uint32_t>(in)==1,"expected YDR v1");
    out.tile_=read<uint32_t>(in);
    require(out.tile_>=2 && out.tile_<=65535,"region size");
    const uint64_t cells=uint64_t(out.tile_)*out.tile_;
    const auto remaining=budget-out.heights_.size()*global_bytes;
    const uint64_t per_cell=city.empty()?14:18;
    require(cells<=remaining/per_cell && cells<=0x7fffffff,"combined region budget");
    out.cell_=read<double>(in);
    out.centre_=read<V>(in);
    out.east_=read<V>(in);
    out.north_=read<V>(in);
    out.radius_=read<double>(in);
    read<std::array<float,4>>(in); // mouth and head
    require(out.cell_>=5 && out.cell_<=1000 && out.radius_>0 && out.cell_*out.tile_<out.radius_ &&
            std::abs(out.radius_-out.circumference_m_/(2*std::numbers::pi))<1e-4,"region scale");
    const auto& a=out.centre_;
    const auto& b=out.east_;
    const auto& c=out.north_;
    for (auto& v:{a,b,c}) require(std::abs(dot(v,v)-1)<1e-8,"region axis");
    V cross{b[1]*a[2]-b[2]*a[1],b[2]*a[0]-b[0]*a[2],b[0]*a[1]-b[1]*a[0]};
    for(int k=0;k<3;++k) require(std::abs(cross[k]-c[k])<1e-8,"region orientation");
    require(std::abs(dot(a,b))<1e-8,"region basis");
    std::map<std::string,int> fields{{"ground",1},{"base",1},{"discharge",1},{"sediment",1},
                                    {"eroded",1},{"receiver",4},{"water",2},{"rock",2}};
    uint64_t parent=0;
    TileFields region;
    read_fields(in,end,cells,fields,"ground",out.ground_,&parent,nullptr,&region);
    const int n=int(out.tile_);
    size_t count=0;
    for(int i=0;i<int(cells);++i){
        int j=region.receiver[i];
        if(j < -1 || j>=int(cells) || region.water[i]>5) throw std::runtime_error("invalid region sample");
        if(region.water[i]==5 && j>=0) {
            require(std::abs(i%n-j%n)<=1 && std::abs(i/n-j/n)<=1 && i!=j,"region reach");
            ++count;
        }
    }
    require(count<=(remaining-per_cell*cells)/(sizeof(Reach)+sizeof(Node)),"reach budget");
    out.reaches_.reserve(count);
    for(int i=0;i<int(cells);++i) {
        int j=region.receiver[i];
        if(region.water[i]!=5 || j<0) continue;
        // Same hydraulic width as the Old Town plan. Coordinates are local metres.
        float half=std::clamp(2.25f*std::sqrt(region.discharge[i]),3.f,160.f);
        out.reaches_.push_back({float((i%n+.5)*out.cell_),float((i/n+.5)*out.cell_),
                                float((j%n-i%n)*out.cell_),float((j/n-i/n)*out.cell_),half});
    }
    if(parent){
        require(parent==ground_id(out.seed_,out.heights_),"region belongs to another terrain");
        out.matched_=true;
    }
    const std::array<double,10> frame{a[0],a[1],a[2],b[0],b[1],b[2],c[0],c[1],c[2],out.cell_};
    for(auto byte:std::as_bytes(std::span(frame)))
        out.identity_=(out.identity_^std::to_integer<uint8_t>(byte))*1099511628211ull;
    out.identity_=ground_id(out.identity_,out.ground_);
    // Hash inputs in file order, independent of the search tree partition.
    out.identity_=ground_id(out.identity_,region.discharge);
    for(auto byte:std::as_bytes(std::span(region.receiver)))
        out.identity_=(out.identity_^std::to_integer<uint8_t>(byte))*1099511628211ull;
    for(uint8_t value:region.water) out.identity_=(out.identity_^value)*1099511628211ull;
    if(count) {
        out.tree_.reserve(count);
        out.subdivide(0,int(count));
    }

    if(!city.empty()){
        require(out.matched_,"detail requires tagged terrain");
        std::ifstream plan(city,std::ios::binary);
        plan.exceptions(std::ios::failbit|std::ios::badbit);
        require(read<uint32_t>(plan)==0x00434459 && read<uint32_t>(plan)==1,"expected YDC v1");
        read<uint64_t>(plan);
        auto side=read<uint32_t>(plan);
        double width=side*read<double>(plan);
        auto origin=read<std::array<float,2>>(plan);
        double extent=n*out.cell_;
        for(double v:origin) require(v>=0 && width>0 && v+width<=extent,"invalid city footprint");
        // Half-range in metres at maximum slope, in tectonics::Rock order.
        constexpr double cap[]={.75,1.15,.85,1.05,.65,.8,.09};
        out.amplitude_.resize(cells);
        const double dx=out.cell_;
        for(int y=1;y<n-1;++y) for(int x=1;x<n-1;++x) {
            int k=y*n+x;
            if(region.rock[k]>6) throw std::runtime_error("invalid rock class");
            if(out.ground_[k]<=1.) continue;
            bool wet=false;
            for(int j=-1;j<=1;++j) for(int i=-1;i<=1;++i)
                wet|=region.water[k+j*n+i]!=0;
            if(wet) continue;
            double a=(x+.5)*dx,b=(y+.5)*dx;
            double dist=std::max({origin[0]-a,a-origin[0]-width,origin[1]-b,b-origin[1]-width});
            if(dist<=dx) continue;
            double city_weight=std::clamp((dist-dx)/(2*dx),0.,1.);
            double bank=out.tree_.empty()?1e9:out.closest(0,a,b,1e9);
            // Suppress every bilinear tap that might contribute inside the channel.
            double dry=std::clamp((bank-1.42*dx-10)/(2*dx),0.,1.);
            double slope=std::hypot(out.ground_[k+1]-out.ground_[k-1],
                                    out.ground_[k+n]-out.ground_[k-n])/(2*dx);
            double strength=.15+.85*std::clamp(slope/.18,0.,1.);
            out.amplitude_[k]=float(cap[region.rock[k]]*strength*city_weight*dry);
        }
        out.identity_=ground_id(out.identity_^0x54370001ull,out.amplitude_);
    }
    return out;
}

int Bake::subdivide(int begin,int end) {
    Node box{1e30f,1e30f,-1e30f,-1e30f,0,begin,end,-1,-1};
    for(int i=begin;i<end;++i) {
        const auto& r=reaches_[i];
        box.x0=std::min({box.x0,r.x,r.x+r.dx}); box.x1=std::max({box.x1,r.x,r.x+r.dx});
        box.y0=std::min({box.y0,r.y,r.y+r.dy}); box.y1=std::max({box.y1,r.y,r.y+r.dy});
        box.max_half=std::max(box.max_half,r.half);
    }
    int id=int(tree_.size());
    tree_.push_back(box);
    if(end-begin>8) {
        int mid=begin+(end-begin)/2;
        bool x=box.x1-box.x0>box.y1-box.y0;
        std::nth_element(reaches_.begin()+begin,reaches_.begin()+mid,reaches_.begin()+end,
            [x](const Reach& a,const Reach& b){return x?a.x<b.x:a.y<b.y;});
        tree_[id].left=subdivide(begin,mid);
        tree_[id].right=subdivide(mid,end);
    }
    return id;
}

double Bake::closest(int node,double x,double y,double best) const {
    const Node& box=tree_[node];
    auto bound=[&](const Node& b) {
        double dx=std::max({b.x0-x,0.,x-b.x1}), dy=std::max({b.y0-y,0.,y-b.y1});
        return std::sqrt(dx*dx+dy*dy)-b.max_half;
    };
    if(box.left>=0) {
        int a=box.left,b=box.right;
        double u=bound(tree_[a]),v=bound(tree_[b]);
        if(u>v){std::swap(u,v);std::swap(a,b);}
        if(u<best) best=closest(a,x,y,best);
        if(v<best) best=closest(b,x,y,best);
    } else for(int i=box.begin;i<box.end;++i){
        const auto& r=reaches_[i];
        double dx=x-r.x,dy=y-r.y;
        double t=std::clamp((dx*r.dx+dy*r.dy)/(double(r.dx)*r.dx+double(r.dy)*r.dy),0.,1.);
        dx-=t*r.dx;dy-=t*r.dy;
        best=std::min(best,std::sqrt(dx*dx+dy*dy)-r.half);
    }
    return best;
}

double Bake::river_bank(double x,double y,double z,double global) const {
    if(!tile_) return global;
    V d{x,y,z};
    double w=dot(d,centre_);
    if(!(w>0)) return global;
    double half=tile_*cell_*.5;
    double a=dot(d,east_)/w*radius_, b=dot(d,north_)/w*radius_;
    double edge=half-std::max(std::abs(a),std::abs(b));
    if(!(edge>0)) return global;
    double local=tree_.empty()?1e9:closest(0,a+half,b+half,1e9);
    double f=std::min(1.,edge/std::min(32*cell_,half*.5));
    if(f>=1) return local;
    // A missing reach uses a distant sentinel. Cap it only inside the transition.
    return std::lerp(std::min(global,50000.),std::min(local,50000.),f*f*(3-2*f));
}

// Fold a one-cell halo onto neighbouring faces. In integer cube coordinates
// the face normal has magnitude n and the first inner row has magnitude n-1.
double Bake::tap(int face,int i,int j) const {
    return field_tap(heights_,face,i,j);
}
double Bake::field_tap(const std::vector<float>& field,int face,int i,int j) const {
    const int n=int(side_);
    auto inside=[n](int k){return k>=0 && k<n;};
    if (inside(i) && inside(j)) return field[(size_t(face)*n+j)*n+i];
    if (!inside(i) && !inside(j)) {
        // All three charts must use the same fourth corner value.
        const int a=std::clamp(i,0,n-1), b=std::clamp(j,0,n-1);
        return (field_tap(field,face,a,b)+field_tap(field,face,i,b)+field_tap(field,face,a,j))/3;
    }
    const int u=inside(i)?2*i+1-n:(i<0?-n:n);
    const int v=inside(j)?2*j+1-n:(j<0?-n:n);
    const int w=n-1;
    const int d[6][3]={{w,v,-u},{-w,v,u},{u,w,-v},{u,-w,v},{u,v,w},{-u,v,-w}};
    auto [f,s,t]=project(d[face][0],d[face][1],d[face][2]);
    // These are linear cell indices, not angular directions.
    int col=int(std::round((s*n+n-1)*0.5)), row=int(std::round((t*n+n-1)*0.5));
    return field[(size_t(f)*n+row)*n+col];
}

Bake::ClimateFields Bake::climate(double x,double y,double z) const {
    auto [f,u,v]=project(x,y,z);
    double a=coord(u,side_)-.5,b=coord(v,side_)-.5;
    int i=int(std::floor(a)),j=int(std::floor(b));
    auto sample=[&](const auto& values){
        auto t=[&](int col,int row){return field_tap(values,f,col,row);};
        return std::lerp(std::lerp(t(i,j),t(i+1,j),a-i),std::lerp(t(i,j+1),t(i+1,j+1),a-i),b-j);
    };
    return {sample(sea_temperature_),sample(aridity_)};
}

namespace {
// Keep arithmetic shared with ydDetail in terrain_bake.glsl. Coordinates in local metres.
double lattice(int x,int y,uint32_t seed) {
    uint32_t h=uint32_t(x)*0x9e3779b9u ^ uint32_t(y)*0x85ebca6bu ^ seed;
    h^=h>>16; h*=0x7feb352du; h^=h>>15; h*=0x846ca68bu; h^=h>>16;
    return double(h>>9)/4194304.-1.;
}
double band(double x,double y,uint32_t seed) {
    int i=int(std::floor(x)),j=int(std::floor(y));
    double u=x-i,v=y-j;
    u=u*u*(3-2*u); v=v*v*(3-2*v);
    return std::lerp(std::lerp(lattice(i,j,seed),lattice(i+1,j,seed),u),
                     std::lerp(lattice(i,j+1,seed),lattice(i+1,j+1,seed),u),v);
}
double detail(double x,double y,uint32_t seed) {
    double u=.8*x-.6*y,v=.6*x+.8*y;
    return .55*band(x/64,y/64,seed)+.28*band(u/22,v/22,seed+1)
          +.12*band(x/8,y/8,seed+2)+.05*band(v/3,-u/3,seed+3);
}
}

double Bake::height_m(double x,double y,double z) const {
    auto [face,u,v]=project(x,y,z);
    auto bilinear=[](double a,double b,auto fetch){
        int i=int(std::floor(a)), j=int(std::floor(b));
        return std::lerp(std::lerp(fetch(i,j),fetch(i+1,j),a-i),
                         std::lerp(fetch(i,j+1),fetch(i+1,j+1),a-i),b-j);
    };
    double base=bilinear(coord(u,side_)-0.5,coord(v,side_)-0.5,
                         [&](int i,int j){return tap(face,i,j);});
    if (!tile_) return base;
    // Inverse of Region::direction, including the perspective divide.
    double scale=std::max({std::abs(x),std::abs(y),std::abs(z)});
    Vec d{x/scale,y/scale,z/scale};
    double w=dot(d,centre_);
    if (w<=0) return base;
    double half=tile_*0.5;
    double a=half+dot(d,east_)/w*(radius_/cell_);
    double b=half+dot(d,north_)/w*(radius_/cell_);
    if (!(a>0 && a<tile_ && b>0 && b<tile_)) return base;
    double distance=std::min({a,b,tile_-a,tile_-b});
    double t=std::min(1.,distance/std::min(32.,half*0.5));
    auto clamp=[this](int k){return std::clamp(k,0,int(tile_)-1);};
    double local=bilinear(a-0.5,b-0.5,[&](int i,int j){
        return double(ground_[size_t(clamp(j))*tile_+clamp(i)]);
    });
    if(!amplitude_.empty()) {
        double amp=bilinear(a-.5,b-.5,[&](int i,int j){
            return double(amplitude_[size_t(clamp(j))*tile_+clamp(i)]);
        });
        // Do not move ground close to sea level, even inside the outer blend.
        double datum=std::lerp(base,local,t*t*(3-2*t));
        if(amp>0 && datum>1 && distance>=1) {
            double weight=std::clamp((datum-1)*.5,0.,1.)*std::min(1.,distance-1);
            local+=weight*amp*detail((a-half)*cell_,(b-half)*cell_,uint32_t(seed_)&0xffffffu);
        }
    }
    return std::lerp(base,local,t*t*(3-2*t));
}

std::array<double,2> Bake::bounds_m() const {
    auto [lo,hi]=std::minmax_element(heights_.begin(),heights_.end());
    if (ground_.empty()) return {*lo,*hi};
    auto [a,b]=std::minmax_element(ground_.begin(),ground_.end());
    double margin=amplitude_.empty()?0.:1.15;
    return {std::min(double(*lo),*a-margin),std::max(double(*hi),*b+margin)};
}

std::array<double,3> Bake::tile_direction(double u,double v) const {
    if (!tile_ || !std::isfinite(u) || !std::isfinite(v)) throw std::invalid_argument("invalid tile query");
    V d{};
    for (int k=0;k<3;++k)
        d[k]=centre_[k]+(east_[k]*(u-.5)+north_[k]*(v-.5))*(cell_*tile_/radius_);
    const double len=std::sqrt(dot(d,d));
    for (auto& x:d) x/=len;
    return d;
}

std::vector<float> Bake::shader_data(uint64_t budget) const {
    const int n=int(side_);
    const size_t count=24+6ull*(n+2)*(n+2)+ground_.size()+amplitude_.size();
    if (count>budget/4 || count>0x7fffffff) throw std::length_error("terrain upload too large");
    std::vector<float> buf(24);
    buf.reserve(count);
    buf[20]=amplitude_.empty()?0.f:float(cell_); buf[21]=float(seed_&0xffffffu);
    buf[0]=float(n); buf[1]=float(tile_); buf[2]=tile_?float(radius_/cell_):0;
    for (int k=0;k<3;++k) {
        buf[4+k]=float(centre_[k]);
        buf[8+k]=float(centre_[k]-double(buf[4+k]));
        buf[12+k]=float(east_[k]);
        buf[16+k]=float(north_[k]);
    }
    // Materialize each halo exactly once. The shader never approximates face rotation.
    for(int f=0;f<6;++f) for(int j=-1;j<=n;++j) for(int i=-1;i<=n;++i)
        buf.push_back(float(tap(f,i,j)));
    buf.insert(buf.end(),ground_.begin(),ground_.end());
    buf.insert(buf.end(),amplitude_.begin(),amplitude_.end());
    return buf;
}
}
