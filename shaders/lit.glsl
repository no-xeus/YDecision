// The light at a place on the scanned head, the same for skin, eyes and hair: in the world or in the studio.
// Needs common, light, sets, air, relief, clouds, ship and probe.
bool studio() { return pc.suit.mode != 0 && pc.suit.mode != 9; }
struct Around {
    vec3 sun, key;                  // where the lamp or the sun is, and its light
    vec3 sky, ground;
    float open;                     // share of the sky past things
    float in_open;                  // the same inside the ship
    float lit;                      // share of the key past everything but the head
};
Around around(vec3 at, vec3 n, float pixel) {
    Around a;
    a.sun = studio() ? pc.suit.sun : pc.sun.xyz;
    a.open = a.in_open = a.lit = 1;
    if (studio()) {
        a.key = pc.suit.key;
        a.sky = a.ground = vec3(0);
        return a;
    }
    vec3 high, up = pc.ground.xyz;
    if (!light_at(at, a.key, a.sky, high)) a.key = vec3(1, 0.98, 0.95) * pc.ground.w, a.sky = vec3(0.0006);
    a.ground = 0.14 * vec3(1, 0.9, 0.8) * a.key * max(dot(up, a.sun), 0);
    vec2 past = past_things(at, n, a.sun, pixel, pc.suit.self);
    a.open = past.y;
    a.in_open = in_ship(at, n).w;
    a.lit = past.x;
    if (a.lit > 0 && pc.ship_at.w != 0) a.lit *= past_map(ship_tex, 2048, pc.ship.middle, pc.ship.across, pc.ship.along, pc.ship.sun, pc.ship.reach, at, n);
    if (a.lit > 0) a.lit *= past_props(at, n);
    if (a.lit > 0) a.lit *= over_mountains(normalize(at - pc.frame.map_centre), dot(at, up) + pc.frame.map_high, pixel);
    return a;
}
vec3 dull_light(Around a, vec3 at, vec3 n) {
    if (studio()) return environment(n, 6);
    float u = dot(n, pc.ground.xyz);
    return (a.sky * (.5 + .5 * u) + a.ground * (.5 - .5 * u)) * a.in_open * a.open + in_ship(at, n).rgb;
}
vec3 mirrored(Around a, vec3 at, vec3 r, float rough) {
    if (studio()) {
        float level = clamp(rough * 5, 0, 5);
        return mix(environment(r, int(level)), environment(r, min(5, int(level) + 1)), fract(level));
    }
    float u = dot(r, pc.ground.xyz), blur = .05 + rough * .6;
    vec3 seen = mix(a.ground * 1.3, a.sky * mix(1.6, .85, max(u, 0)), smoothstep(-blur, blur, u)) * a.in_open * a.open;
    return a.in_open < 1 ? seen + in_ship(at, r).rgb * .8 : seen;
}
// What head and clothes hide, from the finer map.
float past_head(vec3 at, vec3 n) {
    return past_map(head_tex, 2048, pc.portrait.middle, pc.suit.across, pc.suit.along, pc.suit.sun, pc.portrait.reach, at, n);
}
// How far the light has come through the head to get here, metres.
float through_head(vec3 at) {
    vec3 d = at - pc.portrait.middle;
    vec2 q = vec2(dot(d, pc.suit.across), dot(d, pc.suit.along)) / pc.portrait.reach * .5 + .5;
    float own = .5 + .5 * dot(d, pc.suit.sun) / pc.portrait.reach;
    vec4 g = textureGather(head_tex, q);
    return max(dot(g, vec4(.25)) - own, 0) * 2 * pc.portrait.reach;
}
// Light on its way through the hair: the further behind the first hair, the less. `takes` is that for a metre of it.
vec3 past_hair(vec3 at, vec3 takes, float most) {
    vec3 d = at - pc.portrait.middle;
    vec2 q = vec2(dot(d, pc.suit.across), dot(d, pc.suit.along)) / pc.portrait.reach;
    if (any(greaterThan(abs(q), vec2(.985)))) return vec3(1);
    float own = .5 + .5 * dot(d, pc.suit.sun) / pc.portrait.reach;
    float turn_ = 6.2832 * fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(.06711056, .00583715))));
    vec3 sum = vec3(0);
    for (int i = 0; i < 12; ++i) {
        float r = sqrt((i + .5) / 12) * 7, a = i * 2.399963 + turn_;
        vec4 g = textureGather(hair_tex, q * .5 + .5 + r * vec2(cos(a), sin(a)) / 1024);
        vec4 behind = clamp((g - own) * 2 * pc.portrait.reach - .0007, 0, most) * vec4(greaterThan(g, vec4(0)));
        for (int k = 0; k < 4; ++k) sum += exp(-takes * behind[k]);
    }
    return sum / 48;
}
float brdf(float rough, float nh, float nv, float nl) {          // GGX without its Fresnel share, scaled by pi
    float a2 = max(pow(rough, 4), 1e-5), d = nh * nh * (a2 - 1) + 1;
    float g = nl * sqrt(nv * nv * (1 - a2) + a2) + nv * sqrt(nl * nl * (1 - a2) + a2);
    return a2 * nl / (2 * max(g, 1e-5) * d * d);
}
// Share of the surroundings a surface throws back (Karis).
vec2 split(float rough, float nv) {
    vec4 r = rough * vec4(-1, -.0275, -.572, .022) + vec4(1, .0425, 1.04, -.04);
    float a = min(r.x * r.x, exp2(-9.28 * nv)) * r.x + r.y;
    return vec2(-1.04, 1.04) * a + r.zw;
}
float seen_in(float open, float nv, float rough) { return clamp(pow(nv + open, exp2(-16 * rough - 1)) - 1 + open, 0, 1); }
