#version 460
#ifndef CANDY_OPENGL
#extension GL_GOOGLE_include_directive : require
#endif
#include "inc/api.glsl"
#include "inc/static.glsl"
layout(location=0) in vec3 position;
void main(){gl_Position=environment.viewProjection*draw.model*vec4(position,1);}
