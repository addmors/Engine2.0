// Shared physically based directional lighting,
// with weighted PCF 5x5 shadow mapping. Pulls in the camera/light/shadow UBO blocks.

#include "inc/camera.ubo"
#include "inc/light.ubo"
#include "inc/shadow.ubo"

#include "inc/pbr.glsl"
uniform float uMetallic;
uniform float uRoughness;

layout(binding = 8) uniform sampler2DShadow uShadowMap;

// Tangent-space normal mapping (Gram-Schmidt re-orthogonalized TBN).
vec3 mappedNormal(sampler2D normalMap, vec3 vertexNormal, vec3 tangent, vec2 uv)
{
    const vec3 sampled = texture(normalMap, uv).xyz * 2.0 - 1.0;
    const vec3 n = normalize(vertexNormal);
    const vec3 t = normalize(tangent - n * dot(tangent, n));
    const vec3 b = cross(n, t);
    return normalize(t * sampled.x + b * sampled.y + n * sampled.z);
}

vec3 shade(vec3 albedo, vec3 normal, vec3 worldPos)
{
    vec3 lightDir = normalize(-light.sunDirection.xyz); // towards the sun

    // weighted PCF 5x5 shadow sampling.
    vec4 lightSpace = shadow.lightViewProjection * vec4(worldPos, 1.0);
    vec3 proj = lightSpace.xyz / lightSpace.w * 0.5 + 0.5;
    // Derivatives must be evaluated before divergent shadow bounds checks.
    vec3 dx = dFdx(proj);
    vec3 dy = dFdy(proj);
    float determinant = dx.x * dy.y - dx.y * dy.x;
    vec2 depthGradient = vec2(0.0);
    if (abs(determinant) > 1e-10) {
        depthGradient = vec2(dy.y * dx.z - dx.y * dy.z,
                             dx.x * dy.z - dy.x * dx.z) / determinant;
    }
    float shadowFactor = 1.0;
    if (shadow.params.x > 0.5) {
        if (proj.z > 0.0 && proj.z < 1.0
            && all(greaterThanEqual(proj.xy, vec2(0.0)))
            && all(lessThanEqual(proj.xy, vec2(1.0)))) {
            // Compare before bilinear filtering; a weighted 5x5 PCF softens the edge.
            // Account for the receiver's slope across the full PCF footprint.
            float bias = 0.00002 + dot(abs(depthGradient), vec2(shadow.params.y));
            float sum = 0.0;
            for (int x = -2; x <= 2; ++x) {
                for (int y = -2; y <= 2; ++y) {
                    float weight = float((3 - abs(x)) * (3 - abs(y)));
                    vec2 offset = vec2(x, y) * shadow.params.y;
                    float receiverDepth = proj.z + dot(depthGradient, offset) - bias;
                    sum += weight * texture(uShadowMap, vec3(proj.xy + offset, receiverDepth));
                }
            }
            shadowFactor = sum / 81.0;
        }
    }

    const vec3 viewDir = normalize(camera.position.xyz - worldPos);
    float metallic = clamp(uMetallic, 0.0, 1.0);
    vec3 direct = pbrDirect(albedo, normal, viewDir, lightDir, metallic, uRoughness);
    return albedo * light.ambient.rgb * (1.0 - metallic)
        + light.sunColor.rgb * direct * shadowFactor;
}
