// Root-local geometry from models/grass/pack.py. The upper two squares of
// the atlas are the green and dry versions of Grass Medium 01. The lower
// squares are Grass Medium 02 and Grass Bermuda 01, respectively.
void grassGeometry(Plant p, uint kind, uint v, vec2 corner, vec3 ax, vec3 ay, float size, bool closeGrass,
                   out vec3 local, out vec3 normal, out vec3 tint, out vec3 uvAO) {
    vec3 up = p.up;
    vec3 random = rand3(p.seed ^ 0x1397u);
    float soil = float((p.look >> 20) & 63u)/63.;
    float snow = float((p.look >> 26)&31u)/31.;
    float dry = float((p.look >> 8) & 15u)/15.;
    float h = size * (kind == SHORT_GRASS ? .45 : kind == MARSH ? .92 : .72);
    vec3 push = vec3(0);
    for (int i=0; i<8; ++i) {
        vec4 foot = pc.frame.pushers[i];
        if (foot.w <= 0.) continue;
        vec3 delta = p.pos-foot.xyz;
        float contact = 1.-smoothstep(0.,foot.w,length(delta));
        vec3 dir = delta-up*dot(up,delta);
        push += dir/max(length(dir),.001)*contact;
        h *= 1.-.7*contact;
    }
    h *= 1.-.39*snow;
    float t;
    vec2 uv;
    vec2 tile = vec2(kind == STRAW ? 1. : 0.,0.);
    float distance_ = length(p.pos);
    float close = (p.look>>31) != 0u ? 1.-smoothstep(2.5,6.,distance_) : 0.;
    if (!closeGrass && v < 36u) {
        // Three two-segment tufts shared at both LODs. UV rectangles in
        // source pixels, inset from the neighbouring sprites.
        const vec4 rects[3] = {vec4(213,775,491,902),vec4(598,773,817,874),vec4(592,891,808,1015)};
        uint strip = v/12u;
        vec3 r = rand3(p.seed + strip*7919u);
        vec4 box = rects[(strip+p.seed%3u)%3u];
        t = (float((v/6u)%2u)+corner.y)*.5;
        uv = mix(box.xy,box.zw,vec2(r.x<.5 ? corner.x : 1.-corner.x,1.-t))/1024.;
        float angle = float(strip)*2.0944+(r.y-.5)*.8;
        vec3 outward = ax*cos(angle)+ay*sin(angle), right = cross(up,outward);
        float width = kind==MARSH ? 1.56 : kind==MEADOW ? 1.47 : kind==STRAW ? 1.12 : 1.;
        // Scale linear dimensions by the square root to avoid a dip in
        // projected area while the two representations overlap.
        float coverage = sqrt(1.-close);
        float extent = (.67+.63*r.z)*size*width*coverage;
        h *= coverage;
        local = outward*(extent*(.07+.16*r.x+.16*t*t)) + right*((corner.x-.5)*extent*(.58+.42*t))
              + up*(h*t*(.5+.34*r.y)-.032);
        normal = normalize(up*(.84+.4*t)+outward*.38);
    } else {
        // Three alternative meshes per type. The original source pivots
        // are at the base. Source +Y is up and +Z runs opposite ay.
        uint group = kind == MARSH ? 1u : kind == SHORT_GRASS ? 2u : 0u;
        if (group > 0u) tile = vec2(float(group-1u),1.);
        uint tuft = closeGrass ? v/GRASS_FINE : 0u;
        uint mesh = 3u*group + (flora_next(p.seed)+tuft)%3u;
        uint index = closeGrass ? 9u*GRASS_COARSE+GRASS_FINE*mesh+v%GRASS_FINE : GRASS_COARSE*mesh+v-36u;
        GrassVertex blade = pc.frame.flora.blades.vertex[index];
        mat3 basis = mat3(ax,up,-ay);
        t = clamp(blade.position.y,0.,1.);
        float detail = closeGrass ? sqrt(close) : 1.-smoothstep(17.,24.,distance_);
        if (closeGrass) {
            // Three different clumps grow around the same cell. The
            // planted centres stay fixed as the detailed blades grow in.
            float angle = 1.57 + float(tuft)*2.0944 + random.x*.74;
            vec3 radial = ax*cos(angle)+ay*sin(angle);
            basis = mat3(radial,up,cross(radial,up));
            float offset = kind == SHORT_GRASS ? .22 : .3;
            local = radial*(size*offset);
            blade.position.xz *= kind == SHORT_GRASS ? 1.21 : 1.39;
            blade.position.y *= .62 + .32*random[tuft];
        } else local = vec3(0);
        local += (basis*blade.position)*(h*detail)-up*.016;
        normal = normalize(basis*blade.normal+.72*up);
        uv = blade.uv;
        h *= detail;
    }
    vec3 wind = sway(up,t,random.y*31.,.66);
    local += h*(wind/(1.+2.*length(wind)) + push*t*t);
    local -= up*.055*snow;
    tint = mix(vec3(.82,.92,.78),vec3(1.17,1.08,.96),random.z);
    tint *= (1.-.24*soil)*mix(.63,1.13,t);
    tint *= mix(vec3(1),vec3(1.18,.92,.78),dry);
    uvAO = vec3((tile+uv)*.5,.51+.49*t);
}
