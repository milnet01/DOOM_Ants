// Emacs style mode select   -*- C++ -*- 
//-----------------------------------------------------------------------------
//
// Copyright (C) 1993-1996 by id Software, Inc.
//
// This source is available for distribution and/or modification
// only under the terms of the DOOM Source Code License as
// published by id Software. All rights reserved.
//
// The source is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// FITNESS FOR A PARTICULAR PURPOSE. See the DOOM Source Code License
// for more details.
//
// DESCRIPTION:
//	The Video menus: Classic's (RendererDef) and the 3D tiers' crisp one
//	(VideoDef), their rows' values, and the handlers that change each
//	setting.
//
//-----------------------------------------------------------------------------

#include <stdio.h>

#include "doomdef.h"
#include "doomstat.h"
#include "i_video.h"
#include "s_sound.h"
#include "sounds.h"

#include "m_menu.h"
#include "m_menu_local.h"

#include "r_backend.h"   // renderer back-end toggle (DOOM-0026)
#include "gfx_settings.h" // the preset and ray-tracing rows (DOOM-0617)
#include "render_scale.h" // the Render Scale row's sizes (DOOM-0622)


//
// CLASSIC VIDEO MENU (RendererDef): what the Options "Video" row opens under
// Classic. DOOM-0211: only the rows Classic reads -- the 3D tiers' settings live
// on VideoDef, and their config keys keep loading and saving. Back returns to
// Options.
//
enum
{
    rm_renderer,
    rm_widescreen,
    rm_fillstretch,
    rm_fps,		// DOOM-0206 (v2): FPS counter moved here from Options (Classic only)
    rm_back,
    rm_end
} renderer_e;

menuitem_t RendererMenu[]=
{
    {1,"",	M_ChangeRenderer,'r'},
    {1,"",	M_ChangeWidescreen,'w'},
    {1,"",	M_ChangeFillScreen,'f'},
    {1,"",	M_ChangeFPS,'p'},
    {1,"",	M_VideoBack,'k'}
};

menu_t  RendererDef =
{
    rm_end,
    &OptionsDef,
    RendererMenu,
    M_DrawRendererMenu,
    60,60,
    0
};

//
// DOOM-0206 (L3): the consolidated crisp VIDEO menu for the 3D tiers (Solid/Ultra).
// A single column (the DOOM cursor is one-dimensional) grouping every render toggle
// plus the new Ray Tracing row, drawn crisp (display-pixel font) by M_DrawVideoMenu —
// which owns the dim, all rows, values, headings AND the skull, so M_Drawer skips its
// generic patch/skull loop for this menu (M_MenuIsCrisp). Reuses the DOOM-0205
// M_Change* handlers, so menu / hotkey / ~/.doomrc stay in lockstep. Entry is
// tier-conditional (M_RendererMenu routes Classic -> RendererDef, 3D -> VideoDef);
// INV-1 keeps VideoDef off the Classic tier. Rows follow spec §4.5's mockup order.
// Spacer rows are status -1 (skipped by cursor movement); Back is status 1.
//
enum
{
    vid_renderer,       // tier selector (Classic/Solid/Ultra) — re-routes on Classic<->3D
    vid_preset,         // Low/Medium/High/Ultra, or Custom (DOOM-0617)
    vid_raytracing,     // Off/Effects/Full within the 3D tiers (DOOM-0617)
    vid_rtshadows,      // Traced Shadows        -- these three show only in
    vid_rtao,           // Traced Corner Shading -- Effects (M_VideoRowHidden)
    vid_rtquality,      // Trace Quality
    vid_upscaler,
    vid_renderscale,
    vid_brightness,     // status 2 slider
    vid_sharpness,      // status 2 slider (DOOM-0599; menu-only, no hotkey twin)
    vid_eff_head,       // "— Effects —" spacer
    vid_flashlight,
    vid_ssao,
    vid_detile,
    vid_surface,        // "Surface Detail" (DOOM-0273; menu-only, no hotkey twin)
    vid_specular,       // "Shine" (DOOM-0103; menu-only, no hotkey twin)
    vid_filth,          // "Dirt & Grime"
    vid_wet,            // "Wet Liquid"
    vid_fog,            // "Volumetric Fog" (DOOM-0266; `;` key's twin)
    vid_bloom,          // "Bloom" (DOOM-0331; menu-only, no hotkey twin)
    vid_disp_head,      // "— Display —" spacer
    vid_widescreen,
    vid_fillscreen,
    vid_fps,            // "FPS Counter"
    vid_pace,           // "Traced Frame Pacing" (DOOM-0277; hides without ray tracing)
    vid_dev_head,       // "— Developer —" spacer
    vid_debugviews,
    vid_profiler,
    vid_back,
    vid_end
} videoitem_e;

