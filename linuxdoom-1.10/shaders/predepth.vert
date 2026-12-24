#version 450
#extension GL_EXT_buffer_reference     : require
#extension GL_EXT_scalar_block_layout  : require
//
// DOOM-0811 — the raster view's depth-only draw of the level mesh, before the shaded one, so
// that a pixel behind a nearer wall fails the depth test instead of being shaded. It must
// never write a depth nearer than what mesh.frag goes on to paint there, or the pixel stays
// sky. So a face mesh.frag may discard writes none: masked art, and a wall seen from behind
// or so nearly edge-on that rounding decides.
//
#include "formulas/gi_probe.glsl"        // mesh_push.glsl's buffer types
#include "formulas/raster_lights.glsl"
#include "formulas/mesh_push.glsl"
#include "formulas/mesh_vertex.glsl"
#include "formulas/mesh_flags.glsl"

void main()
{
    gl_Position = pc.mvp * vec4(inPos, 1.0);
    const float behind = meshSidedefFace(inFlags)
                       ? dot(inNormal, inPos - vec3(pc.eyeX, pc.eyeY, pc.eyeZ)) : -2.0;
    if (meshAlphaTested(inFlags) || behind > 1.0)
        gl_Position = vec4(2.0, 2.0, 2.0, 1.0);   // dropped whole, as mesh.vert drops it
    else if (behind > -1.0)
        gl_Position.z = gl_Position.w;   // at the far plane: should a triangle's corners
                                         // disagree, it only gets deeper, never nearer
}
