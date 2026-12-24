#version 460
#ifndef CANDY_OPENGL
#extension GL_GOOGLE_include_directive : require
#endif
#include "inc/api.glsl"
#include "inc/static.glsl"
layout(location=0) out uint id;
layout(location=1) out vec4 mask;
void main(){id=draw.objectId; mask=vec4(draw.instanced,draw.hovered,gl_FragCoord.z,1.0);}
