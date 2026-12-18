layout(set = 0, binding = 0, std140) uniform Environment {
    mat4 viewProjection;
    vec4 camera;
    vec4 sunDirection;
    vec4 sunColor;
    vec4 ambient;
    mat4 lightViewProjection;
    vec4 shadowParams;
    mat4 inverseViewProjection;
} environment;

layout(push_constant, std430) uniform Draw {
    mat4 model;
    vec4 color;
    uint terrain;
    uint instanced;
    uint skinned;
    uint boneOffset;
    vec4 material;
} draw;
