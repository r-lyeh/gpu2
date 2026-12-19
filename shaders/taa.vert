#version 450
// a fullscreen triangle from gl_VertexIndex (no vertex buffer)
layout(location = 0) out vec2 v_uv;
void main() {
    vec2 p = vec2(float((gl_VertexIndex << 1) & 2), float(gl_VertexIndex & 2));      // (0,0) (2,0) (0,2)
    v_uv = p;
    gl_Position = vec4(p.x * 2.0 - 1.0, 1.0 - p.y * 2.0, 0.0, 1.0);                   // y up in clip; uv.y = 0 is the top row
}
