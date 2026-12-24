#version 460
#ifndef CANDY_OPENGL
#extension GL_GOOGLE_include_directive : require
#endif
#include "inc/api.glsl"
#include "inc/static.glsl"
#include "inc/surface_lighting.glsl"

layout(CANDY_SET(0) binding = 1) uniform sampler2D textures[5];
layout(location = 0) in vec3 worldPosition;
layout(location = 1) in vec3 worldNormal;
layout(location = 2) in vec2 textureUV;
layout(location = 3) in vec3 worldTangent;
layout(location = 0) out vec4 fragColor;

void main()
{
    vec3 n = normalize(worldNormal);
    vec3 albedo = texture(textures[0], textureUV).rgb;
    if (textureUV.x >= 0.0 && textureSize(textures[1], 0).x > 1) {
        vec3 sampled = texture(textures[1], textureUV).xyz * 2.0 - 1.0;
        vec3 t = normalize(worldTangent - n * dot(worldTangent, n));
        n = normalize(t * sampled.x + cross(n, t) * sampled.y + n * sampled.z);
    }
    fragColor = shadeSurface(worldPosition, albedo, n);
}
