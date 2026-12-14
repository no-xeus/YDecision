// Sunlight reaching a place past the things around it. Each shape is met by a ray exactly, so shadows have no resolution.
vec3 turn(vec4 q, vec3 v) { return v + 2 * cross(q.xyz, cross(q.xyz, v) + q.w * v); }
vec3 turn_back(vec4 q, vec3 v) { return turn(vec4(-q.xyz, q.w), v); }

// x: share of the sun, y: share of the light from all around.
vec2 past_things(vec3 at, vec3 n, vec3 sun, float pixel, int self) {
    vec2 open = vec2(1);
    if (dot(at, at) > 400 * 400) return open;
    for (int i = 0; i < int(pc.shades); ++i) {
        if (i == self) continue;
        Thing t = pc.things.t[i];
        vec3 c = t.pos - at;
        float along = dot(c, sun), d2 = dot(c, c), r2 = t.reach * t.reach;
        // What is close hides part of the sky.
        if (d2 < r2 * 16) open.y *= 1 - 0.8 * clamp(dot(n, c) / sqrt(d2) * 0.5 + 0.5, 0, 1) * min(r2 * 0.5 / d2, 1);
        if (along < -t.reach || d2 - along * along > r2) continue;
        // The sun is a disc, so the edge of a shadow widens with distance.
        float edge = max(along, 0) * 0.0093 + pixel * 1.5 + 1e-4, lit = 1;
        if (t.kind == 0) {
            vec3 o = turn_back(t.rot, -c), d = turn_back(t.rot, sun);
            d = mix(d, vec3(1e-6), lessThan(abs(d), vec3(1e-6)));
            vec3 a = (-t.half_size - o) / d, b = (t.half_size - o) / d, lo = min(a, b), hi = max(a, b);
            float into = max(max(lo.x, lo.y), lo.z), out_ = min(min(hi.x, hi.y), hi.z);
            if (out_ > 0) lit = 1 - smoothstep(0, edge, out_ - max(into, 0));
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
    return open;
}
