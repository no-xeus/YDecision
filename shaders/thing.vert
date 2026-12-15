#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
#include "light.glsl"

layout(location = 0) out vec3 from_camera;
layout(location = 1) out vec3 normal;
layout(location = 2) out vec3 local;        // on the shape before it is turned, in metres
layout(location = 3) flat out uint instance;

const int AROUND = 48, DOWN = 24;           // squares on a ball; a box uses the first 6

void main() {
    Thing t = pc.things.t[gl_InstanceIndex];
    int quad = gl_VertexIndex / 6;
    vec2 c = vec2[6](vec2(0, 0), vec2(1, 0), vec2(1, 1), vec2(0, 0), vec2(1, 1), vec2(0, 1))[gl_VertexIndex % 6];
    vec3 n;
    if (t.kind == 5) {
        // Four drills per patch, ten plants per drill, five tapered leaves per plant.
        int plant = quad / 5;
        float id = t.seed * 41 + plant;
        vec3 r = fract(vec3(id) * vec3(.1031,.11369,.13787));
        r += dot(r,r.yzx + 19.19);
        r = fract((r.xxy + r.yzz) * r.zyx);
        vec2 root = vec2(float(plant / 10) * .5 - .75, float(plant % 10) * .2 - .9)
                  + (r.xy - .5) * vec2(.09,.16);
        float a = r.x * 6.283 + (quad % 5) * 2.4;
        vec3 outwards = vec3(cos(a),0,sin(a));
        vec3 across = vec3(outwards.z,0,-outwards.x);
        float h = c.y, tier = float(quad % 5) / 4;
        vec3 base = vec3(root.x, dot(root,t.half_size.xz) - .13, root.y);
        vec3 stem = vec3(.06,t.half_size.y * (.72 + .34*r.z) * (1.15 - .39*tier),0)
                  + outwards * (.045 + tier*.25);
        n = normalize(cross(across,stem));
        if (dot(n,turn_back(t.rot,t.pos)) > 0) across = -across, n = -n;
        local = base + stem*h + across*(c.x-.5)*mix(.12,.009,h);
        n = normalize(n + vec3(0,.63,0));
    } else if (t.kind != 1 && t.kind != 6) {
        float side = (quad & 1) == 0 ? 1 : -1;
        vec3 f = vec3(0), a = vec3(0);
        f[quad / 2] = side;
        a[(quad / 2 + 1) % 3] = 1;
        n = f;
        local = quad < 6 ? (f + a * (c.x * 2 - 1) + cross(f, a) * (c.y * 2 - 1)) * t.half_size : vec3(0);
    } else {
        vec2 q = (vec2(quad % AROUND, quad / AROUND) + c) / vec2(AROUND, DOWN) * vec2(6.28318530718, 3.14159265359);
        n = vec3(cos(q.x) * sin(q.y), -cos(q.y), -sin(q.x) * sin(q.y));
        local = n * (t.kind == 6 ? t.half_size : t.half_size.xxx);
    }
    normal = turn(t.rot, n);
    from_camera = t.pos + turn(t.rot, local);
    instance = gl_InstanceIndex;
    gl_Position = pc.clip * vec4(from_camera, 1);
    if (t.seed < 0) gl_Position = in_hand(gl_Position, 1);
}
