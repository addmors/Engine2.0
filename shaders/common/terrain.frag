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
layout(location = 0) out vec4 fragColor;

void main()
{
    vec3 blend = texture(textures[0], textureUV).rgb;
    float baseWeight = clamp(1.0 - blend.r - blend.g - blend.b, 0.0, 1.0);
    vec2 tiled = textureUV * 48.0;
    vec3 albedo = texture(textures[1], textureUV).rgb * baseWeight
        + texture(textures[2], tiled).rgb * blend.r
        + texture(textures[3], tiled).rgb * blend.g
        + texture(textures[4], tiled).rgb * blend.b;
    fragColor = shadeSurface(worldPosition, albedo, normalize(worldNormal));
}
