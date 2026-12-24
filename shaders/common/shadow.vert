#version 460
#ifndef CANDY_OPENGL
#extension GL_GOOGLE_include_directive : require
#endif
#include "inc/api.glsl"
#include "inc/static.glsl"

layout(location = 0) in vec3 position;
layout(location = 1) in vec2 uv;
layout(location = 2) in vec3 normal;
layout(location = 3) in vec3 tangent;
layout(location = 4) in ivec4 boneIds;
layout(location = 5) in vec4 boneWeights;
layout(CANDY_SET(0) binding = 3, std430) readonly buffer Instances {
    mat4 models[];
} instances;
layout(location = 0) out vec3 worldPosition;
layout(location = 1) out vec3 worldNormal;
layout(location = 2) out vec2 textureUV;
layout(location = 3) out vec3 worldTangent;

void main()
{
    mat4 model = draw.instanced != 0 ? instances.models[gl_InstanceIndex] : draw.model;
    mat4 skin = mat4(1.0);
    if (draw.skinned != 0 && any(notEqual(boneWeights, vec4(0.0)))) {
        skin = mat4(0.0);
        for (int i = 0; i < 4; ++i) {
            // Zero-weight influences can contain the shared Vertex sentinel -1.
            if (boneWeights[i] > 0.0) {
                skin += boneWeights[i] * instances.models[draw.boneOffset + uint(boneIds[i])];
            }
        }
    }
    vec4 world = model * skin * vec4(position, 1.0);
    worldPosition = world.xyz;
    worldNormal = transpose(inverse(mat3(model))) * (mat3(skin) * normal);
    worldTangent = transpose(inverse(mat3(model))) * (mat3(skin) * tangent);
    textureUV = uv;
    gl_Position = environment.lightViewProjection * world;
}
