// Woody geometry in units of plant height. Bend is the tip displacement of
// the leader. Interpolate between actual trunk rings at each branch socket.
vec3 rand3(uint s) {
    uint a = flora_next(s), b = flora_next(a ^ 0x9e3779b9u), c = flora_next(b ^ 0x85ebca6bu);
    return vec3(a & 0xffffu, b & 0xffffu, c & 0xffffu) / 65535.0;
}

float leaderHeight(uint kind) {
    return kind == 1u ? .92 : kind == 2u ? .62 : kind == 3u ? .18 : .55;
}

vec3 leader(vec3 up, vec3 bend, float t, float height) {
    return (up + bend * t) * (height * t);
}

struct Bough {
    vec3 base, tip, fork, radial;
    float tier;
};

Bough bough(uint kind, uint i, vec3 r, vec3 up, vec3 ax, vec3 ay, vec3 bend, float flex) {
    bool pine = kind == 1u, flatTop = kind == 2u, bush = kind == 3u;
    float tier = (float(i) + .85*r.z) / 8.;
    float a = float(i)*2.399963 + r.x*.94;
    vec3 radial = ax*cos(a) + ay*sin(a), across = cross(up,radial);
    float t = pine ? .24 + .74*tier : bush ? .12 + .82*tier : .55 + .44*tier;
    float lo = floor(t*3.) / 3., h = leaderHeight(kind);
    vec3 base = mix(leader(up,bend,lo,h),leader(up,bend,lo+1./3.,h),fract(t*3.));
    float reach = pine ? .215*(1.-tier)+.032 : flatTop ? .29+.13*r.y :
                  bush ? .42-.18*tier : .245+.06*r.y-.155*tier*tier;
    float lift = pine ? -.055*reach/.24 : flatTop ? .82+.065*r.y-t*h :
                 bush ? .18+.48*tier : .115+.22*tier;
    vec3 limb = radial*reach + up*lift + bend*(lift+.4*reach) + across*(flex*reach);
    vec3 split = across*(r.y < .5 ? -.52 : .52) + up*(pine ? -.08 : .16);
    return Bough(base,base+limb,base+.83*limb+split*reach,radial,tier);
}

// Two overlapping crown volumes project to ellipses, even in a vertical
// view. Return centre height, horizontal radius, vertical radius and offset.
vec4 crownLobe(uint kind, bool upper) {
    if (kind == 1u) return upper ? vec4(.73,.15,.30,0) : vec4(.413,.26,.27,0);
    if (kind == 2u) return vec4(upper ? .86 : .8,.36,.15,.18);
    if (kind == 3u) return vec4(upper ? .55 : .36,.46,.39,.17);
    return upper ? vec4(.748,.267,.256,.066) : vec4(.56,.325,.247,.057);
}
