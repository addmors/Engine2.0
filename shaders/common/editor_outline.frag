#version 460
#ifndef CANDY_OPENGL
#extension GL_GOOGLE_include_directive : require
#endif
#include "inc/api.glsl"
layout(CANDY_SET(0) binding=0) uniform sampler2D maskTexture;
layout(location=0) out vec4 color;
CANDY_PUSH uniform OutlinePass { int selectionChannel; };
void main() {
    ivec2 size = textureSize(maskTexture, 0);
    ivec2 pixel = ivec2(gl_FragCoord.xy);
    vec4 center = texelFetch(maskTexture, pixel, 0);
    bool selection = selectionChannel == 0;
    vec3 tint = selection ? vec3(1.0, 0.65, 0.08) : vec3(0.2, 0.8, 1.0);
    color = vec4(0.0);
    gl_FragDepth = 1.0;
    // Each pass reads only its own silhouette. Hover cannot swallow selection edges.
    if (!selection && center.r > 0.5) { return; }
    if (center[selectionChannel] > 0.5) {
        color = vec4(tint, selection ? 0.22 : 0.14);
        gl_FragDepth = center.b;
        return;
    }
    bool edge = false;
    float edgeDepth = 1.0;
    for (int y = -3; y <= 3; ++y) {
        for (int x = -3; x <= 3; ++x) {
            if (x*x + y*y > 9) { continue; }
            ivec2 samplePixel = pixel + ivec2(x, y);
            if (any(lessThan(samplePixel, ivec2(0))) || any(greaterThanEqual(samplePixel, size))) { continue; }
            vec4 sampleMask = texelFetch(maskTexture, samplePixel, 0);
            if (sampleMask[selectionChannel] > 0.5 && (selection || sampleMask.r < 0.5)) {
                edge = true;
                edgeDepth = min(edgeDepth, sampleMask.b);
            }
        }
    }
    if (edge) {
        color = vec4(tint, 1.0);
        gl_FragDepth = edgeDepth;
    }
}
