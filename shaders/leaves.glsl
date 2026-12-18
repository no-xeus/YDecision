float h21(vec2 p) { return float(flora_hash(7u, uint(int(floor(p.x)) + 65536), uint(int(floor(p.y)) + 65536), 3u) & 0xffffu) / 65535.0; }

// Leaves in a 4 x 4 grid on a card, each a pointed oval at its own angle; needles along twigs for conifers. 1 inside.
float leafCoverage(vec2 uv, uint species, bool exhaustive) {
    if (species == 1u) {
        float side = uv.y - .5 - .055 * sin(uv.x * 6);
        float twig = abs(side);
        // Swept side shoots with varying length, ragged needle clusters.
        float along = (uv.x - twig * (.39 + .1*sin(uv.x*9))) * 13 + step(0,side)*.47;
        float reach = (.26 + .21*h21(vec2(along,sign(side)))) * (1 - uv.x*.68);
        float width = (.24 + .22*h21(uv*vec2(57,85))) * (1 - .7*twig/reach);
        return twig < .018 || (twig < reach && abs(fract(along)-.5) < width) ? 1 : 0;
    }
    // A broad leaf fits inside radius .55 of its centre. Centres are
    // jittered at most .30 either side of the cell midpoint. Therefore
    // only the two closest midpoints per axis can contribute.
    float edge = length(uv - .5) * 2;
    if (edge >= .95 - .2 * h21(uv * 9)) return 0;
    float inside = 0;
    vec2 g = uv * 4;
    // The parity shader can also evaluate the original nine cells.
    vec2 cell = floor(g - (exhaustive ? 0. : .5));
    int first = exhaustive ? -1 : 0;
    for (int j = first; j <= 1; ++j)
        for (int i = first; i <= 1; ++i) {
            vec2 c = cell + vec2(i, j);
            float r = h21(c), a = r * 6.2832;
            vec2 at = c + .5 + (vec2(h21(c + 17.3), h21(c + 31.7)) - .5) * .6;
            vec2 d = g - at;
            d = vec2(cos(a) * d.x + sin(a) * d.y, -sin(a) * d.x + cos(a) * d.y);
            float len = species == 2u ? .35 : .55, wid = species == 2u ? .16 : .26;
            float t = d.x / len;
            if (abs(t) < 1 && abs(d.y) < wid * (1 - t * t)) inside = 1;
        }
    return inside;
}
