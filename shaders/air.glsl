// Light in the air of planets. Units: the sun lights a white surface that faces it with brightness 1.
// Heights count from the radius of the body, so mountains and valleys lie above and below 0.
const float PI = 3.14159265359;

// Height at distance t along a ray, from height h with slope mu. Written so that floats do for a whole planet.
float height_at(AirData a, float h, float mu, float t) {
    float r = a.radius + h;
    return h + t * (2 * r * mu + t) / (sqrt(max(r * r + t * (2 * r * mu + t), 0)) + r);
}
// Where a ray is below height `top`.
bool below(AirData a, float h, float mu, float top, out vec2 t) {
    float r = a.radius + h, d = (top - h) * (2 * a.radius + top + h) + r * r * mu * mu;
    if (d < 0) return false;
    d = sqrt(d);
    t = vec2(-r * mu - d, -r * mu + d);
    return t.y > 0;
}
vec3 thickness(AirData a, float h) {   // of gas, haze and ozone, 1 where they are densest
    return vec3(exp(-max(h, -12000) / a.thins), exp(-max(h, -12000) / a.haze_thins), max(1 - abs(h - 25000) / 15000, 0));
}
vec3 takes(AirData a, vec3 thick) { return a.blue * thick.x + a.haze * 1.11 * thick.y + a.ozone * thick.z; }

// Places in the table of sunlight, fine near the horizon where it changes fastest (after Bruneton).
vec2 sun_place(AirData a, float h, float mu) {
    float b = a.radius + a.low, t = a.radius + a.top, r = clamp(a.radius + h, b, t);
    float H = sqrt((t - b) * (t + b)), rho = sqrt(max((r - b) * (r + b), 0));
    float d = max(-r * mu + sqrt(max(r * r * (mu * mu - 1) + t * t, 0)), 0);
    return vec2((d - (t - r)) / (rho + H - (t - r)), rho / H);
}
vec2 dome_place(AirData a, float h, float mu) {
    return vec2(0.5 + 0.5 * sign(mu) * sqrt(abs(mu)), sqrt(clamp((h - a.low) / (a.top - a.low), 0, 1)));
}
vec2 inner(vec2 uv, vec2 size) { return (uv * (size - 1) + 0.5) / size; }   // middles of the outer texels are 0 and 1

vec3 sunlight(AirData a, float h, float mu) { return texture(sun_tex, vec3(inner(sun_place(a, h, mu), vec2(256, 64)), a.layer)).rgb; }
vec3 again(AirData a, float h, float mu) { return texture(again_tex, vec3(inner(dome_place(a, h, mu), vec2(32)), a.layer)).rgb; }
vec3 dome(AirData a, float h, float mu) { return texture(dome_tex, vec3(inner(dome_place(a, h, mu), vec2(64, 32)), a.layer)).rgb; }

float gas_phase(float c) { return 3 / (16 * PI) * (1 + c * c); }
float haze_phase(float c) {
    const float g = 0.76;
    return 3 / (8 * PI) * ((1 - g * g) * (1 + c * c)) / ((2 + g * g) * pow(1 + g * g - 2 * g * c, 1.5));
}

// Light added and light let through along a ray from height h (slope mu, sun_up the sun's slope there, c the angle to it).
vec3 march(AirData a, float h, float mu, float sun_up, float c, float far, int steps, out vec3 left) {
    left = vec3(1);
    vec2 t;
    if (!below(a, h, mu, a.top, t)) return vec3(0);
    t.x = max(t.x, 0);
    t.y = min(t.y, far);
    if (t.y <= t.x) return vec3(0);
    // Most steps where the air is thickest: near the eye when one is in it, near the ground when one looks down from above.
    bool down = h > 30000 && far < 1e9;
    vec3 sum = vec3(0);
    float r = a.radius + h, last = 0;
    vec2 ph = vec2(gas_phase(c), haze_phase(c)) * PI;
    for (int i = 0; i < steps; ++i) {
        float s = float(i + 1) / steps;
        s = h > 30000 ? (down ? 1 - (1 - s) * (1 - s) : s) : s * s;
        float at = t.x + (t.y - t.x) * (s + last) * 0.5, ds = (t.y - t.x) * (s - last);
        last = s;
        float high = height_at(a, h, mu, at), up = (r * sun_up + at * c) / (a.radius + high);
        vec3 thick = thickness(a, high), take = max(takes(a, thick), vec3(1e-12));
        vec3 gas = a.blue * thick.x, haze = a.haze * thick.y;
        vec3 light = sunlight(a, high, up) * (gas * ph.x + haze * ph.y) + again(a, high, up) * (gas + haze);
        vec3 keep = exp(-take * ds);
        sum += left * light * (1 - keep) / take;
        left *= keep;
    }
    return sum;
}

// Far from a body, floats lose its edge. So a ray starts close to it; returns the way skipped.
float nearer(inout AirData a, vec3 d) {
    float skip = dot(a.centre, d) - a.radius * 1.5;
    if (a.high < a.radius * 2 || skip <= 0) return 0;
    a.centre -= d * skip;
    a.high = length(a.centre) - a.radius;
    return skip;
}

// What all air between the eye and a place `far` away along d adds, and what it lets through.
vec3 through_air(vec3 d, float far, int steps, out vec3 left) {
    left = vec3(1);
    vec3 sum = vec3(0);
    for (uint i = 0; i < pc.frame.airs; ++i) {
        AirData a = pc.frame.air[i];
        float skip = nearer(a, d);
        if (skip >= far) continue;
        vec3 one, up = -a.centre / (a.radius + a.high);
        sum += left * march(a, a.high, dot(d, up), dot(a.sun, up), dot(d, a.sun), far - skip, steps, one);
        left *= one;
    }
    return sum;
}
