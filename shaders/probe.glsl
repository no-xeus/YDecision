// Fixed 128x64 linear RGB layers, filtered by tools/studio_probe.py.
vec3 probeTap(ivec2 p, int level) {
    return pc.suit.environment.texels[(level*64+clamp(p.y,0,63))*128+(p.x&127)];
}
vec3 environment(vec3 direction, int level) {
    vec3 d = turn_back(pc.suit.rot, direction);
    vec2 uv = vec2(atan(d.x,d.z)-pc.suit.rotation,acos(clamp(d.y,-1,1))) * (64./3.14159265) + vec2(63.5,-.5);
    ivec2 p = ivec2(floor(uv));
    vec2 f = fract(uv);
    return mix(mix(probeTap(p,level),probeTap(p+ivec2(1,0),level),f.x),
               mix(probeTap(p+ivec2(0,1),level),probeTap(p+ivec2(1),level),f.x),f.y);
}

// Same pi-scaled convention as shine(), with correlated Smith visibility.
vec3 studioGGX(vec3 n, vec3 v, vec3 l, float rough, vec3 f0) {
    float nl = max(dot(n,l),0), nv = max(dot(n,v),.001);
    if (nl <= 0 || dot(v+l,v+l)<1e-7) return vec3(0);
    vec3 h = normalize(v+l);
    float nh = clamp(dot(n,h),0,1), vh = clamp(dot(v,h),0,1);
    float a2 = pow(max(.07,rough),4);
    float d = nh*nh*(a2-1)+1;
    float g = nl*sqrt(nv*nv*(1-a2)+a2)+nv*sqrt(nl*nl*(1-a2)+a2);
    return mix(f0,vec3(1),pow(1-vh,5))*a2*nl/(2*g*d*d);
}

vec3 mapNormal(vec3 encoded, vec3 n, vec3 t, float hand) {
    vec3 tn = encoded*2-1;
    return normalize(mat3(t,hand*cross(n,t),n)*tn);
}

