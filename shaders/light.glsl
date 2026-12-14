// Sunlight reaching a place past the things around it. Each shape is met by a ray exactly, so shadows have no resolution.
vec3 turn(vec4 q, vec3 v) { return v + 2 * cross(q.xyz, cross(q.xyz, v) + q.w * v); }
vec3 turn_back(vec4 q, vec3 v) { return turn(vec4(-q.xyz, q.w), v); }

// x: share of the sun, y: share of the light from all around.
vec2 past_things(vec3 at, vec3 n, vec3 sun, float pixel, int self) {
    vec2 open = vec2(1);
    float wall = 0;   // how much hull the ray crosses, so plates that meet let nothing through between them
    if (dot(at, at) > 400 * 400) return open;
    for (int i = 0; i < int(pc.shades); ++i) {
        if (i == self) continue;
        bool hull = i >= int(pc.hull_first) && i < int(pc.hull_first + pc.hull_count);
        if (hull && i == int(pc.hull_first)) {
            // A ray that misses the whole ship need not ask each of its parts.
            vec3 c = pc.ship_at.xyz + turn(pc.ship_rot, vec3(0, 1.2, 0.4)) - at;
            float along = dot(c, sun);
            if (along < -9.5 || dot(c, c) - along * along > 9.5 * 9.5) {
                i += int(pc.hull_count) - 1;
                continue;
            }
        }
        Thing t = pc.things.t[i];
        vec3 c = t.pos - at;
        float along = dot(c, sun), d2 = dot(c, c), r2 = t.reach * t.reach;
        // What is close hides part of the sky.
        if (!hull && d2 < r2 * 16) open.y *= 1 - 0.8 * clamp(dot(n, c) / sqrt(d2) * 0.5 + 0.5, 0, 1) * min(r2 * 0.5 / d2, 1);
        if (along < -t.reach || d2 - along * along > r2) continue;
        // The sun is a disc, so the edge of a shadow widens with distance.
        float edge = max(along, 0) * 0.0093 + pixel * 1.5 + 1e-4, lit = 1;
        if (t.kind == 0 || t.kind == 3) {
            vec3 o = turn_back(t.rot, -c), d = turn_back(t.rot, sun);
            d = mix(d, vec3(1e-6), lessThan(abs(d), vec3(1e-6)));
            vec3 a = (-t.half_size - o) / d, b = (t.half_size - o) / d, lo = min(a, b), hi = max(a, b);
            float into = max(max(lo.x, lo.y), lo.z), out_ = min(min(hi.x, hi.y), hi.z);
            float through = max(out_ - max(into, 0), 0);
            if (out_ > 0 && hull) wall += through / edge;
            else if (out_ > 0) lit = 1 - smoothstep(0, edge, through);
        } else {
            vec3 q = c;
            if (t.kind == 2) {   // nearest point of the capsule's axis to the ray
                vec3 axis = turn(t.rot, vec3(0, 1, 0));
                float k = dot(axis, sun), h = t.half_size.y - t.half_size.x;
                float s = clamp((dot(c, sun) * k - dot(c, axis)) / max(1 - k * k, 1e-4), -h, h);
                q = c + axis * s;
            }
            float ahead = dot(q, sun);
            if (ahead > 0) lit = smoothstep(t.half_size.x - edge, t.half_size.x + edge, length(q - sun * ahead));
        }
        open.x *= lit;
    }
    open.x *= 1 - smoothstep(0, 1, wall);
    return open;
}

// Light of the lamps inside the ship, and how much of the sky's still comes in (w).
vec4 in_ship(vec3 at, vec3 n) {
    if (pc.ship_at.w == 0) return vec4(0, 0, 0, 1);
    vec3 p = turn_back(pc.ship_rot, at - pc.ship_at.xyz);
    if (any(lessThan(p, vec3(-2.01, -0.01, -5.01))) || any(greaterThan(p, vec3(2.01, 2.41, 5.2)))) return vec4(0, 0, 0, 1);
    vec3 m = turn_back(pc.ship_rot, n), sum = vec3(0);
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
    float mid = min(max(min(edge.x, edge.y), max(min(edge.x, edge.z), min(edge.y, edge.z))), 0.5) * 2;
    return vec4(sum * vec3(1, 0.88, 0.72) * (0.6 + 0.4 * mid), 0.12);
}
