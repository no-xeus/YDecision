// Derivative frame on a bind-space projection. Mirrored charts reverse bitangent.
vec3 twillNormal(vec3 n, vec2 uv, vec3 dx, vec3 dy) {
    vec2 a = dFdx(uv), b = dFdy(uv);
    float det = a.x*b.y-a.y*b.x;
    vec3 t = (dx*b.y-dy*a.y)*sign(det);
    vec3 bit = (dy*a.x-dx*b.x)*sign(det);
    t -= n*dot(t,n);
    float fade = 1-smoothstep(.08,.27,max(length(a),length(b)));
    if (fade<=0 || dot(t,t)<1e-20) return n;
    ivec2 texel = ivec2(fract(uv/vec2(8,4))*vec2(128,64));
    vec3 mapped = mapNormal(probeTap(texel,7),n,normalize(t),sign(dot(cross(n,t),bit)));
    return normalize(mix(n,mapped,fade));
}

vec3 study(vec3 albedo, float rough, float metal, float ao, vec3 n, vec3 base,
           vec3 v, vec3 key, vec3 direct, vec3 ambient, vec3 reflection, float grain) {
    int mode = pc.suit.mode;
    bool skin = what == SKIN, hair = what == HAIR, fabric = what == FABRIC;
    bool glass = what == EYE || what == VISOR || mode == 14;
    if (fabric && mode >= 10) {
        // Material overrides are inspection swatches on the jacket only.
        if (mode == 10) { albedo = vec3(.54,.51,.47); metal = 1; rough = .28; }
        if (mode == 11) { albedo = vec3(.71,.69,.65); rough = .23; }
        if (mode == 12) {
            vec2 tile = (local.xy+vec2(local.y,-local.x))*320;
            float weave = mod(floor(tile.x)+floor(tile.y),2);
            float fibre = sin(mix(tile.x,tile.y,weave)*31.416);
            albedo = vec3(.018+.009*weave+.004*fibre);
            rough = .25+.16*weave;
        }
        if (mode == 13) { albedo = pc.suit.tone; rough = .41+.07*grain; }
        if (mode == 14) { albedo = vec3(.008,.015,.022); rough = .09; }
        if (mode == 15) { albedo = vec3(.13,.05,.024)*(.65+.7*grain); rough = .35+.28*grain; }
        if (mode == 16) {
            float fibre = texture(puff_tex,local*vec3(75,3,75)).r;
            albedo = vec3(.25,.04,.027)*(.3+fibre);
            rough = .18+.25*fibre;
        }
        fabric = false;
    }
    if (skin) {
        rough = clamp(rough+.12,.40,.69);
        albedo *= mix(.98,1.02,grain);
    }
    if (glass) rough = .095;
    float nv = clamp(dot(n,v),0,1), nl = max(dot(n,key),0);
    vec3 f0 = mix(vec3(skin ? .028 : glass ? .022 : .04),albedo,metal);
    vec3 fresnel = mix(f0,max(vec3(1-rough),f0),pow(1-nv,5));
    vec3 diffuse = albedo*(1-metal)*(1-fresnel);
    vec3 scatter = vec3(nl);
    if (skin) {
        vec3 wrap = vec3(.32,.14,.08);
        scatter = mix(scatter,max((dot(base,key)+wrap)/(1+wrap),vec3(0)),.72);
    }
    vec3 spec = studioGGX(n,v,key,rough,f0);
    if (skin) spec = mix(spec,studioGGX(base,v,key,.24,f0),.12);
    if (hair || what == MUSCLE || mode == 16) {
        // Approximate fibre flow along the body axis, shorter lobe for beard roots.
        vec3 axis = turn(pc.suit.rot,vec3(0,1,0));
        vec3 flow = axis-n*dot(axis,n);
        float along = dot(flow,normalize(v+key));
        float lobe = exp(-along*along*(local.y<1.65 ? 14 : 35));
        spec = spec*.12 + vec3(.014*lobe*nl);
    }
    if (fabric) spec += (.08+.18*albedo)*pow(1-nv,3)*nl;
    if (mode != 9) {
        float level = rough*5;
        vec3 r = reflect(-v,n);
        reflection = mix(environment(r,int(level)),environment(r,min(5,int(level)+1)),fract(level));
        ambient = environment(skin ? base : n,6);
    }
    vec3 bounce = ambient*diffuse*ao + reflection*fresnel*sqrt(ao);
    if (hair) bounce *= .50;
    if (mode == 8) return bounce;
    if (mode == 17) {
        vec3 z = vec3(0,0,1);
        int patchID = int(gl_FragCoord.x*4/(pc.back.w * pc.right.w / pc.up.w));
        if (patchID == 0) return light_of(vec3(.02,.5,.9));
        if (patchID == 1) return mapNormal(vec3(.5,.8,.9),z,vec3(1,0,0),-1)*.5+.5;
        if (patchID == 2) return studioGGX(z,z,z,.5,vec3(.04));
        return vec3(.18);
    }
    if (mode == 4) return turn_back(pc.suit.rot,n)*.5+.5;
    if (mode == 5) return vec3(rough);
    if (mode == 6) return albedo;
    return direct*(diffuse*scatter+spec)+bounce;
}
