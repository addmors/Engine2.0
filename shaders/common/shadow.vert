#version 460
#ifndef CANDY_OPENGL
#extension GL_GOOGLE_include_directive : require
#endif
#include "inc/api.glsl"
#include "inc/static.glsl"

layout(location = 0) in vec3 position;
layout(CANDY_SET(0) binding = 3, std430) readonly buffer Instances {
    mat4 models[];
} instances;

void main()
{
    mat4 model = draw.instanced != 0 ? instances.models[gl_InstanceIndex] : draw.model;
    vec4 world = model * vec4(position, 1.0);
    gl_Position = environment.lightViewProjection * world;
}
