// mesh_flags.glsl — the level mesh's per-vertex flag bits, r_mesh.h's RB_MESH_* (one copy, for the
// raster shaders, the flashlight's shadow pass, and pt_common.glsl's includers; model_fade.glsl
// holds the fade bits), and the face, draw-or-cast and alpha-test rules they share.
#ifndef MESH_FLAGS_GLSL
#define MESH_FLAGS_GLSL

const int FLAG_FLAT     = 0x1;   // matches RB_MESH_FLAT in r_mesh.h
const int FLAG_MASKED   = 0x2;   // matches RB_MESH_MASKED
const int FLAG_SPRITE   = 0x4;   // matches RB_MESH_SPRITE
const int FLAG_PSPRITE  = 0x8;   // matches RB_MESH_PSPRITE
const int FLAG_SKY      = 0x10;  // matches RB_MESH_SKY (NDC backdrop quad)
const int FLAG_EMISSIVE = 0x20;  // matches RB_MESH_EMISSIVE: a sprite that is itself a light
const int FLAG_SKYDOME  = 0x40;  // matches RB_MESH_SKYDOME (world-space sky occluder)
const int FLAG_BLOB     = 0x80;  // matches RB_MESH_BLOB (blob-shadow decal)
const int FLAG_SHADOW   = 0x200; // matches RB_MESH_SHADOW
const int FLAG_MODEL    = 0x400; // matches RB_MESH_MODEL: a triangle of a pickup's model

// DOOM-0539: a light inside a pickup's model feeds the emitter list; it is never a surface.
bool meshModelLight(int flags) { return (flags & (FLAG_MODEL | FLAG_SPRITE)) == FLAG_MODEL; }

// DOOM-0267: a sidedef's face, drawn from its front only. Its normal points into its own
// sidedef's sector. Flats, sprites, the psprite, both sky kinds and blob decals are not
// sidedef faces. A model's light triangles pass too; mesh.frag drops them whole.
bool meshSidedefFace(int flags)
{
    return (flags & (FLAG_FLAT | FLAG_SPRITE | FLAG_PSPRITE | FLAG_SKY | FLAG_SKYDOME | FLAG_BLOB)) == 0;
}

// Sprites and two-sided masked mid-walls store transparency as palette index 0, so their
// texels are alpha-tested. A model is not: its UVs run across its HD atlas, not this art.
bool meshAlphaTested(int flags)
{
    return (flags & (FLAG_SPRITE | FLAG_MASKED)) != 0 && (flags & FLAG_MODEL) == 0;
}

#endif // MESH_FLAGS_GLSL
