#version 460
layout(location = 0) out vec2 ndc;
void main() {
    ndc = vec2(gl_VertexIndex == 1 ? 3 : -1, gl_VertexIndex == 2 ? 3 : -1);
    gl_Position = vec4(ndc, 0, 1);   // depth 0 is infinitely far
}
