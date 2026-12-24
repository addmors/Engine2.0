#version 460
#ifndef CANDY_OPENGL
#extension GL_GOOGLE_include_directive : require
#endif
#include "inc/api.glsl"
#include "inc/static.glsl"
layout(location = 0) in vec2 ndc;
layout(location = 0) out vec4 fragColor;
void main()
{
    // The uploaded projection already includes Vulkan Y and depth conversion.
    vec4 farPoint = environment.inverseViewProjection * vec4(ndc, 1.0, 1.0);
    vec3 ray = normalize(farPoint.xyz / farPoint.w - environment.camera.xyz);
    float up = clamp(ray.y, -1.0, 1.0);
    vec3 horizon = vec3(0.78, 0.87, 0.96);
    vec3 sky = up > 0.0
        ? mix(horizon, vec3(0.16, 0.34, 0.68), pow(up, 0.55))
        : mix(horizon, vec3(0.24, 0.26, 0.30), pow(-up, 0.4));
    float sunAmount = max(dot(ray, -normalize(environment.sunDirection.xyz)), 0.0);
    sky += environment.sunColor.rgb * (pow(sunAmount, 1200.0) * 4.0 + pow(sunAmount, 12.0) * 0.22);
    fragColor = vec4(sky, 1.0);
}
