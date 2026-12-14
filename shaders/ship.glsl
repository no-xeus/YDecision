// What the ship hides from the sun and the sky. Needs sets.glsl and light.glsl.
// Share of the sun that the hull lets through to a place; n keeps a surface from shading itself.
float past_ship(vec3 at, vec3 n, float pixel) {
    if (pc.ship_at.w == 0) return 1;
    Ship s = pc.ship;
    float texel = 2 * s.reach / 2048;
    vec3 d = at + n * texel * 1.6 - s.middle;
    vec2 q = vec2(dot(d, s.across), dot(d, s.along)) / s.reach;
    if (any(greaterThan(abs(q), vec2(0.99)))) return 1;
    vec2 uv = q * 0.5 + 0.5;
    float own = 0.5 + 0.5 * dot(d, s.sun) / s.reach + 0.0004, sum = 0, hits = 0;
    if (own > 1) return 1;
    // How far away is what stands in the way? The edge of its shadow widens with that, as the sun is a disc.
    for (int y = -1; y <= 1; ++y)
        for (int x = -1; x <= 1; ++x) {
            vec4 g = textureGather(ship_tex, uv + vec2(x, y) * 5 / 2048);
            vec4 near = vec4(greaterThan(g, vec4(own)));
            sum += dot(g, near), hits += dot(near, vec4(1));
        }
    if (hits == 0) return 1;
    float wide = clamp((sum / hits - own) * 2 * s.reach * 0.0047, texel * 0.75, 0.10) / texel;
    float lit = 0;
    for (int y = 0; y < 4; ++y)
        for (int x = 0; x < 4; ++x) {
            vec2 t = (uv + (vec2(x, y) - 1.5) / 1.5 * wide / 2048) * 2048 - 0.5, f = fract(t);
            vec4 g = vec4(lessThanEqual(textureGather(ship_tex, (floor(t) + 1) / 2048), vec4(own)));
            lit += mix(mix(g.w, g.z, f.x), mix(g.x, g.y, f.x), f.y);
        }
    return lit / 16;
}
// Share of the sky one sees from beside and below it.
float under_ship(vec3 at) {
    if (pc.ship_at.w == 0) return 1;
    vec3 p = turn_back(pc.ship_rot, at - pc.ship_at.xyz);
    float h = -0.42 - p.y;
    if (h < -0.1 || h > 8) return 1;
    h = max(h, 0);
    float body = smoothstep(2.6 + h, 1.4 - h * 0.3, abs(p.x)) * smoothstep(5.6 + h, 4.4 - h * 0.3, abs(p.z + 0.5));
    float wing = smoothstep(7.4 + h, 6.4 - h * 0.5, abs(p.x)) * smoothstep(2.6 + h, 1.4, abs(p.z - 1.8));
    return (1 - 0.88 * body * exp(-h * 0.35)) * (1 - 0.45 * wing * exp(-h * 0.3));
}
