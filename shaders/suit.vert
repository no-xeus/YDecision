#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
#include "../models/federation.inc"
#include "light.glsl"
layout(constant_id = 0) const int SHADE = 0;   // 1: seen from the sun, for the shadow
layout(location = 0) out vec3 from_camera;
layout(location = 1) out vec3 normal;
layout(location = 2) out vec3 local;           // on the resting body
layout(location = 3) out vec3 local_normal;
layout(location = 4) out float open;
layout(location = 5) flat out uint what;
layout(location = 6) out vec4 color;

layout(location = 8) noperspective out vec3 bary;
layout(location = 7) flat out uint profile;

// Tapered capsules in the posed skeleton. The same offsets apply in the shadow pass.
vec3 clear_limb(vec3 p, int j, float amount) {
    vec4 a = pc.suit.limbs[j], b = pc.suit.limbs[j+1];
    vec3 limb = b.xyz-a.xyz;
    float t = clamp(dot(p-a.xyz,limb) / max(dot(limb,limb),.0001),0,1);
    vec4 axis = mix(a,b,t);
    vec3 radial = p - axis.xyz;
    float dist = length(radial);
    return p + amount * max(axis.w - dist,0) * radial / max(dist,.001);
}

void main() {
    uint index = uint(gl_VertexIndex);
    bary = vec3(0);
    if (SHADE == 0 && pc.suit.mode == 3) {
        bary[index % 3u] = 1;
        index = pc.suit.indices.index[index];
    }
    SuitVertex v = pc.suit.vertices.v[index];
    vec4 w = unpackUnorm4x8(v.weights);
    w /= w.x + w.y + w.z + w.w;
    mat4x3 m = mat4x3(0);
    for (int i = 0; i < 4; ++i) m += pc.suit.bone[v.bones >> (8 * i) & 255u] * w[i];
    local = v.pos;
    local_normal = unpack(v.normal);
    // A continuous field in bind space keeps shared edges between slots together.
    // Taper to zero before the neck, hand anchors, and knees.
    vec4 shape = pc.suit.shape;
    float region = smoothstep(0.55, 0.94, local.y) * (1.0 - smoothstep(1.43, 1.56, local.y))
                 * (1.0 - smoothstep(0.225, 0.43, abs(local.x)));
    float width = mix(shape.z, shape.y, smoothstep(0.93, 1.14, local.y));
    width = mix(width, shape.x, smoothstep(1.14, 1.37, local.y));
    vec3 scale = mix(vec3(1), vec3(width, 1, shape.w), region);
    // Change the silhouette continuously across body, sleeves and layers.
    // Fuller abdomen and glutes versus a tapered rib cage, away from joints.
    float waist = smoothstep(.92,1.115,local.y)*(1-smoothstep(1.115,1.31,local.y));
    float hip = smoothstep(.59,.87,local.y)*(1-smoothstep(.87,1.06,local.y));
    float core = 1-smoothstep(.16,.29,abs(local.x));
    float front = smoothstep(-.05,.10,local.z);
    scale.z += core * ((shape.y-1)*waist*front + (shape.z-1)*hip*(1-front));
    vec3 bind = v.pos * scale;
    // Use the same deformation on lashes, skin and facial hair in both passes.
    if ((gl_InstanceIndex & 8) != 0 && local.y < 1.695 && local.z > .025) {
        vec4 f = pc.suit.features;
        float x = abs(local.x);
        float frontWeight = smoothstep(.025,.11,local.z);
        float jaw = (1-smoothstep(.008,.047,abs(local.y-1.621))) * smoothstep(.01,.055,x);
        float cheek = (1-smoothstep(.006,.026,abs(local.y-1.66))) * smoothstep(.012,.049,x);
        float nose = (1-smoothstep(.004,.023,x)) * (1-smoothstep(.006,.032,abs(local.y-1.66)));
        float chin = (1-smoothstep(.003,.031,abs(local.y-1.602))) * (1-smoothstep(.014,.054,x));
        bind += vec3(sign(local.x)*(.007*jaw*f.x + .003*cheek*f.y), -.007*chin*f.w,
                     .003*cheek*f.y + .004*nose*f.z + .002*chin*f.w) * frontWeight;
    }
    vec3 n = normalize(mat3(m) * (local_normal / scale)), p = m * vec4(bind, 1);
    if ((gl_InstanceIndex & 3) == 3) {
        float hem = 1 - smoothstep(1.02,1.17,local.y);
        float sleeve = smoothstep(.10,.24,abs(local.x)) * (1-smoothstep(1.38,1.51,local.y));
        for (int j = 0; j < 10; j += 5) {
            if (hem > 0) p = clear_limb(p,j,hem);
            if (sleeve > 0) {
                p = clear_limb(p,j+2,sleeve);
                p = clear_limb(p,j+3,sleeve);
            }
        }
    }
    from_camera = pc.suit.at + turn(pc.suit.rot, p);
    normal = turn(pc.suit.rot, n);
    open = float(v.look >> 8 & 255u) / 255;
    what = v.look & 255u;
    profile = v.look >> 20;
    color = unpackUnorm4x8(v.color);
    if (SHADE == 0) {
        // Preserve the baked folds, abrasion and contrasting trim. Only dye the base cloth.
        int garment = gl_InstanceIndex & 3;
        if (garment != 0 && what == 17u) {
            vec4 dye = pc.suit.dyes[garment - 1];
            vec3 base = garment == 3 ? vec3(0.424, 0.473, 0.373) :
                        gl_InstanceIndex > 4 ? vec3(IPF_NAVY) / 255.0 : vec3(0.298, 0.358, 0.403);
            float shade = dot(color.rgb, base) / dot(base, base);
            float cloth = 1.0 - smoothstep(0.06, 0.15, length(color.rgb - shade * base));
            color.rgb = mix(color.rgb, min(dye.rgb * shade, vec3(1)), dye.a * cloth);
        }
        gl_Position = in_hand(pc.clip * vec4(from_camera, 1), pc.suit.near_arms * float(v.look >> 16 & 1u));
    } else {
        // 2: into the finer map round a scanned head.
        vec3 d = from_camera - (SHADE == 2 ? pc.portrait.middle : pc.suit.middle);
        float reach = SHADE == 2 ? pc.portrait.reach : pc.suit.reach;
        gl_Position = vec4(vec3(dot(d, pc.suit.across), dot(d, pc.suit.along), dot(d, pc.suit.sun) * 0.5) / reach + vec3(0, 0, 0.5), 1);
        if (SHADE == 2) gl_Position.z = clamp(gl_Position.z, 0, 1);
    }
}
