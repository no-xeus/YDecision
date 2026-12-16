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
            if (w.y>.005 && dist>1) {
                bool snow = w.z<0;
                vec2 p = gl_FragCoord.xy;
                float crosswind = dot(pc.right.xyz,pc.frame.wind.xyz);
                p.x -= .018*p.y*crosswind;
                p.y += 39*float(hash(ivec3(int(p.x/(snow?15:9)),0,17))&255u)/255;
                p.y -= a.y*(snow?62:670);
                p /= snow ? vec2(15) : vec2(9,43);
                ivec2 cell = ivec2(floor(p));
                uint seed = hash(ivec3(cell,77));
                vec2 q = fract(p)-.5;
                q.x += .7*(float(seed&255u)/255-.5);
                q.y += .26*(float((seed>>16)&255u)/255-.5);
                float fleck = 1-smoothstep(.02,.13,length(q*vec2(1,snow?1:.36)));
                if (float((seed>>8)&255u)<min(160,w.y*110))
                    c += fleck*(snow?.55:.18)*a.w*(.2+.8*daylight)*smoothstep(1,8,dist);
            }
        }
    }
    c = mix(12.92 * c, 1.055 * pow(c, vec3(1 / 2.4)) - 0.055, greaterThan(c, vec3(0.0031308)));
    float n = float(hash(ivec3(gl_FragCoord.xy, 7)) & 255u) / 255 - 0.5;
    color = vec4(c + n / 255, 1);
}
