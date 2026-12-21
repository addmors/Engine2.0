#version 460
#extension GL_GOOGLE_include_directive : require
#include "inc/static.glsl"
layout(location=0) out uint id;
layout(location=1) out vec4 mask;
void main(){id=draw.terrain; mask=vec4(draw.instanced,draw.skinned,gl_FragCoord.z,1.0);}
