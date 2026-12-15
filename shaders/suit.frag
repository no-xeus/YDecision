#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
#include "light.glsl"
#include "sets.glsl"
#include "air.glsl"
#include "relief.glsl"
#include "clouds.glsl"
#include "ship.glsl"
layout(location = 0) in vec3 from_camera;
layout(location = 1) in vec3 normal_in;
layout(location = 2) in vec3 local;
layout(location = 3) in vec3 local_normal;
layout(location = 4) in float open_in;
layout(location = 5) flat in uint what;
layout(location = 6) in vec4 color_in;
layout(location = 0) out vec4 color;
layout(location = 7) flat in uint profile;
#include "portrait.glsl"

// As in models/body.py.
const uint CLOTH = 0, CLOTH2 = 1, SHELL = 2, DARK = 3, METAL = 4, BRASS = 5, RED = 6, RUBBER = 7, VISOR = 8, GLOW = 9, MARK = 10, REDMARK = 11, STRAP = 12, MUSCLE = 13, GREY = 14,
           SKIN = 15, HAIR = 16, FABRIC = 17, LEATHER = 18, EYE = 19, ENAMEL = 20;

layout(location = 8) noperspective in vec3 bary;
vec3 light_of(vec3 c);
#include "probe.glsl"
#include "studio.glsl"

float seam(vec3 p) { return abs(fract(p.y / 0.115 + 0.06 * sin(p.x * 9)) - 0.5) * 0.115; }
// Wrinkles as heights in metres.
float wrinkles(vec3 p, float pixel) {
    float h = 0.0060 * (texture(puff_tex, p * 1.7).r - 0.5) + 0.0030 * (texture(puff_tex, p * vec3(3, 7, 3) + 0.4).b - 0.5);
    // Seams round the limbs press it in.
    if (what == CLOTH) h -= 0.0010 * smoothstep(0.005, 0, seam(p));
    return h * smoothstep(0.02, 0.004, pixel);
}

vec3 light_of(vec3 c) { return mix(c / 12.92, pow((c + 0.055) / 1.055, vec3(2.4)), greaterThan(c, vec3(0.04045))); }
// Pores and fine lines of skin, or threads, as heights in metres.
float fine_height(vec3 p, float pixel) {
    if (what == SKIN) return 0.00022 * (texture(puff_tex, p * 37).g + 0.6 * texture(puff_tex, p * 83 + 0.3).b) * smoothstep(0.0012, 0.0003, pixel);
    return 0.0011 * (texture(puff_tex, p * 9).r - 0.5) * smoothstep(0.004, 0.001, pixel);
}

// Stitch pitch in metres, filtered out when the thread is smaller than a pixel.
float stitch(float across, float along, float pixel) {
    float gap = abs(fract(along / .0055) - .5);
    float thread = 1 - smoothstep(.00035, .001 + pixel*.55, abs(across));
    return thread * (1-smoothstep(.22,.40,gap)) * (1-smoothstep(.0012,.003,pixel));
}

void tailoring(inout vec3 dye, float pixel, float grain) {
    float x = abs(local.x), y = local.y;
    if (profile == 1u) {
        float rib = sin(atan(local.x,local.z-.025)*136) * (1-smoothstep(.001,.002,pixel));
        dye *= .88 + .18*rib;
    } else if (profile == 2u && local.z > .10) {
        // Work jacket. Follow the existing pocket flap, double placket and yoke.
        float flap = max(abs(x-.088)-.049,abs(y-1.378)-.017);
        float pocket = max(abs(x-.088)-.046,abs(y-1.335)-.052);
        float seam = stitch(flap,x+y,pixel)+stitch(pocket,x+y,pixel);
        seam += stitch(x-.010,y,pixel)*(1-smoothstep(1.405,1.42,y));
        dye *= 1-.22*(1-smoothstep(.0003,.002+pixel,abs(flap)));
        dye += vec3(.24,.205,.152)*seam;
        if (x>.039 && x<.137) dye *= 1-.27*(1-smoothstep(.0,.006,abs(y-1.355)));
    } else if (profile == 3u && local.z > .065) {
        float seam = x-.108+.10*(y-1.30);
        float yoke = y-1.387+.32*x;
        float piping = 1-smoothstep(.001,.0035+pixel,abs(yoke));
        dye *= mix(.74,1.,smoothstep(-.004,.003,seam));
        dye *= 1-.46*piping;
        dye += vec3(.16,.15,.13)*(stitch(yoke-.005,x,pixel)+stitch(seam,y,pixel));
        float tape = 1-smoothstep(.007,.009+pixel,x);
        float teeth = (1-smoothstep(.002,.003+pixel,x))*(.5+.5*cos(y*1500));
        dye = mix(dye,vec3(.023,.026,.029)+vec3(.115)*teeth,tape);
    } else if (profile == 4u) {
        dye *= .56 + .75 * grain;
    }
}

