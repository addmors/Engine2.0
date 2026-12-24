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
layout(location = 1) in vec2 uv;
layout(location = 2) in vec3 normal;
layout(location = 3) in vec3 tangent;
layout(location = 0) out vec3 worldPosition;
layout(location = 1) out vec3 worldNormal;
layout(location = 2) out vec2 textureUV;
layout(location = 3) out vec3 worldTangent;

void main()
{
    mat4 model = draw.model;
    mat3 normalMatrix = transpose(inverse(mat3(model)));
#ifdef CANDY_OPENGL
    mat4 skin = skinMatrix();
    vec4 world = model * (skin * vec4(position, 1.0));
    worldNormal = normalMatrix * (mat3(skin) * normal);
    worldTangent = normalMatrix * (mat3(skin) * tangent);
#else
    vec4 world = model * position;
    worldNormal = normalMatrix * normal;
    worldTangent = normalMatrix * tangent;
#endif
    worldPosition = world.xyz;
    textureUV = uv;
    gl_Position = environment.viewProjection * world;
}
