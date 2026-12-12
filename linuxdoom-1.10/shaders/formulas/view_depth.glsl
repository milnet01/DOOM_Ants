// view_depth.glsl — the tags mesh.frag writes in DIRECT's alpha (viewZ), one copy for the
// writer and its readers: ssao.frag, the bloom extract and composite.frag (both through
// scene_recombine.glsl). A world pixel carries its forward depth, at least 1; a world
// sprite carries that depth negated, so SSAO skips it.
#ifndef VIEW_DEPTH_GLSL
#define VIEW_DEPTH_GLSL

const float VIEWZ_SKY        = 100000.0;  // the sky; r_vulkan.cpp clears DIRECT to it too
const float VIEWZ_SKY_MIN    = 50000.0;   // the readers' sky test: at or past this, no surface
const float VIEWZ_WEAPON     = -0.5;      // the weapon psprite (DOOM-0378), apart from every sprite
const float VIEWZ_SPRITE_MAX = -1.0;      // a world sprite's tag is at most this

#endif // VIEW_DEPTH_GLSL
