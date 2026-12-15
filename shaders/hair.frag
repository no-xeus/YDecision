#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
#include "light.glsl"
#include "sets.glsl"
#include "air.glsl"
#include "relief.glsl"
#include "clouds.glsl"
#include "ship.glsl"
#include "probe.glsl"
#include "lit.glsl"
layout(location = 0) in vec3 from_camera;
layout(location = 1) in vec3 along_in;
layout(location = 2) in vec3 skin_in;
layout(location = 3) in vec4 stuff;
layout(location = 4) flat in uint seed;
layout(location = 5) flat in uint kind;
layout(location = 0) out vec4 color;
float bell(float x, float w) { return exp(-.5 * x * x / (w * w)) / (2.5066 * w); }
// Light through and off a hair (after Marschner and Karis): off its scales, through it, and back from its far side.
vec3 fibre(vec3 l, vec3 v, vec3 t, vec3 takes, float rough, float back) {
    float st = clamp(dot(t, l), -1, 1), sv = clamp(dot(t, v), -1, 1), ct = sqrt(1 - st * st), cv = sqrt(1 - sv * sv);
    vec3 lp = l - t * st, vp = v - t * sv;
    float cp = dot(lp, vp) / max(sqrt(dot(lp, lp) * dot(vp, vp)), 1e-4), half_ = sqrt(clamp(.5 + .5 * cp, 0, 1));
    float tilt = .06, w = rough, s = st + sv;
    float cd = sqrt(clamp(.5 + .5 * (ct * cv - st * sv * -1), .05, 1));
    float n = 1.19 / cd + .36 * cd;
    float fr = .046 + .954 * pow(1 - clamp(half_ * cd, 0, 1), 5);
    float R = .25 * half_ * bell(s + tilt * 2, w) * fr;
    float h = half_ * (1 + (1 / n) * (.6 - .8 * cp));
    float ftt = pow(1 - fr, 2);
    vec3 tt = exp(-takes * sqrt(max(1 - h * h / (n * n), 0)) / cd * 2.0) * ftt * exp(-3.65 * cp - 3.98) * bell(s - tilt, w * .5) * back;
    float g = .046 + .954 * pow(1 - cd * .5, 5);
    vec3 trt = exp(-takes * 2.6 / cd) * (1 - g) * (1 - g) * g * 3.2 * exp(17 * cp - 16.78) * bell(s - tilt * 2.2, w * 1.9);
    return (vec3(R) + tt + trt) * ct * 3.14159;
}
void main() {
    float far = length(from_camera), pixel = far * pc.up.w * 2 / pc.back.w;
    vec3 v = -from_camera / far, t = normalize(along_in), skin = normalize(skin_in);
    vec4 own = vec4(seed & 255u, seed >> 8 & 255u, seed >> 16 & 255u, seed >> 24) / 255;
    // Each hair has its own colour; tips are lighter than roots; a few went grey.
    vec3 takes = pc.portrait.hair * exp2((own.x - .5) * 1.1) * mix(1.15, .82, stuff.x);
    if (kind == 3) takes = vec3(.10, .16, .26);
    if (kind == 4) takes = vec3(3.2, 4, 5);
    if (kind == 1 || kind == 2) takes *= 1.15;
    // Scales stand a little askew, differently along it.
    vec3 n = normalize(cross(cross(t, v), t));
    t = normalize(t + n * (own.y - .5) * .16 + skin * (own.z - .5) * .08);
    Around a = around(from_camera, skin, pixel);
    float head = past_head(from_camera, skin * .5 + a.sun * .6);
    vec3 crowd = past_hair(from_camera, vec3(150, 190, 235) * clamp(dot(pc.portrait.hair, vec3(.33)) * .8, .4, 1.2), .05);
    if (kind != 0) crowd = max(crowd, vec3(.35));
    vec3 key = a.key * a.lit * head;
    float open = kind == 0 ? stuff.y : mix(.6, 1, stuff.x), rough = mix(.20, .30, own.w);
    vec3 result = key * crowd * fibre(a.sun, v, t, takes, rough, .8 * crowd.g);
    // Light thrown from hair to hair, as if off a soft surface between its side and the skin below.
    vec3 body = exp(-takes * 1.05);
    vec3 fake = normalize(mix(normalize(a.sun - t * dot(a.sun, t) + 1e-4), skin, .55));
    result += key * mix(crowd, sqrt(crowd), .4) * body * .42 * (.25 + .75 * max(dot(fake, a.sun), 0));
    // All around: from the sky on the outside, and a highlight where the surroundings are bright across it.
    vec3 outer = normalize(n * .5 + skin);
    result += dull_light(a, from_camera, outer) * body * .85 * open;
    vec3 r = normalize(reflect(-v, normalize(n + skin * .35)));
    vec3 far_ = mirrored(a, from_camera, r, .55);
    result += far_ * (vec3(.030) + exp(-takes * 2.4) * .085) * open * open;
    if (kind == 3) result *= 1.2;

    float cover = stuff.w * smoothstep(1.02, .72, abs(stuff.z) * mix(1, .9, stuff.w));
    cover *= kind == 0 ? 1.12 : 1;
    if (kind == 3) cover *= .45;
    // Which samples of the pixel it fills differs from hair to hair. If all took the same ones, a thousand thin hairs
    // would still let the background through.
    uint dice = seed ^ uint(gl_FragCoord.x) * 1973u ^ uint(gl_FragCoord.y) * 9277u;
    dice = (dice ^ dice >> 15) * 0x2C1B3C6Du, dice = (dice ^ dice >> 12) * 0x297A2D39u, dice ^= dice >> 15;
    const int n_ = 4;   // Renderer::SAMPLES
    int filled = int(clamp(cover, 0, 1) * n_ + (dice & 65535u) / 65536.);
    int mode = pc.suit.mode;
    if (mode == 3) result = vec3(.30, .26, .10), cover = 1;
    if (mode == 4) result = turn_back(pc.suit.rot, n) * .5 + .5;
    if (mode == 5) result = vec3(rough);
    if (mode == 6) result = body;
    if (mode == 7) result = crowd * head;
    vec3 left = vec3(1), air = !studio() && far > 30 ? through_air(-v, far, 4, left) : vec3(0);
    if (mode == 3) filled = n_;
    int mask = (1 << filled) - 1 << int(dice >> 16 & 7u) % n_;
    gl_SampleMask[0] = mask | mask >> n_;
    color = vec4(result * left + air, 1);
}
