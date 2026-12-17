#version 460
#extension GL_GOOGLE_include_directive : require
#include "inc/static.glsl"
layout(location = 0) out vec4 fragColor;
void main()
{
    fragColor = draw.color;
}
