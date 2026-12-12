// mesh_vertex.glsl — the level mesh's vertex attributes (r_mesh.c's vertex layout), one copy
// for the world pass (mesh.vert) and the flashlight's shadow pass (shadow.vert). blob.vert
// declares only the three it reads, at these same locations.
#ifndef MESH_VERTEX_GLSL
#define MESH_VERTEX_GLSL

layout(location = 0) in vec3  inPos;
layout(location = 1) in vec3  inNormal;
layout(location = 2) in vec2  inUV;
layout(location = 3) in float inLight;
layout(location = 4) in int   inTexnum;
layout(location = 5) in int   inFlags;

#endif // MESH_VERTEX_GLSL
