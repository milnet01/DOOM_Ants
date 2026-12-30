// Emacs style mode select   -*- C -*-
//-----------------------------------------------------------------------------
//
// Copyright(C) 1993-1996 Id Software, Inc.
// Copyright(C) 2026 DOOM_Ants contributors
//
// This program is free software; you can redistribute it and/or
// modify it under the terms of the GNU General Public License
// as published by the Free Software Foundation; either version 2
// of the License, or (at your option) any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License for more details.
//
// DESCRIPTION:
//    The Vulkan back-end's entry points (DOOM-0405) -- one declaration each,
//    seen by the C++ side that defines them and the C side that calls them.
//
//    Before this header the C side hand-wrote its own `extern` for every one of
//    them, so the two sides were independent copies of the same signature with
//    nothing comparing them. Both are plain C linkage, so a signature that
//    changed on one side and not the other LINKED, and the mismatch surfaced at
//    run time as a corrupt argument rather than at build time as an error. That
//    is the whole reason this file exists; there is no other.
//
//    Why it is not r_backend.h. That header pulls d_player.h and the rest of the
//    DOOM C headers, which are not C++-clean, so r_vulkan.cpp cannot include it
//    -- which is exactly how the copies came about. This header includes only
//    r_mesh.h and run_ledger.h, neither of which pulls in a DOOM header. Keep it that way: anything added here that drags in
//    a DOOM header puts r_vulkan.cpp back on its own hand-written copies.
//
//    The settings r_vulkan.cpp defines and the C side reads or writes are declared
//    here too, for the same reason.
//
//    What r_vulkan.cpp IMPORTS from the C side is deliberately NOT here: those names
//    are defined in C, and their own headers are the ones that are not C++-clean.
//    r_vulkan.cpp mirrors them near its top, with the reasoning at the mirror site;
//    `gamemode` is an enum there mirrored as a plain int, whose width this relies on.
//    They stay unchecked copies.
//
//-----------------------------------------------------------------------------

#ifndef __RB_VULKAN__
#define __RB_VULKAN__

#include "r_mesh.h"     // rb_view_t -- the POD camera handed across the seam
#include "run_ledger.h" // rl_facts_t -- no DOOM headers either

#ifdef __cplusplus
extern "C" {
#endif

// Headless capability probe: the best tier this machine supports, as an RB_*
// value. Needs no window or surface, so RB_Init calls it before anything is
// created. Declared here rather than in r_backend.h so the definition in
// r_vulkan.cpp is checked against it.
int  RB_VulkanProbe(void);

// want_rt: require the hardware ray-tracing extensions. Nonzero if this machine
// can run the back-end on those terms.
int  RB_Vulkan_Available(int want_rt);

// 0 when no device can present and run the 3D renderer: Vulkan is torn down, the
// window is left for Classic to recreate, and Available() reports no 3D tier after.
int  RB_Vulkan_Init(void);
void RB_Vulkan_SetResolution(int w, int h);
void RB_Vulkan_RenderView(const rb_view_t* view);
void RB_Vulkan_SetOverlay(const unsigned char* pixels, int w, int h);
// DOOM-0379: this frame's palette flash, out = scale * frame + bias per channel
// (bias in [0,1]). scale NULL means no flash.
void RB_Vulkan_SetTint(const float* scale, const float* bias);
// DOOM-0379 screen melt. WipeStart: a melt begins, so keep the world now on
// screen. SetWipe: this frame's melt -- ncols two-pixel columns, each moved
// cols[i] of `rows` rows down (below zero counts as zero). ncols 0: no melt.
void RB_Vulkan_WipeStart(void);
void RB_Vulkan_SetWipe(const int* cols, int ncols, int rows);
void RB_Vulkan_Present(void);
void RB_Vulkan_Shutdown(void);
void RB_Vulkan_BuildLevel(void);
// DOOM-0456: rendermode moved between Solid and Ultra without a re-init. Leaving
// Ultra puts back the all-paletted HD set, so Solid keeps DOOM's own art.
void RB_Vulkan_TierChanged(void);
// DOOM-0283: nonzero if the HD asset root holds materials.csv, i.e. Ultra will
// load HD art rather than fall back to the original art. Needs no device.
int  RB_Vulkan_HdArtFound(void);
// DOOM-0502: fills the GPU and swapchain facts of a frameledger run's header.
void RB_Vulkan_LedgerFacts(rl_facts_t* f);
// DOOM-0622: the output's size and the size the world is drawn at this frame.
void RB_Vulkan_RenderSize(int* outW, int* outH, int* drawW, int* drawH);

// DOOM-0650: the light lab (`-lightlab`). The map starts lit by the sky alone; each
// bit below puts one kind of light back. i_video.c's number keys flip them live.
// The handheld torch is rb_flashlight, not a bit here.
enum
{
    LAB_WALLS  = 1 << 0,   // wall textures that are lights (screens, light strips)
    LAB_FLATS  = 1 << 1,   // floor and ceiling lights, glowing liquids included
    LAB_LAMPS  = 1 << 2,   // light sprites and model lights: lamps, torches, candles
    LAB_GLOW   = 1 << 3,   // every light's own glow, as seen by the eye
    LAB_ROOM   = 1 << 4,   // light with no source: the room's brightness number, the traced
                           // ambient floor and the traced fog's indoor sky floor
    LAB_BOUNCE = 1 << 5,   // light from the lights above, bounced (the GI bake)
    LAB_MUZZLE = 1 << 6,   // the muzzle flash
    LAB_ALL    = (1 << 7) - 1
};
extern int rb_lightlab;    // LAB_* bits; read only under -lightlab

extern int rb_rtdebug;     // the path tracer's view: 0 = off (raster), 6 = denoised, 1-4 diagnostics
extern int rb_rtdebug_menu;   // DOOM-0135: 1 = the `~` key cycles the diagnostic views
extern int rb_renderscale; // the traced view's render size, percent of the display

// The settings the menu, the config file and the hotkeys change. Each one's meaning and
// range is written at its definition, in r_vulkan.cpp beside rb_lightlab.
extern int rb_wireframe;
extern int rb_flashlight;
extern int rb_upscaler, rb_exposure, rb_sharpness;
extern int rb_drs;
extern int rt_pace;
extern int rb_ssao;
extern int rb_profile;
extern int rb_detile;
extern int rb_surface_detail;
extern int rb_specular;
extern int rb_filth;
extern int rb_wet;
extern int rb_fog;
extern int rb_bloom, rb_bloom_rt;
#ifdef DOOM_DEV
extern int rb_devshot;     // the developer screenshot request, in presents
#endif

#ifdef __cplusplus
}
#endif

#endif
