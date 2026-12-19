#version 450
// nothing: for a pass that is after the depth alone (the ground's, before the plants: src/gpu.c). The pipeline writes no colour
layout(location = 0) out vec4 o_col;
layout(location = 1) out vec4 o_alb;
void main() { o_col = o_alb = vec4(0.0); }
