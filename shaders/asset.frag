#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
#include "light.glsl"
#include "sets.glsl"
#include "air.glsl"
#include "relief.glsl"
#include "clouds.glsl"
#include "ship.glsl"
#include "asset.glsl"
layout(constant_id = 0) const int OPEN = 0;   // 1: sheets, seen from both sides; 2: glazing, blended over the scene
layout(location = 0) in vec3 from_camera;
layout(location = 1) in vec3 normal_in;
layout(location = 2) in vec4 tangent_in;
layout(location = 3) in vec2 uv;
layout(location = 4) in vec2 colour;
layout(location = 5) flat in uint instance;
layout(location = 6) in vec3 asset_pos;
layout(location = 7) in vec3 asset_normal;
layout(location = 0) out vec4 color;

vec4 sample_slot(uint base, uint slot, vec2 at) {
    if (asset_frame.mode == 6u && asset_frame.preview_level >= 0) {
        // The CPU preview samples one level; this image starts at the finest level on the card.
        float level = max(float(asset_frame.preview_level) - float(asset_frame.instances.i[instance].levels), 0);
        return textureLod(asset_tex[nonuniformEXT(base + slot)], at, level);
    }
    return texture(asset_tex[nonuniformEXT(base + slot)], at);
}
float max3(vec3 v) { return max(v.x, max(v.y, v.z)); }

// The detail slot (asset/yda/detail.py): a tiling map `tile` metres across, projected along the asset's three axes and
// blended by its normal. r, g lean the normal along each plane's (u, v); b, a are roughness and albedo ratios / 2. The
// albedo's alpha is how much of it a texel takes. Returns (tilt in asset space, roughness ratio, albedo ratio).
struct Detail { vec3 tilt; float rough, albedo; };
Detail detail_at(uint base, vec3 p, vec3 nrm, float tile) {
    vec3 w = pow(abs(nrm), vec3(4)); w /= max(w.x + w.y + w.z, 1e-6);
    vec4 x = sample_slot(base, 3, p.zy / tile), y = sample_slot(base, 3, p.xz / tile), z = sample_slot(base, 3, p.xy / tile);
    vec2 tx = x.rg * 2 - 1, ty = y.rg * 2 - 1, tz = z.rg * 2 - 1;
    Detail d;
    d.tilt = w.x * vec3(0, tx.y, tx.x) + w.y * vec3(ty.x, 0, ty.y) + w.z * vec3(tz.x, tz.y, 0);
    d.rough = 2 * (w.x * x.b + w.y * y.b + w.z * z.b);
    d.albedo = 2 * (w.x * x.a + w.y * y.a + w.z * z.a);
    return d;
}

// asset/yda/preview.py render(): one sun, a two-colour sky and GGX, without shadows, in asset space; then its tone curve.
vec3 as_preview(vec3 albedo, vec3 orm, vec3 n, vec3 v, float vao) {
    const vec3 SUN = normalize(vec3(-0.45, 0.8, 0.4));
    float ao = orm.r * vao, rough = clamp(orm.g, 0.05, 1), metal = orm.b;
    vec3 h = normalize(v + SUN);
    float nl = clamp(dot(n, SUN), 1e-4, 1), nv = clamp(dot(n, v), 1e-4, 1), nh = clamp(dot(n, h), 1e-4, 1), vh = clamp(dot(v, h), 1e-4, 1);
    float a2 = pow(rough, 4), D = a2 / (3.14159265 * pow(nh * nh * (a2 - 1) + 1, 2));
    float k = (rough + 1) * (rough + 1) / 8, G = nl / (nl * (1 - k) + k) * nv / (nv * (1 - k) + k);
    vec3 F0 = 0.04 * (1 - metal) + albedo * metal, F = F0 + (1 - F0) * pow(1 - vh, 5);
    vec3 spec = D * G * F / (4 * nl * nv), diff = albedo * (1 - metal) / 3.14159265;
    vec3 sky = vec3(0.40, 0.47, 0.60) * (0.5 + 0.5 * n.y) + vec3(0.10, 0.09, 0.08) * (0.5 - 0.5 * n.y);
    vec3 col = (diff + spec) * nl * 3.2 + (diff * 3.14159265 + F0 * 0.25) * sky * ao;
    vec3 x = col * 0.9;
    return clamp(x * (2.51 * x + 0.03) / (x * (2.43 * x + 0.59) + 0.14), 0, 1);
}

