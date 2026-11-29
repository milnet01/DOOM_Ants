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
//    Renderer back-end seam (DOOM-0026). Classic is the software renderer;
//    the RB_RT3D / RB_RASTER3D slots are the Vulkan 3D back-end (DOOM-0008),
//    which brings up a device + swapchain and presents through this seam.
//    Classic stays the default and is untouched.
//
//-----------------------------------------------------------------------------

#include <math.h>
#include <stdio.h>      // printf -- say why a -rtview value was refused (DOOM-0405)
#include <stdlib.h>     // strtol via rb_argparse.h (DOOM-0351: -rtview)
#include <string.h>     // memset (wipe screens[0] on a mode switch)

#include "r_backend.h"
#include "doomdef.h"    // SCREENWIDTH/SCREENHEIGHT
#include "r_main.h"     // R_RenderPlayerView, view-window globals
#include "i_video.h"    // I_FinishUpdate
#include "m_fixed.h"    // FRACUNIT
#include "r_sky.h"      // skytexture (the sky's wall-texture index)
#include "render_bounds.h" // RenderEyeZ (DOOM-0364)
#include "doomstat.h"   // gamemode/gameepisode/gamemap (DOOM-0011 L4 hell haze)
#include "rb_argparse.h" // RB_ParseIntArg -- refuse a non-numeric -rtview value
#include "r_mesh.h"     // rb_view_t (POD camera across the seam), RB_OVERLAY_KEY
#include "rb_vulkan.h"  // the back-end's entry points, declared once (DOOM-0405)
#include "v_video.h"    // screens[] (the paletted 2D overlay buffer)
#include "st_stuff.h"   // ST_Start (force a full status-bar redraw on switch)
#include "m_argv.h"     // M_CheckParm / myargc / myargv (DOOM-0351: -rtview)
#include "f_wipe.h"       // wipe_MeltColumns: the melt the 3D tiers follow (DOOM-0379)
#include "palette_tint.h" // RB_FitPaletteTint: the palette flash as a blend (DOOM-0379)
#include "d_net.h"        // NetUpdate: service the network mid-frame (DOOM-0456)
#include "fixed_colormap.h" // RB_FixedMode: invulnerability / visor (DOOM-0455)
#include "gfx_settings.h"   // the preset and rt_mode decisions (DOOM-0617)

// A level is loaded once the BSP segs exist (r_state.h). Used by RB_Init to
// catch up the scene build when a map was loaded before the back-end came up
// (the -warp autostart path: G_InitNew runs P_SetupLevel before D_DoomLoop).
extern int numsegs;

// Selected mode (RB_*). Default Classic — exact parity for anyone who never
// touches the menu option. Persisted by m_misc.c's defaults[] table.
int rendermode = RB_CLASSIC;

// DOOM-0617: see r_backend.h. Each starts at its config default (m_misc.c).
int   gfx_preset = GFX_LOW;
int   rt_mode    = RTM_OFF;
int   rt_shadows = 1;
int   rt_ao      = 1;
int   rt_quality = RTQ_HALF;
char* gfx_gpu_id = "";

// The `~` key's memory: the last rt_mode other than Off. Not persisted -- a
// saved rt_mode other than Off seeds it through RB_SetRtMode at boot.
static int rt_mode_last = RTM_OFF;

//
// Classic back-end — wraps the existing software renderer unchanged. The
// engine already calls R_Init in D_DoomMain, and Classic draws the world
// into screens[0] then presents via the usual I_FinishUpdate, exactly as
// before; the only difference is the call is dispatched through `active`.
//
static boolean Classic_Available(void)              { return true; }
static void    Classic_Init(void)                   { I_ReinitGraphicsForClassic(); }
static void    Classic_SetResolution(int w, int h)  { (void)w; (void)h; }
static void    Classic_RenderPlayerView(player_t* p){ R_RenderPlayerView(p); }
static void    Classic_Present(void)                { I_FinishUpdate(); }
static void    Classic_Shutdown(void)               { }

