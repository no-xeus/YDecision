// How the scanned head moves: expressions, then the bones of the body. Needs common.glsl and light.glsl.
vec3 way(uint a, uint b) { return vec3(unpackSnorm2x16(a), unpackSnorm2x16(b).x) * pc.portrait.morph; }
mat4x3 bones_of(FaceVertex v) {
    vec4 w = unpackUnorm4x8(v.weights);
    return pc.suit.bone[5] * w.x + pc.suit.bone[4] * w.y + pc.suit.bone[3] * max(1 - w.x - w.y, 0);
}
float shut(FaceVertex v) { return v.pos.x > 0 ? pc.portrait.mood.x : pc.portrait.mood.y; }
vec3 moved(FaceVertex v) {
    vec4 m = pc.portrait.mood;
    // The lid slides over the ball, so half-way it stands a little further out than on the straight line.
    vec3 b = way(v.blink[0], v.blink[1]);
    float s = shut(v);
    b = b * s + vec3(0, 0, 1) * (length(b) * .22 * s * (1 - s) * 2);
    vec2 a0 = unpackSnorm2x16(v.mood[0]), a1 = unpackSnorm2x16(v.mood[1]), a2 = unpackSnorm2x16(v.mood[2]);
    return b + (vec3(a0, a1.x) * m.z + vec3(a1.y, a2) * m.w) * pc.portrait.morph;
}
// Into the picture, or into a shadow map: 1 that of the whole person, 2 those of the head.
vec4 projected(vec3 at, int shade) {
    if (shade == 0) return pc.clip * vec4(at, 1);
    vec3 d = at - (shade == 2 ? pc.portrait.middle : pc.suit.middle);
    float reach = shade == 2 ? pc.portrait.reach : pc.suit.reach;
    return vec4(vec3(dot(d, pc.suit.across), dot(d, pc.suit.along), dot(d, pc.suit.sun) * 0.5) / reach + vec3(0, 0, 0.5), 1);
}
