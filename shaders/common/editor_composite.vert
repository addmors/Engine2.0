#version 460
#ifndef CANDY_OPENGL
#extension GL_GOOGLE_include_directive : require
#endif
#include "inc/api.glsl"
void main(){vec2 p=vec2((gl_VertexIndex<<1)&2, gl_VertexIndex&2);gl_Position=vec4(p*2-1,0,1);}