//
// Vulkan 3D back-end (DOOM-0008), implemented in r_vulkan.cpp and declared in
// rb_vulkan.h, which both sides include — DOOM-0405 replaced the hand-written
// copies that used to sit here, and that header says why it is not r_backend.h.
// The seam struct is assembled from those entry points below. RT3D and Raster3D
// share one implementation — they differ only in
// the capability they require (hardware ray tracing vs. plain Vulkan) and, in
// later increments, the integrator path; this Stage-1 increment presents a
// cleared frame for both, proving the device + swapchain + present loop.
//

// Software-renderer automap "seen" marking (r_main.c). The 3D back-ends bypass
// the seg pipeline that sets ML_MAPPED, so the automap needs this run per play
// frame to reveal what the player sees (DOOM-0064).
extern void R_MarkAutomapLines(player_t* player);

static boolean Vulkan_RT_Available(void)     { return RB_Vulkan_Available(1); }
static boolean Vulkan_Raster_Available(void) { return RB_Vulkan_Available(0); }
static void    Vulkan_Init(void)                   { RB_Vulkan_Init(); }
static void    Vulkan_SetResolution(int w, int h)  { RB_Vulkan_SetResolution(w, h); }

// ---------------------------------------------------------------------------
// Render interpolation (DOOM-0048). The 3D back-ends can present faster than the
// 35 Hz game tic; between tics we lerp the camera between the previous and the
// current tic's player view so motion is smooth at the display refresh. This is
// render-only -- the simulation is never touched, so demos stay bit-exact and the
// only cost is up to one tic (~28 ms) of view latency. Driven by the single-player
// loop in D_DoomLoop; net/demo/Classic leave it disabled and read the live state.
// Position is fixed_t, angle a 32-bit binary angle (lerp the signed short-way delta
// so a turn past north takes the short arc). A teleport or level load makes the
// per-tic delta huge, so we snap instead of smearing the camera across the map.
// ---------------------------------------------------------------------------
#define RB_TELEPORT_SNAP (128.0 * FRACUNIT)   // a per-tic move this large is a warp

static boolean rb_interpActive = false;
static double  rb_interpFrac   = 1.0;
static fixed_t rb_pX, rb_pY, rb_pZ;   static angle_t rb_pAng;   // previous tic
static fixed_t rb_cX, rb_cY, rb_cZ;   static angle_t rb_cAng;   // current tic

// Snap both endpoints to the player's current view and turn interpolation off --
// used when (re)entering the uncapped path so a stale previous frame can't smear.
void RB_InterpReset(player_t* p)
{
    if (p && p->mo)
    {
        rb_pX = rb_cX = p->mo->x;
        rb_pY = rb_cY = p->mo->y;
        rb_pZ = rb_cZ = RenderEyeZ(p->viewz, p->mo->ceilingz);
        rb_pAng = rb_cAng = p->mo->angle;
    }
    rb_interpActive = false;
    rb_interpFrac   = 1.0;
}

// A game tic completed: the old "current" becomes "previous" and the player's
// fresh view becomes "current". A warp-sized jump snaps both ends (no lerp).
void RB_InterpSnapshot(player_t* p)
{
    if (!p || !p->mo)
        return;
    rb_pX = rb_cX; rb_pY = rb_cY; rb_pZ = rb_cZ; rb_pAng = rb_cAng;
    rb_cX = p->mo->x; rb_cY = p->mo->y; rb_cZ = RenderEyeZ(p->viewz, p->mo->ceilingz); rb_cAng = p->mo->angle;
    if (fabs((double)rb_cX - rb_pX) > RB_TELEPORT_SNAP
        || fabs((double)rb_cY - rb_pY) > RB_TELEPORT_SNAP)
    {
        rb_pX = rb_cX; rb_pY = rb_cY; rb_pZ = rb_cZ; rb_pAng = rb_cAng;
    }
}

