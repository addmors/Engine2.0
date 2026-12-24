#version 460
#ifndef CANDY_OPENGL
#extension GL_GOOGLE_include_directive : require
#endif
#include "inc/api.glsl"
CANDY_PUSH uniform Parameters { vec4 color; } parameters;
layout(location=0) out vec4 color;
void main() { color = parameters.color; }
