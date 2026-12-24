#include "api.glsl"
layout(CANDY_SET(0) binding = 0, std140) uniform Environment {
    mat4 viewProjection;
    vec4 camera;
    vec4 sunDirection;
    vec4 sunColor;
    vec4 ambient;
    mat4 lightViewProjection;
    vec4 shadowParams;
    mat4 inverseViewProjection;
} environment;

CANDY_PUSH uniform Draw {
    mat4 model;
    vec4 color;
    uint objectId;
    uint instanced;
    uint hovered;
    uint boneOffset;
    vec4 material;
} draw;