// Sub-tic fraction [0,1] for this frame; enables interpolation for the next view.
void RB_InterpSetFrac(double frac)
{
    rb_interpFrac   = frac < 0.0 ? 0.0 : (frac > 1.0 ? 1.0 : frac);
    rb_interpActive = true;
}

// Render the live tic state with no lerp (net/demo/Classic, or a paused loop).
void RB_InterpDisable(void) { rb_interpActive = false; }

// DOOM-0011 L4: the hell profile's fog density. Half kAreaDensity (0.0020, the goo
// profile's) because hell's haze covers the WHOLE level and so is collected along
// every ray at every distance, where goo is a pool you stand in or look across.
// A first guess, to be tuned on hardware with kHellTint (spec Q7).
static const float kHazeDensityDefault = 0.0010f;

// Convert the player's view to a POD camera and hand it across the seam. viewz
// is the eye height (player->viewz); angle_t is a 32-bit binary angle (full
// circle = 2^32), so scale it to radians. mo is always set for a live view.
// When interpolation is active the camera is lerped between the last two tics
// (DOOM-0048); otherwise the live tic state is used unchanged. The eye height goes
// through RenderEyeZ, which restores the ceiling clamp vanilla drops in mid-air
// (DOOM-0364); Classic keeps the original.
static void Vulkan_RenderPlayerView(player_t* p)
{
    rb_view_t view;
    if (rb_interpActive)
    {
        const double f = rb_interpFrac;
        view.x = (rb_pX + f * ((double)rb_cX - rb_pX)) / (double)FRACUNIT;
        view.y = (rb_pY + f * ((double)rb_cY - rb_pY)) / (double)FRACUNIT;
        view.z = (rb_pZ + f * ((double)rb_cZ - rb_pZ)) / (double)FRACUNIT;
        // Shortest signed arc on the binary angle: the int cast of the unsigned
        // difference wraps to [-2^31, 2^31), i.e. the short way round.
        const double dAng = (double)(int)(rb_cAng - rb_pAng);
        view.angle = (float)(((double)rb_pAng + f * dAng) * (2.0 * M_PI / 4294967296.0));
    }
    else
    {
        view.x     = p->mo->x  / (float)FRACUNIT;
        view.y     = p->mo->y  / (float)FRACUNIT;
        view.z     = RenderEyeZ(p->viewz, p->mo->ceilingz) / (float)FRACUNIT;
        view.angle = (float)(p->mo->angle * (2.0 * M_PI / 4294967296.0));
    }
    // Muzzle-flash brighten: A_Light1/2 set extralight to 1/2 light-segments while
    // a gun fires (p_pspr.c). The software renderer adds it to the light index
    // (lightnum = (lightlevel >> LIGHTSEGSHIFT) + extralight); one segment is
    // 1<<LIGHTSEGSHIFT = 16 of the 0..255 lightlevel units. Fold the same step
    // into the [0,1] shade so the whole 3D view flickers brighter, as it always did.
    view.extralight = p->extralight * (16.0f / 255.0f);
    // DOOM-0455: invulnerability and the light-amp visor. Read only; the
    // end-of-powerup blink comes free, as p_user.c toggles fixedcolormap per tic.
    view.fixedMode = RB_FixedMode(p->fixedcolormap);
    // Sky backdrop: hand the sky's wall-texture index across the seam so the
    // 3D back-end can sample it (RB_BuildSky). skytexture is set per level by
    // R_SetupLevel; the C++ side never touches DOOM globals.
    view.skytexnum = skytexture;
    // DOOM-0011 L4: the hell fog profile — a thin red haze over a whole level, as
    // opposed to the goo profile, which the shader keys off the primary hit. Spec
    // §4.5's concrete v1 rule: DOOM 1's Inferno (episode 3 and up), or DOOM II's
    // hell run (map 20 and up).
    //
    // Name the two DOOM-1 modes rather than writing `gamemode != commercial`, which
    // also admits `shareware` and the no-IWAD `indetermined` (doomdef.h's GameMode_t
    // is { shareware, registered, commercial, retail, indetermined }). It is inert
    // today — shareware ships Episode 1 only — but it is not the rule the spec states
    // and a wider IWAD would diverge silently.
    //
    // The spec also allows "or a fire/hell sky" as a third disjunct. Not implemented,
    // and deliberately: vanilla DOOM picks skytexture from these same two globals in
    // G_DoLoadLevel, so the sky test can never fire where the two above do not. It
    // would earn its keep only for a PWAD that sets the sky independently, which this
    // engine has no way to express.
    view.hazeDensity = (((gamemode == registered || gamemode == retail) && gameepisode >= 3)
                        || (gamemode == commercial && gamemap >= 20))
                     ? kHazeDensityDefault : 0.0f;
    RB_Vulkan_RenderView(&view);

    // DOOM-0456: check for new console commands, as R_RenderPlayerView does
    // around its BSP walk, so a slow 3D frame still services a netgame. Safe now
    // the menu's renderer switch waits for the frame boundary (RB_SetMode).
    NetUpdate();

    // Reveal the automap the same way Classic does: the software seg renderer
    // sets ML_MAPPED on every visible linedef (R_StoreWallRange), but the Vulkan
    // path never runs it, so the map stayed blank in Solid/Ultra. Run a cheap
    // mark-only BSP pass each play frame -- frustum + occlusion correct, no
    // drawing -- so what the player can see is flagged seen (DOOM-0064). Only
    // during play: when the automap is open this whole function is skipped
    // (D_Display gates it on !automapactive), matching Classic, which likewise
    // marks nothing new while you stare at the map.
    R_MarkAutomapLines(p);
    NetUpdate();

    // The 3D world goes to Vulkan, so the engine never draws it into screens[0].
    // Clear the view's footprint there to the transparent key (RB_OVERLAY_KEY) so
    // the 2D overlay composited on top (RB_Vulkan_SetOverlay) keys this region out
    // and the rendered 3D scene shows through. The 2D drawers that run after this
    // (HU_Drawer messages, M_Drawer menu, the pause pic) paint opaquely over the
    // key and so appear on top of the 3D view. Mirrors D_Display's gate for this
    // call, so the rect always matches the frame the renderer just produced.
    {
        int x, yy;
        for (yy = 0; yy < viewheight; yy++)
        {
            byte* row = screens[0] + (viewwindowy + yy) * SCREENWIDTH + viewwindowx;
            for (x = 0; x < viewwidth; x++)
                row[x] = RB_OVERLAY_KEY;
        }
    }
}
// The current palette flash as a blend (DOOM-0379); RB_SetPalette fits it.
static rb_tint_t rb_tint;