menuitem_t VideoMenu[]=
{
    {1,"",	M_ChangeRenderer,'r'},
    {1,"",	M_ChangePreset,'n'},
    {1,"",	M_ChangeRayTracing,'t'},
    // Rows that can be hidden: the jump-key search skips them while hidden (DOOM-0676).
    {1,"",	M_ChangeRtShadows,0},
    {1,"",	M_ChangeRtAo,0},
    {1,"",	M_ChangeRtQuality,0},
    {1,"",	M_ChangeUpscaler,'u'},
    {1,"",	M_ChangeRenderScale,'c'},
    {2,"",	M_ChangeBrightness,'b'},
    {2,"",	M_ChangeSharpness,'a'},
    {-1,"",0},
    {1,"",	M_ChangeFlashlight,'f'},
    {1,"",	M_ChangeSSAO,'s'},
    {1,"",	M_ChangeDetile,'d'},
    {1,"",	M_ChangeSurfaceDetail,'e'},
    {1,"",	M_ChangeSpecular,'h'},
    {1,"",	M_ChangeFilth,'g'},
    {1,"",	M_ChangeWet,'w'},
    {1,"",	M_ChangeFog,'v'},
    {1,"",	M_ChangeBloom,'m'},
    {-1,"",0},
    {1,"",	M_ChangeWidescreen,'i'},
    {1,"",	M_ChangeFillScreen,'l'},
    {1,"",	M_ChangeFPS,'p'},
    {1,"",	M_ChangePacing,0},	// can hide: no jump key (DOOM-0676)
    {-1,"",0},
    {1,"",	M_ChangeDebugViews,'v'},
    {1,"",	M_ChangeProfiler,'o'},
    {1,"",	M_VideoBack,'k'}
};

menu_t  VideoDef =
{
    vid_end,
    &OptionsDef,
    VideoMenu,
    M_DrawVideoMenu,
    60,40,
    0
};

#define NUM_FPS_CORNERS	4	// fpsCorner's values; M_ChangeFPS cycles through them
char	fpsPosNames[NUM_FPS_CORNERS][11]	= {"Off","Top-Left","Top-Centre","Top-Right"};

