layout(location = 4) in ivec4 boneIds;
layout(location = 5) in vec4 boneWeights;
layout(CANDY_SET(0) binding = 3, std430) readonly buffer Instances {
    mat4 models[];
} instances;

mat4 skinMatrix()
{
    mat4 skin = mat4(1.0);
    if (any(notEqual(boneWeights, vec4(0.0)))) {
        skin = mat4(0.0);
        for (int i = 0; i < 4; ++i) {
            // Zero-weight influences can contain the shared Vertex sentinel -1.
            if (boneWeights[i] > 0.0) {
                skin += boneWeights[i] * instances.models[draw.boneOffset + uint(boneIds[i])];
            }
        }
    }
    return skin;
}
