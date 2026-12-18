#version 460
#extension GL_GOOGLE_include_directive : require
// Plants made from nothing but their seed: grass in clumps of blades, trees of a trunk and cards of leaves, and far away
// three crossed cards. Which of the four draws this is follows from where the plant lies in the buffer.
#include "common.glsl"
#include "flora_hash.h"
#include "sets.glsl"
#include "air.glsl"
#include "clouds.glsl"

layout(location = 0) out vec3 from_camera;
layout(location = 1) out vec3 normal;
layout(location = 2) out vec3 albedo;
layout(location = 3) out vec3 card;          // xy: place on a card or blade, z: light that reaches inside
layout(location = 4) flat out uint mode;     // 0 grass, 1 bark, 2 leaves, 3 far upright, 4 far from above; species << 4
layout(location = 5) out vec3 up_out;
layout(location = 6) out vec3 incident;
layout(location = 7) out vec3 ambient;
layout(location = 8) out vec3 extinction;
layout(location = 9) out vec3 inscatter;

const vec2 QUAD[6] = vec2[6](vec2(0, 0), vec2(1, 0), vec2(1, 1), vec2(0, 0), vec2(1, 1), vec2(0, 1));

vec3 rand3(uint s) {
    uint a = flora_next(s), b = flora_next(a ^ 0x9e3779b9u), c = flora_next(b ^ 0x85ebca6bu);
    return vec3(a & 0xffffu, b & 0xffffu, c & 0xffffu) / 65535.0;
}

vec3 sway(vec3 up, float t, float phase, float stiff) {
    vec4 w = pc.frame.wind;
    float time = pc.frame.time;
    float gust = 0.5 + 0.5 * sin(time * 0.7 + phase * 0.3) * sin(time * 0.31 + phase);
    vec3 push = w.xyz - up * dot(w.xyz, up);
    return push * (t * t) * (0.6 + w.w * gust) * stiff * 0.06
         + cross(up, normalize(push + vec3(1e-4))) * sin(time * 2.3 + phase) * t * t * stiff * 0.02 * length(push);
}