// The FPS Counter row's value name; out of range (a hand-edited config) reads as Off.
static const char* M_FpsCornerName(void)
{
    return fpsPosNames[(fpsCorner >= 0 && fpsCorner < NUM_FPS_CORNERS) ? fpsCorner : 0];
}
// Temporal upscaler (DOOM-0009 6-d): selector text. rb_upscaler, rb_renderscale
// and rb_drs live in r_vulkan.cpp. The Render Scale row's sizes are render_scale.h's.
extern int	rb_upscaler;
extern int	rb_renderscale;
extern int	rb_drs;			// DOOM-0596: the row's Dynamic choice
extern int	rt_pace;		// DOOM-0277: the Traced Frame Pacing row (r_vulkan.cpp)
void RB_Vulkan_RenderSize(int* outW, int* outH, int* drawW, int* drawH);
extern int	rb_exposure;
extern int	rb_sharpness;	// DOOM-0599 RCAS slider (0 Off .. 5), in r_vulkan.cpp
extern int	rb_rtdebug_menu;	// DOOM-0135 Debug Views toggle
char	upscalerNames[2][8]	= {"Off","TAAU"};
// DOOM-0205: render-effect toggles surfaced in the Video menu (VideoDef). Each is the
// same var bound in m_misc.c defaults[] (so a menu change persists to ~/.doomrc).
extern int	rb_flashlight;		// F key      (rt config: flashlight)
extern int	rb_ssao;		// SSAO       (rt config: ssao)
extern int	rb_detile;		// ] key 0/1/2 (rt config: rt_detile)
extern int	rb_surface_detail;	// DOOM-0273 menu row (config: surface_detail)
extern int	rb_specular;		// DOOM-0103 menu row (config: specular)
extern int	rb_filth;		// [ key      (rt config: rt_filth)
extern int	rb_wet;			// ' key      (rt config: rt_wet)
extern int	rb_profile;		// profiler   (rt config: rt_profile)
char	detileNames[3][7]	= {"Off","2-tap","4-tap"};
extern int	rb_fog;			// DOOM-0011 volumetric fog strength (`;` key; rt config: rt_fog)
char	fogNames[4][6]		= {"Off","Low","Med","High"};
extern int	rb_bloom;		// DOOM-0331 bloom strength (no hotkey; rt config: rt_bloom)
char	bloomNames[4][6]	= {"Off","Low","Med","High"};
extern int	rb_rtdebug;			// r_vulkan.cpp: RT view/debug mode (6 = RT on, 0 = off)
//
// Renderer sub-menu: the 3D back-end + path-tracer upscaler (DOOM-0009 6-d).
//
void M_RendererMenu(int choice)
{
    // DOOM-0206 (L3): tier-conditional entry. Classic keeps the original bitmap
    // RendererDef (INV-1: VideoDef is never shown under RB_CLASSIC); the 3D tiers
    // get the consolidated crisp VideoDef.
    M_SetupNextMenu(rendermode==RB_CLASSIC ? &RendererDef : &VideoDef);
}

// DOOM-0206 (L3): the Video menu's rows as display strings, for the crisp
// renderer (M_DrawCrispMenu), in videoitem_e order.
const char* videoLabels[vid_end] =
{
    "Renderer", "Preset", "Ray Tracing", "Traced Shadows", "Traced Corner Shading",
    "Trace Quality", "Upscaler", "Render Scale", "Brightness", "Sharpness",
    "-  EFFECTS  -",
    "Flashlight", "SSAO", "De-tile", "Surface Detail", "Shine", "Dirt & Grime", "Wet Liquid", "Volumetric Fog",
    "Bloom",
    "-  DISPLAY  -",
    "Widescreen", "Fill Screen", "FPS Counter", "Traced Frame Pacing",
    "-  DEVELOPER  -",
    "Debug Views", "Profiler",
    "Back"
};

// DOOM-0211: Classic's Video menu (RendererDef), drawn crisp under Classic.
const char* rendererLabels[rm_end] =
{
    "Renderer", "Widescreen", "Fill Screen", "FPS Counter", "Back"
};

_Static_assert (vid_end <= MAXCRISPROWS, "VideoDef exceeds MAXCRISPROWS");
_Static_assert (rm_end <= MAXCRISPROWS, "RendererDef exceeds MAXCRISPROWS");


// DOOM-0622: the Render Scale row says what size the world is drawn at, read from
// the renderer each time so a resized window stays true: "1920x1080 (50%)", or
// "Dynamic (1920x1080)" with the size the Dynamic choice is drawing at now.
static const char* M_RenderScaleName(void)
{
    static char buf[40];
    int		ow, oh, dw, dh;

    RB_Vulkan_RenderSize(&ow, &oh, &dw, &dh);
    if (rb_drs)
	snprintf(buf, sizeof buf, "Dynamic (%dx%d)", dw, dh);
    else
	snprintf(buf, sizeof buf, "%dx%d (%d%%)", dw, dh,
		 rb_renderscale < RS_CLAMP_MIN ? RS_CLAMP_MIN
		 : (rb_renderscale > RS_MAX_PCT ? RS_MAX_PCT : rb_renderscale));
    return buf;
}