void main() {
    AssetInstance a = asset_frame.instances.i[instance];
    // A LOD crossing over: the two draw complementary halves of a fine dither, so no pixel has both or neither.
    if (a.fade != 0) {
        float noise = (float(hash(ivec3(ivec2(gl_FragCoord.xy), 11)) & 1023u) + 0.5) / 1024;
        if (a.fade > 0 ? noise >= a.fade : noise < -a.fade) discard;
    }
    uint mode = asset_frame.mode;
    vec3 N = normalize(normal_in);
    if (OPEN >= 1 && !gl_FrontFacing) N = -N;
    vec3 T = normalize(tangent_in.xyz - N * dot(N, tangent_in.xyz)), B = cross(N, T) * tangent_in.w;
    vec4 albedo_w = sample_slot(a.textures, 0, uv);
    vec3 albedo = albedo_w.rgb;
    vec2 nxy = sample_slot(a.textures, 1, uv).rg * 2 - 1;
    vec3 orm = sample_slot(a.textures, 2, uv).rgb;
    vec3 n = normalize(T * nxy.x + B * nxy.y + N * sqrt(max(1 - dot(nxy, nxy), 0)));
    if (a.detail > 0 && albedo_w.a > 0.004) {
        Detail d = detail_at(a.textures, asset_pos, normalize(asset_normal), a.detail);
        vec3 tilt = turn(a.rot, d.tilt);
        n = normalize(n + albedo_w.a * (tilt - n * dot(tilt, n)));
        orm.g = clamp(orm.g * mix(1, d.rough, albedo_w.a), 0.02, 1);
        albedo = clamp(albedo * mix(1, d.albedo, albedo_w.a), 0, 1);
    }
    vec3 v = -normalize(from_camera);
    float far = length(from_camera), pixel = far * pc.up.w * 2 / pc.back.w;

    if (mode == 6u) {
        color = vec4(as_preview(albedo, orm, turn_back(a.rot, n), turn_back(a.rot, v), colour.r), 1);
        return;
    }
    if (mode == 1u) { color = vec4(albedo, 1); return; }
    if (mode == 2u) { color = vec4(n * 0.5 + 0.5, 1); return; }
    if (mode == 3u || mode == 4u) {
        const vec3 hue[8] = vec3[8](vec3(0.9, 0.25, 0.2), vec3(0.95, 0.75, 0.2), vec3(0.3, 0.8, 0.3), vec3(0.2, 0.55, 0.95),
                                    vec3(0.7, 0.35, 0.9), vec3(0.2, 0.85, 0.85), vec3(0.95, 0.5, 0.75), vec3(0.6, 0.6, 0.6));
        uint pick = mode == 3u ? a.lod : a.material;   // the material view draws each material range apart
        color = vec4(hue[pick % 8u] * (0.35 + 0.65 * max(dot(n, pc.sun.xyz), 0)), 1);
        return;
    }
    if (mode == 5u) {
        // Which texture level a pixel takes: red finest, blue coarsest, and magenta where a finer one is wanted than is here.
        float wanted = textureQueryLod(asset_tex[nonuniformEXT(a.textures)], uv).y + float(a.levels);
        float shown = max(wanted, float(a.levels));
        vec3 heat = mix(vec3(1, 0.15, 0.1), vec3(0.1, 0.3, 1), clamp(shown / 6, 0, 1));
        color = vec4(wanted < float(a.levels) - 0.5 ? vec3(1, 0, 1) : heat, 1);
        return;
    }

    // ---- light, as the rest of the world has it
    float ao = orm.r * colour.r, rough = clamp(orm.g, 0.05, 1), metal = orm.b;
    vec3 up = pc.ground.xyz, sun = pc.sun.xyz;
    vec3 sunny, sky, high;
    float day = pc.ground.w;
    bool airy = light_at(from_camera, sunny, sky, high);
    if (!airy) sunny = vec3(1, 0.98, 0.95) * day, sky = vec3(0.03 * day + 0.0006);
    vec3 ground = 0.14 * vec3(1, 0.9, 0.8) * sunny * max(dot(up, sun), 0);
    vec2 open = past_things(from_camera, N, sun, pixel, a.self) * vec2(past_ship(from_camera, N, pixel), under_ship(from_camera));
    float light = dot(N, sun) > -0.05 ? open.x : 0;
    if (light > 0) {
        vec3 middle = normalize(pc.frame.map_centre);
        float above = pc.frame.map_high, slope = far > 0 ? -dot(from_camera / far, middle) : 0, r = pc.frame.map_radius + above;
        above += far * (2 * r * slope + far) / (sqrt(r * r + far * (2 * r * slope + far)) + r);
        light *= over_mountains(normalize(from_camera - pc.frame.map_centre), above, pixel);
    }
    float f0 = mix(0.04, max3(albedo), metal), nv = max(dot(n, v), 0);
    vec3 tint = mix(vec3(1), albedo / max(max3(albedo), 1e-3), metal), dull = albedo * (1 - metal);
    vec3 result = sunny * light * (dull * max(dot(n, sun), 0) + tint * shine(n, v, sun, rough, f0));
    vec3 r = reflect(-v, n);
    float mirror = f0 + (max(1 - rough, f0) - f0) * pow(1 - nv, 5), blur = 0.08 + rough * 0.6;
    vec4 lamps = in_ship(from_camera, n);
    vec3 low = sky * (0.5 + 0.5 * dot(n, up)) + ground * (0.5 - 0.5 * dot(n, up));
    vec3 seen = mix(ground * 1.3, sky * mix(1.5, 0.85, max(dot(r, up), 0)), smoothstep(-blur, blur, dot(r, up)));
    float shade = ao * open.y * lamps.w;
    result += (dull * low + tint * mirror * seen) * shade;
    if (lamps.w < 1) result += (dull * lamps.rgb + tint * mirror * in_ship(from_camera, r).rgb * 0.8) * ao;
    if (a.glow > 0) {
        // Inside a ship's closed rooms (SDK craft): the sun and sky do not reach through the hull; warm overhead cabin
        // lamps light it instead, an approximation like the legacy cabin's (shaders/light.glsl). Benchmark lighting only.
        float facing = 0.55 + 0.45 * max(dot(n, up), 0);   // lamps overhead: floors brightest, ceilings by bounce
        vec3 lamp = vec3(1.0, 0.86, 0.68) * a.glow;
        result = (dull * lamp * facing + tint * mirror * lamp * 0.35) * ao;
    } else if (a.glow < 0) {
        // A glazed room (a cockpit under its canopy): sun and sky reach it as outside; its own lamps add to them.
        float facing = 0.55 + 0.45 * max(dot(n, up), 0);
        vec3 lamp = vec3(1.0, 0.86, 0.68) * -a.glow;
        result += (dull * lamp * facing + tint * mirror * lamp * 0.35) * ao;
    }
    vec3 left = vec3(1), air = far > 30 ? through_air(-v, far, 4, left) : vec3(0);
    if (OPEN == 2) {
        // Glazing (premultiplied over what is behind): a dielectric's reflection of sun, sky and cabin lamps, plus the
        // little light its tinted body scatters. It stops `opacity` of the light behind it face on, more at grazing
        // angles as reflection takes over (Schlick, f0 0.04). No refraction or coloured transmission.
        float fr = 0.04 + (max(1 - rough, 0.04) - 0.04) * pow(1 - nv, 5);
        vec3 refl = sunny * light * shine(n, v, sun, rough, 0.04) + fr * seen * shade;
        if (lamps.w < 1) refl += fr * in_ship(from_camera, r).rgb * 0.8 * ao;
        vec3 body = albedo * (sunny * light * max(dot(n, sun), 0) + low * shade) * a.opacity;
        float alpha = clamp(a.opacity + (1 - a.opacity) * fr, 0, 1);
        color = vec4((refl + body) * left + air * alpha, alpha);
        return;
    }
    color = vec4(result * left + air, 1);
}
