"""Run from engine root. Argument is a checkout containing src/tectonics."""
from pathlib import Path
import re, subprocess, sys, tempfile
src = Path(sys.argv[1]) / 'src/tectonics'
writer = (src/'output.cpp').read_text()
writer = writer[writer.index('bool save_ydt('):].split('\n}',1)[0]+'\n}'
header = (src/'plates.h').read_text()
params = header[header.index('struct Params {'):].split('\n};',1)[0]+'\n};'
version = re.search(r'constexpr uint32_t YDT_VERSION = \d+;', (src/'output.h').read_text())[0]
# Compile the actual writer against only its data members. No simulation or GLM required.
fields = re.findall(r'\{"(\w+)", (\d), t\.(\w+)\.data',writer)
members = ''.join('std::vector<'+['','float','uint8_t','int16_t','int32_t'][int(t)]+'> '+m+';\n' for _,t,m in fields)
init = ''.join('t.'+m+'.resize(6*n*n);\n' for _,_,m in fields)
code = """
#include "terrain_bake.h"
#include <cstring>
#include <fstream>
#include <iostream>
#include <cmath>
#include <limits>
#include <array>
using yd::terrain::Bake;
""" + params + version + 'struct Tectonics { Params params; '+members+'};\n'+writer+"""
void check(bool ok){if (!ok) throw std::runtime_error("test failure");}
int main(){
    Tectonics t;
    const int n=32;
    t.params.n=n;
    """+init+"""
    t.receiver.assign(6*n*n,-1);
    for(int i=0;i<6*n*n;++i) t.elevation[i]=i-3000;
    check(save_ydt(t,"valid"));
    auto b=Bake::load("valid");
    check(b.side()==n && b.seed()==1 && b.circumference_m()==32500000);
    for(int j=0;j<n;j++) for(int i=0;i<n;i++){
        double u=std::tan(((i+.5)*2/n-1)*std::atan(1.));
        double v=std::tan(((j+.5)*2/n-1)*std::atan(1.));
        double d[6][3]={{1,v,-u},{-1,v,u},{u,1,-v},{u,-1,v},{u,v,1},{-u,v,-1}};
        for(int f=0;f<6;f++) check(b.cell_height_m(d[f][0],d[f][1],d[f][2])==(f*n+j)*n+i-3000);
    }
    check(b.cell_height_m(1,1,1)==(n-1)*n-3000);
    check(b.cell_height_m(0,1,1)==2*n*n+n/2-3000);
    for(double x:{0.,std::numeric_limits<double>::infinity(),std::numeric_limits<double>::quiet_NaN()}){
        try{b.cell_height_m(x,0,0);return 2;}catch(const std::invalid_argument&){}
    }
    try{Bake::load("valid",6*n*n*4-1);return 3;}catch(const std::runtime_error&){}
    auto reject=[](){try{Bake::load("bad");}catch(const std::runtime_error&){return;}throw std::runtime_error("accepted bad file");};
    std::ifstream file("valid",std::ios::binary);
    std::string data((std::istreambuf_iterator<char>(file)),{});
    auto bad=[&](std::string s){std::ofstream("bad",std::ios::binary).write(s.data(),s.size());reject();};
    bad(data.substr(0,8)); bad(data.substr(0,data.size()-1)); bad(data+"x");
    for(int offset:{0,4,16,44,48,64,68}){auto s=data;s[offset]^=1;bad(s);}
    auto s=data;s.replace(s.find("continental"),16,std::string("plate")+std::string(11,0));bad(s);
    t.elevation[0]=std::numeric_limits<float>::quiet_NaN();check(save_ydt(t,"bad"));reject();
    t.elevation[0]=0;t.precipitation.clear();t.receiver.clear();t.water_kind.clear();
    check(save_ydt(t,"bad"));reject();
    std::cout<<"PASS 6144 centres, 2 ties, 3 invalid directions, budget, 13 invalid files"<<std::endl;
}
"""
with tempfile.TemporaryDirectory() as tmp:
    p=Path(tmp)
    (p/'test.cpp').write_text(code)
    subprocess.run(['g++','-std=c++20','-Wall','-Wextra','-Werror','-O2','-Isrc','src/terrain_bake.cpp',str(p/'test.cpp'),'-o',str(p/'test')],check=True)
    subprocess.run([str(p/'test')],cwd=p,check=True)
region=(src/'regional.cpp').read_text()
region=region[region.index('bool save_region('):].split('\n}',1)[0]+'\n}'
pre=code.split('void check')[0].replace('struct Tectonics {','struct Tectonics { explicit Tectonics(const Params& p):params(p){} ')
test=(Path(__file__).parent/'terrain_bake_test.cpp').read_text()
pre=pre.replace('using yd::terrain::Bake;', 'namespace tectonics {')
pre+="""
using dvec3 = std::array<double,3>;
struct Region {
    uint64_t parent_id=0;
    struct {int n; double cell;} params;
    dvec3 centre,east,north;
    double radius;
    std::array<float,2> mouth{},head{};
    std::vector<float> ground,base,discharge,sediment,eroded;
    std::vector<int32_t> receiver;
    std::vector<uint8_t> water,rock;
};
"""+region+'\n}\n'
test='\n'.join(l for l in test.splitlines() if not l.startswith('#include "'))
with tempfile.TemporaryDirectory() as tmp:
    p=Path(tmp)
    (p/'test.cpp').write_text(pre+test)
    subprocess.run(['g++','-std=c++20','-Wall','-Wextra','-Werror','-DYD_WRITER_ONLY','-O2','-Isrc','src/terrain_bake.cpp',str(p/'test.cpp'),'-o',str(p/'test')],check=True)
    subprocess.run([str(p/'test')],cwd=p,check=True)
