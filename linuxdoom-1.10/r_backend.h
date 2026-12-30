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
//    Renderer back-end seam (DOOM-0026). Lets the Classic software renderer
//    and the Vulkan 3D renderer (Solid and Ultra) be selected at runtime,
//    behind one plain-C interface. See docs/specs/DOOM-0026-renderer-backend.md.
//
//-----------------------------------------------------------------------------

#ifndef __R_BACKEND__
#define __R_BACKEND__

#include "doomtype.h"
#include "d_player.h"

typedef enum
{
    RB_CLASSIC,         // the original software renderer
    RB_RT3D,            // Ultra: Vulkan, HD art; needs hardware ray tracing
    RB_RASTER3D,        // Solid: Vulkan, the original art; runs without hardware RT
    RB_NUMMODES
} rendermode_t;

typedef struct
{
    const char* name;
    boolean     (*Available)(void);             // can this run on this machine?
    void        (*Init)(void);
    void        (*SetResolution)(int w, int h);
    void        (*RenderPlayerView)(player_t* player);  // the world view
    void        (*Present)(void);               // composite UI + world, flip
    void        (*Shutdown)(void);
    void        (*BuildLevel)(void);            // optional: per-level scene build
} renderer_backend_t;

// Selected mode, persisted via m_misc.c's defaults[] table. Holds an RB_*
// value; typed int so it matches default_t.location (an int*).
extern int rendermode;

// RB_VulkanProbe moved to rb_vulkan.h (DOOM-0405). Its only two callers are
// r_backend.c and r_vulkan.cpp itself, and that header is the one both include,
// so the declaration now sits where the definition can be checked against it.

// Resolve + init the back-end. Clamps `rendermode` to one that is actually
// available (always at least Classic). Call once, after I_InitGraphics.
void RB_Init(void);

// Frame hooks the main loop (D_Display) calls through the active back-end.
void RB_RenderPlayerView(player_t* player);
void RB_Present(void);

// The window's drawable size changed (i_video.c). Vulkan rebuilds its swapchain at the
// next present: not every window system reports a resize as an out-of-date swapchain.
void RB_SetResolution(int w, int h);

// Render interpolation (DOOM-0048): the single-player loop snapshots the player
// view each tic and sets a sub-tic fraction so the 3D back-ends can present a
// smooth camera between 35 Hz tics. Render-only; the simulation is untouched.
// Net/demo/Classic call RB_InterpDisable() to render the live tic state.
void RB_InterpReset(player_t* player);     // snap both ends to now; disable
void RB_InterpSnapshot(player_t* player);  // a tic ran: shift current -> previous
void RB_InterpSetFrac(double frac);        // [0,1] sub-tic fraction; enable
void RB_InterpDisable(void);               // render the live tic state, no lerp
double RB_TicClockSeconds(void);           // the effects' clock when tics are paced by pictures, else -1

// Per-level scene build, called at the end of P_SetupLevel. No-op under
// Classic; the 3D back-end converts the map to meshes + acceleration structures.
void RB_BuildLevel(void);

// Ask to switch back-end at runtime (the menu); an unavailable mode is ignored.
// Only records the request: RB_ApplyPendingMode makes the switch between frames
// (DOOM-0456), because the menu can be reached from inside a frame.
void RB_SetMode(rendermode_t mode);

// The mode the next frame will use: a pending request, else rendermode.
rendermode_t RB_RequestedMode(void);

// Make a pending switch, if any. Call only between frames. Returns true when
// rendermode changed.
boolean RB_ApplyPendingMode(void);

// The palette the engine just set (I_SetPalette's argument). The 3D tiers show
// a flash palette as a blend over the frame (DOOM-0379); kept here, not in the
// back-end, so a flash survives a switch between tiers.
void RB_SetPalette(const byte* pal);

// A screen melt is starting (D_Display, beside wipe_StartScreen). The 3D tiers
// keep the picture on screen now so their world melts away with the 2D screen
// (DOOM-0379); Classic needs nothing, as its world is in screens[0].
void RB_WipeStart(void);

// Menu helpers: display name for a mode, and whether it can be selected now.
const char* RB_ModeName(rendermode_t mode);
// As RB_ModeName, but for a MENU value column: adds a short reason when this is
// the only mode the machine can run, so the row that will not change says why
// (DOOM-0026 INV-4's display half). Returns a pointer to a static buffer.
const char* RB_ModeMenuName(rendermode_t mode);
boolean     RB_ModeAvailable(rendermode_t mode);
// Next selectable mode in the menu's fidelity order (Classic -> Solid -> Ultra),
// skipping modes unavailable on this machine; returns `cur` if none other fits.
rendermode_t RB_NextAvailableMode(rendermode_t cur);

// DOOM-0617: the graphics preset and the ray-tracing settings, persisted under
// the same names by m_misc.c. The decisions are gfx_settings.h's; these apply
// them. rt_mode picks the view in both 3D tiers: RTM_FULL draws the traced
// frame, RTM_OFF and RTM_EFFECTS the rasterised one.
extern int   gfx_preset;     // GFX_*: written on save, from the rows (RB_GfxPreset)
extern int   rt_mode;        // RTM_*
extern int   rt_shadows;     // Traced Shadows, 0 / 1
extern int   rt_ao;          // Traced Corner Shading, 0 / 1
extern int   rt_quality;     // RTQ_*: Trace Quality
extern char* gfx_gpu_id;     // the GPU the hardware test measured (B5)

boolean RB_RtCapable(void);           // can this machine trace at all (Ultra available)
void    RB_SetRtMode(int mode);       // set rt_mode and apply it to the view now
void    RB_ToggleRtMode(void);        // the `~` key: Off <-> the last mode not Off
void    RB_ApplyGfxPreset(int preset);
int     RB_GfxPreset(void);           // the preset the rows match, or GFX_CUSTOM

#endif
