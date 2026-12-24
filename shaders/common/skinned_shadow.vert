#version 460
#ifndef CANDY_OPENGL
#extension GL_GOOGLE_include_directive : require
#endif
#include "inc/api.glsl"
#include "inc/static.glsl"

#ifdef CANDY_OPENGL
layout(location = 0) in vec3 position;
#include "inc/skinning.glsl"
#else
layout(location = 0) in vec4 position;
#endif

void main()
{
#ifdef CANDY_OPENGL
    vec4 world = draw.model * skinMatrix() * vec4(position, 1.0);
#else
    vec4 world = draw.model * position;
#endif
    gl_Position = environment.lightViewProjection * world;
}