void M_VideoCrispValue(int i, crispval_t* cv)
{
    switch (i)
    {
      case vid_renderer:   cv->str = (const char*)RB_ModeMenuName(rendermode); break;
      case vid_preset:     cv->str = gfxPresetNames[RB_GfxPreset()]; break;
      case vid_raytracing:
	cv->str = gfxRtModeNames[rt_mode];
	if (rb_rtdebug_menu) cv->valcol = 0x707070FFu;   // greyed while Debug Views owns rb_rtdebug
	break;
      case vid_rtshadows:  cv->str = rt_shadows ? "On" : "Off"; break;
      case vid_rtao:       cv->str = rt_ao ? "On" : "Off"; break;
      case vid_rtquality:  cv->str = gfxQualityNames[rt_quality]; break;
      case vid_upscaler:   cv->str = upscalerNames[(rb_upscaler == 1) ? 1 : 0]; break;
      case vid_renderscale: cv->str = M_RenderScaleName(); break;
      case vid_brightness: cv->slider = 1; cv->num = rb_exposure; cv->den = 15; break;
      case vid_sharpness:  cv->slider = 1; cv->num = rb_sharpness; cv->den = 5; break;
      case vid_flashlight: cv->str = rb_flashlight ? "On" : "Off"; break;
      case vid_ssao:       cv->str = rb_ssao ? "On" : "Off"; break;
      case vid_detile:
	cv->str = detileNames[(rb_detile >= 0 && rb_detile <= 2) ? rb_detile : 0]; break;
      case vid_surface:    cv->str = rb_surface_detail ? "On" : "Off"; break;
      case vid_specular:   cv->str = rb_specular ? "On" : "Off"; break;
      case vid_filth:      cv->str = rb_filth ? "On" : "Off"; break;
      case vid_wet:        cv->str = rb_wet ? "On" : "Off"; break;
      case vid_fog:
	cv->str = fogNames[(rb_fog >= 0 && rb_fog <= 3) ? rb_fog : 0]; break;
      case vid_bloom:
	cv->str = bloomNames[(rb_bloom >= 0 && rb_bloom <= 3) ? rb_bloom : 0]; break;
      case vid_widescreen: cv->str = widescreen ? "On (restart)" : "Off (restart)"; break;
      case vid_fillscreen: cv->str = fillstretch ? "On" : "Off"; break;
      case vid_fps:        cv->str = M_FpsCornerName(); break;
      case vid_pace:       cv->str = rt_pace ? "Even" : "Off"; break;
      case vid_debugviews: cv->str = rb_rtdebug_menu ? "On" : "Off"; break;
      case vid_profiler:   cv->str = rb_profile ? "On" : "Off"; break;
      case vid_back:       cv->centered = 1; break;
      default: break;
    }
}

// DOOM-0617 (spec § 4.2): the Ray Tracing row needs a GPU that traces, and the
// Effects mode's rows show only while that row says Effects.
int M_VideoRowHidden(int i)
{
    switch (i)
    {
      case vid_raytracing:
      case vid_pace:		// DOOM-0277: paces only the traced view
	return !RB_RtCapable();
      case vid_rtshadows:
      case vid_rtao:
      case vid_rtquality:
	return !RB_RtCapable() || rt_mode != RTM_EFFECTS;
      default:
	return 0;
    }
}

