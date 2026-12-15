// How thick clouds are. Needs sets.glsl and air.glsl.
const float THICK = 0.035;   // light taken per metre in the middle of a cloud

float blur = 0;   // 1 where a pixel is so wide that only the average of clouds counts
void set_blur(float away) { blur = smoothstep(900, 5000, away * pc.up.w * 2 / pc.back.w); }

// Where there are clouds at all, seen from far: 0 clear, 1 covered. p from the middle of the body.
float regional_clouds(vec3 p) {
    vec3 m = abs(p);
    int axis = m.x >= max(m.y,m.z) ? 0 : m.y >= m.z ? 1 : 2;
    vec3 q = clamp(6*p/m[axis]+6,0,12);
    ivec3 cell = min(ivec3(q),ivec3(11));
    cell[axis] = p[axis]>0 ? 12 : 0;
    ivec3 stride = ivec3(169,13,1);
    int i = cell.x*169+cell.y*13+cell.z;
    int a = (axis+1)%3, b = (axis+2)%3;
    int u = stride[a], v = stride[b];
    vec3 f = q-vec3(cell);
    return mix(mix(pc.frame.coverage[i],pc.frame.coverage[i+u],f[a]),
               mix(pc.frame.coverage[i+v],pc.frame.coverage[i+u+v],f[a]),f[b]);
}
float cover(AirData a, vec3 p) {
    if (pc.frame.ocean.x>0) a.cloudy = regional_clouds(p);
    p -= pc.frame.wind.xyz*pc.frame.waves.y;
    // Wide bands, drawn out and curled by the wind.
    p += 260e3 * (textureLod(puff_tex, p / 2600e3 + vec3(0.1, 0.5, 0.8), 0).aaa * vec3(2, -1, 1.5) - vec3(1, -0.5, 0.75));
    float far = textureLod(puff_tex, p * vec3(1, 1.8, 1) / 1900e3, 0).a * 0.6 + textureLod(puff_tex, p / 330e3 + 0.31, 0).a * 0.4;
    float near = textureLod(puff_tex, p / 52e3 + 0.17, 0).r;
    float all = far * 0.72 + near * 0.28;
    return smoothstep(0.64 - a.cloudy * 0.42, 0.80 - a.cloudy * 0.42, all);
}
// Share of the layer's height that is filled, and the thickness there.
float cloud(AirData a, vec3 p, float h, float c, bool fine) {
    float x = (h - a.cloud_low) / (a.cloud_high - a.cloud_low);
    if (x <= 0 || x >= 1) return 0;
    if (c <= 0.01) return 0;
    // Flat below, heaped above; where there is more cloud it towers higher.
    float form = smoothstep(0, 0.10, x) * smoothstep(0.25 + 0.75 * c, 0.15 + 0.35 * c, x);
    p.x += pc.frame.time * 9;
    vec4 n = textureLod(puff_tex, p / 11e3, 0);
    float d = mix(n.r * 0.7 + n.g * 0.3, 0.5, blur);
    d = (d - (1 - c * form * 0.92)) / max(c, 0.2);
    if (d <= 0) return 0;
    if (fine && blur < 1) {
        vec4 f = textureLod(puff_tex, p / 1700, 0);
        float eat = mix(1 - (f.g * 0.6 + f.b * 0.4), f.g * 0.6 + f.b * 0.4, clamp(x * 4, 0, 1));
        d = d - (1 - eat) * 0.28 * (1 - clamp(d, 0, 1));
        vec4 g = textureLod(puff_tex, p / 330, 0);
        d -= (1 - g.g) * 0.07 * (1 - clamp(d, 0, 1));
    }
    return clamp(d * 2.2, 0, 1);
}
// Share of the sun that reaches a place under the clouds; up and h are those of the place.
float under_clouds(AirData a, vec3 up, float h) {
    float s = dot(up, a.sun);
    if (a.cloudy <= 0 || s < 0.01 || h > a.cloud_high) return 1;
    float sum = 0, c = -1;   // the cover changes over kilometres, so once will do
    for (int i = 0; i < 3; ++i) {
        float at = mix(a.cloud_low, a.cloud_high, 0.14 + 0.2 * i);
        if (h > at) continue;
        vec2 t;
        below(a, h, s, at, t);
        vec3 p = up * (a.radius + h) + a.sun * t.y;
        if (c < 0) c = cover(a, p);
        if (c <= 0.01) return 1;
        sum += cloud(a, p, at, c, false);
    }
    return mix(mix(0.08, 1, exp(-sum * 2.2)), 1 - 0.4 * max(c, 0), blur);   // from far only the average
}
// Sunlight and light of the sky at a place. False where there is no air.
bool light_at(vec3 at, out vec3 sun, out vec3 sky, out vec3 up) {
    for (uint i = 0; i < pc.frame.airs; ++i) {
        AirData a = pc.frame.air[i];
        float t = length(at), mu = t > 0 ? dot(at / t, -a.centre / (a.radius + a.high)) : 1;
        // The first keeps millimetres near by, the second does not go wrong far away.
        float h = t < 50e3 ? height_at(a, a.high, mu, t) : length(at - a.centre) - a.radius;
        if (h > a.top) continue;
        up = normalize(at - a.centre);
        float s = dot(up, a.sun);
        set_blur(t);
        float clear = under_clouds(a, up, h);
        sun = sunlight(a, h, s) * clear;
        sky = dome(a, h, s) * mix(1.15, 1, clear);
        return true;
    }
    return false;
}
