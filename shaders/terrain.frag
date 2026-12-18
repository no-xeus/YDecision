#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
#include "light.glsl"
#include "sets.glsl"
#include "air.glsl"
#include "relief.glsl"
#include "clouds.glsl"
#include "ship.glsl"
#include "stones.glsl"

layout(location = 0) in vec3 from_camera;
layout(location = 1) in vec3 from_centre;
layout(location = 2) in vec3 grain;
layout(location = 3) in vec3 normal_in;
layout(location = 4) in float height;
layout(location = 5) flat in uint instance;
layout(location = 6) in vec4 soft;      // grass, litter, sand, cracked earth: see biome.glsl
layout(location = 7) in vec4 hard;      // rock, moss, snow, silt
layout(location = 8) in vec2 extra;     // moisture, trees
layout(location = 9) flat in uint biome;
layout(location = 10) in float channel;
layout(location = 11) in vec2 scar;
layout(location = 0) out vec4 color;

// Value noise with its slope: x value -1..1, yzw slope. Repeats every `wrap` cells.
vec4 noise(vec3 p, int wrap) {
    ivec3 i = ivec3(floor(p));
    vec3 f = p - vec3(i), u = f * f * f * (f * (f * 6 - 15) + 10), du = 30 * f * f * (f * (f - 2) + 1);
    float c[8];
    for (int k = 0; k < 8; ++k) {
        ivec3 q = i + ivec3(k & 1, k >> 1 & 1, k >> 2);
        if (wrap > 0) q &= wrap - 1;
        c[k] = float(hash(q) & 0xffffu) / 32767.5 - 1;
    }
    float a = c[0], b = c[1] - a, d = c[2] - a, e = c[4] - a;
    float g = a - c[1] - c[2] + c[3], h = a - c[2] - c[4] + c[6], l = a - c[1] - c[4] + c[5];
    float m = -a + c[1] + c[2] - c[3] + c[4] - c[5] - c[6] + c[7];
    return vec4(a + b * u.x + d * u.y + e * u.z + g * u.x * u.y + h * u.y * u.z + l * u.z * u.x + m * u.x * u.y * u.z,
                du * (vec3(b, d, e) + u.yzx * vec3(g, h, l) + u.zxy * vec3(l, g, h) + u.yzx * u.zxy * m));
}

// Pebbles that lie in a grid of cells with side 1: xyz slope, w height, 0 between them. `there` is the share of cells with one.
vec4 pebbles(vec3 p, int wrap, float there) {
    ivec3 base = ivec3(floor(p - 0.5));
    vec4 best = vec4(0);
    for (int k = 0; k < 8; ++k) {
        ivec3 c = base + ivec3(k & 1, k >> 1 & 1, k >> 2);
        uint h = hash((c & (wrap - 1)) + 977);
        if (float(h & 255u) > there * 255) continue;
        vec3 at = vec3(c) + 0.3 + 0.4 * vec3(h >> 8 & 255u, h >> 16 & 255u, h >> 24) / 255;
        float r = 0.22 + 0.26 * float(h >> 4 & 63u) / 63;
        vec3 d = (p - at) / r * (0.8 + 0.4 * vec3(h >> 10 & 63u, h >> 14 & 63u, h >> 18 & 63u) / 63);
        float top = 1 - dot(d, d);
        if (top > 0 && sqrt(top) * r > best.w) best = vec4(-d, sqrt(top) * r);
    }
    return best;
}

// Ground is in the site's tangent plane. The CPU supplies the camera offset in
// double precision before conversion, so paint and joints stay fixed across patches.
float stripe(float d, float halfWidth, float aa) {
    return (1 - smoothstep(halfWidth - aa, halfWidth + aa, abs(d))) * min(1.0, halfWidth / aa);
}