static void    Vulkan_Present(void)
{
    // Hand the freshly-drawn 2D overlay (status bar / menu / messages) to the
    // back-end, then present; it composites screens[0] over the 3D frame.
    RB_Vulkan_SetOverlay(screens[0], SCREENWIDTH, SCREENHEIGHT);
    RB_Vulkan_SetTint(rb_tint.active ? rb_tint.scale : NULL, rb_tint.bias);
    {
        const int* cols = NULL;
        int ncols = wipe_MeltColumns(&cols);
        RB_Vulkan_SetWipe(cols, ncols, SCREENHEIGHT);
    }
    RB_Vulkan_Present();
}
static void    Vulkan_Shutdown(void)               { RB_Vulkan_Shutdown(); }
static void    Vulkan_BuildLevel(void)             { RB_Vulkan_BuildLevel(); }

static renderer_backend_t backends[RB_NUMMODES] =
{
    [RB_CLASSIC] =
    {
        "Classic", Classic_Available, Classic_Init, Classic_SetResolution,
        Classic_RenderPlayerView, Classic_Present, Classic_Shutdown, NULL
    },
    [RB_RT3D] =
    {
        "Ultra", Vulkan_RT_Available, Vulkan_Init, Vulkan_SetResolution,
        Vulkan_RenderPlayerView, Vulkan_Present, Vulkan_Shutdown, Vulkan_BuildLevel
    },
    [RB_RASTER3D] =
    {
        "Solid", Vulkan_Raster_Available, Vulkan_Init, Vulkan_SetResolution,
        Vulkan_RenderPlayerView, Vulkan_Present, Vulkan_Shutdown, Vulkan_BuildLevel
    },
};

