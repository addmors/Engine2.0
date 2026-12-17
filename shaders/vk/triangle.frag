#version 460
layout(location=0) in vec3 color;
layout(location=0) out vec4 outColor;
layout(set=0,binding=0,std140) uniform Frame { vec4 tint; } frame;
layout(set=0,binding=1) uniform sampler2D srgbTexture;
layout(set=0,binding=2) uniform sampler2D linearTexture;
layout(set=0,binding=3,std430) readonly buffer Data { vec4 multiplier; } data;
void main() {
    outColor = mix(texture(srgbTexture,color.xy),texture(linearTexture,color.xy),0.25)
        * frame.tint * data.multiplier;
}