// A hidden row must be skipped by the cursor too, and M_Responder skips status -1
// rows (spacers), so a hidden row is given status -1. Every row that can hide is a
// status 1 row when shown. A cursor left on a row that has just hidden (the `~` key
// can hide them with the menu open) moves up to the nearest shown row. M_Responder
// calls this before it reads a key, and the draw calls it too (DOOM-0676).
void M_VideoSyncRows(void)
{
    int i;

    for (i = vid_raytracing ; i <= vid_rtquality ; i++)
	VideoMenu[i].status = M_VideoRowHidden(i) ? -1 : 1;
    VideoMenu[vid_pace].status = M_VideoRowHidden(vid_pace) ? -1 : 1;
    if (currentMenu == &VideoDef)
	while (itemOn > 0 && VideoMenu[itemOn].status == -1)
	    itemOn--;
}

// DOOM-0211: RendererDef's rows are a subset of VideoDef's, so each takes the
// value its VideoDef twin shows.
void M_RendererCrispValue(int i, crispval_t* cv)
{
    static const int twin[rm_end] =
	{ vid_renderer, vid_widescreen, vid_fillscreen, vid_fps, vid_back };

    if (i >= 0 && i < rm_end)
	M_VideoCrispValue(twin[i], cv);
}

// RendererDef's bitmap draw, for Classic before the SDL presenter has its font:
// the crisp rows' labels and values in the HUD font, "Label:" with the value in
// a column beside it. No header: one drawn above RendererDef.y would clip off
// the top once M_ClassicMenuShift lifts the rows clear of the status bar.
void M_DrawRendererMenu(void)
{
    char	label[32];
    int		i, y;

    for (i = 0 ; i < rm_end ; i++)
    {
	crispval_t cv;

	cv.str = ""; cv.slider = 0; cv.num = 0; cv.den = 1; cv.centered = 0; cv.valcol = 0;
	M_RendererCrispValue(i, &cv);
	y = RendererDef.y + LINEHEIGHT*i;
	if (cv.str && cv.str[0])
	{
	    snprintf(label, sizeof label, "%s:", rendererLabels[i]);
	    M_WriteText(RendererDef.x, y, label);
	    M_WriteText(RendererDef.x + 120, y, (char *)cv.str);
	}
	else
	    M_WriteText(RendererDef.x, y, (char *)rendererLabels[i]);
    }
}

// VideoDef.routine still points here (defensive). The crisp path calls
// M_DrawCrispMenu(currentMenu) directly from M_Drawer, never routine(), so this
// forwarder only runs if VideoDef were ever drawn via the classic path — which it
// isn't (VideoDef is 3D-only). Kept so the routine pointer stays valid.
void M_DrawVideoMenu(void)
{
    M_DrawCrispMenu(&VideoDef);
}



//
// Cycle the renderer back-end (DOOM-0026). Advances to the next available mode
// in fidelity order (Classic -> Solid -> Ultra), skipping any this machine
// can't run. If nothing else is available (no Vulkan device), say so.
//
void M_ChangeRenderer(int choice)
{
    rendermode_t from, next;

    // DOOM-0456: cycle from the REQUESTED mode, since the switch itself waits for
    // the frame boundary; two presses inside one frame then advance twice.
    from = RB_RequestedMode();
    next = RB_NextAvailableMode(from);

    if (next == from)
    {
	// No other back-end available — nothing to switch to yet.
	S_StartSound(NULL, sfx_oof);
	players[consoleplayer].message = "3D renderer not yet available";
	message_forced = true;
	return;
    }

    RB_SetMode(next);
}

//
// The tier just changed from `was` (DOOM-0456: called where the switch lands,
// between frames, so no frame is drawn with one tier's skin under the other).
//
// DOOM-0206 (L3): the menu skin is tied to the tier. A tier change that crosses
// the Classic<->3D boundary re-routes currentMenu so the classic bitmap skin
// (RendererDef) and the crisp skin (VideoDef) each only ever show under their own
// tiers. A Solid<->Ultra change keeps VideoDef (no needless cursor jump). itemOn
// is pinned to the destination's tier row so the cursor stays put across the swap
// (M_SetupNextMenu would restore lastOn, not necessarily that row).
//
void M_RendererChanged(int was)
{
    int prevClassic = (was == RB_CLASSIC);
    int nextClassic = (rendermode == RB_CLASSIC);

    if (prevClassic != nextClassic &&
	(currentMenu == &VideoDef || currentMenu == &RendererDef))
    {
	if (nextClassic) { currentMenu = &RendererDef; itemOn = rm_renderer; }
	else             { currentMenu = &VideoDef;    itemOn = vid_renderer; }
    }
}