// Player-facing names for the menu (DOOM-0008). Classic = 1997 software
// renderer; Solid = real 3D with the original flat-shaded look (raster); Ultra
// = 3D with ray-traced lighting. The rendermode_t enum values are frozen for
// config/tier lockstep, so the menu's cycle order lives in cycleOrder[] below.
static const char* modeNames[RB_NUMMODES] =
{
    [RB_CLASSIC]  = "Classic",
    [RB_RT3D]     = "Ultra",
    [RB_RASTER3D] = "Solid",
};

// Menu cycle order: ascending visual fidelity (Classic -> Solid -> Ultra),
// decoupled from the enum's numeric values (RB_RT3D=1, RB_RASTER3D=2).
static const rendermode_t cycleOrder[RB_NUMMODES] =
{
    RB_CLASSIC, RB_RASTER3D, RB_RT3D
};

static renderer_backend_t* active = &backends[RB_CLASSIC];

boolean RB_ModeAvailable(rendermode_t mode)
{
    return mode >= 0 && mode < RB_NUMMODES
        && backends[mode].Available
        && backends[mode].Available();
}

const char* RB_ModeName(rendermode_t mode)
{
    if (mode >= 0 && mode < RB_NUMMODES && modeNames[mode])
        return modeNames[mode];
    return "?";
}

// DOOM-0403: the same name, plus a reason when the row cannot be changed.
//
// DOOM-0026 INV-4 has two halves: the 3D tiers are not selectable while no 3D
// back-end reports Available(), and the menu says so. The first half shipped --
// M_ChangeRenderer lands back on the mode it started from -- and the second did
// not, so on a machine with no Vulkan device the Renderer row simply refused to
// move and offered no explanation. RB_NextAvailableMode's own comment says it
// returns `cur` "so the menu can say not yet available"; nothing asked it.
//
// Classic is cycleOrder[0] and always available, so the test is exact: the next
// available mode being the current one means there is no other mode at all.
//
// Kept short deliberately. The narrowest of the four value columns starts at
// OptionsDef.x + 88, which leaves room for about twenty characters of hu_font.
//
// DOOM-0283: Ultra without its HD art draws the original art, which looks like
// Solid. The row says so, so a player can tell before picking it.
const char* RB_ModeMenuName(rendermode_t mode)
{
    static char buf[40];

    if (mode == RB_RT3D && !RB_Vulkan_HdArtFound())
        return "Ultra (no HD art)";

    if (RB_NextAvailableMode(mode) != mode)
        return RB_ModeName(mode);

    snprintf(buf, sizeof buf, "%s (no 3D)", RB_ModeName(mode));
    return buf;
}

// Next selectable mode after `cur`, walking cycleOrder[] (Classic -> Solid ->
// Ultra -> ...) and skipping any unavailable on this machine. Returns `cur`
// when nothing else is available, so the menu can say "not yet available".
rendermode_t RB_NextAvailableMode(rendermode_t cur)
{
    int i, j;
    for (i = 0; i < RB_NUMMODES; i++)
        if (cycleOrder[i] == cur)
            break;
    for (j = 1; j <= RB_NUMMODES; j++)
    {
        rendermode_t m = cycleOrder[(i + j) % RB_NUMMODES];
        if (RB_ModeAvailable(m))
            return m;
    }
    return cur;
}

