#version 460
#ifndef CANDY_OPENGL
#extension GL_GOOGLE_include_directive : require
#endif
#include "inc/api.glsl"
#include "inc/static.glsl"
#include "inc/pbr.glsl"

layout(CANDY_SET(0) binding = 1) uniform sampler2D textures[5];
layout(CANDY_SET(0) binding = CANDY_SHADOW_BINDING) uniform sampler2DShadow shadowMap;
layout(location = 0) in vec3 worldPosition;
layout(location = 1) in vec3 worldNormal;
layout(location = 2) in vec2 textureUV;
layout(location = 3) in vec3 worldTangent;
layout(location = 0) out vec4 fragColor;

void main()
{
    vec3 albedo = draw.color.rgb;
    if (draw.terrain != 0) {
        vec3 blend = texture(textures[0], textureUV).rgb;
        float baseWeight = clamp(1.0 - blend.r - blend.g - blend.b, 0.0, 1.0);
        vec2 tiled = textureUV * 48.0;
        albedo = texture(textures[1], textureUV).rgb * baseWeight
            + texture(textures[2], tiled).rgb * blend.r
            + texture(textures[3], tiled).rgb * blend.g
            + texture(textures[4], tiled).rgb * blend.b;
    }
    vec3 n = normalize(worldNormal);
    if (draw.skinned != 0) {
        albedo = texture(textures[0], textureUV).rgb;
        if (textureUV.x >= 0.0 && textureSize(textures[1], 0).x > 1) {
            vec3 sampled = texture(textures[1], textureUV).xyz * 2.0 - 1.0;
            vec3 t = normalize(worldTangent - n * dot(worldTangent, n));
            n = normalize(t * sampled.x + cross(n, t) * sampled.y + n * sampled.z);
        }
    }
    vec3 lightDirection = normalize(-environment.sunDirection.xyz);
    vec3 viewDirection = normalize(environment.camera.xyz - worldPosition);
    float metallic = clamp(draw.material.x, 0.0, 1.0);
    float roughness = clamp(draw.material.y, 0.045, 1.0);
    vec4 lightSpace = environment.lightViewProjection * vec4(worldPosition, 1.0);
    vec3 projected = lightSpace.xyz / lightSpace.w;
    projected.xy = projected.xy * 0.5 + 0.5;
    // Derivatives must be evaluated before divergent shadow bounds checks.
    vec3 dx = dFdx(projected);
    vec3 dy = dFdy(projected);
    float determinant = dx.x * dy.y - dx.y * dy.x;
    vec2 depthGradient = vec2(0.0);
    if (abs(determinant) > 1e-10) {
        depthGradient = vec2(dy.y * dx.z - dx.y * dy.z,
                             dx.x * dy.z - dy.x * dx.z) / determinant;
    }
    float visibility = 1.0;
    if (environment.shadowParams.x > 0.5) {
        if (projected.z > 0.0 && projected.z < 1.0
            && all(greaterThanEqual(projected.xy, vec2(0.0)))
            && all(lessThanEqual(projected.xy, vec2(1.0)))) {
            // Compare before bilinear filtering; a weighted 5x5 PCF softens the edge.
            // Account for the receiver's slope across the full PCF footprint.
            float bias = 0.00002 + dot(abs(depthGradient), vec2(environment.shadowParams.y));
            float sum = 0.0;
            for (int x = -2; x <= 2; ++x) {
                for (int y = -2; y <= 2; ++y) {
                    float weight = float((3 - abs(x)) * (3 - abs(y)));
                    vec2 offset = vec2(x, y) * environment.shadowParams.y;
                    float receiverDepth = projected.z + dot(depthGradient, offset) - bias;
                    sum += weight * texture(shadowMap, vec3(projected.xy + offset, receiverDepth));
                }
            }
            visibility = sum / 81.0;
        }
    }
    vec3 direct = pbrDirect(albedo, n, viewDirection, lightDirection, metallic, roughness);
    fragColor = vec4(albedo * environment.ambient.rgb * (1.0 - metallic)
        + environment.sunColor.rgb * direct * visibility, 1.0);
}
