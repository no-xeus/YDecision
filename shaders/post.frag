#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
#include "sets.glsl"

layout(location = 0) in vec2 ndc;
layout(location = 0) out vec4 color;

vec3 film(vec3 x) {
    return clamp(x * (2.51 * x + 0.03) / (x * (2.43 * x + 0.59) + 0.14), 0, 1);
}

vec3 grade(vec3 source, vec4 controls) {
    vec3 neutral = film(source);
    if (controls.x <= 0) return neutral;
    const vec3 luma = vec3(.2126, .7152, .0722);
    float y = dot(source, luma);
    // Raise exposure only in the toe. Black space remains black.
    float shadows = 1.0 / (1.0 + 12.0 * y);
    vec3 c = source * (1.0 + controls.w * 1.9 * shadows * shadows);
    // Cool skylight in shade, warm sunlit midtones, neutral white highlights.
    float lit = smoothstep(.025, .42, y);
    float balance = mix(-.12, .055, lit) + controls.y * .28;
    c *= exp2(vec3(.82, -.04, -1.0) * balance);
    // Ease bright channels into white before the film curve clips them.
    vec3 excess = max(c - .68, 0);
    c = film(min(c, .68) + excess / (1 + .55 * excess));
    float grey = dot(c, luma);
    c = mix(vec3(grey), c, controls.z);
    return clamp(mix(neutral, c, controls.x), 0, 1);
}

// Drops in one grid of cells along the ray, nearest first, up to `reach` metres: each cell of size `cell` (a power of two
// that divides 512) holds a drop
// with probability `chance`, a segment `streak` long along `along`. Returns how much of the pixel they cover. A drop
// thinner than a pixel is drawn a pixel wide and as much fainter, so distant rain thins out instead of shimmering.
float drops(vec3 origin, vec3 ray, float reach, float cell, float chance, vec3 along, float streak, float radius,
            float pixel, bool snow, uint salt) {
    vec3 p = origin/cell;
    ivec3 at = ivec3(floor(p));
    vec3 step = sign(ray);
    vec3 inv = 1/max(abs(ray),vec3(1e-6));
    vec3 next = (step*(vec3(at)-p)+step*.5+.5)*inv*cell;   // distance to the next wall on each axis
    vec3 delta = inv*cell;
    float t = 0, seen = 0;
    for (int i = 0; i < 72 && t < reach; ++i) {
        // The pattern repeats every 512 m, as the camera's place in the rain wraps there, so nothing jumps.
        ivec3 key = at & ivec3(int(512/cell)-1);
        uint h = hash(key+ivec3(salt,salt*7u,salt*13u));
        if (float(h&1023u) < chance*1024) {
            vec3 jitter = vec3(float((h>>10)&255u),float((h>>18)&255u),float(hash(key+ivec3(salt))&255u))/255;
            vec3 centre = (vec3(at)+.2+.6*jitter)*cell;
            if (snow) centre += .18*cell*vec3(sin(pc.frame.time*1.3+jitter.x*40),0,cos(pc.frame.time*1.1+jitter.y*40));
            // Closest approach of the ray to the drop's segment.
            vec3 w0 = origin-centre;
            float b = dot(ray,along), d = dot(ray,w0), e = dot(along,w0);
            float u = clamp((e-b*d)/max(1-b*b,1e-4),-.5*streak,.5*streak);
            vec3 q = centre+along*u;
            float tc = dot(q-origin,ray);
            float gap = length(origin+ray*tc-q);
            if (tc > .3 && tc < reach) {
                float wide = max(radius,.6*pixel*tc);
                float a = (1-smoothstep(.0,wide,gap))*(radius/wide)*(1-smoothstep(.7*reach,reach,tc));
                seen += (1-seen)*a;
            }
        }
        // To the next cell.
        if (next.x < next.y && next.x < next.z) { t = next.x; next.x += delta.x; at.x += int(step.x); }
        else if (next.y < next.z) { t = next.y; next.y += delta.y; at.y += int(step.y); }
        else { t = next.z; next.z += delta.z; at.z += int(step.z); }
    }
    return seen;
}

