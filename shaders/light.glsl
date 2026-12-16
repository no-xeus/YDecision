// Sunlight reaching a place past the things around it. Each shape is met by a ray exactly, so shadows have no resolution.
vec3 turn(vec4 q, vec3 v) { return v + 2 * cross(q.xyz, cross(q.xyz, v) + q.w * v); }
vec3 turn_back(vec4 q, vec3 v) { return turn(vec4(-q.xyz, q.w), v); }

// Shine of one light. l towards it.
float shine(vec3 n, vec3 v, vec3 l, float rough, float f0) {
    vec3 h = normalize(v + l);
    float a = rough * rough, a2 = a * a, nh = max(dot(n, h), 0), nl = max(dot(n, l), 0), nv = max(dot(n, v), 1e-3);
    float d = nh * nh * (a2 - 1) + 1, k = a * 0.5;
    float g = 1 / ((nl * (1 - k) + k) * (nv * (1 - k) + k));
    return a2 / (d * d) * g * 0.25 * nl * (f0 + (1 - f0) * pow(1 - max(dot(v, h), 0), 5));
}

// Within the assets' shadow map their shadows come from their meshes; their boxes (kind 7) still darken the sky there.
bool in_props_map(vec3 p) {
    if (pc.frame.props_on == 0) return false;
    vec3 d = p - pc.frame.props_middle;
    return all(lessThan(abs(vec2(dot(d, pc.frame.props_across), dot(d, pc.frame.props_along))), vec2(pc.frame.props_reach * 0.9)));
}
// x: share of the sun, y: share of the light from all around.
vec2 past_things(vec3 at, vec3 n, vec3 sun, float pixel, int self) {
    vec2 open = vec2(1);
    if (dot(at, at) > 400 * 400) return open;
    for (int i = 0; i < int(pc.shades); ++i) {
        if (i == self) continue;
        Thing t = pc.things.t[i];
        vec3 c = t.pos - at;
        float along = dot(c, sun), d2 = dot(c, c), r2 = t.reach * t.reach;
        // A thin beam covers much less sky than its bounding sphere.
        bool box = t.kind == 0 || t.kind == 3 || t.kind == 4 || t.kind == 7;
        if (d2 < r2 * 16) {
            float area = box ? dot(t.half_size, t.half_size.yzx) : r2;
            float facing = clamp(dot(n, c) * inversesqrt(max(d2, 1e-6)) * .5 + .5, 0, 1);
            open.y *= 1 - .72 * facing * area / (area + 1.65 * d2 + 1e-6);
        }
        if (t.kind == 2 || along < -t.reach || d2 - along * along > r2) continue;   // the person has a shadow map, see ship.glsl
        if (t.kind == 7 && in_props_map(t.pos) && in_props_map(at)) continue;      // and so have assets near the camera
        // The sun is a disc, so the edge of a shadow widens with distance.
        float edge = max(along, 0) * 0.0093 + pixel * 1.5 + 1e-4, lit = 1;
        if (box) {
            vec3 o = turn_back(t.rot, -c), d = turn_back(t.rot, sun);
            d = mix(d, vec3(1e-6), lessThan(abs(d), vec3(1e-6)));
            vec3 a = (-t.half_size - o) / d, b = (t.half_size - o) / d, lo = min(a, b), hi = max(a, b);
            float into = max(max(lo.x, lo.y), lo.z), out_ = min(min(hi.x, hi.y), hi.z);
            float through = max(out_ - max(into, 0), 0);
            if (out_ > 0) lit = 1 - smoothstep(0, edge, through);
        } else {
            if (along > 0) lit = smoothstep(t.half_size.x - edge, t.half_size.x + edge, length(c - sun * along));
        }
        open.x *= lit;
    }
    open.y = max(open.y, .16); // indirect bounce in built-up areas
    return open;
}

// Light of the lamps at a place inside the ship, in its own axes.
vec3 cabin(vec3 p, vec3 m) {
    vec3 sum = vec3(0);
    const vec3 lamps[4] = vec3[4](vec3(0, 2.3, 0.6), vec3(0, 2.3, 1.8), vec3(0, 2.3, 3.0), vec3(0, 2.3, -2.6));
    for (int i = 0; i < 4; ++i) {
        vec3 d = lamps[i] - p;
        float r2 = dot(d, d);
        // The wall between cockpit and hold keeps each side's light there.
        float same = (p.z < -1.8) == (i == 3) ? 1 : 0.04;
        sum += (max(dot(m, d / sqrt(r2)), 0) * 0.8 + 0.12) / (r2 + 0.4) * same * (i == 3 ? 0.55 : 0.5);
    }
    // Corners are a little darker.
    vec3 edge = min(p - vec3(-2, 0, -5), vec3(2, 2.4, 5) - p);
    float mid = clamp(max(min(edge.x, edge.y), max(min(edge.x, edge.z), min(edge.y, edge.z))), 0, 0.5) * 2;
    return sum * vec3(1, 0.88, 0.72) * (0.6 + 0.4 * mid);
}

// The same for things, and how much of the sky's still comes in (w).
vec4 in_ship(vec3 at, vec3 n) {
    if (pc.ship_at.w == 0) return vec4(0, 0, 0, 1);
    vec3 p = turn_back(pc.ship_rot, at - pc.ship_at.xyz);
    if (any(lessThan(p, vec3(-2.01, -0.01, -5.01))) || any(greaterThan(p, vec3(2.01, 2.41, 5.2)))) return vec4(0, 0, 0, 1);
    return vec4(cabin(p, turn_back(pc.ship_rot, n)), 0.12);
}
