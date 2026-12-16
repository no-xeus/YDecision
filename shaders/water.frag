#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
#include "sets.glsl"
#include "air.glsl"
layout(location=0) in vec2 ndc;
layout(location=0) out vec4 color;

void main() {
    vec3 ray = pc.right.xyz*ndc.x*pc.right.w-pc.up.xyz*ndc.y*pc.up.w-pc.back.xyz;
    vec3 d = normalize(ray), up = pc.ground.xyz;
    vec4 o = pc.frame.ocean;
    // Factored quadratic avoids subtracting two squared planetary radii.
    float b = dot(d,up)*(o.x+o.y);
    float c = o.y*(2*o.x+o.y);
    float disc = b*b-c;
    if (disc < 0) discard;
    float t = o.y < 0 ? sqrt(disc)-b : c/max(.0001,sqrt(disc)-b);
    if ((o.y >= 0 && b >= 0) || t < .1) discard;
    vec3 k = vec3(.31,.17,.23);
    float phase = o.w+dot(k,d)*t;
    float amp = o.z*(1-smoothstep(50,350,t));
    t += amp*sin(phase)/min(-.22,dot(d,up)) * float(o.y>0);
    if (t < .1) discard;
    vec3 p = d*t;
    vec3 n = normalize(up*(o.x+o.y)+p);
    k -= n*dot(n,k);
    // Cross seas and wind ripples. Filter wavelengths below a pixel.
    vec3 along = normalize(pc.frame.wind.xyz+vec3(.001));
    vec3 side = cross(n,along);
    vec2 uv = vec2(dot(along,p),dot(side,p));
    float sec = pc.frame.waves.y;
    vec2 slope = vec2(0);
    for (int i=0; i<7; ++i) {
        float a = float(i)*2.4;
        vec2 axis = vec2(cos(a),sin(a));
        float frequency = .34*exp2(.78*float(i));
        float angle = dot(axis,uv)*frequency-sec*sqrt(9.8*frequency);
        float filterWeight = 1-smoothstep(.35,2.4,frequency*t*pc.up.w*2/pc.back.w);
        slope += axis*cos(angle)*filterWeight;
    }
    n = normalize(n-k*amp*cos(phase)-(along*slope.x+side*slope.y)*(.028+.06*amp));
    float fresnel = .035+.965*pow(1-clamp(abs(dot(n,d)),0,1),5);
    float glint = pow(max(0,dot(reflect(d,n),pc.sun.xyz)),240);
    float day = max(0,dot(pc.sun.xyz,n));
    vec3 sea = mix(vec3(.009,.064,.073),vec3(.27,.39,.5),fresnel);
    sea = sea*(.004+.28*day)+vec3(1,.88,.68)*glint*day*(1-pc.frame.weather.x);
    if (o.y<0) sea = vec3(.12,.42,.49)*(.04+day)*(.5+.5*dot(n,d));
    vec3 left, air = through_air(d,t,6,left);
    color = vec4(sea*left+air,1);
    gl_FragDepth = .1*length(ray)/t;
}
