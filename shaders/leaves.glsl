float h21(vec2 p) { return float(flora_hash(7u, uint(int(floor(p.x)) + 65536), uint(int(floor(p.y)) + 65536), 3u) & 0xffffu) / 65535.0; }

// Leaves in a 10 x 10 grid on a card, each a pointed oval at its own angle; needles along twigs for conifers. 1 inside.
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
    vec2 g = uv * 10;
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
            float len = species == 2u ? .41 : .55, wid = species == 2u ? .20 : .28;
            float t = d.x / len;
            if (abs(t) < 1 && abs(d.y) < wid * (1 - t * t)) inside = 1;
        }
    return inside;
}

// Stagger two rows along the rachis. The width profile goes to zero at
// each leaflet tip and the lighter central rib connects through to the stem.
float frondLight(vec2 uv) {
    float x = abs(uv.x*2.-1.), y = uv.y;
    if (x < .038*(1.-y*.87)) return 1.34;
    float row = y*13. - (.53*x+.26*x*x) + step(.5,uv.x)*.36;
    float at = (floor(row)+.5)/13.;
    if (at<.08 || at>.94) return 0.;
    float reach = (1.-pow(abs(at-.46)*2.12,2.))*(.79+.2*h21(vec2(row,sign(uv.x-.5))));
    if (x>=reach) return 0.;
    float t = x/reach;
    float width = (.24+.36*t)*(1.-t*t);
    float d = abs(fract(row)-.5)/width;
    if (d>=1.) return 0.;
    float ribs = smoothstep(.7,1.,sin(t*75.-d*3.));
    return .74+.31*t+.22*d+.22*exp(-16.*d)+.08*ribs;
}

// Cut gaps both within and between clumps. Vary the pattern per tree
// without tying noise to screen coordinates or the transient instance ID.
float crownLight(vec2 uv, float taper, float seed) {
    vec2 shift = vec2(seed,seed*.67);
    float coarse = h21(uv*5.+shift);
    float leaf = h21(uv*23.+shift);
    float silhouette = length(uv)+uv.y*taper;
    if (silhouette > .70+.19*coarse+.105*leaf || leaf < .12+.24*silhouette) return 0.;
    return .59+.43*coarse+.28*leaf;
}