void main() {
    uint index = gl_InstanceIndex;
    uint draw = index >= FLORA_BASE[3] ? 3u : index >= FLORA_BASE[2] ? 2u : index >= FLORA_BASE[1] ? 1u : 0u;
    Plant p = pc.frame.flora.plants.p[index];
    uint species = p.look & 15u;
    float wet = float(p.look >> 4 & 15u) / 15, dry = float(p.look >> 8 & 15u) / 15, fade = float(p.look >> 12 & 255u) / 255;
    vec3 up = p.up;
    vec3 side = normalize(cross(up, abs(up.y) < .9 ? vec3(0, 1, 0) : vec3(1, 0, 0))), ahead = cross(up, side);
    float spin = float(p.seed & 1023u) / 1023 * 6.2832;
    vec3 ax = side * cos(spin) + ahead * sin(spin), ay = cross(up, ax);
    uint v = uint(gl_VertexIndex);
    vec2 c = QUAD[v % 6u];
    vec3 local = vec3(0), n = up;
    vec3 colour = vec3(.1);
    vec3 ext = vec3(c, 1);
    uint m = 0u;
    float size = p.size * (1 - fade);   // grows out of the ground at the edge of where plants are made

    // Repurpose three near blades for sub-step debris, without increasing
    // the indirect vertex budget. The same cell edits and soil cover apply.
    if (draw==0u && v>=234u && (p.seed & 3u)!=0u) {
        uint q=(v-234u)/6u;
        uint piece=q/3u;
        vec3 r=rand3(p.seed+piece*3571u);
        float angle=(float(q%3u)+c.x)*2.0943951;
        float visibility=1.-smoothstep(8.,18.,length(p.pos));
        bool wood=piece==0u && wet>.32;
        float length_=wood ? .23+.29*r.x : .04+.07*r.z;
        float radius=wood ? .018 : length_*.34;
        vec3 along=normalize(ax*(.3+r.y)+ay*(r.x-.5));
        vec3 across=cross(up,along);
        n=up*cos(angle)+across*sin(angle);
        vec3 root=(ax*(r.x-.5)+ay*(r.z-.5))*.34;
        local=root+visibility*(along*(c.y-.5)*length_+n*radius*(1.-.6*c.y)+up*.009);
        colour=wood ? vec3(.14,.08,.037) : mix(vec3(.26,.205,.135),vec3(.11,.105,.094),r.x);
        colour*=1.-.33*clamp(pc.frame.weather.y+wet*.5,0.,1.);
        m=1u;
        ext=vec3(c,.75);
    } else if (draw <= 1u) {
        // Blades: near sixteen of three segments, far six of one, wider.
        uint segs = draw == 0u ? 3u : 1u, per = segs * 6u, blade = v / per, seg = (v % per) / 6u;
        vec3 r = rand3(p.seed + blade * 7919u);
        float a = r.x * 6.2832, d = sqrt(r.y) * .38;
        vec3 root = (ax * cos(a) + ay * sin(a)) * d;
        float h = size * (.55 + .7 * r.z);
        float t = (float(seg) + c.y) / float(segs);
        vec3 facing = ax * cos(a * 3.1) + ay * sin(a * 3.1);
        vec3 lean = (ax * cos(a + 1.3) + ay * sin(a + 1.3)) * (.15 + .3 * r.y);
        // Feet press the grass down and away.
        vec3 world_root = p.pos + root;
        for (int i = 0; i < 8; ++i) {
            vec4 f = pc.frame.pushers[i];
            if (f.w <= 0) continue;
            vec3 o = world_root - f.xyz;
            float distance3 = length(o);
            if (distance3 >= f.w) continue;
            o -= up * dot(o, up);
            float k = 1 - smoothstep(0, f.w, distance3);
            lean += normalize(o + ax * 1e-3) * k * 1.6;
            h *= 1 - .55 * k;
        }
        float wide = (draw == 0u ? .016 : .036) * (1 - t) * (.8 + .5 * r.x);
        local = root + up * h * t + lean * h * t * t + sway(up, t, r.x * 40, 1) * h
              + facing * (c.x - .5) * wide;
        vec3 along = normalize(up + lean * 2 * t + vec3(1e-4));
        n = normalize(normalize(cross(facing, along)) + up * .8);
        vec3 green = mix(vec3(.05, .085, .02), vec3(.10, .14, .035), r.z);
        vec3 straw = mix(vec3(.30, .25, .12), vec3(.42, .36, .19), r.z);
        colour = mix(green, straw, clamp(dry * 1.1 + r.y * .25 - .1, 0, 1)) * mix(.55, 1.15, t);
        ext = vec3(c.x, t, .55 + .45 * t);
        m = 0u;
    } else if (draw == 2u) {
        // A trunk of eight sides and three segments, then leaves on 28 cards.
        float trunk = species == 1u ? .92 : species == 2u ? .62 : species == 3u ? .18 : .55;
        float thick = size * (species == 1u ? .016 : species == 2u ? .022 : species == 3u ? .02 : .019) + .04;
        if (v < 144u) {
            uint q = v / 6u, around = q % 8u, ring = q / 8u;
            float t = (float(ring) + c.y) / 3, a = (float(around) + c.x) / 8 * 6.2831853;
            float r = thick * mix(1.25, .35, t) * (species == 3u ? .6 : 1);
            r*=1.+.081*cos(3.*a+spin+2.*t)+.048*sin(5.*a-spin+t);
            vec3 out_ = ax * cos(a) + ay * sin(a);
            local = up * size * trunk * t + out_ * r + sway(up, t * trunk, spin * 5, .4) * size;
            n = out_;
            colour = species == 1u ? vec3(.10, .065, .045) : species == 2u ? vec3(.13, .10, .075) : vec3(.11, .09, .07);
            ext = vec3((float(around) + c.x) / 8, t * 4, .5 + .5 * t);
            m = 1u;
        } else if (v>=312u) {
            // One reusable topology. Six root spurs, eight scaffold limbs
            // and one fork on each limb. Four-sided tapered tubes.
            uint segment=(v-312u)/24u;
            bool root=segment<6u, fork=segment>=14u;
            uint branch=root ? segment : (segment-6u)%8u;
            vec3 r=rand3(p.seed+branch*104729u);
            float a=float(branch)*2.399963+r.x*.67;
            vec3 radial=ax*cos(a)+ay*sin(a);
            vec3 across=cross(up,radial);
            float tier=(float(branch)+r.z*.8)/8.;
            float t=species==1u ? .22+.71*tier : .52+.44*tier;
            float span=species==1u ? .22*(1.-tier)+.04 : .17+.12*r.y;
            vec3 start=up*(size*trunk*t);
            vec3 limb=(radial*span+up*(species==1u ? -.055 : .13+.14*r.z))*size;
            float radius=thick*.38*(1.-.56*tier);
            if (fork) {
                start+=limb*.57;
                limb=limb*.31+(across*(r.y<.5 ? -.08 : .08)+up*.06)*size;
                radius*=.51;
            }
            if (root) {
                start=up*(.15+min(.26,thick*.7));
                limb=radial*thick*(2.5+2.*r.y)-up*(.21+min(.26,thick*.7));
                radius=thick*.56;
            }
            // Fine branches persist further in gusts and taper away
            // before the near-to-far switch. Trunk contacts stay fixed.
            float wind=clamp(length(pc.frame.wind.xyz)/18.,0.,1.);
            float limit=(root ? 36. : fork ? 64. : 108.)*(1.+.32*wind);
            float detail=1.-smoothstep(.65*limit,limit,length(p.pos));
            if (species==3u) detail*=.48;
            float angle=(float(((v-312u)/6u)%4u)+c.x)*1.570796327;
            vec3 tangent=normalize(limb+radial*.00001);
            vec3 normalA=normalize(cross(tangent,up));
            n=normalA*cos(angle)+cross(tangent,normalA)*sin(angle);
            local=start+limb*c.y*detail+n*radius*detail*(1.-.8*c.y);
            if (!root) local+=sway(up,clamp(dot(local,up)/max(.1,size),0.,1.),spin*5,.4)*size;
            colour=mix(vec3(.067,.041,.024),vec3(.16,.103,.059),r.z);
            ext=vec3(c,.65);
            m=1u;
        } else {
            uint k = (v - 144u) / 6u;
            vec3 r = rand3(p.seed + k * 104729u);
            float a = r.x * 6.2832;
            vec3 out_ = ax * cos(a) + ay * sin(a);
            vec3 at, ca, cb;
            float s;
            if (species == 1u) {        // tiers of drooping branches, narrowing to the top
                float t = .2 + .8 * (float(k) + r.z * .7) / 28;
                float reach = (1.05 - t) * size * .24 + .3;
                at = up * size * t + out_ * reach * .5;
                ca = out_ * reach * 1.15;
                cb = normalize(cross(up, out_)) * reach * .7;
                ca -= up * reach * .35;
                s = 1;
            } else if (species == 2u) { // a flat, wide top
                float rr = sqrt(r.y) * size * .5;
                at = up * size * (.82 + .1 * r.z) + out_ * rr;
                ca = out_ * size * .32;
                cb = normalize(cross(up, out_)) * size * .32;
                ca += up * size * .03;
                s = 1;
            } else {                    // a rounded crown; shrubs are all crown
                float low = species == 3u ? .45 : .64, rx = species == 3u ? .6 : .34, ry = species == 3u ? .5 : .36;
                vec3 dir = normalize(out_ * sqrt(1 - (r.z * 2 - 1) * (r.z * 2 - 1)) + up * (r.z * 2 - 1));
                float rr = pow(r.y, .35);
                at = up * size * (low + dir.y * 0 + dot(dir, up) * ry * rr) + (dir - up * dot(dir, up)) * size * rx * rr;
                vec3 face = normalize(dir + (rand3(p.seed + k * 31u) - .5) * 1.2);
                ca = normalize(cross(face, up + vec3(1e-3))) * size * (species == 3u ? .42 : .3);
                cb = cross(face, normalize(ca)) * size * (species == 3u ? .42 : .3);
                s = 1;
            }
            local = at + ca * (c.x - .5) * s + cb * (c.y - .5) * s;
            local += sway(up, clamp(dot(local, up) / max(size, .1), 0, 1), r.x * 20 + spin * 5, 1) * size;
            n = normalize(cross(ca, cb));
            if (dot(n, up) < 0) n = -n;
            // Leaves face the light a little more than their card does; more light reaches the outside of the crown.
            vec3 from_mid = local - up * size * (species == 1u ? .55 : species == 2u ? .85 : species == 3u ? .45 : .64);
            n = normalize(n * .5 + normalize(from_mid + up * .1) * .8);
            float outer = clamp(length(from_mid) / (size * (species == 2u ? .5 : .36)), 0, 1);
            vec3 broad = mix(vec3(.035, .07, .02), vec3(.08, .12, .03), r.y);
            vec3 needle = mix(vec3(.02, .045, .025), vec3(.04, .07, .035), r.y);
            vec3 acacia = mix(vec3(.07, .09, .03), vec3(.11, .12, .045), r.y);
            vec3 shrub = mix(vec3(.08, .09, .04), vec3(.16, .14, .07), r.y);
            colour = species == 1u ? needle : species == 2u ? acacia : species == 3u ? shrub : broad;
            colour = mix(colour, colour * vec3(1.5, 1.2, .7), dry * .6);
            ext = vec3(c, .35 + .65 * outer);
            m = 2u;
        }
    } else {
        // Far: two upright cards across each other and one seen from above, at the crown.
        uint k = v / 6u;
        float crown = species == 2u ? .55 : species == 3u ? .6 : species == 1u ? .26 : .36;
        if (k < 2u) {
            vec3 across = k == 0u ? ax : ay;
            local = across * (c.x - .5) * size * crown * 2 + up * size * c.y;
            n = normalize(cross(across, up));
            ext = vec3(c, 1);
            m = 3u;
        } else {
            float h = species == 2u ? .86 : species == 3u ? .5 : species == 1u ? .45 : .66;
            local = up * size * h + (ax * (c.x - .5) + ay * (c.y - .5)) * size * crown * 2;
            n = up;
            ext = vec3(c, 1);
            m = 4u;
        }
        local += sway(up, c.y, spin * 5, .4) * size;
        vec3 broad = vec3(.05, .085, .025), needle = vec3(.028, .055, .03), acacia = vec3(.085, .10, .04), shrub = vec3(.11, .11, .055);
        colour = species == 1u ? needle : species == 2u ? acacia : species == 3u ? shrub : broad;
        colour = mix(colour, colour * vec3(1.5, 1.2, .7), dry * .6);
    }
    from_camera = p.pos + local;
    // Atmospheric transport varies slowly over a distant crown. Keep
    // pixel coverage, normals and mountain shadows in the fragment stage.
    incident = ambient = extinction = inscatter = vec3(0);
    if (m >= 2u) {
        vec3 high;
        if (!light_at(from_camera, incident, ambient, high)) incident = ambient = vec3(0);
        float distance_ = max(length(from_camera), .001);
        inscatter = through_air(from_camera / distance_, distance_, 5, extinction);
    }
    normal = n;
    albedo = colour * (.85 + .3 * float(p.seed >> 24) / 255);
    card = ext;
    mode = m | species << 4;
    up_out = up;
    gl_Position = pc.clip * vec4(from_camera, 1);
    if (size <= 0.01) gl_Position = vec4(2, 2, 2, 1);   // nothing to draw
}
