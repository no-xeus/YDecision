float ydLattice(ivec2 p,uint seed){
    uint h=uint(p.x)*0x9e3779b9u ^ uint(p.y)*0x85ebca6bu ^ seed;
    h^=h>>16; h*=0x7feb352du; h^=h>>15; h*=0x846ca68bu; h^=h>>16;
    return float(h>>9)/4194304.0-1.0;
}
float ydBand(vec2 p,uint seed){
    ivec2 i=ivec2(floor(p));
    vec2 f=smoothstep(vec2(0),vec2(1),fract(p));
    return mix(mix(ydLattice(i,seed),ydLattice(i+ivec2(1,0),seed),f.x),
               mix(ydLattice(i+ivec2(0,1),seed),ydLattice(i+ivec2(1),seed),f.x),f.y);
}
float ydDetail(vec2 p,uint seed){
    vec2 r=vec2(.8*p.x-.6*p.y,.6*p.x+.8*p.y);
    return .55*ydBand(p/64.,seed)+.28*ydBand(r/22.,seed+1u)
          +.12*ydBand(p/8.,seed+2u)+.05*ydBand(vec2(r.y,-r.x)/3.,seed+3u);
}
// YD_DATA(index) reads the float array from Bake::shader_data.
// Unit directions are supplied as a high part and a residual for regional precision.
vec3 ydRead3(int i) { return vec3(YD_DATA(i),YD_DATA(i+1),YD_DATA(i+2)); }
float ydBilinear(int offset,int stride,vec2 p) {
    ivec2 ij=ivec2(floor(p));
    vec2 f=fract(p);
    int k=offset+ij.y*stride+ij.x;
    return mix(mix(YD_DATA(k),YD_DATA(k+1),f.x),
               mix(YD_DATA(k+stride),YD_DATA(k+stride+1),f.x),f.y);
}
// atan on [-1,1]. Two half-angle reductions keep the series within |x| <= 0.199.
vec2 ydAngle(vec2 t) {
    t/=1.0+sqrt(1.0+t*t);
    t/=1.0+sqrt(1.0+t*t);
    vec2 x=t*t;
    return (4.0*t)*(1.0+x*(-1.0/3.0+x*(1.0/5.0+x*(-1.0/7.0+x*(1.0/9.0-x/11.0)))));
}
float ydBakeHeight(vec3 d,vec3 residual) {
    int n=int(YD_DATA(0)), m=int(YD_DATA(1)), stride=n+2;
    vec3 a=abs(d);
    int face;
    vec2 t;
    if (a.x>=a.y && a.x>=a.z) {
        face=d.x>0?0:1; t=vec2(d.x>0?-d.z:d.z,d.y)/a.x;
    } else if (a.y>=a.z) {
        face=d.y>0?2:3; t=vec2(d.x,d.y>0?-d.z:d.z)/a.y;
    } else {
        face=d.z>0?4:5; t=vec2(d.z>0?d.x:-d.x,d.y)/a.z;
    }
    vec2 p=(ydAngle(t)*1.273239544735+1.0)*(0.5*float(n))+0.5;
    float h=ydBilinear(24+face*stride*stride,stride,p);
    if (m==0) return h;
    vec3 centre=ydRead3(4);
    float w=dot(d,centre);
    if (w<=0.0) return h;
    precise vec3 delta=(d-centre)+(residual-ydRead3(8));
    vec2 q=0.5*float(m)+vec2(dot(delta,ydRead3(12)),dot(delta,ydRead3(16)))*(YD_DATA(2)/w);
    vec2 e=min(q,float(m)-q);
    float edge=min(e.x,e.y);
    if (edge<=0.0) return h;
    vec2 pos=clamp(q-0.5,vec2(0),vec2(float(m-1)));
    // Clamp the final cell's *lower* tap so the upper tap stays inside the tile.
    ivec2 ij=min(ivec2(pos),ivec2(m-2));
    int k=24+6*stride*stride+ij.y*m+ij.x;
    vec2 f=pos-vec2(ij);
    float local=mix(mix(YD_DATA(k),YD_DATA(k+1),f.x),
                    mix(YD_DATA(k+m),YD_DATA(k+m+1),f.x),f.y);
    float fade=smoothstep(0.,min(32.,.25*float(m)),edge);
    float datum=mix(h,local,fade);
    if(YD_DATA(20)>0. && edge>=1. && datum>1.){
        int off=k+m*m;
        float amp=mix(mix(YD_DATA(off),YD_DATA(off+1),f.x),
                      mix(YD_DATA(off+m),YD_DATA(off+m+1),f.x),f.y);
        float weight=clamp((datum-1.)*.5,0.,1.)*min(1.,edge-1.);
        vec2 metres=(q-.5*float(m))*YD_DATA(20);
        datum+=fade*weight*amp*ydDetail(metres,uint(YD_DATA(21)));
    }
    return datum;
}
