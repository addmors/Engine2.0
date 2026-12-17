#version 460
layout(location=0) in vec3 position;
layout(location=1) in vec2 uv;
layout(location=2) in ivec4 bones;
layout(location=0) out vec3 color;
void main() {
    gl_Position = vec4(position, 1.0);
    color = vec3(uv, 0.5 + float(bones.x) * 0.01);
}