void main() {
    vec3 hdr = texelFetch(scene_tex, ivec2(gl_FragCoord.xy), 0).rgb * pc.frame.exposure * pc.frame.eye.used_to;
    int mode = pc.suit.mode;
    vec3 c = grade(clamp(hdr, 0, 1024), pc.frame.grade);
    if (mode != 0 && mode != 9) {
        vec3 raw = texelFetch(scene_tex, ivec2(gl_FragCoord.xy), 0).rgb;
        c = (mode >= 3 && mode <= 7) || mode == 17 ? clamp(raw, 0, 1) : film(clamp(raw * pc.frame.exposure, 0, 1024));
    }
    // regional visibility
    if (pc.frame.ocean.x > 0 && mode == 0) {
        vec4 w = pc.frame.weather, a = pc.frame.waves;
        float z = texelFetch(depth_tex,ivec2(gl_FragCoord.xy),0).r;
        float dist = .1/max(z,1e-8);
        float daylight = smoothstep(-.1,.3,dot(pc.ground.xyz,pc.sun.xyz));
        if (a.x>0) {
            vec3 tr = exp(-vec3(.23,.081,.055)*dist);
            c = c*tr+vec3(.018,.19,.23)*(1-tr)*exp(-a.x*.08)*(.12+.88*daylight);
        } else if (a.w>0) {
            float fog = smoothstep(.72,1,w.w)*.0004+min(.002,w.y*.0003);
            c = mix(c,vec3(.38,.435,.48)*(.04+.96*daylight),a.w*(1-exp(-fog*min(dist,3500))));
            c += a.z*a.w*vec3(.35,.41,.5);
            if (w.y>.005) {
                // Rain and snow are drops placed in the world, not a pattern on the screen: they stand in a grid of
                // cells that falls with the drops, so moving and turning the camera gives them parallax, nearer ones
                // pass larger, they lean with the wind, and anything nearer than a drop hides it.
                bool snow = w.z<0;
                vec3 ray = normalize(pc.right.xyz*ndc.x*pc.right.w - pc.up.xyz*ndc.y*pc.up.w - pc.back.xyz);
                float reach = dist/max(dot(ray,-pc.back.xyz),.05);   // along the ray to what is drawn
                float pixel = 2*pc.up.w/pc.back.w;
                vec3 fall = pc.frame.rain_fall.xyz;
                float speed = max(length(fall),.1);
                vec3 along = fall/speed;
                // The streak a drop draws in a 1/30 s exposure; a snowflake barely moves.
                float streak = snow ? .02 : speed*.034;
                float radius = pc.frame.rain_fall.w;
                float chance = clamp(w.y*(snow?.05:.035),.03,snow?.5:.45);
                float near = drops(pc.frame.rain_at.xyz,ray,min(reach,18.),.5,chance,along,streak,radius,pixel,snow,9u);
                float far = drops(pc.frame.rain_at.xyz,ray,min(reach,90.),2.,chance*.8,along,streak*1.6,radius*1.8,pixel,snow,31u);
                float seen = 1-(1-near)*(1-far);
                // A drop shows the light around it: pale against shade, a little darker against a bright sky, and in
                // the dark only what the scene itself gives.
                vec3 lit = vec3(.6,.64,.69)*(.06+.94*daylight);
                vec3 drop = snow ? vec3(.82,.85,.9)*(.08+.92*daylight)+.25*c : mix(lit,c*1.3+.015,.4);
                c = mix(c,drop,seen*(snow?.85:.5)*a.w);
            }
        }
    }
    c = mix(12.92 * c, 1.055 * pow(c, vec3(1 / 2.4)) - 0.055, greaterThan(c, vec3(0.0031308)));
    float n = float(hash(ivec3(gl_FragCoord.xy, 7)) & 255u) / 255 - 0.5;
    color = vec4(c + n / 255, 1);
}
