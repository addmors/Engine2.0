#version 460
#extension GL_GOOGLE_include_directive : require
#include "inc/static.glsl"

layout(set = 0, binding = 1) uniform sampler2D textures[5];
layout(location = 0) in vec3 worldPosition;
layout(location = 1) in vec3 worldNormal;
layout(location = 2) in vec2 textureUV;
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
    vec3 lightDirection = normalize(-environment.sunDirection.xyz);
    float diffuse = max(dot(n, lightDirection), 0.0);
    vec3 viewDirection = normalize(environment.camera.xyz - worldPosition);
    vec3 halfway = normalize(lightDirection + viewDirection);
    float shininess = draw.terrain != 0 ? 16.0 : 32.0;
    float strength = draw.terrain != 0 ? 0.02 : 0.15;
    float specular = pow(max(dot(n, halfway), 0.0), shininess) * strength;
    fragColor = vec4(albedo * (environment.ambient.rgb + environment.sunColor.rgb * diffuse)
        + environment.sunColor.rgb * specular, 1.0);
}
