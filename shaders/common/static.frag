#version 460
#ifndef CANDY_OPENGL
#extension GL_GOOGLE_include_directive : require
#endif
#include "inc/api.glsl"
#include "inc/static.glsl"
#include "inc/surface_lighting.glsl"

layout(location = 0) in vec3 worldPosition;
layout(location = 1) in vec3 worldNormal;
layout(location = 2) in vec2 textureUV;
// Static surface slots follow MaterialMap in RenderTypes.hpp.
layout(CANDY_SET(0) binding = 1) uniform sampler2D textures[5];
layout(location = 0) out vec4 fragColor;

void main()
{
    vec3 normal = normalize(worldNormal);
    if (draw.material.z > 0.5) {
        vec3 dx = dFdx(worldPosition);
        vec3 dy = dFdy(worldPosition);
        vec2 duvX = dFdx(textureUV);
        vec2 duvY = dFdy(textureUV);
        float determinant = duvX.x * duvY.y - duvX.y * duvY.x;
        if (abs(determinant) > 1e-10) {
            vec3 tangent = (dx * duvY.y - dy * duvX.y) / determinant;
            vec3 bitangent = (dy * duvX.x - dx * duvY.x) / determinant;
            tangent -= normal * dot(normal, tangent);
            if (dot(tangent, tangent) > 1e-12) {
                tangent = normalize(tangent);
                vec3 crossAxis = cross(normal, tangent);
                float handedness = dot(crossAxis, bitangent) < 0.0 ? -1.0 : 1.0;
                vec3 mapNormal = textureGrad(textures[1], textureUV, duvX, duvY).rgb * 2.0 - 1.0;
                normal = normalize(mat3(tangent, crossAxis * handedness, normal) * mapNormal);
            }
        }
    }
    vec3 albedo = draw.color.rgb * texture(textures[0], textureUV).rgb;
    float metallic = draw.material.x * texture(textures[2], textureUV).r;
    float roughness = draw.material.y * texture(textures[3], textureUV).r;
    float occlusion = texture(textures[4], textureUV).r;
    fragColor = shadeSurface(worldPosition, albedo, normal, metallic, roughness, occlusion);
}