// DOOM-0380: the best available tier at or below `want`, walking cycleOrder[]
// DOWNWARD from it. DOOM-0026 INV-3 says a config naming an unavailable back-end
// resolves to the best available one, so a Vulkan-capable but non-RT machine
// asking for Ultra lands on Solid rather than the 1997 software renderer.
//
// RB_NextAvailableMode above cannot serve this: it is the MENU cycle, walking
// cycleOrder[] upward and wrapping, so from Ultra it yields Classic whatever else
// the machine can run.
//
// Classic is cycleOrder[0] and always available, so the walk always terminates.
static rendermode_t RB_BestAvailableAtOrBelow(rendermode_t want)
{
    int i;

    // Not a mode at all (a hand-edited out-of-range value): take the one tier
    // that always works rather than promoting a typo up the ladder.
    if (want < 0 || want >= RB_NUMMODES)
        return RB_CLASSIC;

    for (i = RB_NUMMODES - 1; i >= 0; i--)
        if (cycleOrder[i] == want)
            break;

    for (; i >= 0; i--)
        if (RB_ModeAvailable(cycleOrder[i]))
            return cycleOrder[i];

    return RB_CLASSIC;
}

// DOOM-0617: rt_mode picks the view in both 3D tiers -- the tier picks the art,
// rt_mode how it is traced (spec § 3). This replaces DOOM-0169's per-tier
// forcing (Solid raster, Ultra traced). Skipped while Debug Views is on
// (rb_rtdebug_menu), so the developer diagnostic cycle keeps control of
// rb_rtdebug. Classic is the software renderer and does not use the Vulkan
// tracer, so its rb_rtdebug is left alone.
static void RB_ApplyRtMode(void)
{
    extern int rb_rtdebug;          // r_vulkan.cpp
    extern int rb_rtdebug_menu;     // r_vulkan.cpp (DOOM-0135)

    if (!rb_rtdebug_menu && rendermode != RB_CLASSIC)
        rb_rtdebug = GfxRtView(rt_mode);
}

boolean RB_RtCapable(void)
{
    return RB_ModeAvailable(RB_RT3D);
}

void RB_SetRtMode(int mode)
{
    rt_mode = RB_RtCapable() ? ConfigClamp(mode, RTM_OFF, RTM_FULL, RTM_OFF) : RTM_OFF;
    if (rt_mode != RTM_OFF)
        rt_mode_last = rt_mode;
    RB_ApplyRtMode();
}

void RB_ToggleRtMode(void)
{
    RB_SetRtMode(GfxToggleRtMode(rt_mode, rt_mode_last, RB_RtCapable()));
}

static gfx_settings_t RB_GfxCurrent(void)
{
    extern int rb_renderscale;      // r_vulkan.cpp
    gfx_settings_t s = { rt_mode, rt_shadows, rt_ao, rt_quality, rb_renderscale };
    return s;
}

void RB_ApplyGfxPreset(int preset)
{
    extern int rb_renderscale;      // r_vulkan.cpp
    gfx_settings_t s = RB_GfxCurrent();

    GfxApplyPreset(&s, preset, RB_RtCapable());
    rt_shadows     = s.rtShadows;
    rt_ao          = s.rtAo;
    rt_quality     = s.rtQuality;
    rb_renderscale = s.renderScale;
    RB_SetRtMode(s.rtMode);
    gfx_preset     = RB_GfxPreset();
}

int RB_GfxPreset(void)
{
    gfx_settings_t s = RB_GfxCurrent();
    return GfxMatchPreset(&s, RB_RtCapable());
}