//
// DOOM-0617: the Ray Tracing row, Off -> Effects -> Full (both 3D tiers; the spec's
// § 4.1). No-op when Debug Views (rb_rtdebug_menu) owns rb_rtdebug — that developer
// mode cycles it through the diagnostic set via the `~` key, so this row goes visually
// greyed and its handler returns early (DOOM-0206 INV-4 forbids touching M_Responder,
// so the row stays status 1 and Enter still fires here — hence the guard).
//
void M_ChangeRayTracing(int choice)
{
    if (rb_rtdebug_menu)
	return;
    RB_SetRtMode(GfxNextRtMode(rt_mode, RB_RtCapable()));
}

// DOOM-0617: the Preset row sets the rows its preset names (gfx_settings.h).
void M_ChangePreset(int choice)
{
    RB_ApplyGfxPreset(GfxNextPreset(RB_GfxPreset(), RB_RtCapable()));
}

// DOOM-0617: the Effects mode's rows. They take effect from B3 and B4, when the
// traced passes exist; until then Effects draws as Off.
void M_ChangeRtShadows(int choice) { rt_shadows = !rt_shadows; }
void M_ChangeRtAo(int choice)      { rt_ao = !rt_ao; }
void M_ChangeRtQuality(int choice)
{
    rt_quality = (rt_quality >= RTQ_FULL) ? RTQ_QUARTER : rt_quality + 1;
}

//
// DOOM-0206 (L3): Back row on the Video menu — return to Options (Esc does the same via
// the classic prevMenu path).
//
void M_VideoBack(int choice)
{
    M_SetupNextMenu(&OptionsDef);
}




//
// Cycle the FPS counter: Off -> Top-Left -> Top-Centre -> Top-Right (DOOM-0046)
//
//
// Cycle the temporal upscaler: Off -> TAAU (DOOM-0009 build step 6-d). FSR 2 /
// FSR 3.1 are later phases on the same plumbing; only TAAU ships here.
//
void M_ChangeUpscaler(int choice)
{
    rb_upscaler = (rb_upscaler + 1) % 2;
}

//
// DOOM-0205: one toggle handler per render effect. Each flips the same var its
// hotkey does, so the menu, the hotkey and the persisted ~/.doomrc all stay in
// lockstep.
//

void M_ChangeFlashlight(int choice)
{
    rb_flashlight = rb_flashlight ? 0 : 1;
}

void M_ChangeSSAO(int choice)
{
    rb_ssao = rb_ssao ? 0 : 1;
}

void M_ChangeDetile(int choice)
{
    rb_detile = (rb_detile + 1) % 3;   // Off -> 2-tap -> 4-tap
}

// DOOM-0273: surface detail (derived normal/height/roughness) on or off.
void M_ChangeSurfaceDetail(int choice)
{
    rb_surface_detail = rb_surface_detail ? 0 : 1;
}

// DOOM-0103: specular highlights on or off.
void M_ChangeSpecular(int choice)
{
    rb_specular = rb_specular ? 0 : 1;
}

// DOOM-0011 L6 / DOOM-0266: the menu twin of the `;` hotkey. Same variable, same
// wrap, so menu / hotkey / ~/.doomrc (rt_fog) stay in lockstep by construction.
void M_ChangeFog(int choice)
{
    rb_fog = (rb_fog + 1) % 4;         // Off -> Low -> Med -> High
}

