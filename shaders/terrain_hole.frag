#version 450
#extension GL_GOOGLE_include_directive : require
#define SDF_HOLE
layout(depth_greater) out float gl_FragDepth;
#include "terrain.glsl"
