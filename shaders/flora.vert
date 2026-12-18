#version 460
#extension GL_GOOGLE_include_directive : require
// Seeded grass meshes and crown geometry. Trees have a trunk and sprays of leaves, and far away
// a leader and two projected crown lobes. Which of the five draws this is follows from where the plant lies in the buffer.
#include "common.glsl"
#include "flora_hash.h"
#include "sets.glsl"
#include "air.glsl"
#include "clouds.glsl"

layout(location = 0) out vec3 from_camera;
layout(location = 1) out vec3 normal;
layout(location = 2) out vec3 albedo;
layout(location = 3) out vec3 card;          // xy: place on a card or blade, z: light that reaches inside
layout(location = 4) flat out uint mode;     // 0 grass, 1 bark, 2 leaves, 3 far crown, 4 far trunk, 5 frond, 6 grass asset; species << 4, crown pattern << 8
layout(location = 5) out vec3 up_out;
layout(location = 6) out vec3 incident;
layout(location = 7) out vec3 ambient;
layout(location = 8) out vec3 extinction;
layout(location = 9) out vec3 inscatter;

const vec2 QUAD[6] = vec2[6](vec2(0, 0), vec2(1, 0), vec2(1, 1), vec2(0, 0), vec2(1, 1), vec2(0, 1));

#include "crown.glsl"

vec3 sway(vec3 up, float t, float phase, float stiff) {
    vec4 w = pc.frame.wind;
    float time = pc.frame.time;
    float gust = 0.5 + 0.5 * sin(time * 0.7 + phase * 0.3) * sin(time * 0.31 + phase);
    vec3 push = w.xyz - up * dot(w.xyz, up);
    return push * (t * t) * (0.6 + w.w * gust) * stiff * 0.06
         + cross(up, normalize(push + vec3(1e-4))) * sin(time * 2.3 + phase) * t * t * stiff * 0.02 * length(push);
}

#include "grass.glsl"

