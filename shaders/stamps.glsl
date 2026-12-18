// Grids have an odd number of floats. The next one can start at any word.
layout(buffer_reference, scalar, buffer_reference_align=4) readonly buffer StampGrid { float h[]; };
struct StampProjection {
    vec3 right, forward, up;
    float radius;
    StampGrid grid;
};
struct StampBatch {
    StampProjection items[64];
    uint count, padding;
};

float stampHeight(StampProjection s, vec3 ray) {
    if (dot(s.up,ray) <= 0.) return 0.;
    vec2 p = 128. * (1. + vec2(dot(s.right,ray),dot(s.forward,ray)) / s.radius);
    if (any(lessThan(p,vec2(0))) || any(greaterThanEqual(p,vec2(256)))) return 0.;
    uint k = uint(p.y)*257u+uint(p.x);
    vec2 f = fract(p);
    return mix(mix(s.grid.h[k],s.grid.h[k+1],f.x),
               mix(s.grid.h[k+257],s.grid.h[k+258],f.x),f.y);
}