// At boot and on each tier change: hold rt_mode to what this machine can do
// (INV-6) and apply it, then let -rtview pin the view over it.
static void RB_ApplyTierRt(void)
{
    extern int rb_rtdebug;          // r_vulkan.cpp

    // DOOM-0380: Debug Views guards the rt_mode view only (RB_ApplyRtMode), never
    // the -rtview pin below -- rb_rtdebug_menu is persisted, so a config left with
    // Debug Views on would otherwise make every -rtview N a silent no-op.
    RB_SetRtMode(rt_mode);

    // DOOM-0351: `-rtview N` pins the path-tracer view for a headless run, applied AFTER
    // the rt_mode view so it wins -- which is the whole point. rt_mode owns rb_rtdebug
    // from a config, so `rt_view 6` is silently overridden at startup, and
    // the two ways to reach Solid-with-RT (the `~` key, the menu's Ray Tracing row) are
    // both runtime-only and unreachable under -noinput. That left the one arm that
    // separates "the ray-traced CHAIN looks different" from "the HD ART looks different"
    // impossible to photograph, since Ultra changes both at once (EnsureHdMaterials loads
    // the HD set on that tier alone).
    //
    // It pins NOTHING ELSE, deliberately: -shotverify also forces rb_rtdebug = 6 but drags
    // the whole canonical golden config with it, which is right for a reproducible gate and
    // exactly wrong for an A/B over one toggle (DOOM-0303's reasoning, same trap).
    //
    // Same accepted set as the sanitiser in RB_Init: {0,1,2,3,4,6}. 5 is the headless
    // verify-only path (-rtverify) and is not a view; an out-of-range value is ignored
    // rather than clamped, so a typo leaves the tier default rather than silently
    // selecting a view nobody asked for.
    //
    // DOOM-0405: a refused value SAYS SO. rb_argparse.h's own preamble names the
    // original defect as garbage accepted with nothing printed; wiring the parser
    // in changed which wrong thing happens and kept the silence. That silence is
    // worst on exactly this flag, whose whole purpose is a reproducible headless
    // capture: a typo'd -rtview leaves the run on the tier default, the capture
    // succeeds, and the resulting image is filed as evidence for a view it never
    // rendered. It still does not exit -- DOOM-0026 INV-3 -- so the message is the
    // entire difference between a wrong capture and a wrong capture you can see.
    {
        int p = M_CheckParm("-rtview");
        if (p)
        {
            int v;
            if (p + 1 >= myargc)
                printf("-rtview: no value given; view stays %d.\n", rb_rtdebug);
            else if (!RB_ParseIntArg(myargv[p + 1], &v))
                printf("-rtview: \"%s\" is not a whole number; view stays %d.\n",
                       myargv[p + 1], rb_rtdebug);
            else if (v < 0 || v > 6 || v == 5)
                printf("-rtview: %d is not a view (want 0-4 or 6; 5 is -rtverify); "
                       "view stays %d.\n", v, rb_rtdebug);
            else
                rb_rtdebug = v;
        }
    }
}

void RB_Init(void)
{
    // DOOM-0008: log the 3D tier this machine supports. The Vulkan back-ends are
    // selectable via the menu (Solid/Ultra) and a persisted "renderer" choice;
    // the clamp below resolves a config that names an unavailable mode to the
    // best tier this machine can actually run (DOOM-0380).
    RB_VulkanProbe();

    // Clamp a persisted choice to a back-end that actually exists here.
    // Classic is always available, so this never leaves `active` NULL.
    // DOOM-0380: to the BEST available tier (INV-3), not straight to Classic --
    // that sent a Vulkan-capable but non-RT machine asking for Ultra all the way
    // back to the software renderer with Solid sitting unused.
    if (!RB_ModeAvailable(rendermode))
        rendermode = RB_BestAvailableAtOrBelow(rendermode);

    // Sanitise the persisted Ultra path-tracer view (DOOM-0116): the `~` cycle
    // only ever yields {0,1,2,3,4,6} (mode 5 is the headless verify path), so a
    // hand-edited config that picks 5 or an out-of-range value snaps to 6 (the
    // denoised SVGF view, also the default for a fresh config).
    {
        extern int rb_rtdebug;          // r_vulkan.cpp
        if (rb_rtdebug < 0 || rb_rtdebug > 6 || rb_rtdebug == 5)
            rb_rtdebug = 6;
    }

    // DOOM-0617: let the persisted rt_mode pick the view before the back-end inits,
    // so a fresh config starts on the smooth raster path.
    RB_ApplyTierRt();

    active = &backends[rendermode];
    if (active->Init)
        active->Init();

    // If a map was already loaded before we got here (the -warp autostart path
    // runs P_SetupLevel before D_DoomLoop inits the back-end), build its scene
    // now. The normal new-game path builds via P_SetupLevel's RB_BuildLevel,
    // which by then sees the initialised 3D back-end.
    if (numsegs > 0 && active->BuildLevel)
        active->BuildLevel();
}

