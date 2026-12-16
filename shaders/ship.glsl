// What the ship hides from the sun and the sky. Needs sets.glsl and light.glsl.
// A shadow map: a square of `size` points, 2 * reach wide, round `middle`, seen from the sun.
float past_map(sampler2D map, float size, vec3 middle, vec3 across, vec3 along, vec3 sun, float reach, vec3 at, vec3 n) {
    float texel = 2 * reach / size;
    vec3 d = at + n * texel * 1.6 - middle;
    vec2 q = vec2(dot(d, across), dot(d, along)) / reach;
    if (any(greaterThan(abs(q), vec2(0.99)))) return 1;
    vec2 uv = q * 0.5 + 0.5;
    float own = 0.5 + 0.5 * dot(d, sun) / reach + 0.0004, sum = 0, hits = 0;
    if (own > 1) return 1;
    float against = max(own, 1e-6);   // far behind the map its empty places, 0, still hide nothing
    // How far away is what stands in the way? The edge of its shadow widens with that, as the sun is a disc.
    for (int y = -1; y <= 1; ++y)
        for (int x = -1; x <= 1; ++x) {
            vec4 g = textureGather(map, uv + vec2(x, y) * 5 / size);
            vec4 near = vec4(greaterThan(g, vec4(against)));
            sum += dot(g, near), hits += dot(near, vec4(1));
        }
    if (hits == 0) return 1;
    float wide = clamp((sum / hits - own) * 2 * reach * 0.0047, texel * 0.75, texel * 9) / texel;
    float lit = 0;
    for (int y = 0; y < 4; ++y)
        for (int x = 0; x < 4; ++x) {
            vec2 t = (uv + (vec2(x, y) - 1.5) / 1.5 * wide / size) * size - 0.5, f = fract(t);
            vec4 g = vec4(lessThanEqual(textureGather(map, (floor(t) + 1) / size), vec4(against)));
            lit += mix(mix(g.w, g.z, f.x), mix(g.x, g.y, f.x), f.y);
        }
    return lit / 16;
}
// Share of the sun the assets near the camera let through, from their meshes seen from the sun.
float past_props(vec3 at, vec3 n) {
    if (pc.frame.props_on == 0) return 1;
    return past_map(props_tex, 2048, pc.frame.props_middle, pc.frame.props_across, pc.frame.props_along, pc.frame.props_sun, pc.frame.props_reach, at, n);
}
// Share of the sun that hull, person and assets let through to a place; n keeps a surface from shading itself.
float past_ship(vec3 at, vec3 n, float pixel) {
    float lit = 1;
    if (pc.ship_at.w != 0) lit = past_map(ship_tex, 2048, pc.ship.middle, pc.ship.across, pc.ship.along, pc.ship.sun, pc.ship.reach, at, n);
    if (lit > 0 && pc.suit.shown != 0) lit *= past_map(suit_tex, 2048, pc.suit.middle, pc.suit.across, pc.suit.along, pc.suit.sun, pc.suit.reach, at, n);
    lit *= past_props(at, n);
    return lit;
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
