#version 460 core

// Debug overlays: unlit flat color with alpha (x-ray collider solids, terrain
// collider wireframe). No lighting, no textures, no varyings — the vertex
// stage (skinned.vert / terrain.vert) does all the transforms.

layout(location = 0) out vec4 fragColor;

uniform vec3 uColor;
uniform float uAlpha;

void main()
{
    fragColor = vec4(uColor, uAlpha);
}
