#version 460 core
layout(location=0) out uint id;
layout(location=1) out vec4 mask;
uniform uint objectId;
uniform vec3 flags;
void main() { id = objectId; mask = vec4(flags.xy, gl_FragCoord.z, 1.0); }