void RB_SetPalette(const byte* pal)
{
    // Fitted on every call, under Classic too, so a tier switch mid-flash keeps
    // the flash. Called only when the palette changes, so the cost is nothing.
    RB_FitPaletteTint(RB_PlayPal(), pal, &rb_tint);
}

void RB_WipeStart(void)
{
    if (rendermode != RB_CLASSIC)
        RB_Vulkan_WipeStart();
}

void RB_RenderPlayerView(player_t* player)
{
    active->RenderPlayerView(player);
}

void RB_Present(void)
{
    active->Present();
}

void RB_SetResolution(int w, int h)
{
    active->SetResolution(w, h);
}

void RB_BuildLevel(void)
{
    if (active->BuildLevel)
        active->BuildLevel();

    // DOOM-0283: say on screen, at each level start, that Ultra is showing the
    // original art. The log line alone is invisible while the game has the display.
    // P_SetupLevel calls this after the players spawn, so mo is set in a level.
    if (rendermode == RB_RT3D && !RB_Vulkan_HdArtFound() && players[consoleplayer].mo)
        players[consoleplayer].message = "Ultra: HD art not found";
}

// DOOM-0456: a switch waits for the frame boundary. NetUpdate reaches the menu
// (D_ProcessEvents -> M_Responder -> M_ChangeRenderer), and D_Display calls
// NetUpdate mid-frame, so an immediate switch could destroy the Vulkan device
// inside the frame still using it. RB_NUMMODES means "nothing pending".
static rendermode_t rb_pendingMode = RB_NUMMODES;

void RB_SetMode(rendermode_t mode)
{
    if (RB_ModeAvailable(mode))
        rb_pendingMode = mode;
}

rendermode_t RB_RequestedMode(void)
{
    return rb_pendingMode != RB_NUMMODES ? rb_pendingMode : rendermode;
}

boolean RB_ApplyPendingMode(void)
{
    rendermode_t mode = rb_pendingMode;
    boolean rebuild;

    rb_pendingMode = RB_NUMMODES;
    if (mode == RB_NUMMODES || mode == rendermode)
        return false;

    // DOOM-0456: Solid and Ultra are one Vulkan back-end, so a switch between
    // them keeps the window, device, pipelines and level. Only the HD art
    // belongs to a tier, and RB_Vulkan_TierChanged sees to that.
    rebuild = backends[mode].Init != active->Init;

    if (rebuild && active->Shutdown)
        active->Shutdown();

    rendermode = mode;
    // DOOM-0617: entering a 3D tier applies rt_mode, which both 3D tiers share.
    RB_ApplyTierRt();
    active = &backends[rendermode];
    if (!rebuild)
        RB_Vulkan_TierChanged();
    else
    {
        if (active->Init)
            active->Init();

        // Switching mid-game: the new back-end starts with no scene. Rebuild the
        // current level so the 3D back-ends draw the world immediately instead of a
        // blank view (RB_Init does the same on the -warp autostart path). Classic's
        // BuildLevel is NULL, so this is a no-op when switching to it.
        if (numsegs > 0 && active->BuildLevel)
            active->BuildLevel();
    }

    // screens[0] (the paletted 2D buffer) is shared across back-ends and carries
    // stale pixels across the hand-off -- the 3D compositor's magenta key colour
    // and any half-drawn menu. Wipe it so the next mode starts clean, and force a
    // full status-bar repaint. We deliberately do NOT force setsizeneeded here:
    // recomputing the view size drives the hi-res view-border + visplane path,
    // which has latent DOOM-0027 bugs that crashed Classic on switch (DOOM-0055).
    // The view tables stay valid from startup, so Classic renders without it.
    memset(screens[0], 0, SCREENWIDTH * SCREENHEIGHT);
    ST_Start();             // full status-bar repaint (sets st_firsttime)
    return true;
}
