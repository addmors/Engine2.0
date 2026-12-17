#version 460
#extension GL_GOOGLE_include_directive : require
#include "inc/static.glsl"

layout(set = 0, binding = 1) uniform sampler2D textures[5];
layout(set = 0, binding = 2) uniform sampler2D shadowMap;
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
    float diffuse = max(dot(n, lightDirection), 0.0);
    vec3 viewDirection = normalize(environment.camera.xyz - worldPosition);
    vec3 halfway = normalize(lightDirection + viewDirection);
    float shininess = draw.skinned != 0 ? 24.0 : (draw.terrain != 0 ? 16.0 : 32.0);
    float strength = draw.skinned != 0 ? texture(textures[2], textureUV).r : (draw.terrain != 0 ? 0.02 : 0.15);
    float specular = pow(max(dot(n, halfway), 0.0), shininess) * strength;
    float visibility = 1.0;
    if (environment.shadowParams.x > 0.5) {
        vec4 light = environment.lightViewProjection * vec4(worldPosition, 1.0);
        vec3 projected = light.xyz / light.w;
        projected.xy = projected.xy * 0.5 + 0.5;
        if (projected.z <= 1.0) {
            visibility = 0.0;
            for (int x = -1; x <= 1; ++x) {
                for (int y = -1; y <= 1; ++y) {
                    float depth = texture(shadowMap, projected.xy + vec2(x,y) * environment.shadowParams.y).r;
                    visibility += projected.z - 0.0015 > depth ? 0.0 : 1.0;
                }
            }
            visibility /= 9.0;
        }
    }
    fragColor = vec4(albedo * (environment.ambient.rgb + environment.sunColor.rgb * diffuse * visibility)
        + environment.sunColor.rgb * specular * visibility, 1.0);
}
