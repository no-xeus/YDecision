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
layout(location = 0) out vec4 color;

float h21(vec2 p) { return float(flora_hash(7u, uint(int(floor(p.x)) + 65536), uint(int(floor(p.y)) + 65536), 3u) & 0xffffu) / 65535.0; }

// Leaves in a 4 x 4 grid on a card, each a pointed oval at its own angle; needles along twigs for conifers. 1 inside.
float leaves(vec2 uv, uint species) {
    if (species == 1u) {
        float side = uv.y - .5 - .055 * sin(uv.x * 6);
        float twig = abs(side);
        // Swept side shoots with varying length, ragged needle clusters.
        float along = (uv.x - twig * (.39 + .1*sin(uv.x*9))) * 13 + step(0,side)*.47;
        float reach = (.26 + .21*h21(vec2(along,sign(side)))) * (1 - uv.x*.68);
        float width = (.24 + .22*h21(uv*vec2(57,85))) * (1 - .7*twig/reach);
        return twig < .018 || (twig < reach && abs(fract(along)-.5) < width) ? 1 : 0;
    }
    float inside = 0;
    vec2 g = uv * 4;
    vec2 cell = floor(g);
    for (int j = -1; j <= 1; ++j)
        for (int i = -1; i <= 1; ++i) {
            vec2 c = cell + vec2(i, j);
            float r = h21(c), a = r * 6.2832;
            vec2 at = c + .5 + (vec2(h21(c + 17.3), h21(c + 31.7)) - .5) * .6;
            vec2 d = g - at;
            d = vec2(cos(a) * d.x + sin(a) * d.y, -sin(a) * d.x + cos(a) * d.y);
            float len = species == 2u ? .35 : .55, wid = species == 2u ? .16 : .26;
            float t = d.x / len;
            if (abs(t) < 1 && abs(d.y) < wid * (1 - t * t)) inside = 1;
        }
    // Fewer towards the edge of the card, so cards do not show their squares.
    float edge = length(uv - .5) * 2;
    return edge < .95 - .2 * h21(uv * 9) ? inside : 0;
}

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
    if (m == 2u && leaves(card.xy, species) < .5) discard;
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
    vec3 sunny, sky, high;
    light_at(from_camera, sunny, sky, high);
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
    vec3 left, air = through_air(from_camera / far, far, far < 5000 ? 5 : 9, left);
    color = vec4(base * (shine + around) * left + air, 1);
}
