#ifndef CANDY_SHADER_API
#define CANDY_SHADER_API
#ifdef CANDY_OPENGL
#define CANDY_SET(index)
#define CANDY_PUSH layout(std140, binding=4)
#define CANDY_SHADOW_BINDING 6
#define gl_VertexIndex gl_VertexID
#define gl_InstanceIndex (gl_InstanceID + gl_BaseInstance)
#else
#define CANDY_SET(index) set=index,
#define CANDY_PUSH layout(push_constant)
#define CANDY_SHADOW_BINDING 2
#endif
#endif
