// mesh_push.glsl — the push-constant block mesh.vert and mesh.frag share (one push-constant
// range, so both stages must see the same block). r_vulkan.cpp fills it each frame from
// RB_Vulkan_RenderView. Include after formulas/gi_probe.glsl and formulas/raster_lights.glsl,
// which declare ProbesRO, TriSs and LightsRO.
//
// mvp and extralight are vertex-only; the fragment stage reads the rest: yaw pans the sky
// panorama, numWall/numFlat give the material-id offsets (walls|flats|sprites), eyeX/Y/Z
// place the camera (flashlight, highlights, facing and view-depth tests), and the fields
// below carry the flashlight, GI probes, light grid and fixed colormap. The vertex stage
// reads the probes and the light grid too, for Things (DOOM-0642 B5).
#ifndef MESH_PUSH_GLSL
#define MESH_PUSH_GLSL

layout(push_constant) uniform Push {
    mat4  mvp;          // projection * view, column-major (Vulkan clip space)
    float extralight;   // muzzle-flash view brighten, added to every shade [0,1]
    float yaw;          // view yaw, radians
    float eyeX;         // camera world position (separate floats: tight push-
    float eyeY;         // constant packing, no vec3 16-byte alignment hole)
    float eyeZ;
    int   numWall;      // flats start at this id; sprites at numWall + numFlat
    int   numFlat;
    float flashlight;   // DOOM-0044 headlamp on/off (1=on); Solid raster cone
    // DOOM-0170 L1a/L1b: baked SH-L1 GI probes + the light grid, read in raster (RT-off).
    // 64-bit device addresses (8-byte aligned; byte offset 96/112, probeCount at 120)
    // keep the block under the 128 B guaranteed floor.
    ProbesRO probes;    // baked SH-L1 probe lattice (DOOM-0652 B3; 0 if no bake)
    uint     skyTint;   // DOOM-0509: the level's sky tint, packUnorm4x8; for the sky's mist
    uint     pad0;      // free
    LightsRO lights;    // DOOM-0652: the light grid
    uint     probeCount; // probes on the lattice; 0 disables the bounce and the lights
    // DOOM-0455: RB_FIXED_* (formulas/fixed_colormap.glsl) at offset 124. The block is
    // now 128 B, the guaranteed floor: past pad0 the next field needs a buffer.
    uint     fixedMode;
} pc;

#endif // MESH_PUSH_GLSL