void main() {
    float far = length(from_camera), pixel = far * pc.up.w * 2 / pc.back.w;
    vec3 n = normalize(normal_in), v = -from_camera / far, up = pc.ground.xyz, sun = pc.sun.xyz;
    if (!gl_FrontFacing) n = -n;   // the inner side of cloth
    vec3 dx = dFdx(from_camera), dy = dFdy(from_camera);
    bool pack = what == CLOTH || what == CLOTH2 || what == STRAP, living = what == SKIN, soft = pack || what == FABRIC, tilted = soft || living;
    vec3 own = light_of(color_in.rgb);

    vec3 sunny, sky, high;
    if (!light_at(from_camera, sunny, sky, high)) sunny = vec3(1, 0.98, 0.95) * pc.ground.w, sky = vec3(0.0006);
    int mode = pc.suit.mode;
    bool isolated = mode != 0 && mode != 9;
    if (isolated) {
        sun = pc.suit.sun;
        sunny = pc.suit.key;
        sky = vec3(.28);
    }
    float day = max(dot(up, sun), 0);
    vec3 ground = 0.14 * vec3(1, 0.9, 0.8) * sunny * day;

    // ---- what it is made of
    float worn = texture(puff_tex, local * 1.3).r * 0.6 + texture(puff_tex, local * 5.1 + 0.3).b * 0.4;
    float fine = pixel < 0.004 ? texture(puff_tex, local * 23).g : 0.5;
    vec3 albedo = vec3(0.5), glow = vec3(0);
    float rough = 0.5, metal = 0, weave = 0;
    vec2 slope = vec2(0);   // of the heights, from pixel to pixel
    if (pack) {
        albedo = what == CLOTH ? vec3(0.50, 0.475, 0.425) : what == CLOTH2 ? vec3(0.27, 0.265, 0.25) : vec3(0.075, 0.073, 0.066);
        rough = 0.85;
        if (what != STRAP) {
            vec3 lx = dFdx(local), ly = dFdy(local);
            float here = wrinkles(local, pixel);
            slope = vec2(wrinkles(local + lx, pixel), wrinkles(local + ly, pixel)) - here;
        }
        // Threads, as long as a pixel is finer than they are.
        vec3 w = abs(local_normal);
        vec2 q = w.y > max(w.x, w.z) ? local.zx : w.x > w.z ? local.zy : local.xy;
        float seen = smoothstep(0.0012, 0.0004, pixel);
        vec2 t = sin(q * 6.2831853 / (what == STRAP ? 0.003 : 0.0022));
        weave = t.x * t.y * seen;
        albedo *= 0.90 + 0.18 * worn + 0.08 * weave;
        // Seams round the limbs, with stitches.
        if (what == CLOTH) {
            float line = smoothstep(0.0016 + pixel, 0.0007, seam(local)) * clamp(0.004 / pixel, 0, 1);
            albedo *= 1 - 0.28 * line;
        }
        // Dust from the ground up.
        float dirt = smoothstep(0.75, 0.05, local.y) * smoothstep(0.25, 0.7, worn) * 0.6;
        albedo = mix(albedo, vec3(0.24, 0.18, 0.13), dirt);
    } else if (what == SHELL) {
        albedo = vec3(0.60, 0.605, 0.60) * (0.93 + 0.1 * worn);
        rough = 0.34 + 0.12 * fine;
        // Scratches down to the bare stuff.
        float s = smoothstep(0.66, 0.74, texture(puff_tex, local * vec3(2.3, 9, 2.3) + 0.7).r * 0.55 + worn * 0.45);
        albedo = mix(albedo, vec3(0.20, 0.205, 0.21), s * 0.5);
        rough += 0.2 * s;
        // Dust low down on the legs.
        float dirt = smoothstep(0.55, 0.0, local.y) * smoothstep(0.25, 0.75, worn) * 0.55;
        albedo = mix(albedo, vec3(0.24, 0.18, 0.13), dirt);
        rough = mix(rough, 0.8, dirt);
    } else if (living) {
        // What differs from the cheek times the complexion, so the face, the hands and all between go together.
        albedo = color_in.rgb * color_in.rgb * 2 * pc.suit.tone * (0.95 + 0.1 * fine);
        rough = mix(0.36, 0.52, color_in.a) + 0.10 * (fine - 0.5);
        if (profile != 0u && local.z > .09 && local.y > 1.575)
            portrait(albedo, rough, pixel, fine);
    } else if (what == HAIR) {
        albedo = own * exp2(2.4 * pc.suit.finishing.z) * (0.45 + 0.55 * smoothstep(0.05, 0.7, open_in));
        rough = 0.57;
    } else if (what == EYE) {
        albedo = profile == 0u ? own * .8 : cornea(pixel);
        rough = .145;
    } else if (what == FABRIC) {
        // Twill: a slanted thread, as long as a pixel is finer than it.
        vec3 w = abs(local_normal);
        vec2 q = w.y > max(w.x, w.z) ? local.zx : w.x > w.z ? local.zy : local.xy;
        float thread = sin((q.x + q.y) * 6.2831853 / 0.0016) * smoothstep(0.0009, 0.0003, pixel);
        albedo = own * (0.90 + 0.16 * worn + 0.10 * thread);
        rough = .79 + .10 * (fine-.5);
        // Dye variation and the cross-thread of the weave.
        float warp = cos((q.x-q.y)*6.2831853/.0024)*(1-smoothstep(.0004,.0015,pixel));
        albedo *= 1 + .07*warp + .12*(fine-.5);
        tailoring(albedo,pixel,fine);
        if (!gl_FrontFacing) albedo *= 0.6;
    } else if (what == LEATHER) {
        albedo = own * (0.8 + 0.35 * worn);
        rough = 0.44 + 0.22 * fine;
    } else if (what == ENAMEL) {   // thick paint, knocked off to the bare metal here and there
        albedo = vec3(0.55, 0.27, 0.030) * (0.9 + 0.16 * worn);
        rough = 0.30 + 0.14 * fine;
        float s = smoothstep(0.64, 0.68, texture(puff_tex, local * vec3(3.1, 11, 3.1) + 0.2).r * 0.5 + worn * 0.5);
        albedo = mix(albedo, vec3(0.19, 0.18, 0.17), s);
        metal = 0.7 * s;
    } else if (what == MUSCLE) {   // fibres, a little shiny, dark in the grooves between them
        float thread = pixel < 0.0015 ? texture(puff_tex, local * vec3(60, 4, 60)).b : 0.5;
        albedo = vec3(0.40, 0.405, 0.41) * (0.8 + 0.4 * thread) * (0.35 + 0.65 * smoothstep(0.15, 0.75, open_in));
        rough = 0.46;
    } else if (what == GREY) {
        albedo = vec3(0.135, 0.14, 0.145) * (0.85 + 0.3 * worn);
        rough = 0.40 + 0.15 * fine;
    } else if (what == DARK || what == RUBBER) {
        albedo = vec3(0.028, 0.029, 0.031) * (0.8 + 0.5 * worn);
        rough = what == DARK ? 0.42 + 0.15 * fine : 0.72;
    } else if (what == METAL) {
        albedo = vec3(0.42, 0.42, 0.43) * (0.8 + 0.3 * worn);
        rough = 0.34 + 0.12 * fine;
        metal = 1;
    } else if (what == BRASS) {
        albedo = vec3(0.74, 0.50, 0.19) * (0.65 + 0.5 * worn);
        rough = 0.28 + 0.2 * fine;
        metal = 1;
    } else if (what == RED) {
        albedo = vec3(0.56, 0.035, 0.022) * (0.85 + 0.25 * worn);
        rough = 0.42;
    } else if (what == VISOR) {
        albedo = vec3(0.006, 0.007, 0.009);
        rough = 0.06;
    } else if (what == GLOW) {
        albedo = vec3(0.02);
        rough = 0.2;
        glow = vec3(0.95, 0.42, 0.10) * 0.55;
    } else {
        albedo = what == MARK ? vec3(0.035, 0.037, 0.04) : vec3(0.45, 0.03, 0.02);
        rough = 0.5;
    }
    if (living || what == FABRIC) {
        vec3 lx = dFdx(local), ly = dFdy(local);
        float here = fine_height(local, pixel);
        slope = vec2(fine_height(local + lx, pixel), fine_height(local + ly, pixel)) - here;
    }
    if (tilted) {   // tilt the surface by the slope of the heights
        vec3 a = cross(dy, n), b = cross(n, dx);
        float det = dot(dx, a);
        n = normalize(abs(det) * n - sign(det) * (slope.x * a + slope.y * b));
    }

    // ---- light
    vec3 round_ = normalize(normal_in) * (gl_FrontFacing ? 1 : -1);
    float f0 = what == VISOR ? 0.34 : living ? 0.028 : mix(0.04, 0.6, metal), closed = open_in * open_in * 0.4 + open_in * 0.6;
    vec3 tint = what == VISOR ? vec3(1, 0.86, 0.66) : mix(vec3(1), albedo / max(max(albedo.r, max(albedo.g, albedo.b)), 1e-3), metal);
    vec3 dull = albedo * (1 - metal * 0.9);
    vec2 past = past_things(from_camera, round_, sun, pixel, pc.suit.self);
    float light = dot(round_, sun) > -0.2 ? past.x * past_ship(from_camera, round_, pixel) : 0;
    if (light > 0) light *= over_mountains(normalize(from_camera - pc.frame.map_centre), dot(from_camera, up) + pc.frame.map_high, pixel);
    vec4 lamps = in_ship(from_camera, n);
    if (isolated) {
        light = past_ship(from_camera, round_,pixel);
        lamps = vec4(0,0,0,1);
        past = vec2(1);
    }
    vec3 r = reflect(-v, n);
    float nv = max(dot(n, v), 0), mirror = f0 + (max(1 - rough, f0) - f0) * pow(1 - nv, 5);
    // Light goes a little way into cloth and comes out beside where it went in.
    float nl = dot(n, sun), lit = soft ? max((nl + 0.12) / 1.12, 0) * smoothstep(-0.2, 0.1, dot(round_, sun)) : max(nl, 0);
    vec3 through = vec3(lit);
    if (living) {   // red light goes furthest into skin, so the edge of its shade is red
        float nr = dot(round_, sun);
        through = vec3(max((nr + 0.22) / 1.22, 0), max((mix(nl, nr, 0.5) + 0.07) / 1.07, 0), max(nl, 0));
    }
    vec3 gloss = soft ? vec3(0) : tint * shine(n, v, sun, rough, f0);
    if (what == HAIR) {
        gloss = min(gloss * .09, vec3(.035));
        mirror *= .22;
    }
    if (what == EYE) gloss = min(gloss, vec3(2));
    vec3 result = sunny * light * (dull * through + gloss);
    vec3 low = (sky * (0.5 + 0.5 * dot(n, up)) + ground * (0.5 - 0.5 * dot(n, up))) * lamps.w * past.y;
    float blur = 0.05 + rough * 0.6;
    vec3 seen = mix(ground * 1.3, sky * mix(1.6, 0.85, max(dot(r, up), 0)), smoothstep(-blur, blur, dot(r, up))) * lamps.w;
    if (lamps.w < 1) seen += in_ship(from_camera, r).rgb * 0.8;
    result += (dull * (low + lamps.rgb) + (soft ? vec3(0) : tint * mirror * seen)) * closed;
    if (what == EYE) {
        // A broad reflection from the upper sky remains readable at portrait distance.
        float sky_lobe = pow(max(dot(r, up),0), 10);
        // Approximate the clear bulge over the iris from its local tangent plane.
        if (profile != 0u) {
            vec2 eye = eye_plane() - vec2(30., -1.);
            eye.x *= sign(local.x);
            vec2 glint = eye - vec2(-1.6,1.85);
            float reflection = 1 - smoothstep(.23,.72+pixel*440,length(glint));
            result += reflection * (sunny*light*.48 + sky*lamps.w + lamps.rgb) *
                      (1-smoothstep(.0008,.002,pixel));
        }
        result += sky_lobe * sky * lamps.w * .58 * closed;
    }
    if (soft) result += albedo * 0.35 * pow(1 - nv, 3) * (low + lamps.rgb) * closed;   // fluff at the edge
    if (mode >= 2) {
        if (isolated && what == FABRIC && mode <= 8)
            n = twillNormal(n,local.xy/.002,dx,dy);
        // Keep the broken alpha-cutout lash fragments from floating over the lid.
        if (what == HAIR && local.z > .09 && abs(eye_plane().y)<10 && abs(abs(local.x)-.03)<.022)
            discard;
        result = study(albedo,rough,metal,closed,n,round_,v,sun,sunny*light,low+lamps.rgb,seen,fine);
        if (mode == 7) result = vec3(light);
        if (mode == 3) {
            vec3 edge = bary / max(fwidth(bary),vec3(1e-6));
            result = mix(vec3(.015,.027,.039),vec3(.39,.75,.81),smoothstep(.15,.95,min(edge.x,min(edge.y,edge.z))));
        }
    }
    vec3 left = vec3(1), air = far > 30 ? through_air(-v, far, 4, left) : vec3(0);
    color = vec4((result + glow) * left + air, 1);
}
