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

// Outline of a whole tree seen from the side (mode 3) or from above (mode 4).
float outline(vec2 uv, uint species, bool above) {
    float rough = h21(uv * 14) * .18 + h21(uv * 37) * .1;
    if (above) return length(uv - .5) * 2 < .9 - rough ? 1 : 0;
    float x = abs(uv.x - .5) * 2, y = uv.y;
    if (species == 1u) return (x < .04 && y < .3) || (y > .15 && x < (1.02 - y) * 1.05 - rough * .6) ? 1 : 0;
    if (species == 2u) return (x < .05 && y < .8) || (y > .74 && y < .97 && x < 1 - rough - pow(abs(y - .86) * 8, 2) * .2) ? 1 : 0;
    float low = species == 3u ? .0 : .28, mid = species == 3u ? .45 : .66, r = species == 3u ? .5 : .36;
    float e = length(vec2(x * .9, (y - mid) / r));
    return (x < .045 && y < mid && species != 3u) || (y > low && e < 1 - rough) ? 1 : 0;
}

void main() {
    uint m = mode & 15u, species = mode >> 4;
    if (m == 2u && leafCoverage(card.xy, species, false) < .5) discard;
    if ((m == 3u || m == 4u) && outline(card.xy, species, m == 4u) < .5) discard;
    vec3 n = normalize(normal);
    if (!gl_FrontFacing && m != 2u) n = -n;
    vec3 sun = pc.sun.xyz, up = normalize(up_in);
    float far = length(from_camera);
    float pixel = far * 2 * pc.up.w / pc.back.w;
    float facing = dot(n, sun);
    // Through a leaf or blade some of the sun comes, and both sides of a card are lit.
    bool thin = m == 0u || m == 2u || m >= 3u;
    float light = thin ? max(abs(facing), 0) * (facing > 0 ? 1 : .55) : max(facing, 0);
    float ao = card.z;
    vec3 sunny = incident, sky = ambient, left = extinction, air = inscatter;
    if (m < 2u || far < 24.) {
        vec3 high;
        if (!light_at(from_camera, sunny, sky, high)) sunny = sky = vec3(0);
        air = through_air(from_camera / far, far, 5, left);
    }
    vec3 centre = pc.frame.map_centre, place = from_camera - centre;
    float height = length(place) - pc.frame.map_radius;
    if (light > 0) light *= over_mountains(normalize(place), height, pixel);
    vec3 base = albedo;
    if (m == 1u) {
        float groove=card.x*94.+.5*sin(card.y*15.)+.22*sin(card.y*35.);
        float ridge=pow(abs(sin(groove)),.4);
        base*=mix(.54,1.12,ridge)*(.81+.33*h21(card.xy*vec2(330,32)));
    }
    vec3 around = sky * (.55 + .45 * dot(n, up)) * ao;
    vec3 shine = sunny * light * (.35 + .65 * ao) * (thin && facing < 0 ? vec3(.9, 1.1, .6) : vec3(1));
    color = vec4(base * (shine + around) * left + air, 1);
}
