#version 460
#extension GL_GOOGLE_include_directive : require
// Plants lit as the ground is: sun past the mountains, light of the sky, the air between. Leaves let some sun through.
#include "common.glsl"
#include "light.glsl"
#include "sets.glsl"
#include "air.glsl"
#include "relief.glsl"
#include "clouds.glsl"
#include "flora_hash.h"

layout(location = 0) in vec3 from_camera;
layout(location = 1) in vec3 normal;
layout(location = 2) in vec3 albedo;
layout(location = 3) in vec3 card;
layout(location = 4) flat in uint mode;
layout(location = 5) in vec3 up_in;
layout(location = 6) in vec3 incident;
layout(location = 7) in vec3 ambient;
layout(location = 8) in vec3 extinction;
layout(location = 9) in vec3 inscatter;
layout(location = 0) out vec4 color;

#include "leaves.glsl"

// Continuous, elongated grain on close bark.
float grain(vec2 p) {
    vec2 i = floor(p), f = smoothstep(vec2(0),vec2(1),fract(p));
    return mix(mix(h21(i),h21(i+vec2(1,0)),f.x),
               mix(h21(i+vec2(0,1)),h21(i+vec2(1)),f.x),f.y);
}

void main() {
    uint m = mode & 15u, species = (mode >> 4) & 15u;
    if (m == 2u && leafCoverage(card.xy, species, false) < .5) discard;
    vec3 pigment = albedo;
    if (m == 6u) {
        vec4 sample_ = texture(grass_tex,card.xy);
        if (sample_.a < .38) discard;
        pigment *= sample_.rgb/sample_.a;
    }
    float variation = 1.;
    if (m == 3u) {
        float taper = species == 1u ? .29*(1.-abs(dot(up_in,normalize(from_camera)))) : 0.;
        variation = crownLight(card.xy,taper,float(mode>>8));
        if (variation == 0.) discard;
    }
    if (m == 5u) {
        variation = frondLight(card.xy);
        if (variation == 0.) discard;
    }
    vec3 n = normalize(normal);
    if (m == 6u) {
        // Keep both sides of each tuft lit from the sky hemisphere.
        n = normalize(n + up_in*max(.0,.45-dot(n,up_in)));
    } else if (!gl_FrontFacing && m != 2u && m != 3u && m != 4u) n = -n;
    vec3 sun = pc.sun.xyz, up = normalize(up_in);
    float far = length(from_camera);
    float pixel = far * 2 * pc.up.w / pc.back.w;
    float facing = dot(n, sun);
    // Through a leaf or blade some of the sun comes, and both sides of a card are lit.
    bool thin = m == 0u || m == 2u || m == 3u || m == 5u || m == 6u;
    float light = thin ? max(abs(facing), 0) * (facing > 0 ? 1 : .55) : max(facing, 0);
    float ao = card.z;
    vec3 sunny = incident, sky = ambient, left = extinction, air = inscatter;
    if (m < 2u || m == 5u || far < (m == 6u ? 3. : 24.)) {
        vec3 high;
        if (!light_at(from_camera, sunny, sky, high)) sunny = sky = vec3(0);
        air = through_air(from_camera / far, far, 5, left);
    }
    vec3 centre = pc.frame.map_centre, place = from_camera - centre;
    float height = length(place) - pc.frame.map_radius;
    if (light > 0) light *= over_mountains(normalize(place), height, pixel);
    vec3 base = pigment * variation;
    if (m == 1u) {
        vec2 p = card.xy*vec2(62.,9.);
        p.x += 1.85*grain(p*.32);
        float ridge = grain(p);
        float fleck = grain(p*vec2(4.,6.));
        base *= (.43+.77*smoothstep(.15,.55,ridge+.21*fleck))*(.71+.52*fleck);
        base *= 1.-.26*clamp(pc.frame.weather.y*.5,0.,1.);
    }
    vec3 around = sky * (.55 + .45 * dot(n, up)) * ao;
    vec3 shine = sunny * light * (.35 + .65 * ao) * (thin && facing < 0 ? vec3(.9, 1.1, .6) : vec3(1));
    color = vec4(base * (shine + around) * left + air, 1);
}
