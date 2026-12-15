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
layout(location = 1) centroid in vec3 local;
layout(location = 2) centroid in float open;
layout(location = 3) flat in vec3 axis;
layout(location = 4) flat in vec4 turn_out;
layout(location = 0) out vec4 color;
void main() {
    float far = length(from_camera), pixel = far * pc.up.w * 2 / pc.back.w;
    vec3 v = -from_camera / far;
    Around a = around(from_camera, turn(turn_out, normalize(local)), pixel);
    vec3 view = turn_back(turn_out, v), sun = turn_back(turn_out, a.sun);
    float ball = pc.portrait.ball[0].w, iris = pc.portrait.ball[1].w, R = iris * 1.32, rim = iris * 1.08;
    float m = sqrt(ball * ball - rim * rim) - sqrt(R * R - rim * rim);
    vec3 side = normalize(cross(vec3(0, 1, 0), axis)), up = cross(axis, side);
    vec3 smooth_ = normalize(local);
    float s = length(local - axis * dot(local, axis));
    float clear = 1 - smoothstep(iris * .94, rim * 1.04, s);
    vec3 n = normalize(mix(smooth_, normalize(local - axis * m), clear));
    // Tears are not quite even.
    vec3 wet = normalize(n + (texture(puff_tex, local * 95).rgb - .5) * mix(.030, .004, clear));

    // Into the clear bulge, bent, down to the plane of the iris.
    float plane = sqrt(ball * ball - iris * iris) - iris * .06, inside = dot(local, axis);
    vec3 uvw = smooth_, hit = local;
    float depth = 0;
    vec3 in_ = refract(-view, n, 1 / 1.336);
    if (clear > 0 && dot(in_, axis) < -.05) {
        depth = max((plane - inside) / dot(in_, axis), 0);
        hit = local + in_ * depth;
    }
    vec2 p = vec2(dot(hit, side), dot(hit, up)), pe = vec2(dot(local, side), dot(local, up));
    vec2 at = mix(pe, p, clear);
    float l = length(at);
    float angle = dot(smooth_, axis) < 0 ? 3.14159 - asin(min(length(pe) / ball, 1)) : asin(min(l / ball, 1));
    vec2 uv = at / max(l, 1e-6) * angle / 1.5707963 * .5;
    uv = vec2(.5 + uv.x, .5 - uv.y);
    vec4 paint = texture(eye_color, uv);
    paint.rgb *= mix(vec3(.74, .70, .66), vec3(.62, .60, .58), clear);      // as the neighbouring skin: no white of an eye is white
    float is_iris = 1 - smoothstep(iris * .97, iris * 1.06, l);

    vec3 wn = turn(turn_out, wet), round_ = turn(turn_out, smooth_);
    float nl = dot(smooth_, sun);
    float head = past_head(from_camera, round_);
    vec3 key = a.key * a.lit * head * past_hair(from_camera, vec3(90), .01);
    // The white lets light in and spreads it; the iris is a bowl that gathers it on the side away from the lamp.
    vec3 white = key * paint.rgb * vec3(max((nl + .35) / 1.35, 0), max((nl + .22) / 1.22, 0), max((nl + .16) / 1.16, 0));
    vec2 g = vec2(dFdx(paint.a), dFdy(paint.a));
    vec3 into = refract(-sun, axis, 1 / 1.336);
    float gather = 1 + 1.5 * clamp(dot(at / iris, vec2(dot(into, side), dot(into, up))) * 1.2, -.45, .8);
    float bump = clamp(1 + (g.x * dot(a.sun, pc.right.xyz) - g.y * dot(a.sun, pc.up.xyz)) * 2.0, .5, 1.6);
    vec3 bowl = key * paint.rgb * max(dot(axis, sun) * .85 + .15, 0) * gather * bump * 1.25;
    float shade = open * smoothstep(0, .55, open + .12);
    vec3 dim = dull_light(a, from_camera, round_);
    vec3 result = mix(white, bowl, is_iris) + paint.rgb * dim * mix(vec3(shade), pow(vec3(shade), vec3(.7, .95, 1.05)), .7) * mix(1., 1.25, is_iris);

    // The film of tears: sharp on the bulge, a little less so on the white.
    float rough = mix(.16, .055, clear);
    vec3 h = normalize(v + a.sun);
    float nv = max(dot(wn, v), 1e-3), nh = max(dot(wn, h), 0), nl2 = max(dot(wn, a.sun), 0), f = .025 + .975 * pow(1 - max(dot(v, h), 0), 5);
    vec3 spec = key * min(brdf(rough + .02, nh, nv, nl2), 120) * f;
    vec3 r = reflect(-v, wn);
    vec2 k = split(rough, nv);
    // Lids and lashes stand before most of what the eye could mirror.
    float seen = smoothstep(.10, .70, open) * mix(.75, 1., smoothstep(-.3, .3, dot(turn_back(turn_out, r), vec3(0, 0, 1))));
    vec3 mirror = mirrored(a, from_camera, r, rough) * (.025 * k.x + k.y) * seen;
    result += spec + mirror;

    int mode = pc.suit.mode;
    if (mode == 4) result = turn_back(pc.suit.rot, wn) * .5 + .5;
    if (mode == 5) result = vec3(rough);
    if (mode == 6) result = paint.rgb;
    if (mode == 7) result = vec3(head);
    if (mode == 8) result = paint.rgb * dim * shade + mirror;
    if (mode == 3) result = vec3(.05, .12, .14);
    vec3 left = vec3(1), air = !studio() && far > 30 ? through_air(-v, far, 4, left) : vec3(0);
    color = vec4(result * left + air, 1);
}