void approach(inout vec3 albedo, inout vec3 n, vec3 base, float pixel, float mottle, float dust, float grit) {
    uint type = pc.frame.surface;
    if (type == 0u) return;
    vec4 right = pc.frame.site_right, forward = pc.frame.site_forward;
    vec2 uv = vec2(dot(right.xyz, from_camera) + right.w, dot(forward.xyz, from_camera) + forward.w);
    if (type == 3u) {
        float aa = max(pixel * .8,.001);
        // A sheltered growing basin fading into the pale high country.
        float basin = length((uv-vec2(0,14))*vec2(1,.86)) + 15*mottle + 5*dust;
        vec3 pasture = mix(vec3(.054,.069,.026),vec3(.265,.213,.086),
                           smoothstep(-1.1,1.3,mottle + .52*dust + .27*grit));
        pasture *= clamp(1+.26*grit+.18*dust,.44,1.6);
        albedo = mix(albedo,pasture,(1-smoothstep(78.,213.,basin)) *
                     (1-smoothstep(370.,560.,length(from_camera))));
        vec2 pad = uv - vec2(-9,32);
        float radius = length(pad);
        float edge = 1 - smoothstep(11.45-aa,11.65+aa,radius);
        vec2 joints = abs(fract(pad/2+.5)-.5)*2;
        float seam = stripe(min(joints.x,joints.y),.016,aa);
        float ring = stripe(radius-8.8,.14,aa) + stripe(radius-10.9,.07,aa);
        float bars = stripe(abs(pad.x)-1.9,.32,aa)*stripe(pad.y,3.,aa)
                   + stripe(pad.x,1.9,aa)*stripe(pad.y,.3,aa);
        vec3 slab = mix(vec3(.145,.159,.158),vec3(.87,.49,.068),min(ring,1));
        slab = mix(slab,vec3(.78,.74,.58),min(bars,1));
        albedo = mix(albedo,slab*(1+.14*grit+.08*dust-.5*seam),edge);
        n = normalize(mix(n,base,.78*edge));
        if (edge > 0) return;
        // Dark soil between the drills, with worn paths around the field edges.
        vec2 q = abs(uv);
        bool bed = (uv.y > -22 && uv.y < -8 && q.x < 29 && (uv.x < -15 || uv.x > 13))
                || (uv.x > 6 && uv.x < 28 && ((uv.y>19 && uv.y<31) || (uv.y>34 && uv.y<48)))
                || (uv.x > -29 && uv.x < -23 && uv.y>26 && uv.y<46)
                || (q.x>39 && q.x<45 && uv.y > -16 && uv.y<48);
        if (bed) {
            float row = stripe(fract(uv.x*2)-.5,.29,aa*2);
            albedo = vec3(.121,.063,.029)*(.69+.26*grit+.33*row+.14*dust);
            return;
        }
        float lane = min(max(abs(uv.x+9)-2.,abs(uv.y-18)-5.),
                         max(abs(uv.y+5)-2.,abs(uv.x)-34.));
        albedo = mix(albedo,vec3(.31,.18,.091)*(1+.17*grit),1-smoothstep(-.4,.9,lane+dust*.32));
    }
    vec2 extent = abs(uv - vec2(0, 6));
    float outer = max(extent.x - 9.0, extent.y - 8.5);
    float apron = 1 - smoothstep(-.4, 2.3, outer + dust * .55);
    if (apron <= 0) return;
    float aa = max(pixel * .8, .001);
    float x = abs(uv.x);
    float tracks = stripe(x - 1.12 + dust * .045, .18, aa + .06);
    if (type == 3u) {
        // Compacted ochre earth and a pair of shallow wheel tracks at the rail market.
        float tread = stripe(fract(uv.y * 4 + x * 1.6) - .5, .15, aa * 4);
        vec3 clay = mix(vec3(.23,.115,.065), vec3(.47,.295,.154), smoothstep(-.82,.9,dust+.23*mottle));
        albedo = mix(albedo, clay * (1 + .16 * grit - tracks * (.12 + .14 * tread)), apron * .83);
        n = normalize(mix(n, base, apron * (.28 + .33 * tracks)));
        return;
    }

    bool transit = type == 4u, lunar = type == 2u;
    vec2 size = transit ? vec2(1.2,.6) : lunar ? vec2(1.6,2.4) : vec2(2.4,3.2);
    vec2 grid = uv / size + vec2(.5,0);
    if (transit) grid.x += .5 * mod(floor(grid.y), 2);
    vec2 tile = (fract(grid) - .5) * size;
    vec2 edge = size * .5 - abs(tile);
    float gap = min(edge.x,edge.y);
    float seam = stripe(gap, transit ? .007 : .013, aa);
    float bevel = stripe(gap - .023, .012, aa);
    float variation = float(hash(ivec3(floor(grid), int(type))) & 255u) / 255.0 - .5;
    vec3 pavement = transit ? vec3(.32,.33,.31) : lunar ? vec3(.16,.18,.21) : vec3(.19,.178,.155);
    if (transit && x > 3.0) pavement *= vec3(.52,.61,.6);
    float stain = smoothstep(.2, 1.4, dust + .35 * mottle);
    pavement *= (1 + variation * .19 + grit * .12 + mottle * .05 - .22 * stain - .11 * tracks);
    float paint = stripe(x - 2.82, .054, aa);
    if (!transit) {
        paint = max(paint, stripe(x - 2.64, .019, aa));
        float dash = stripe(mod(uv.y, 3.2) - 1.6, .66, aa);
        paint = max(paint, stripe(x, .054, aa) * dash);
        float hazard = stripe(fract((x + uv.y) * 2) - .5, .24, aa * 2);
        paint = max(paint, hazard * stripe(x - 5.32, .24, aa));
    }
    vec3 mark = transit ? vec3(.09,.31,.29) : lunar ? vec3(.68,.75,.78) : vec3(.75,.40,.065);
    float wear = smoothstep(-.82,.1,grit + .4 * mottle);
    pavement = mix(pavement, mark, paint * (.33 + .59 * wear));
    float stud = stripe(length(edge - vec2(.087)), .023, aa);
    pavement *= 1 - .67 * seam - .54 * stud + .14 * bevel;
    float cover = mix(apron, 1 - smoothstep(-.45, .05, outer), .75);
    float sand = smoothstep(.5, 1.6, dust + .55 * mottle) * .55 + .06;
    cover *= 1 - sand;
    albedo = mix(albedo, pavement, cover);
    vec3 lip = edge.x < edge.y ? sign(tile.x)*right.xyz : sign(tile.y)*forward.xyz;
    n = normalize(mix(n, base + lip * bevel * .27, cover * .86));
}