void main() {
    uint index = gl_InstanceIndex;
    bool closeGrass = index >= FLORA_PLANTS;
    if (closeGrass) index = pc.frame.flora.detail[index-FLORA_PLANTS];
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
    if (!closeGrass && draw==0u && species!=FROND && v>=234u && (p.seed & 3u)!=0u) {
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
    } else if (draw <= 1u && species != FROND && (closeGrass || v < 234u)) {
        grassGeometry(p,species,v,c,ax,ay,size,closeGrass,local,n,colour,ext);
        m = 6u;
    } else if (draw <= 1u) {
        // Trade blade count for curvature. Fronds use eight six-segment
        // strips near the eye and three two-segment strips at a distance.
        bool frond = species == FROND;
        uint segs = (draw == 0u ? 3u : 1u) * (frond ? 2u : 1u);
        uint per = segs * 6u, blade = v / per, seg = (v % per) / 6u;
        vec3 r = rand3(p.seed + blade * 7919u);
        float a = r.x * 6.2832, d = sqrt(r.y) * .38;
        vec3 root = (ax * cos(a) + ay * sin(a)) * d;
        float h = size * (.55 + .7 * r.z);
        float t = (float(seg) + c.y) / float(segs);
        vec3 facing = ax * cos(a * 3.1) + ay * sin(a * 3.1);
        vec3 lean = (ax * cos(a + 1.3) + ay * sin(a + 1.3)) * (.15 + .3 * r.y);
        if (frond) {
            // Arch outward from a common crown. The three coarser fronds
            // keep their original bearings when finer blades disappear.
            a = float(blade)*2.399963+r.x*.44;
            vec3 radial = ax*cos(a)+ay*sin(a);
            root = radial*.035-up*.018;
            facing = cross(up,radial);
            lean = radial*(.64+.65*r.y);
            h *= .72+.56*r.x;
        }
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
        if (frond) {
            float width = h*(draw == 0u ? .30 : .46);
            float arch = t*(1.9-1.42*t);
            vec3 dir = up*(1.9-2.84*t)+lean*(.4+1.2*t);
            vec3 motion = sway(up,t,spin+r.x,.53);
            motion /= 1.+2.*length(motion);
            local = root+h*(up*arch + lean*t*(.4+.6*t) + motion)
                  + facing*(c.x-.5)*width;
            n = normalize(cross(dir,facing)+up*.35);
            colour = mix(vec3(.032,.068,.018),vec3(.143,.208,.045),.6*t+.4*r.y);
            colour *= mix(vec3(1),vec3(1.7,1.19,.8),dry);
            m = 5u;
        } else {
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
        }
    } else {
        bool pine = species == 1u, flatTop = species == 2u, bush = species == 3u;
        float trunk = leaderHeight(species);
        float thick = size * (pine ? .016 : flatTop ? .022 : bush ? .02 : .019) + .04;
        vec3 motion = sway(up,1.,spin*5.,.4);
        vec3 bend = motion / (1. + 5.*length(motion));
        vec3 green = pine ? vec3(.031,.062,.032) : flatTop ? vec3(.093,.115,.041) :
                     bush ? vec3(.108,.122,.048) : vec3(.054,.095,.025);
        vec3 bark = pine ? vec3(.10,.065,.045) : flatTop ? vec3(.13,.10,.075) : vec3(.11,.09,.07);
        float tint = rand3(p.seed ^ 0xc481u).y;
        green *= mix(vec3(.69,.81,.94),vec3(1.34,1.18,1.02),tint);
        green *= mix(vec3(1),vec3(1.5,1.2,.7),dry*.6);

        if (draw == 3u) {
            // One narrow leader and two offset crown lobes. Project each
            // spheroid onto the view plane instead of crossing flat sheets.
            uint k = v / 6u;
            vec3 eye = normalize(-p.pos);
            vec3 right = cross(up,eye);
            right = dot(right,right) > 1e-8 ? normalize(right) : ax;
            vec3 vertical = cross(eye,right);
            if (k == 0u) {
                local = leader(up,bend,c.y,trunk)*size + right*(2.*c.x-1.)*thick*(1.2-.84*c.y)*(1.-fade);
                colour = bark;
                n = eye;
                m = 4u;
                ext.z = .6;
            } else {
                bool upper = k == 2u;
                vec4 lobe = crownLobe(species,upper);
                float y = dot(up,eye);
                float radius = sqrt(mix(lobe.z*lobe.z,lobe.y*lobe.y,y*y));
                vec3 centre = leader(up,bend,lobe.x,1.) + ax*(upper ? lobe.w : -lobe.w);
                vec2 uv = c*2.-1.;
                local = size*(centre + right*(uv.x*lobe.y) + vertical*(uv.y*radius));
                // Interpolate a rounded normal over the face. The final
                // silhouette and small gaps are resolved per fragment.
                n = .56*eye + right*uv.x + vertical*uv.y + .3*up;
                colour = green*(upper ? 1.02 : .81);
                ext = vec3(uv, .73 + .19*uv.y);
                m = 3u;
            }
        } else if (v < 144u) {
            uint q = v / 6u, around = q % 8u, ring = q / 8u;
            float t = (float(ring) + c.y) / 3, a = (float(around) + c.x) / 8 * 6.2831853;
            float r = thick * mix(1.25, .35, t) * (bush ? .6 : 1);
            r *= 1.+.081*cos(3.*a+spin+2.*t)+.048*sin(5.*a-spin+t);
            n = ax*cos(a)+ay*sin(a);
            local = leader(up,bend,t,trunk)*size + n*r;
            colour = bark;
            ext = vec3((float(around) + c.x) / 8, t * 4, .5 + .5 * t);
            m = 1u;
        } else {
            // Six roots, eight limbs, eight triangular forks, four sprays
            // per limb and a fifth on each of the top four limbs.
            bool root = v < 288u, fork = v >= 480u && v < 624u;
            uint spray = v >= 624u ? (v-624u)/6u : 0u;
            uint branch = root ? (v-144u)/24u : v < 480u ? (v-288u)/24u :
                          fork ? (v-480u)/18u : spray >= 32u ? spray-28u : spray%8u;
            vec3 r = rand3(p.seed + branch*104729u);
            float gust = min(length(pc.frame.wind.xyz)*.06,1.);
            float flex = gust*.11*sin(pc.frame.time*1.7+spin+9.*r.y);
            Bough b = bough(species,branch,r,up,ax,ay,bend,flex);
            vec3 across = cross(up,b.radial);
            if (v < 624u) {
                vec3 start = b.base*size, end = b.tip*size;
                float radius = thick*.43*(1.-.52*b.tier);
                if (fork) {
                    start = mix(start,end,.57);
                    end = b.fork*size;
                    radius *= .51;
                }
                if (root) {
                    start = up*min(.15+thick*.7,size*.19);
                    end = b.radial*thick*(2.5+2.*r.y)-up*.1;
                    radius = thick*.62*(1.-smoothstep(24.,38.,length(p.pos)));
                }
                uint sides = fork ? 3u : 4u;
                float angle = (float((v/6u)%sides)+c.x)*(6.2831853/float(sides));
                vec3 tangent = normalize(end-start);
                vec3 normalA = normalize(cross(tangent,across));
                n = normalA*cos(angle)+cross(tangent,normalA)*sin(angle);
                local = mix(start,end,c.y) + n*radius*(1.-.77*c.y);
                colour = bark*(.75+.46*r.z);
                ext = vec3(angle/6.2831853,c.y,.63+.19*c.y);
                m = 1u;
            } else {
                uint layer = spray/8u;
                vec3 noise = rand3(p.seed+spray*3571u);
                vec3 at = layer == 0u ? mix(b.base,b.tip,.62) : layer == 1u ? b.fork :
                          layer == 4u ? mix(b.base,b.tip,.32) : b.tip;
                float spread = pine ? .34-.215*b.tier : flatTop ? .38 : bush ? .5 : .325;
                vec3 along = b.radial;
                float tilt = (noise.x-.5)*1.3;
                vec3 ca, cb;
                if (pine) {
                    along = normalize(along + across*(layer == 1u ? (r.y<.5 ? -.67 : .67) : tilt));
                    ca = normalize(along-up*(.2+.4*noise.z));
                    cb = normalize(cross(up,ca)+up*tilt)*.78;
                    at -= ca*(spread*.27);
                } else {
                    ca = normalize(across+up*tilt);
                    float slope = flatTop ? .15+tilt*.46 : layer == 3u ? -.94 : .22+noise.z*1.33;
                    cb = normalize(along+up*slope);
                }
                // Rotate both sides about the attachment. The centre rides
                // the deformed limb and only the outer leaves flutter.
                cb += up*(gust*.13*sin(pc.frame.time*4.+noise.y*40.));
                local = (at + spread*(ca*(c.x-.5)+cb*(c.y-.5)))*size;
                n = normalize(cross(ca,cb));
                if (dot(n,up)<0.) n = -n;
                n = normalize(.54*n+.68*along+up*(b.tier-.34));
                colour = green*(.79+.37*noise.y);
                ext = vec3(c.x,noise.z<.5 ? c.y : 1.-c.y,layer==0u ? .49 : .62+.33*b.tier);
                m = 2u;
            }
        }
    }
    from_camera = p.pos + local;
    // Atmospheric transport varies slowly over a distant crown. Keep
    // pixel coverage, normals and mountain shadows in the fragment stage.
    incident = ambient = extinction = inscatter = vec3(0);
    if ((m >= 2u && m <= 4u) || m == 6u) {
        vec3 high;
        if (!light_at(from_camera, incident, ambient, high)) incident = ambient = vec3(0);
        float distance_ = max(length(from_camera), .001);
        inscatter = through_air(from_camera / distance_, distance_, 5, extinction);
    }
    normal = n;
    albedo = colour * (.85 + .3 * float(p.seed >> 24) / 255);
    card = ext;
    mode = m | species << 4 | (p.seed & 255u) << 8;
    up_out = up;
    gl_Position = pc.clip * vec4(from_camera, 1);
    if (size <= 0.01) gl_Position = vec4(2, 2, 2, 1);   // nothing to draw
}
