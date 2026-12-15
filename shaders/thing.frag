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
layout(location = 3) flat in uint instance;
layout(location = 0) out vec4 color;

void main() {
    Thing t = pc.things.t[instance];
    vec3 n = normalize(normal_in), sun = pc.sun.xyz;
    float pixel = max(length(dFdx(from_camera)), length(dFdy(from_camera)));
    vec3 albedo = t.color;
    if (t.kind == 4) {
        color = vec4(t.color * 2, 1);
        return;
    }
    vec3 eye = normalize(from_camera);
    if (t.kind == 6) {
        // Brightest where one looks through the middle, and fading along its length.
        float core = pow(abs(dot(n, eye)), 3), tail = clamp(0.5 - local.z / t.half_size.z * 0.5, 0, 1);
        color = vec4(t.color * core * tail * tail * 2.5, 0);
        return;
    }
    if (t.kind == 5) {
        float tip = clamp((local.y - dot(local.xz,t.half_size.xz)) / t.half_size.y,0,1);
        albedo = mix(albedo*.23,albedo*1.35 + vec3(.1,.085,.025),tip);
    } else if (t.kind == 0) {
        // A frame around each face of a crate, and a groove beside it.
        vec3 edge = t.half_size - abs(local), a = abs(turn_back(t.rot, n));
        float e = a.x > 0.5 ? min(edge.y, edge.z) : a.y > 0.5 ? min(edge.x, edge.z) : min(edge.x, edge.y);
        float w = min(t.half_size.x, min(t.half_size.y, t.half_size.z)) * 0.2;
        float panel = smoothstep(-pixel, pixel, e - w), groove = panel * smoothstep(w * 1.2 + pixel, w * 1.2 - pixel, e);
        albedo = mix(albedo * 1.15, albedo * 0.7, panel) * (1 - 0.6 * groove);
    } else if (t.kind == 1) {
        // Two colours, so one sees it roll.
        vec3 s = local;
        float m = min(min(abs(s.x), abs(s.y)), abs(s.z));
        float flip = sign(s.x * s.y * s.z) * smoothstep(0, pixel * 1.5, m);
        albedo *= 0.75 + 0.35 * flip;
    }
    vec3 up = normalize(pc.ground.xyz);
    vec2 open = past_things(from_camera, n, sun, pixel, int(instance)) * vec2(past_ship(from_camera, n, pixel), under_ship(from_camera));
    float day = pc.ground.w;                         // none behind the planet
    float light = max(dot(n, sun), 0) * open.x * day;
    // From below comes what the lit ground throws back.
    vec3 sunny, sky, high;
    if (!light_at(from_camera, sunny, sky, high)) sunny = vec3(1, 0.98, 0.95) * day, sky = vec3(0.03 * day + 0.0006);
    else light = max(dot(n, sun), 0) * open.x;
    if (t.kind == 5) light = max(light, .45 * abs(dot(n,sun)) * open.x * day);
    vec3 around = (sky * (0.5 + 0.5 * dot(n, up)) + 0.14 * vec3(1, 0.9, 0.8) * sunny * (0.5 - 0.5 * dot(n, up)) * max(dot(up, sun), 0)) * open.y;
    vec3 middle = normalize(pc.frame.map_centre);
    float dist = length(from_camera), above = pc.frame.map_high;
    float slope = dist > 0 ? -dot(from_camera / dist, middle) : 0, r = pc.frame.map_radius + above;
    above += dist * (2 * r * slope + dist) / (sqrt(r * r + dist * (2 * r * slope + dist)) + r);
    if (light > 0) light *= over_mountains(normalize(from_camera - pc.frame.map_centre), above, dist * pc.up.w * 2 / pc.back.w);
    vec4 lamps = in_ship(from_camera, n);
    around *= lamps.w;
    if (pc.frame.surface == 3u && (t.kind == 3 || t.kind == 0)) {
        vec4 r = pc.frame.site_right, f = pc.frame.site_forward;
        vec3 u = cross(r.xyz,f.xyz);
        vec3 p = vec3(dot(r.xyz,from_camera)+r.w, dot(u,from_camera)+pc.frame.site_height+1.7,
                      dot(f.xyz,from_camera)+f.w);
        bool house = p.x < 0;
        vec3 room = p - (house ? vec3(-20,1.82,10) : vec3(20,2.64,10));
        float ceiling = house ? 3.3 : 5.2;
        if (abs(room.x)<(house?4.99:6.49) && abs(room.z)<5 && room.y>=-.01 && room.y<ceiling) {
            vec3 normal = vec3(dot(n,r.xyz),dot(n,u),dot(n,f.xyz));
            for (int j=0;j<3;++j) {
                vec3 delta = vec3(0,ceiling-.2,-5+2*j)-room;
                float falloff = 1/(2+dot(delta,delta));
                around += vec3(1,.79,.51)*falloff*(.63+3.8*max(dot(normal,delta)*sqrt(falloff),0));
            }
        }
        // Filter the grain and cladding joints as they approach a pixel.
        float grain = float(hash(ivec3(floor(local*80))) & 255u)/255. - .5;
        albedo *= 1 + .26*grain*(1-smoothstep(.008,.04,pixel));
        vec3 face = abs(turn_back(t.rot,n));
        if (face.y < .1 && t.half_size.y > 1.) {
            float s = face.x>.5 ? local.z : local.x;
            float joint = house && room.y>0 ? local.y/.23 : s/.34;
            float aa = max(pixel*4,.001);
            float line = 1-smoothstep(.026-aa,.026+aa,abs(fract(joint)-.5));
            albedo *= (1-.36*line*min(1.,.04/aa))*(.62+.38*smoothstep(0.,.85,local.y+t.half_size.y));
        }
        if (face.y>.9 && t.half_size.y<.2 && t.half_size.x>=1.49 && t.half_size.z>3. &&
            p.z<3 && abs(room.x)<3.6 && p.y<3.) {
            float edge = t.half_size.x-abs(local.x);
            if (edge<.16) albedo = vec3(.71,.34,.036);
            albedo *= .82+.18*smoothstep(0.,.075,abs(fract(local.z*3.)-.5));
        }
    }
    float far = length(from_camera);
    vec3 left = vec3(1), air = far > 30 ? through_air(eye, far, 4, left) : vec3(0);
    color = vec4(albedo * (lamps.rgb + light * sunny + around) * left + air, 1);
}
