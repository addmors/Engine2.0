#version 460
#ifndef CANDY_OPENGL
#extension GL_GOOGLE_include_directive : require
#endif
#include "inc/api.glsl"
#include "inc/static.glsl"

layout(location = 0) in vec3 position;
layout(location = 1) in vec2 uv;
layout(location = 2) in vec3 normal;
layout(CANDY_SET(0) binding = 3, std430) readonly buffer Instances {
    mat4 models[];
} instances;
layout(location = 0) out vec3 worldPosition;
layout(location = 1) out vec3 worldNormal;

layout(location = 2) out vec2 textureUV;

void main()
{
    mat4 model = draw.instanced != 0 ? instances.models[gl_InstanceIndex] : draw.model;
    vec4 world = model * vec4(position, 1.0);
    textureUV = uv;
    worldPosition = world.xyz;
    worldNormal = transpose(inverse(mat3(model))) * normal;
    gl_Position = environment.viewProjection * world;
}
