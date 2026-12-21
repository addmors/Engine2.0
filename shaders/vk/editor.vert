#version 460
#extension GL_GOOGLE_include_directive : require
#include "inc/static.glsl"
layout(location=0) in vec3 position;
void main(){gl_Position=environment.viewProjection*draw.model*vec4(position,1);}
