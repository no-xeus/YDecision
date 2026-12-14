// Where the mountains throw their shadows. Around the camera lie square maps, each four times as wide as the one before, on
// planes that touch the globe. They hold the height of the ground and the height its shadow reaches.
const int MAP = 1024;

vec3 map_dir(ReliefData m, vec2 uv) { return normalize(m.mid + (uv.x * 2 - 1) * m.half_wide * m.east + (uv.y * 2 - 1) * m.half_wide * m.north); }
// Where a direction from the middle of the body lies on a map; outside 0..1 it does not.
vec2 map_place(ReliefData m, vec3 dir) {
    float d = dot(dir, m.mid);
    return d < 0.2 ? vec2(-1) : vec2(dot(dir, m.east), dot(dir, m.north)) / (d * m.half_wide) * 0.5 + 0.5;
}
// Share of the sun that passes the mountains, at a direction and height on the body the maps are for. Maps much finer than a
// pixel (its width in metres) are passed over, they would only flicker.
float over_mountains(vec3 dir, float height, float pixel) {
    for (uint i = 0; i < pc.frame.maps; ++i) {
        ReliefData m = pc.frame.map[i];
        if (i + 1 < pc.frame.maps && m.half_wide * m.radius * 2 / MAP < pixel * 0.3) continue;
        vec2 uv = map_place(m, dir), off = abs(uv - 0.5);
        float edge = max(off.x, off.y);
        if (edge > 0.49) continue;
        vec2 s = textureLod(shade_tex, vec3(uv, m.layer), 0).rg;
        float lit = smoothstep(-0.5, 0.5, (height - s.x) / max(s.y, 0.3));
        // Into the next map without a seam.
        float over = smoothstep(0.42, 0.49, edge);
        if (over > 0) {
            float next = 1;
            if (i + 1 < pc.frame.maps) {
                ReliefData n = pc.frame.map[i + 1];
                s = textureLod(shade_tex, vec3(map_place(n, dir), n.layer), 0).rg;
                next = smoothstep(-0.5, 0.5, (height - s.x) / max(s.y, 0.3));
            }
            lit = mix(lit, next, over);
        }
        return lit;
    }
    return 1;
}