// Colours of the biome view, in the order of src/planet.h.
const vec3 BIOME_SHOWN[14] = vec3[14](vec3(.10,.20,.43), vec3(.86,.80,.59), vec3(.92,.94,.98), vec3(.55,.55,.43), vec3(.16,.31,.20),
    vec3(.20,.47,.16), vec3(.51,.67,.24), vec3(.71,.63,.27), vec3(.90,.75,.43), vec3(.67,.47,.31), vec3(.47,.43,.39), vec3(1),
    vec3(.24,.67,.47), vec3(.12,.47,1));
// Finest detail the ground's materials have, metres, and what the closest approved view asks for: 512 texels a metre.
const float FINEST = 64.0 / 16384.0, TARGET = 1.0 / 512.0;

void main() {
    Patch p = pc.patches.p[instance];
    vec3 up = normalize(from_centre);
    if (channel >= 0) {
        if (channel < .001) discard;
        float dist = length(from_camera);
        vec3 ray = from_camera/dist;
        vec3 across = normalize(cross(up,abs(up.y)<.9?vec3(0,1,0):vec3(1,0,0)));
        float phase = pc.frame.waves.y*sqrt(channel);
        float ripples = sin(dot(grain,vec3(.7,.3,.25))+phase)
                      + .5*sin(dot(grain,vec3(.3,1.2,-1.7))-2*phase);
        vec3 normalWater = normalize(up+.055*ripples*across);
        float reflectance = pow(1-clamp(dot(normalWater,-ray),0,1),4);
        vec3 river = mix(vec3(.026,.092,.084),vec3(.16,.11,.058),clamp(p.hydro.w*.02,0,1));
        river = mix(river,vec3(.37,.45,.53),.08+.85*reflectance);
        vec3 trans;
        vec3 air = through_air(ray,dist,5,trans);
        color = vec4(river*(.003+.27*max(0,dot(p.sun,normalWater))*(1-.66*pc.frame.weather.x))*trans+air,1);
        return;
    }
    vec3 n = normalize(normal_in);
    float slope = 1 - clamp(dot(n, up), 0, 1);
    bool planet = p.kind == 0;
    // Shares of the ground materials, summing to 1.
    float total = dot(soft, vec4(1)) + dot(hard, vec4(1));
    vec4 ws = planet ? soft / max(total, 1e-4) : vec4(0), wh = planet ? hard / max(total, 1e-4) : vec4(1, 0, 0, 0);
    if (planet && total < 1e-3) ws = vec4(1, 0, 0, 0);

    // Grain of the ground, 64 m down to 4 mm. Each size fades out before it is finer than a pixel.
    // Between the short and the long side of a pixel's footprint: far ground neither smears nor flickers.
    float pixel = sqrt(length(dFdx(from_camera)) * length(dFdy(from_camera)));
    vec3 bump = vec3(0);
    float mottle = 0, sediment = 0, grit = 0, dust = 0;
    vec3 ridges = vec3(0);
    float cell = 64;
    int wrap = 16;
    for (int i = 0; i < 15; ++i, cell *= 0.5, wrap *= 2) {
        float w = clamp(cell / pixel * 0.25 - 0.5, 0, 1);
        if (w <= 0) break;
        vec4 v = noise(grain / cell, wrap);
        bump += v.yzw * w;
        mottle += v.x * w * 0.35;
        if (i < 4) sediment += v.x * w * .55;
        else if (i < 8) dust += v.x * w * .53;
        else grit += v.x * w * .57;
        if (i >= 4 && i < 10) ridges += v.yzw * w * clamp(v.x * 5, -1, 1);
    }
    // Sharp-edged fragments break through softer wind-blown deposits.
    float rocky = planet ? wh.x + ws.w * .6 + wh.y * .3 : 1;
    float broken = smoothstep(-.45,.85,dust + .36 * sediment + slope * 2) * mix(.25, 1, rocky);
    bump += ridges * broken * 1.15;
    bump -= n * dot(bump, n);
    vec3 base = n;
    // Gravel in patches, in two sizes; little of it in grass, sand and snow.
    float stony = planet ? clamp(wh.x + ws.w * .8 + wh.w * .5 + ws.z * .15 + wh.y * .3 + slope * 2, 0, 1) : 1;
    float gravel = smoothstep(-0.25, 0.45, noise(grain / 8, 128).x + 0.4 * noise(grain / 2, 512).x + slope + 0.5 * (stony - 1)) * stony, pebble = 0;
    vec3 lumps = vec3(0);
    for (int i = 0; i < 2; ++i) {
        float size = i == 0 ? 0.125 : 0.03125, w = clamp(size / pixel * 0.2 - 0.4, 0, 1);
        if (w <= 0 || gravel <= 0) break;
        vec4 q = pebbles(grain / size, i == 0 ? 8192 : 32768, gravel * (i == 0 ? 0.45 : 0.8));
        if (q.w <= 0) continue;
        lumps = mix(lumps, q.xyz, w);
        pebble = max(pebble, w);
    }
    float relief = planet ? 0.05 * (1 - .45 * ws.x - .3 * wh.z - .2 * ws.z) : 0.04;

    // Broad colours, from places on the globe.
    vec3 globe = from_centre / p.radius;
    float broad = noise(globe * 7, 0).x * 0.6 + noise(globe * 19, 0).x * 0.3 + noise(globe * 53, 0).x * 0.15;
    float rock = smoothstep(0.06, 0.22, slope + mottle * 0.03);
    vec3 albedo;
    float far = length(from_camera);
    if (planet) {
        float wet = extra.x, trees = extra.y;
        // Sand lies in ripples a quarter of a metre apart, bent by the larger grain. They fade before they flicker.
        float ripple_w = clamp(0.25 / pixel * 0.25 - 0.5, 0, 1);
        float phase = dot(grain, vec3(.83, .21, .52)) * 25.13 + sediment * 6 + dust * 2.5;
        vec3 ripple_n = vec3(.83, .21, .52) * cos(phase) * ripple_w;
        // Cracked dry earth: the lines where slow noise passes zero, half a metre apart.
        float crack_w = clamp(0.5 / pixel * 0.15 - 0.5, 0, 1);
        float crack = (1 - smoothstep(0.0, 0.07, abs(noise(grain / 0.5, 2048).x))) * crack_w;
        bump += (ripple_n - n * dot(ripple_n, n)) * 3 * ws.z;

        float tuft = smoothstep(-.6, .8, dust + .5 * grit);
        vec3 green = mix(vec3(.052,.078,.026), vec3(.098,.122,.043), tuft);
        vec3 straw = mix(vec3(.23,.19,.095), vec3(.33,.28,.15), tuft);
        vec3 grass = mix(straw, green, smoothstep(.22, .72, wet + .15 * sediment + .06 * broad)) * (1 + .22 * mottle);
        vec3 litter = mix(vec3(.07,.05,.032), vec3(.15,.10,.055), smoothstep(-.5, .7, dust + .4 * grit)) * (1 + .3 * grit);
        vec3 sand = mix(vec3(.52,.40,.26), vec3(.68,.56,.38), smoothstep(-.6, .6, broad * .6 + sediment * .5)) * (1 + .05 * cos(phase) * ripple_w);
        vec3 earth = mix(vec3(.39,.29,.19), vec3(.52,.41,.28), smoothstep(-.5, .5, mottle)) * (1 - .45 * crack);
        float layer = noise(vec3(height / 90, globe.xy * 40), 0).x * 0.5 + noise(vec3(height / 23, globe.yz * 60), 0).x * 0.5;
        vec3 stone = mix(vec3(0.19, 0.17, 0.15), vec3(0.36, 0.32, 0.27), layer * 0.5 + 0.5);
        // Tilted sedimentary beds. Suppress sub-pixel layers on approach.
        float bedding = height * 2.8 + 4.0 * layer + .33 * broad;
        float exposure = rock * (1.0 - smoothstep(.3, 1.7, pixel));
        stone *= 1.0 + exposure * (.16 * sin(bedding) + .09 * sin(bedding * 2.41));
        stone = mix(stone, stone * vec3(1.15, .9, .75), smoothstep(.3, .9, ws.w + ws.z));   // warmer in deserts
        vec3 moss = mix(vec3(.11,.12,.065), vec3(.24,.23,.13), smoothstep(-.6, .6, dust + grit * .5));
        vec3 snow = vec3(.80,.83,.88) * (1 + .04 * grit);
        vec3 silt = mix(vec3(.16,.15,.12), vec3(.25,.22,.17), smoothstep(-.5, .5, mottle));
        albedo = grass * ws.x + litter * ws.y + sand * ws.z + earth * ws.w + stone * wh.x + moss * wh.y + snow * wh.z + silt * wh.w;
        // Soil does not hold on steep ground; snow holds a little better.
        albedo = mix(albedo, stone, rock * (1 - .55 * wh.z) * (1 - .5 * ws.z));
        albedo = mix(albedo, albedo * vec3(.86,.95,1.08), .46 * broken * (1 - wh.z));
        // Wet ground by the sea.
        albedo *= 1 - .35 * (1 - smoothstep(.2, 2.2, height)) * step(-1.0, height);
        // Under trees the floor is darker; from afar, where single trees are no longer drawn, the canopy is what one sees.
        float canopy = trees * (pc.frame.has_flora != 0 ? smoothstep(900., 1250., far) : 1) * .92;
        albedo *= 1 - 0.3 * trees * (1 - canopy);
        albedo = mix(albedo, mix(vec3(.03,.05,.022), vec3(.045,.065,.028), wet) * (1 + .3 * broad), canopy);
    } else {
        albedo = mix(vec3(0.11, 0.11, 0.115), vec3(0.24, 0.235, 0.225), smoothstep(-0.6, 0.6, broad + height * 2e-4));
        albedo *= mix(vec3(.76,.80,.89), vec3(1.12,1.095,1.05), smoothstep(-.9,.85,sediment));
        albedo = mix(albedo, vec3(0.27, 0.265, 0.26), rock * 0.6);
    }
    if (planet && scar.x > 0) {
        vec3 soil = mix(vec3(.032,.024,.021), vec3(.32,.213,.123), min(1.,scar.y*2));
        albedo = mix(albedo,soil*(.85+.22*broad),min(1.,scar.x*1.35));
    }
    n = normalize(n - bump * relief * (1 + 2 * slope) * (1 - 0.6 * pebble) - (lumps - up * dot(lumps, up) * 0.6) * 0.6);
    albedo *= clamp(1 + .15 * mottle + .125 * grit, .48, 1.65) * mix(1.04, .91, gravel) * mix(1, .77, pebble);
    approach(albedo, n, base, pixel, mottle, dust, grit);
    if (planet) {
        float damp = p.hydro.y;
        float pool = smoothstep(.72,1,damp)*(1-smoothstep(.001,.02,slope))*smoothstep(-.3,.1,-mottle);
        albedo = mix(albedo*(1-.36*damp), vec3(.07,.105,.12), pool);
        albedo = mix(albedo, vec3(.74,.8,.86),p.hydro.z*(1-smoothstep(.09,.55,slope)));
    }

    uint overlay = pc.frame.overlay;
    if (overlay == 1u && planet) albedo = BIOME_SHOWN[min(biome, 13u)] * .6;
    if (overlay == 2u && planet) albedo = mix(mix(vec3(.5,.32,.12), vec3(.08,.25,.55), extra.x), vec3(.05,.4,.08), extra.y * .8) * .6;
    if (overlay == 3u) {
        // How much finer the finest material detail is than a pixel: blue where the material is too coarse for the screen,
        // green where they match, red where detail is finer than pixels and only filtered away. Hatched where the view is
        // closer than the approved distance would need.
        float v = log2(FINEST / pixel);
        vec3 c = v > 1 ? vec3(.1,.25,.9) : v < -1 ? vec3(.85,.15,.1) : vec3(.15,.7,.2);
        albedo = mix(albedo, c * .6, .85);
        if (pixel < TARGET && fract((gl_FragCoord.x + gl_FragCoord.y) / 12) < .5) albedo *= .4;
    }

    float light = max(dot(n, p.sun), 0);
    // The globe's own shadow, so bumps on the night side stay dark.
    vec3 sunny, sky, high;
    bool airy = light_at(from_camera, sunny, sky, high);
    if (!airy) light *= smoothstep(-0.02, 0.03, dot(up, p.sun)), sunny = vec3(1, 0.98, 0.95), sky = vec3(0.0006);
    // Little comes from the sky without air: light thrown back by the ground around, and stars.
    vec3 around = sky * (0.5 + 0.5 * dot(n, up)) + 0.06 * sunny * max(dot(up, p.sun), 0) * (0.5 + 0.5 * slope);
    if (light > 0 && p.radius == pc.frame.map_radius) light *= over_mountains(up, height, pixel);
    vec2 open = past_things(from_camera, up, p.sun, pixel, -1);
    if (far < 400) open *= vec2(light > 0 ? past_ship(from_camera, up, pixel) : 1, under_ship(from_camera));
    if (far < 70) open = min(open, past_stones(from_camera, up, p.sun, pixel));
    light *= open.x;
    around *= open.y;
    vec3 left, air = through_air(from_camera / far, far, far < 5000 ? 5 : far < 50000 ? 9 : 14, left);
    color = vec4(albedo * (light * sunny + around) * left + air, 1);
}
