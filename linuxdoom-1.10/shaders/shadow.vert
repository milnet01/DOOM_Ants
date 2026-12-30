#version 450
//
// DOOM-0170 L2c — flashlight cast-shadow map, vertex stage (Pass A, §4.4).
//
// Renders the world mesh depth-only from the flashlight's point of view so mesh.frag
// can later test each fragment against it (3x3 PCF) and shadow the DOOM-0044 raster
// flashlight cone. lightVP is the light's view-projection, built CPU-side each torch-on
// frame exactly like the camera matrix (Mat4LookAt * Mat4PerspectiveH), at the eye and
// along the view yaw.
//
// Exclusions: the NDC weapon psprite and the sky (flat backdrop + world dome) must never
// cast, so their verts are pushed past the far plane (z > w) and clipped away. Ordinary
// walls/flats AND monster/item billboards fall through and cast their true silhouette
// (the fragment stage alpha-tests the cut-outs).
//
layout(push_constant) uniform Push {
    mat4 lightVP;
    int  numWall;   // material-id offsets, so the fragment stage maps texnum -> bindless id
    int  numFlat;
} pc;

#include "formulas/mesh_vertex.glsl"   // mesh.vert's attributes; inNormal and inLight unused here

layout(location = 0) out vec2 vUV;
layout(location = 1) flat out int vTexnum;
layout(location = 2) flat out int vFlags;

#include "formulas/mesh_flags.glsl"

// DOOM-0718: on in g.shadowSolidPipeline, which has no fragment stage: the level's cut-outs
// are dropped here, and g.shadowPipeline draws them after.
layout(constant_id = 0) const bool kSolidLevel = false;

void main()
{
    vUV     = inUV;
    vTexnum = inTexnum;
    vFlags  = inFlags;
    // Weapon psprite (NDC) + sky must not cast: emit a clipped vertex (z > w).
    if ((inFlags & (FLAG_PSPRITE | FLAG_SKY | FLAG_SKYDOME)) != 0
        || (kSolidLevel && meshAlphaTested(inFlags)))
    {
        gl_Position = vec4(0.0, 0.0, 2.0, 1.0);
        return;
    }
    gl_Position = pc.lightVP * vec4(inPos, 1.0);
}