// DOOM-0331 L1: the bloom dial. No hotkey twin -- the spec's §9 rejects a debug key
// (the A/B harness drives effects through a temp config, and cannot inject keystrokes
// under Wayland anyway), so the menu row is the player's only control. The modulus is
// not a clamp: it maps a hand-edited rt_bloom of 9 to 2 rather than reading out of
// range. The out-of-range guard lives at each site that INDEXES with rb_bloom --
// bloomNames[] (M_VideoCrispValue), and kBloomPresets[] in r_vulkan.cpp.
void M_ChangeBloom(int choice)
{
    rb_bloom = (rb_bloom + 1) % 4;     // Off -> Low -> Med -> High
}

void M_ChangeFilth(int choice)
{
    rb_filth = rb_filth ? 0 : 1;
}

void M_ChangeWet(int choice)
{
    rb_wet = rb_wet ? 0 : 1;
}

void M_ChangeProfiler(int choice)
{
    rb_profile = rb_profile ? 0 : 1;
}

//
// Cycle the render scale: Dynamic, then each size this screen lists, largest
// first (DOOM-0596, DOOM-0622). The traced view needs the upscaler on to use it.
//
void M_ChangeRenderScale(int choice)
{
    int ow, oh, dw, dh;
    RB_Vulkan_RenderSize(&ow, &oh, &dw, &dh);
    RsNextChoice(ow, oh, &rb_drs, &rb_renderscale);
}

//
// Toggle the path-tracer Debug Views (DOOM-0135). Off = the `~` key flips the Ray
// Tracing setting; On = `~` cycles the diagnostic views. Turning it off puts the
// view back to the one the Ray Tracing row names, so the picture never sticks on
// e.g. white-furnace once the cycle key is no longer reachable.
//
void M_ChangeDebugViews(int choice)
{
    rb_rtdebug_menu = rb_rtdebug_menu ? 0 : 1;
    if (!rb_rtdebug_menu)
	RB_SetRtMode(rt_mode);   // DOOM-0617: back to the view the Ray Tracing row names
}

//
// Brightness slider for the Ultra/denoiser view (DOOM-0096): left/right nudge the
// exposure EV fed to the path-tracer composite tonemap, through RB_ExposureEV. Right is
// brighter.
//
void M_ChangeBrightness(int choice)
{
    switch (choice)
    {
      case 0:
	if (rb_exposure > 0)  rb_exposure--;
	break;
      case 1:
	if (rb_exposure < 15) rb_exposure++;
	break;
    }
}

//
// Sharpness slider for the traced view's upscaled picture (DOOM-0599): left/right step
// RCAS between Off and 5. It adds shimmer as it sharpens, so it starts at Off.
//
void M_ChangeSharpness(int choice)
{
    switch (choice)
    {
      case 0:
	if (rb_sharpness > 0) rb_sharpness--;
	break;
      case 1:
	if (rb_sharpness < 5) rb_sharpness++;
	break;
    }
}

//
// DOOM-0147 Part C: Widescreen on/off. SCREENWIDTH (and the screen buffers + SDL
// texture sized from it) is fixed once at startup, so the change only takes effect
// on the next launch -- the menu value shows "(restart)". Persisted to ~/.doomrc.
//
void M_ChangeWidescreen(int choice)
{
    widescreen = widescreen ? 0 : 1;
}

//
// DOOM-0147 Part C: Fill Screen on/off -- stretch the present to fill the whole
// monitor vs. authentic 4:3 with black bars. Applied live via I_SetAspect (present
// time only, no reallocation). Persisted to ~/.doomrc.
//
void M_ChangeFillScreen(int choice)
{
    fillstretch = fillstretch ? 0 : 1;
    I_SetAspect();
}

void M_ChangeFPS(int choice)
{
    fpsCorner = (fpsCorner + 1) % NUM_FPS_CORNERS;
}

//
// DOOM-0277: Traced Frame Pacing, Even <-> Off. Even shows every traced frame for the
// same number of refreshes (frame_pace.h); the renderer picks the change up on its
// next frame. Persisted as rt_pace.
//
void M_ChangePacing(int choice)
{
    rt_pace = !rt_pace;
}




