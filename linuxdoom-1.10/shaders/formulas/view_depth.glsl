// view_depth.glsl — the tags mesh.frag writes in DIRECT's alpha (viewZ), one copy for the
// writer and its readers: ssao.frag, the bloom extract and composite.frag (both through
// scene_recombine.glsl). A world pixel carries its forward depth, at least 1; a world
// sprite carries that depth negated, so SSAO skips it. DIRECT is a 16-bit float target
// (largest finite value 65504), so every tag is a value it stores exactly.
#ifndef VIEW_DEPTH_GLSL
#define VIEW_DEPTH_GLSL

const float VIEWZ_SKY        = 60000.0;   // the sky; r_vulkan.cpp clears DIRECT to it too
const float VIEWZ_SKY_MIN    = 50000.0;   // the readers' sky test: at or past this, no surface
const float VIEWZ_WORLD_MAX  = 49152.0;   // a world depth's cap, below the sky test (the far plane is 100000)
const float VIEWZ_WEAPON     = -0.5;      // the weapon psprite (DOOM-0378), apart from every sprite
const float VIEWZ_SPRITE_MAX = -1.0;      // a world sprite's tag is at most this

#endif // VIEW_DEPTH_GLSL
