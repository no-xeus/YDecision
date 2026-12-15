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
layout(location = 0) centroid in vec3 from_camera;
layout(location = 1) centroid in vec3 normal_in;
layout(location = 2) centroid in vec3 tangent_in;
layout(location = 3) centroid in vec2 uv;
layout(location = 4) centroid in vec4 stuff_in;
layout(location = 5) centroid in float under;
layout(location = 6) flat in uint back;
layout(location = 0) out vec4 color;

// Light of one direction on a surface that spreads it inside: a bell on the sphere, as wide as the light travels
// against how the surface bends there (after Pettineo and Hill).
float spread_light(float nl, float wide) {
    float l = 1 / max(wide * wide, 4e-4), e = exp(-l), e2 = e * e, rl = 1 / l;
    float scale = 1 + 2 * e2 - rl, bias = (e - e2) * rl - e2, x = sqrt(max(1 - scale, 1e-6));
    float x0 = .36 * nl, x1 = x / 1.44, n = x0 + x1;
    return max(scale * (abs(x0) <= x1 ? n * n / x : clamp(nl, 0, 1)) + bias, 0);
}
void main() {
    float far = length(from_camera), pixel = far * pc.up.w * 2 / pc.back.w;
    vec3 v = -from_camera / far, round_ = normalize(normal_in), t = normalize(tangent_in - round_ * dot(tangent_in, round_)), b = cross(round_, t);
    if (!gl_FrontFacing) round_ = -round_;
    vec3 paint, stuff;
    vec2 tilt;
    if (back == 0) paint = texture(face_color, uv).rgb, tilt = texture(face_normal, uv).xy * 2 - 1, stuff = texture(face_stuff, uv).rgb;
    else paint = texture(back_color, uv).rgb, tilt = texture(back_normal, uv).xy * 2 - 1, stuff = texture(back_stuff, uv).rgb;
    float lip = stuff.b, hairy = stuff_in.w;
    tilt *= mix(.62, .80, lip);
    vec3 n = normalize(t * tilt.x + b * tilt.y + round_ * sqrt(max(1 - dot(tilt, tilt), .05)));
    // Between the pores, finer than the picture: cells some tenths of a millimetre wide.
    vec2 q = uv * (back == 0 ? 360 : 150);
    float fine = smoothstep(.00012, .00004, pixel);
    if (fine > 0) {
        vec2 g = vec2(texture(puff_tex, vec3(q, .31)).g - texture(puff_tex, vec3(q + vec2(.012, 0), .31)).g,
                      texture(puff_tex, vec3(q, .31)).g - texture(puff_tex, vec3(q + vec2(0, .012), .31)).g);
        n = normalize(n + (t * g.x + b * g.y) * .5 * fine);
    }
    vec3 albedo = paint * mix(1, .90, lip);
    float rough = stuff.r;
    // Shorn hair and its roots darken the skin below what stands on it.
    albedo *= mix(vec3(1), vec3(.40, .33, .28), hairy * .80);
    rough = mix(rough, .62, hairy);
    // Highlights that bend away within a pixel widen instead of glittering.
    vec3 nx = dFdx(n), ny = dFdy(n);
    rough = pow(clamp(pow(rough, 4) + min(.30 * (dot(nx, nx) + dot(ny, ny)), .12), 0, 1), .25);

    Around a = around(from_camera, round_, pixel);
    float open = stuff_in.x * (1 - .72 * under), cavity = stuff.g;
    float head = past_head(from_camera, round_), nlr = dot(round_, a.sun);
    vec3 hair = past_hair(from_camera + round_ * .0004, vec3(95, 120, 145), .03);
    vec3 key = a.key * a.lit;
    // Red travels furthest, so the finest bumps lose their red shade first.
    vec3 nr = normalize(mix(n, round_, .86)), ng = normalize(mix(n, round_, .55)), nb = normalize(mix(n, round_, .28));
    float bent = stuff_in.z * 250;
    vec3 reach = clamp(vec3(.0040, .0017, .0009) * max(bent, 9), 0, .75);
    vec3 dull = vec3(spread_light(dot(nr, a.sun), reach.r), spread_light(dot(ng, a.sun), reach.g), spread_light(dot(nb, a.sun), reach.b));
    // The edge of a shadow is red for the same reason. On the far side of a nose the map alone would cut it off.
    float soft = smoothstep(-.30, .10, nlr);
    vec3 past = mix(vec3(head), pow(vec3(head), vec3(.50, .85, 1)), soft);
    past = mix(past, max(past, vec3(.6, .25, .12) * (1 - smoothstep(0, .12, abs(nlr + .02)))), .5);
    vec3 result = key * albedo * dull * past * hair;
    // Ears and the wings of the nose glow with the light behind them.
    float thin = max(stuff_in.y * .05, through_head(from_camera - round_ * .0006));
    vec3 through = exp(-thin * vec3(130, 420, 700)) * smoothstep(.016, .004, thin) * clamp(dot(-round_, a.sun) * .8 + .25, 0, 1);
    result += key * through * vec3(1, .42, .28) * albedo * .6 * hair;

    // Oil on the skin: a broad highlight and a narrow one.
    vec3 h = normalize(v + a.sun);
    float nv = max(dot(n, v), 1e-3), nl = max(dot(n, a.sun), 0), nh = max(dot(n, h), 0), vh = max(dot(v, h), 0);
    float f0 = mix(.028, .034, lip), f = f0 + (1 - f0) * pow(1 - vh, 5);
    float gloss = .82 * brdf(rough, nh, nv, nl) + .18 * brdf(rough * .52, nh, nv, nl);
    result += key * head * hair * gloss * f * cavity;

    // From all around, also softened; red again reaches furthest into folds.
    vec3 folds = pow(vec3(clamp(open * mix(1, cavity, .5), .02, 1)), vec3(.72, .95, 1.06));
    vec3 dim = vec3(dull_light(a, from_camera, nr).r, dull_light(a, from_camera, ng).g, dull_light(a, from_camera, nb).b);
    vec3 low = albedo * dim * folds;
    vec2 k = split(rough, nv);
    vec3 r = reflect(-v, n);
    vec3 around_ = mirrored(a, from_camera, r, rough) * (f0 * k.x + k.y) * seen_in(open, nv, rough) * cavity * clamp(1 + dot(r, round_) * 1.6, 0, 1);
    result += low + around_ * (1 - .6 * under);

    int mode = pc.suit.mode;
    if (mode == 3) result = vec3(.39, .75, .81);
    if (mode == 4) result = turn_back(pc.suit.rot, n) * .5 + .5;
    if (mode == 5) result = vec3(rough);
    if (mode == 6) result = albedo;
    if (mode == 7) result = vec3(head) * hair;
    if (mode == 8) result = low + around_;
    vec3 left = vec3(1), air = !studio() && far > 30 ? through_air(-v, far, 4, left) : vec3(0);
    color = vec4(result * left + air, 1);
}
