#version 460
#ifndef CANDY_OPENGL
#extension GL_GOOGLE_include_directive : require
#endif
#include "inc/api.glsl"
#include "inc/static.glsl"
layout(location = 0) out vec4 fragColor;
void main()
{
    fragColor = draw.color;
}
