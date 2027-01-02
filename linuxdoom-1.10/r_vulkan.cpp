// Emacs style mode select   -*- C++ -*-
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
//    Vulkan 3D renderer back-end (DOOM-0008) — the C++ side of the plain-C
//    renderer_backend_t seam (DOOM-0026). See docs/specs/DOOM-0008-3d-renderer.md
//    and ADR docs/decisions/0001-renderer-language-and-api.md.
//
//    Holds the headless tier probe, the Vulkan device and swapchain, the
//    rasterised view (materials, sprites, light grid, bloom, the 2D overlay
//    composite) and the ray-traced view (path tracer, SVGF denoiser, TAAU
//    upscale, bloom), plus the level and HD-art loaders that feed both.
//
//-----------------------------------------------------------------------------

#include <vulkan/vulkan.h>

#include <SDL.h>
#include <SDL_vulkan.h>

#include <chrono>      // DOOM-0170 perf: CPU-side wall-clock frame profiler
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <cstdint>
#include <cstdlib>     // exit() for the -rtverify self-test
#include <algorithm>   // std::equal (DOOM-0289's clearance-moved compare)
#include <sys/stat.h>  // stat() for DOOM-0632's stale-PNG check; mkdir() for DOOM-0294's screenshots
#include <memory>      // std::unique_ptr (DOOM-0273's per-tile mask)
#include <initializer_list>
#include <map>         // DOOM-0011 L3: emitter -> (lattice cell, room) clustering for the fog lights
#include <vector>
#include <string>
#include <filesystem>  // DOOM-0712: -svgfdump's output folders
#include <functional>  // std::cref
#include <atomic>      // DOOM-0681: the surface-map derive's work counter
#include <thread>      // DOOM-0681: the surface-map derive's threads
#include <system_error> // what std::thread throws when the system refuses one
#ifdef __GLIBC__
#include <malloc.h>    // malloc_trim() after DOOM-0769's pipeline builder threads
#endif

// POD-only, DOOM-header-free seam: the C geometry builder (r_mesh.c) and the
// per-frame camera (rb_view_t).
#include "r_mesh.h"
#include "gamma_curve.h"

// Power-importance emitter-sampling math (build step 3c-2), shared with the
// unbiasedness test (tests/nee_sampling_test.cpp) so both use one implementation.
#include "nee_sampling.h"
#include "new_view.h"
#include "device_pick.h"    // RB_PickDevice (DOOM-0225)

// Per-material emitter derivation (build step 3b, §4.2), shared with
// tests/emissive_derive_test.cpp. Defines the `emis` namespace used below.
#include "emissive_derive.h"
#include "light_grid.h"     // DOOM-0652: the raster light grid
#include "sky_vis.h"        // DOOM-0651: what outdoor air a fog cell can see
static_assert(RB_SKYVIS_RANGE == 4.0f * RB_SEEP_FALLOFF, "sky_vis.h's range is 4 seep falloffs");
#include "sky_spot.h"       // DOOM-0658: stronger sky fill at a picked spot
#include "surface_derive.h"     // DOOM-0273: surf::kLiquidFlats, the surface-map derive

// DOOM-0042 Ultra HD PBR materials. rb_materials.h is header-only (inline pure
// logic: sidecar parse, name->id resolution, control table, VRAM budget), shared
// with tests/rb_materials_test.cpp. rb_image.h is the vendored-stb PNG decoder
// (compiled in rb_image.c; self-guards extern "C").
#include "rb_materials.h"
#include "rb_image.h"
#include "rb_hdpack.h"     // DOOM-0632: ultra.hdpack, the HD art packed for the GPU
#include "rb_argparse.h"   // RB_ParseFloatArg -- refuse a non-numeric -rippletime value
// DOOM-0405: the back-end's own entry points. Including it here is the point --
// it makes every definition below get checked against the declaration the C side
// calls through, which nothing did while both sides hand-wrote their own.
#include "rb_vulkan.h"
// DOOM-0206 (L1b): the pure-logic stb_truetype glyph-atlas baker (compiled in rb_text.c;
// self-guards extern "C"). The GPU side (atlas image + text pipeline + batch API) is here.
#include "rb_text.h"
#include "menu_text.h"     // DOOM-0211: the crisp menu queue (rb_text_* / rb_menu_*)
#include "fixed_colormap.h" // DOOM-0455: RB_FIXED_* (invulnerability / visor)
#include "r_lightwall.h"    // DOOM-0652 B2: RB_LightWalls

// C engine symbols the HD material loader resolves DOOM names against (defined in
// r_data.c / w_wad.c). Declared here since r_vulkan.cpp doesn't pull r_state.h.
extern "C" {
    int R_CheckTextureNumForName(char* name);   // wall texnum, or -1
    int W_CheckNumForName(char* name);          // lump number, or -1
    extern int firstflat;                       // lump index of the first flat
    extern int numflats;                        // flat count
    extern int usegamma;                        // v_video.c: the gamma level (DOOM-0491)
    extern int gametic;                         // g_game.c: game tics run (DOOM-0569)
    double RB_TicClockSeconds(void);            // r_backend.h (DOOM-0519)
    extern int rendermode;                      // r_backend.h: selected tier (TIER_* mirror below)
    extern int rt_mode;                         // r_backend.h: RTM_*; -rtverify prints it (DOOM-0748)
    // DOOM-0297: -rtverify picks its sample count from the game, because DOOM 2's emitter
    // set converges slower and one count cannot serve both (INV-6's table).
    // gamemode's real C type is GameMode_t (doomdef.h enum typedef; the extern lives in
    // doomstat.h); mirrored here as plain int rather than pulling those headers in (not
    // C++-clean, see the probe comment below). Unlike rendermode (a genuine plain `int`,
    // r_backend.c), this relies on the enum's int-width representation under this toolchain
    // (no -fshort-enums; enums default to int width here), so declaring it `int` across the
    // C/C++ boundary is safe but not a like-for-like mirror of the rendermode dodge.
    extern int gamemode;                        // doomdef.h: GameMode_t
    // DOOM-0658: which map is loaded, for its sky spot (doomstat.h, r_state.h).
    extern int gameepisode, gamemap, numsectors, numlines;
    // DOOM-0011 L3: the map's own line-of-sight test, for the fog-light bake (p_sight.c).
    // Mirrored here for the same reason as the externs above -- p_local.h pulls the whole
    // playsim header chain, and this file needs exactly one function out of it. `fixed_t`
    // is `int` (m_fixed.h) so the parameters are like-for-like; the return is DOOM's
    // `boolean`, an int-width enum, mirrored as int by the same reasoning as gamemode.
    int P_CheckSightTrace(int x1, int y1, int z1, int x2, int y2, int zBot, int zTop);
    // DOOM-0854: the art the game swaps in after load (p_switch.c, p_spec.c).
    extern int switchlist[], numswitches;       // numswitches pairs of wall textures
    int P_AnimCycle(int i, int* istexture, int* first);
}
// doomdef.h GameMode_t: shareware=0, registered=1, commercial=2, retail=3.
static const int kGameModeCommercial = 2;

// The std430 MatCtrl struct in shaders/formulas/hd_set.glsl mirrors this byte for byte;
// this checks the size only, not the field order.
static_assert(sizeof(rb_matctrl_t) == 48, "rb_matctrl_t must be 48 bytes (std430 MatCtrl)");

#include "rb_exposure.h"
#include "rb_sharpness.h"
#include "render_scale.h"   // DOOM-0596 / DOOM-0622: RsRenderSize, DrsStep
#include "frame_pace.h"     // DOOM-0277: the traced view's even frame rate
#include "effects_clock.h"  // EffectsClockWrap: the effects clock's hourly wrap
#include "fog_light.h"      // DOOM-0321: a big light lights the fog no brighter than itself
#include "fog_bake_timer.h" // DOOM-0845: when the fog-light grid is baked again
#include "liquid_fog.h"     // DOOM-0316: each liquid's fog-light gain
#include "rt_verdict.h"     // DOOM-0419: what -rtverify's figures prove

// The compiled shaders, embedded as byte arrays (Makefile: GLSL -> SPIR-V -> xxd -i).
// rb_shaders.cpp #includes the generated headers that define them, so a shader edit
// recompiles that small file instead of this one. Each name needs its #include there;
// a missing one fails the link.
#define RB_SHADER(n) extern unsigned char n##_spv[]; extern unsigned int n##_spv_len;
RB_SHADER(mesh_vert)
RB_SHADER(mesh_frag)
RB_SHADER(mesh_overlay_frag)
RB_SHADER(predepth_vert)
RB_SHADER(shadow_vert)
RB_SHADER(shadow_frag)
RB_SHADER(blob_vert)
RB_SHADER(blob_frag)
RB_SHADER(overlay_vert)
RB_SHADER(overlay_frag)
RB_SHADER(tint_frag)
RB_SHADER(wipe_frag)
RB_SHADER(gamma_frag)
RB_SHADER(sharpen_frag)
RB_SHADER(gamma_inplace_comp)
RB_SHADER(composite_vert)
RB_SHADER(composite_frag)
RB_SHADER(text_vert)
RB_SHADER(text_frag)
RB_SHADER(cursor_frag)
RB_SHADER(ssao_frag)
RB_SHADER(pathtrace_comp)
RB_SHADER(bake_comp)
RB_SHADER(svgf_temporal_comp)
RB_SHADER(svgf_atrous_comp)
RB_SHADER(svgf_composite_comp)
RB_SHADER(label_comp)
RB_SHADER(taau_comp)
RB_SHADER(rcas_comp)
RB_SHADER(bloom_extract_raster_comp)
RB_SHADER(bloom_blur_comp)
RB_SHADER(svgf_composite_split_comp)
RB_SHADER(svgf_atrous_tile_comp)
RB_SHADER(bake_ref_comp)
RB_SHADER(rt_tonemap_comp)
RB_SHADER(bloom_extract_rt_comp)
#undef RB_SHADER
#include "assets/Oxanium-SemiBold.ttf.h"    // DOOM-0206 L4: bundled OFL menu font (oxanium_ttf[])
#include "run_ledger.h"                     // DOOM-0502: per-frame rows for a benchmark run

// The core features every 3D tier needs (DOOM-0225, DOOM-0669): the four Vulkan 1.2
// descriptor-indexing features of the bindless material array; bufferDeviceAddress,
// because mesh.vert / mesh.frag declare GL_EXT_buffer_reference on every tier
// (DOOM-0486); and geometryShader, because mesh.frag reads gl_PrimitiveID (DOOM-0170).
// RB_VulkanProbe and PickPhysicalAndDevice both ask this, so the menu offers Solid
// only on a device that device creation accepts. Returns what the device lacks, worded
// to follow "GPU lacks " in PickPhysicalAndDevice's message, or nullptr when it has it all.
// PickPhysicalAndDevice's enable12 list switches on the same features.
static const char* Missing3DFeature(VkPhysicalDevice d)
{
    VkPhysicalDeviceVulkan12Features f12 = {};
    f12.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
    VkPhysicalDeviceFeatures2 f2 = {};
    f2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
    f2.pNext = &f12;
    vkGetPhysicalDeviceFeatures2(d, &f2);
    if (!(f12.runtimeDescriptorArray
          && f12.shaderSampledImageArrayNonUniformIndexing
          && f12.descriptorBindingVariableDescriptorCount
          && f12.descriptorBindingPartiallyBound))
        return "Vulkan 1.2 descriptor indexing "
               "(runtimeDescriptorArray / nonUniform / variableCount / "
               "partiallyBound) — the 3D renderer needs bindless materials.";
    if (!f12.bufferDeviceAddress)
        return "bufferDeviceAddress — the 3D renderer's shaders need it.";
    if (!f2.features.geometryShader)
        return "geometryShader — the 3D renderer's shaders need it.";
    return nullptr;
}

static bool DeviceCanRun3D(VkPhysicalDevice d)
{
    return Missing3DFeature(d) == nullptr;
}

// Tier values returned by RB_VulkanProbe — kept numerically in lockstep with
// rendermode_t in r_backend.h (RB_CLASSIC=0, RB_RT3D=1, RB_RASTER3D=2). The
// probe deliberately does not include the DOOM C headers (which are not C++
// clean), so the values are mirrored here with this contract instead.
enum { TIER_CLASSIC = 0, TIER_RT3D = 1, TIER_RASTER3D = 2 };

// A device's extensions, or none if the query itself fails (DOOM-0412). Both callers
// only ask "is extension X there?", so "none" is the safe answer: the device is
// treated as lacking ray tracing rather than trusted on a failed enumeration.
static std::vector<VkExtensionProperties> DeviceExtensions(VkPhysicalDevice d)
{
    uint32_t n = 0;
    if (vkEnumerateDeviceExtensionProperties(d, nullptr, &n, nullptr) < 0)
        return {};
    std::vector<VkExtensionProperties> exts(n);
    if (n && vkEnumerateDeviceExtensionProperties(d, nullptr, &n, exts.data()) < 0)
        return {};
    exts.resize(n);                 // VK_INCOMPLETE: keep only what was written
    return exts;
}

// DOOM-0277: present id + present wait, the extensions and their feature bits. The
// pacing uses them to learn when a frame reached the screen; without them it runs on
// a timer.
static bool DeviceHasPresentWait(VkPhysicalDevice d)
{
    bool id = false, wait = false;
    for (const VkExtensionProperties& e : DeviceExtensions(d))
    {
        if (!strcmp(e.extensionName, VK_KHR_PRESENT_ID_EXTENSION_NAME))
            id = true;
        if (!strcmp(e.extensionName, VK_KHR_PRESENT_WAIT_EXTENSION_NAME))
            wait = true;
    }
    if (!id || !wait)
        return false;
    VkPhysicalDevicePresentWaitFeaturesKHR fWait = {};
    fWait.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_WAIT_FEATURES_KHR;
    VkPhysicalDevicePresentIdFeaturesKHR fId = {};
    fId.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_ID_FEATURES_KHR;
    fId.pNext = &fWait;
    VkPhysicalDeviceFeatures2 f2 = {};
    f2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
    f2.pNext = &fId;
    vkGetPhysicalDeviceFeatures2(d, &f2);
    return fId.presentId && fWait.presentWait;
}

// The ray-traced view's push constants. Vulkan promises only 128 bytes, so a device is
// asked for this many.
static constexpr uint32_t kRtPushBytes = 256;
static constexpr uint32_t kRtFogMode     = 7u;   // DOOM-0316: pathtrace.comp's fog pass
static constexpr uint32_t kRtFogMistMode = 8u;   // and the same with liquid mist

// Can this device run the ray-traced view? The extensions AND their feature bits
// (accelerationStructure, rayQuery, and bufferDeviceAddress, which the AS build uses
// to read the mesh): the extension strings alone don't make the feature usable. It also
// needs room for the push constants, and storage images in the motion target's format,
// rg16f (DOOM-0841).
// RB_VulkanProbe and PickPhysicalAndDevice both ask this (DOOM-0669), so the tier the
// menu offers is the tier device creation enables. The feature structs are chained
// only once the extensions are known to be there.
static bool DeviceHasRT(VkPhysicalDevice d)
{
    bool accel = false, rayq = false;
    for (const VkExtensionProperties& e : DeviceExtensions(d))
    {
        if (!strcmp(e.extensionName, VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME))
            accel = true;
        if (!strcmp(e.extensionName, VK_KHR_RAY_QUERY_EXTENSION_NAME))
            rayq = true;
    }
    if (!accel || !rayq)
        return false;
    VkPhysicalDeviceRayQueryFeaturesKHR fRq = {};
    fRq.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR;
    VkPhysicalDeviceAccelerationStructureFeaturesKHR fAs = {};
    fAs.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR;
    fAs.pNext = &fRq;
    VkPhysicalDeviceVulkan12Features f12 = {};
    f12.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
    f12.pNext = &fAs;
    VkPhysicalDeviceFeatures2 f2 = {};
    f2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
    f2.pNext = &f12;
    vkGetPhysicalDeviceFeatures2(d, &f2);
    VkPhysicalDeviceProperties props = {};
    vkGetPhysicalDeviceProperties(d, &props);
    return fAs.accelerationStructure && fRq.rayQuery && f12.bufferDeviceAddress
        && f2.features.shaderStorageImageExtendedFormats
        && props.limits.maxPushConstantsSize >= kRtPushBytes;
}

//
// RB_VulkanProbe — pick the best 3D tier this machine supports.
//
// RT3D     : a device that passes DeviceCanRun3D and DeviceHasRT
//            (hardware ray tracing — the full path-traced tier).
// Raster3D : a device that passes DeviceCanRun3D only.
// Classic  : no usable Vulkan at all (caller stays on the software renderer).
//
// Headless: no SDL window or VkSurface is created, so this is safe to call at
// startup before any window rework (per the spec's Window & device ownership).
// The one thing it therefore cannot ask is whether a device can present: on a
// machine where only a non-RT GPU drives the display, RT is offered and absent.
//
extern "C" int RB_VulkanProbe(void)
{
    // Probe once and cache: RB_Init logs it, and the back-end Available()
    // checks reuse it (the menu may poll repeatedly). One instance create,
    // one line of output.
    static int cached = -1;
    if (cached >= 0)
        return cached;

    VkApplicationInfo app = {};
    app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    app.pApplicationName = "DOOM_Ants";
    app.apiVersion = VK_API_VERSION_1_2;

    VkInstanceCreateInfo ici = {};
    ici.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    ici.pApplicationInfo = &app;

    VkInstance inst = VK_NULL_HANDLE;
    if (vkCreateInstance(&ici, nullptr, &inst) != VK_SUCCESS)
    {
        printf("RB_VulkanProbe: no Vulkan instance - software (Classic) only.\n");
        return cached = TIER_CLASSIC;
    }

    // A failed enumeration is "no device" (DOOM-0412's rule, as in DeviceExtensions):
    // on an error the array's contents are undefined, and the loop below would hand
    // those handles straight to vkGetPhysicalDeviceProperties.
    uint32_t ndev = 0;
    if (vkEnumeratePhysicalDevices(inst, &ndev, nullptr) < 0)
        ndev = 0;
    std::vector<VkPhysicalDevice> devs(ndev);
    if (ndev && vkEnumeratePhysicalDevices(inst, &ndev, devs.data()) < 0)
        ndev = 0;
    devs.resize(ndev);                  // VK_INCOMPLETE: keep only what was written

    // Start pessimistic and upgrade only for a device that can actually run the
    // 3D path (DOOM-0059): a device merely existing is no longer enough.
    int best = TIER_CLASSIC;
    char bestName[VK_MAX_PHYSICAL_DEVICE_NAME_SIZE] = "";

    for (VkPhysicalDevice d : devs)
    {
        VkPhysicalDeviceProperties props = {};
        vkGetPhysicalDeviceProperties(d, &props);

        // DOOM-0059: gate the tier on the SAME features PickPhysicalAndDevice
        // requires, so a GPU lacking them is reported Classic-only and never
        // offered Solid/Ultra, instead of aborting at device creation after the
        // user has picked a 3D mode.
        if (!DeviceCanRun3D(d))
            continue;  // cannot run the 3D path — leave it on Classic.

        if (DeviceHasRT(d))
        {
            best = TIER_RT3D;
            snprintf(bestName, sizeof bestName, "%s", props.deviceName);   // DOOM-0434: always NUL-terminates
            break;  // RT-capable is the top tier; no need to look further.
        }
        // Bindless-capable but no RT: at least the raster-3D tier. (An RT device
        // always breaks above, so best is only ever CLASSIC or RASTER3D here.)
        best = TIER_RASTER3D;
        if (bestName[0] == '\0')
            snprintf(bestName, sizeof bestName, "%s", props.deviceName);   // DOOM-0434: always NUL-terminates
    }

    if (best == TIER_RT3D)
        printf("RB_VulkanProbe: hardware ray tracing on \"%s\" - RT3D (path-traced) tier.\n", bestName);
    else if (best == TIER_RASTER3D)
        printf("RB_VulkanProbe: Vulkan device \"%s\" without hardware ray tracing - raster-3D tier.\n", bestName);
    else if (devs.empty())
        printf("RB_VulkanProbe: no Vulkan device - software (Classic) only.\n");
    else
        printf("RB_VulkanProbe: %zu Vulkan device(s), none can run the 3D renderer - "
               "software (Classic) only.\n", devs.size());

    vkDestroyInstance(inst, nullptr);
    return cached = best;
}

//=============================================================================
//
// Vulkan device, swapchain and the two 3D views.
//
// The C++ side of the renderer_backend_t seam (DOOM-0026) for the RB_RT3D /
// RB_RASTER3D slots. It recreates the SDL window as a Vulkan window, owns the
// surface, swapchain and render targets, and draws each frame either rasterised
// or path traced, then composites the 2D overlay and presents.
//
// Once Available() has reported a tier usable, a later failure is a genuine bug
// (not a capability gap), so these abort loudly via I_Error rather than
// silently degrading to Classic — by then the Classic window is already gone.
// The one exception is the device pick: the probe cannot ask which device can
// present, so RB_Vulkan_Init returns 0 there and the caller starts Classic.
//
//=============================================================================

// From i_video.c (C). The window crosses the seam as an opaque pointer so the
// DOOM C translation units need not include SDL; we cast it back here.
extern "C" void* I_GetWindow(void);
extern "C" void  I_ShutdownGraphicsForVulkan(void);
extern "C" [[noreturn]] void I_Error(const char* error, ...);
extern "C" void I_Quit(void);
extern "C" int M_CheckParm(const char* check);   // m_argv.c — for -rtverify (step 4d)
extern "C" void M_PinShotSettings(void);          // m_misc.c — for -shotverify
#ifdef DOOM_DEV
extern "C" void G_DevShotInfo(const char* pngpath, int w, int h);   // g_devtools.c — DOOM-0501
#endif
// DOOM-0206 v2: decode the real WAD menu skull (M_SKULL1) to a brightened RGBA buffer,
// cached in m_menu.c. Uploaded once as the crisp cursor texture (CreateTextResources).
extern "C" const unsigned char* M_CursorSkullRGBA(int* out_w, int* out_h);
// DOOM-0206: the real M_DOOM logo lump decoded to RGBA (main-menu crisp title).
extern "C" const unsigned char* M_MenuLogoRGBA(int* out_w, int* out_h);
extern "C" const unsigned char* M_WheelSheetRGBA(int* out_w, int* out_h);   // DOOM-0804
// DOOM-0202: argv (optional -shotverify output path) + the vendored PNG writer
// (stbi_write_png: declarations only here; rb_image.c compiles the code).
extern "C" { extern int myargc; extern char** myargv; }
#include "stb_image_write.h"

// DOOM-0011 L3: both are defined beside the emitter set, because the grid is baked from
// it — but RB_Vulkan_Init needs the upload half far earlier, to stand an empty grid in
// binding 6 before any level exists. Declared out here rather than inside the anonymous
// namespace below: the definitions are at file scope, and a declaration in the anonymous
// namespace would be a DIFFERENT function that is never defined.
void UploadFogLightGrid(const std::vector<float>& grid, uint32_t cells);
void BuildFogLightGrid();
void StartFogLightBake(float dt, bool holdState);
void DropStaleFogLightBake();
void ServiceFogLightBake(float dt);
bool FogLightBakeHeld();
void CancelFogLightBake();
void BuildSkyVis();         // DOOM-0651

namespace {

// SVGF denoiser images (DOOM-0009 build step 6), indices into g.svImg/svMem/svView.
// gpos/gnorm/hcol/hmom/atrous/hspec/satrous ping-pong (2 each); albedo/illum are
// current-frame only. gpos and hmom are rg32ui (shaders/formulas/gpos.glsl and
// svgf_temporal.comp's packMom), motion is rg16f, fog is half the render size, and the rest
// are rgba16f (CreateSvgfTargets). ClearSvgfHistory says which are cleared. Every byte here
// costs frame time: halving gpos and hmom took 0.8 ms off a frame (DOOM-0279).
enum {
    SV_GPOS0, SV_GPOS1, SV_GNORM0, SV_GNORM1, SV_ALBEDO, SV_ILLUM,
    SV_HCOL0, SV_HCOL1, SV_HMOM0, SV_HMOM1, SV_ATROUS0, SV_ATROUS1,
    SV_MOTION,   // build step 6-d: render-res motion vector (rg16f), composite writes it
    SV_FOG,      // DOOM-0011 L1: HALF-res fog target (rgba16f) — binding 9 in both
                 // pathtrace.comp (read/write, set 2) and svgf_composite.comp (read, set 0)
    SV_SPEC,     // DOOM-0103: noisy specular light, NOT divided by albedo (binding 10)
    SV_HSPEC0, SV_HSPEC1,   // DOOM-0103: its temporal history, ping-ponged (binding 11)
    SV_SATROUS0, SV_SATROUS1, // DOOM-0565: its own a-trous ping-pong (binding 12)
    SV_COUNT
};

// build step 6-d TAAU targets (display-resolution): two history images that
// ping-pong by frame parity, plus the upscaled output the present path blits.
enum { TA_HIST0, TA_HIST1, TA_OUT, TA_COUNT };

// DOOM-0206 (L1b): one textured glyph-quad vertex, queued by menu_text.c (DOOM-0211).
// Position is in DISPLAY PIXELS with a top-left origin (text.vert converts to NDC via the
// invDisplay push constant), UV indexes the R8 atlas, and the colour is R8G8B8A8_UNORM
// (decoded to a normalized vec4 tint).
typedef mt_vertex_t TextVertex;
static_assert(sizeof(TextVertex) == 20, "TextVertex must stay float x,y,u,v + RGBA8 (text.vert input)");

struct VulkanState
{
    VkInstance       instance    = VK_NULL_HANDLE;
    VkSurfaceKHR     surface     = VK_NULL_HANDLE;
    VkPhysicalDevice phys        = VK_NULL_HANDLE;
    VkDevice         device      = VK_NULL_HANDLE;
    uint32_t         queueFamily = 0;
    VkQueue          queue       = VK_NULL_HANDLE;

    VkSwapchainKHR           swapchain = VK_NULL_HANDLE;
    VkFormat                 format    = VK_FORMAT_UNDEFINED;
    VkExtent2D               extent    = { 0, 0 };
    bool                     presentVsync = true;   // DOOM-0502: FIFO waits for the display; MAILBOX does not
    // DOOM-0277: the traced view's pacing. paceWanted is what this frame asks for,
    // swapPaced what the swapchain was built for (FIFO); they differ until the rebuild
    // the change asks for runs. presentWaitDevice: the device can say when a frame
    // reached the screen; presentWait: this swapchain still uses that (PaceWaitShown).
    bool                     paceWanted  = false;
    bool                     swapPaced   = false;
    bool                     presentWaitDevice = false;
    bool                     presentWait = false;
    int                      presentWaitMisses = 0; // timeouts in a row
    PFN_vkWaitForPresentKHR  pfnWaitForPresent = nullptr;
    uint64_t                 presentId = 0;         // the last paced present's id; 0 = none yet
    double                   paceShownAt = -1.0;    // CpuNowMs the last frame showed; <0 unknown
    // FLED-0132: the ledger frame that presented presentId, and the last id whose
    // showing was timed, with its ledger frame and time (frame/shown_interval).
    long long                presentIdFrame = -1;
    uint64_t                 shownId = 0;
    long long                shownFrame = -1;
    double                   shownAt = 0.0;
    double                   paceLastPresent = 0.0; // CpuNowMs of the last paced hand-over
    double                   refreshHz = 0.0;       // the window's display; 0 = not reported
    std::vector<VkImage>     images;
    std::vector<VkImageView> imageViews;

    // Depth buffer (recreated with the swapchain).
    VkImage        depthImage  = VK_NULL_HANDLE;
    VkDeviceMemory depthMemory = VK_NULL_HANDLE;
    VkImageView    depthView   = VK_NULL_HANDLE;

    VkRenderPass               renderPass = VK_NULL_HANDLE;
    std::vector<VkFramebuffer> framebuffers;

    // DOOM-0170 L2a — off-screen scene canvas. The world is drawn into sceneImage via
    // scenePass (colour STORE, final layout SHADER_READ_ONLY); a full-screen composite
    // pass (compositePipeline, in renderPass) then samples it to the swapchain. This is
    // the seam where the HDR tone-map + the L2 shadow/AO composites land. sceneFb binds
    // sceneView + the shared depthView. Same size/format as the swapchain (step 1); the
    // format flips to HDR float in step 2.
    VkImage        sceneImage  = VK_NULL_HANDLE;
    VkDeviceMemory sceneMemory = VK_NULL_HANDLE;
    VkImageView    sceneView   = VK_NULL_HANDLE;
    VkFramebuffer  sceneFb     = VK_NULL_HANDLE;
    VkRenderPass   scenePass   = VK_NULL_HANDLE;
    // DOOM-0170 L2b — the scene pass now writes TWO HDR colour targets so SSAO can darken
    // ambient light without touching direct light (§3/§4.3). sceneImage is the AMBIENT
    // target (attachment 0: sector light × dist + baked bounce — the term AO multiplies);
    // sceneDirImage is the DIRECT target (attachment 1: flashlight cone + point lights, and
    // the full colour of sprites/sky so AO never darkens them). The composite recombines
    // them: DIRECT + AO×AMBIENT. Both kSceneFormat, same size, freed together.
    VkImage        sceneDirImage  = VK_NULL_HANDLE;
    VkDeviceMemory sceneDirMemory = VK_NULL_HANDLE;
    VkImageView    sceneDirView   = VK_NULL_HANDLE;

    // DOOM-0170 L2b — SSAO (contact shadows, §4.3). A HALF-resolution R8 occlusion image the
    // ssao.frag pass writes (reading the DIRECT target's packed depth), which the composite
    // blurs + multiplies into AMBIENT. aoImage/View/Memory + aoFb are size-dependent (rebuilt
    // on resize with the scene target); aoPass/aoPipeline/aoPipeLayout + the ssaoDs (which
    // samples the DIRECT target) are size-independent (viewport is dynamic).
    VkImage        aoImage   = VK_NULL_HANDLE;
    VkDeviceMemory aoMemory  = VK_NULL_HANDLE;
    VkImageView    aoView    = VK_NULL_HANDLE;
    VkFramebuffer  aoFb      = VK_NULL_HANDLE;
    VkExtent2D     aoExtent  = { 0, 0 };
    VkRenderPass   aoPass    = VK_NULL_HANDLE;
    VkPipeline            aoPipeline    = VK_NULL_HANDLE;
    VkPipelineLayout      aoPipeLayout  = VK_NULL_HANDLE;
    VkDescriptorSetLayout ssaoDsLayout  = VK_NULL_HANDLE;
    VkDescriptorPool      ssaoDsPool    = VK_NULL_HANDLE;
    VkDescriptorSet       ssaoDs        = VK_NULL_HANDLE;

    // DOOM-0331 L2 (§5) — the bloom chain's three targets: [0] half-display (the bright
    // pass's output), [1] and [2] quarter-display (the two blur passes' ping-pong, L3).
    // kSceneFormat throughout so the halo keeps the HDR range it was extracted from;
    // STORAGE (written by compute) + SAMPLED (read by the next pass / the composite).
    // Size-dependent, so they ride CreateSceneTarget/DestroySceneTarget with the AO image;
    // shared with DOOM-0345 because only one chain runs per frame and the mode toggle
    // already drains the device. The extract's pipeline/set are size-independent (its
    // views are re-pointed by RepointSceneTargetDescriptors), so they are built once.
    VkImage        bloomImage[3]  = {};
    VkDeviceMemory bloomMemory[3] = {};
    VkImageView    bloomView[3]   = {};
    VkExtent2D     bloomExtent[3] = {};
    VkDescriptorSetLayout bloomExtractDsLayout   = VK_NULL_HANDLE;
    VkDescriptorPool      bloomExtractDsPool     = VK_NULL_HANDLE;
    VkDescriptorSet       bloomExtractDs         = VK_NULL_HANDLE;
    VkPipelineLayout      bloomExtractPipeLayout = VK_NULL_HANDLE;
    VkPipeline            bloomExtractRasterPipeline = VK_NULL_HANDLE;

    // DOOM-0331 L3 (§4.3) — the separable blur. ONE pipeline dispatched twice with the axis
    // in a push constant, and TWO descriptor sets because the ping-pong reverses which target
    // is read and which is written: [0] reads bloomImage[0] and writes [1], [1] reads [1] and
    // writes [2]. Size-independent like the extract's — the views are re-pointed on resize.
    VkDescriptorSetLayout bloomBlurDsLayout   = VK_NULL_HANDLE;
    VkDescriptorPool      bloomBlurDsPool     = VK_NULL_HANDLE;
    VkDescriptorSet       bloomBlurDs[2]      = {};
    VkPipelineLayout      bloomBlurPipeLayout = VK_NULL_HANDLE;
    VkPipeline            bloomBlurPipeline   = VK_NULL_HANDLE;

    // DOOM-0170 L2c — flashlight cast-shadow map (§4.4). A fixed 2048^2 depth image the
    // world is rendered into (depth-only) from the flashlight's viewpoint each torch-on
    // frame; mesh.frag samples it (3x3 PCF, set 1) to shadow the DOOM-0044 cone. Fixed
    // size (independent of window/render-scale), so these are built once and never
    // recreated on resize. sceneUbo carries lightVP to mesh.frag (the push block is full).
    VkImage               shadowImage      = VK_NULL_HANDLE;
    VkDeviceMemory        shadowMemory     = VK_NULL_HANDLE;
    VkImageView           shadowView       = VK_NULL_HANDLE;
    VkSampler             shadowSampler    = VK_NULL_HANDLE;
    VkRenderPass          shadowPass       = VK_NULL_HANDLE;
    VkFramebuffer         shadowFb         = VK_NULL_HANDLE;
    VkPipeline            shadowPipeline   = VK_NULL_HANDLE;
    VkPipeline            shadowSolidPipeline = VK_NULL_HANDLE;   // DOOM-0718: the level's solid faces
    VkPipeline            preDepthPipeline = VK_NULL_HANDLE;   // DOOM-0811
    VkPipelineLayout      shadowPipeLayout = VK_NULL_HANDLE;
    VkDescriptorSetLayout shadowDsLayout   = VK_NULL_HANDLE;   // set 1 for the world pipeline
    VkDescriptorPool      shadowDsPool     = VK_NULL_HANDLE;
    VkDescriptorSet       shadowDs         = VK_NULL_HANDLE;
    VkBuffer              sceneUbo         = VK_NULL_HANDLE;    // mesh.frag's SceneUbo, persistently mapped
    VkDeviceMemory        sceneUboMemory   = VK_NULL_HANDLE;
    void*                 sceneUboMapped   = nullptr;

    VkPipelineLayout pipelineLayout = VK_NULL_HANDLE;
    // World pipeline. DOOM-0170 L2a step 3: built against the 16-bit-float g.scenePass
    // (the raster path draws the whole scene into the HDR off-screen target), so it is
    // NOT format-compatible with the 8-bit swapchain passes — the RT weapon overlay uses
    // rtWeaponPipeline (below) instead.
    VkPipeline       pipeline       = VK_NULL_HANDLE;
    VkPipeline       hdPipeline     = VK_NULL_HANDLE;   // DOOM-0182: the world, with Ultra's HD art
    VkPipeline       noSpecPipeline   = VK_NULL_HANDLE; // DOOM-0680: pipeline, specular compiled out
    VkPipeline       hdNoSpecPipeline = VK_NULL_HANDLE; // DOOM-0680: hdPipeline, the same
    // DOOM-0718: the four above for the level's solid faces alone, by [HD art][specular off].
    VkPipeline       solidPipeline[2][2] = {};
    // DOOM-0718: the level mesh's cut-out faces, as runs of vertices. The world pipeline
    // draws these after the solid ones.
    struct VertexRun { uint32_t first, count; };
    std::vector<VertexRun> levelCutouts;
    // DOOM-0170 L2a step 3: 8-bit twin of `pipeline` (same shaders/state) built against
    // renderPass, for the RT/Ultra weapon overlay which draws onto the 8-bit swapchain
    // after the traced world — the one place the world pipeline still meets an 8-bit target.
    VkPipeline       rtWeaponPipeline = VK_NULL_HANDLE;
    // Same layout/shaders as `pipeline`, but depth test + write disabled, so the
    // sky backdrop paints behind everything and the world overdraws it.
    VkPipeline       skyPipeline    = VK_NULL_HANDLE;
    // Wireframe variant of `pipeline` (polygonMode LINE) for the debug view
    // toggled by rb_wireframe / the gamepad Share button. Only built when the GPU
    // advertises fillModeNonSolid (wireSupported); else the toggle is a no-op.
    VkPipeline       wirePipeline   = VK_NULL_HANDLE;
    bool             wireSupported  = false;
    // DOOM-0170 L2d: blob-shadow decals. Same mesh.vert + g.pipelineLayout as the world,
    // but blob.frag + alpha blend + depth-test-on/write-off, so each floor quad darkens
    // the floor without occluding. Drawn from g.spriteVbuf after the world, before sprites.
    VkPipeline       blobPipeline   = VK_NULL_HANDLE;
    // DOOM-0508: writes only the Spectres' shape into the scene targets' alpha, leaving the
    // picture behind them for composite.frag to bend.
    VkPipeline       spectrePipeline = VK_NULL_HANDLE;
    // 2D HUD/menu compositor (DOOM-0008): a vertexless full-screen pass that
    // draws the paletted screens[0] overlay over the rendered 3D scene, keying
    // out the transparent index. Shares pipelineLayout + descriptor set 0.
    VkPipeline       overlayPipeline = VK_NULL_HANDLE;
    // DOOM-0379: Classic's palette flash as one blend over the finished frame,
    // drawn after the overlay. Own layout: a vec4 push constant, no sets. The
    // flash itself arrives each frame through RB_Vulkan_SetTint.
    VkPipeline       tintPipeline    = VK_NULL_HANDLE;
    VkPipelineLayout tintPipeLayout  = VK_NULL_HANDLE;
    bool             tintOn          = false;
    float            tintScale[3]    = { 1.0f, 1.0f, 1.0f };
    float            tintBias[3]     = { 0.0f, 0.0f, 0.0f };
    // DOOM-0379 screen melt. A melt starting (RB_Vulkan_WipeStart) makes the next present
    // rebuild the previous frame's WORLD into wipeImage before the new world records
    // (RecordWipeCapture); each melt frame then draws it moved down column by column
    // (RecordWipeDraw, wipe.frag). Normal play records none of it. wipeImage is
    // display-sized, so it goes with the swapchain targets and is made again at the
    // next melt.
    static const int kWipeMaxCols = 640;            // MAXWIDTH / 2 (doomdef.h)
    VkRenderPass     wipePass       = VK_NULL_HANDLE;   // renderPass's twin for wipeImage
    VkImage          wipeImage      = VK_NULL_HANDLE;
    VkDeviceMemory   wipeMemory     = VK_NULL_HANDLE;
    VkImageView      wipeView       = VK_NULL_HANDLE;
    VkFramebuffer    wipeFb         = VK_NULL_HANDLE;
    VkBuffer         wipeColBuf     = VK_NULL_HANDLE;   // the column offsets, device-local
    VkDeviceMemory   wipeColMem     = VK_NULL_HANDLE;
    VkDescriptorSetLayout wipeDsLayout = VK_NULL_HANDLE;
    VkDescriptorPool wipeDsPool     = VK_NULL_HANDLE;
    VkDescriptorSet  wipeDs         = VK_NULL_HANDLE;
    VkPipelineLayout wipePipeLayout = VK_NULL_HANDLE;
    VkPipeline       wipePipeline   = VK_NULL_HANDLE;
    // DOOM-0491: the gamma setting, the frame's last step (RecordGamma). gammaImage holds
    // a copy of the finished frame, made on the first frame that wants it.
    VkImage          gammaImage     = VK_NULL_HANDLE;
    VkDeviceMemory   gammaMemory    = VK_NULL_HANDLE;
    VkImageView      gammaView      = VK_NULL_HANDLE;
    VkDescriptorSetLayout gammaDsLayout = VK_NULL_HANDLE;
    VkDescriptorPool gammaDsPool    = VK_NULL_HANDLE;
    VkDescriptorSet  gammaDs        = VK_NULL_HANDLE;
    VkPipelineLayout gammaPipeLayout = VK_NULL_HANDLE;
    // DOOM-0716: where the swapchain can be a storage image, one compute dispatch rewrites
    // the finished frame in place, and the copy into gammaImage is skipped. A set per
    // swapchain image, written when that image's view changes.
    static const uint32_t kGammaSets = 8;
    bool             storageNoFormat = false;   // the device can read and write a BGRA storage image
    bool             swapStorage     = false;   // the swapchain images are storage images
    VkPipeline       gammaInPlacePipe   = VK_NULL_HANDLE;
    VkPipelineLayout gammaInPlaceLayout = VK_NULL_HANDLE;
    VkDescriptorSetLayout gammaInPlaceDsLayout = VK_NULL_HANDLE;
    VkDescriptorPool gammaInPlacePool = VK_NULL_HANDLE;
    VkDescriptorSet  gammaInPlaceDs[kGammaSets]   = {};
    VkImageView      gammaInPlaceView[kGammaSets] = {};
    VkPipeline       gammaPipeline  = VK_NULL_HANDLE;
    bool             wipeWanted     = false;   // a melt began: capture at the next present
    bool             wipeHave       = false;   // wipeImage holds the melt's old world
    int              wipeCols       = 0;       // this frame's melt (RB_Vulkan_SetWipe)
    int              wipeRows       = 0;
    int32_t          wipeY[kWipeMaxCols] = {};
    // How the last presented frame drew its world, so a capture can draw it again:
    // 0 = nothing that can be (no frame yet, or the swapchain was rebuilt since);
    // 1 = raster, the composite with lastCoPush; 2 = traced, lastRtFinal (or, where
    // rtDirect is set, TAAU's history through sharpenPush) plus the weapon in
    // lastWeaponBuf drawn with lastWeaponPc.
    int              lastWorld       = 0;
    float            lastCoPush[5]   = {};   // DOOM-0455: + fixedMode (INV-9)
    VkImage          lastRtFinal     = VK_NULL_HANDLE;
    // DOOM-0279: the traced world drawn straight to the swapchain by sharpen.frag, in
    // RecordRtOverlay's pass, instead of into an image and then blitted.
    bool             rtDirect        = false;   // the last traced frame took that way
    struct { uint32_t cur; float scale; } sharpenPush = {};   // its push block
    VkDescriptorSetLayout sharpenDsLayout = VK_NULL_HANDLE;
    VkDescriptorPool sharpenDsPool   = VK_NULL_HANDLE;
    VkDescriptorSet  sharpenDs       = VK_NULL_HANDLE;
    VkPipelineLayout sharpenPipeLayout = VK_NULL_HANDLE;
    VkPipeline       sharpenPipeline = VK_NULL_HANDLE;
    VkBuffer         lastWeaponBuf   = VK_NULL_HANDLE;
    uint32_t         lastWeaponVerts = 0;
    float            lastWeaponPc[32] = {};  // the mesh block, full at 128 B (INV-9)
    // DOOM-0094: LOAD-variant of renderPass (colour loadOp=LOAD to keep a blitted
    // trace, depth cleared). Used after RecordRtTrace to draw the traced world where the
    // frame is rtDirect, then the weapon viewmodel + the 2D HUD/menu/FPS overlay over it. Format-compatible
    // with renderPass, so it reuses g.framebuffers and the world/overlay pipelines.
    VkRenderPass     rtOverlayPass   = VK_NULL_HANDLE;

    // DOOM-0170 L2a composite pass: its own 4-sampler descriptor set (ambient and direct
    // scene targets, half-res AO, blurred bloom), kept separate from g.dsLayout whose
    // variable-count material array must stay the last binding. compositePipeLayout binds
    // this set + the 20-byte push block g.lastCoPush.
    VkPipeline            compositePipeline   = VK_NULL_HANDLE;
    VkPipelineLayout      compositePipeLayout = VK_NULL_HANDLE;
    VkDescriptorSetLayout compositeDsLayout   = VK_NULL_HANDLE;
    VkDescriptorPool      compositeDsPool     = VK_NULL_HANDLE;
    VkDescriptorSet       compositeDs         = VK_NULL_HANDLE;
    // DOOM-0170 L2a step 2: linear + clamp sampler for the composite's upscale of the
    // render-scaled scene (texSampler is nearest+repeat, wrong for a smooth upscale).
    VkSampler             compositeSampler    = VK_NULL_HANDLE;

    VkCommandPool   cmdPool = VK_NULL_HANDLE;
    VkCommandBuffer cmd     = VK_NULL_HANDLE;

    VkSemaphore imageAvailable = VK_NULL_HANDLE;
    // One renderFinished per swapchain image, indexed by the acquired image index.
    // A single shared semaphore is unsafe: the queue submit signals it but the
    // *presentation engine* consumes it, which the per-frame fence does not track,
    // so the next submit could re-signal it while a present still holds it
    // (VUID-vkQueueSubmit-pSignalSemaphores-00067). Image idx is only re-acquired
    // after its previous present finished, so renderFinished[idx] is then unsignalled.
    std::vector<VkSemaphore> renderFinished;
    VkFence     inFlight       = VK_NULL_HANDLE;

    // DOOM-0074: build-ahead double-buffering. The expensive CPU work each frame is
    // the "build" (moving-sector re-height + per-subsector point-light cull + sprite
    // billboards), not command recording or the GPU. Running that build BEFORE the
    // top-of-frame fence wait lets the CPU prepare frame N+1's data while the GPU is
    // still rendering frame N -- recovering the CPU/GPU overlap the single-frame
    // design left on the table (toward the 60 FPS floor). The GPU itself stays on ONE
    // serialized timeline behind g.inFlight: one command buffer, one set of render
    // targets, the BLAS/TLAS and the denoiser history are all untouched and race-free.
    // Only the three buffers the build writes and the GPU then reads (vbuf vertex
    // input, spriteVbuf vertex input, lightBuf point-light SSBO by device address)
    // need one copy per in-flight slot: g.vbuf / g.spriteVbuf / g.lightBuf (+ memory +
    // mapped ptr) are re-pointed at slot[frameSlot] at the top of each frame, so every
    // downstream bind / device-address / re-height site keeps using g.<name>. Only a
    // render-mode toggle serializes instead (see RB_Vulkan_Present). The structures the
    // traced view builds on the GPU stay single-copy: frames never overlap there.
    static constexpr uint32_t kFramesInFlight = 2;
    static_assert(kFramesInFlight == 2, "the per-slot initialisers below spell out two slots");
    uint32_t       frameSlot = 0;
    VkBuffer       vbufSlot[kFramesInFlight]       = {};
    VkDeviceMemory vbufMemSlot[kFramesInFlight]    = {};
    void*          vbufMappedSlot[kFramesInFlight] = {};
    // DOOM-0443: what each slot's vertex buffer was last given of the fields that change
    // (DOOM-0813). Every CPU read of the level vertices goes here or to g.levelMesh->verts,
    // not to the mapped (write-combined) copy.
    std::vector<rb_vlive_t> vbufLiveSlot[kFramesInFlight];
    // DOOM-0569: the game tic each slot's vertices were last re-heighted for; -1 = never.
    int            reheightTic[kFramesInFlight]    = { -1, -1 };
    VkBuffer       spriteVbufSlot[kFramesInFlight]    = {};
    VkDeviceMemory spriteVbufMemSlot[kFramesInFlight] = {};
    void*          spriteMappedSlot[kFramesInFlight]  = {};
    VkBuffer       lightBufSlot[kFramesInFlight]    = {};
    VkDeviceMemory lightMemSlot[kFramesInFlight]    = {};
    void*          lightMappedSlot[kFramesInFlight] = {};
    VkDeviceSize   lightSlotBytes[kFramesInFlight]  = {};   // DOOM-0652: each copy's size
    uint32_t       lightSlotGen[kFramesInFlight]    = { ~0u, ~0u };  // static grid it holds
    uint32_t       lightSlotColGen[kFramesInFlight] = { ~0u, ~0u };  // ...and its colours
    uint32_t       lightSlotDynGen[kFramesInFlight] = { ~0u, ~0u };  // moving-light lists it holds
    uint32_t       lightSlotDynAt[kFramesInFlight]  = { 0, 0 };      // ...at this offset
    // DOOM-0812: the traced frame's own host-filled buffers, so its build runs ahead too.
    // PointHostSlots points g.sprWorldBuf / g.emitBuf / g.emitSecBuf (+ mapped) at one.
    struct HostSlot
    {
        VkBuffer       buf    = VK_NULL_HANDLE;
        VkDeviceMemory mem    = VK_NULL_HANDLE;
        void*          mapped = nullptr;
    };
    HostSlot       sprWorldSlot[kFramesInFlight];
    HostSlot       emitSlot[kFramesInFlight];
    HostSlot       emitSecSlot[kFramesInFlight];
    bool           lastRtActive = false;   // last frame's render mode (toggle -> drain)

    // DOOM-0090: opt-in per-pass GPU timer (toggled by rb_profile / the `\` key).
    // A timestamp query pool is sampled at the pass boundaries of whichever view
    // recorded the frame (raster or traced; profRasterFrame says which) and read back
    // after the next top-of-frame fence wait, when that frame is complete, so the read
    // adds no stall. profMs accumulates the per-pass costs (slots below); printed once
    // a second. kGpuTimerSlots sizes the pool, its resets and profMs.
    static constexpr uint32_t kGpuTimerSlots = 10;
    VkQueryPool gpuTimerPool    = VK_NULL_HANDLE;
    float       timestampPeriod = 0.0f;   // ns per tick (0 = timestamps unusable)
    uint64_t    timestampMask = 0;        // the bits of a timestamp the queue counts in
    bool        gpuTimersInUse  = false;  // last frame wrote timestamps
    // DOOM-0596: the Dynamic render scale. drsScaled says the last timed frame was one
    // the scale applies to, so its time may steer the controller.
    drs_t       drs             = DrsStart(50);   // the old default: boots playable
    bool        drsScaled       = false;
    uint32_t    svgfPrevW = 0, svgfPrevH = 0;   // the size the denoiser's history was drawn at
    uint32_t    svgfSpecLast = 1;   // the specular setting the last denoised frame ran with (DOOM-0768)
    bool        profRasterFrame = false;  // last timed frame was raster (routes the readback: raster passes vs RT passes)
    long long   gpuTimedFrame   = -1;     // DOOM-0502: the ledger frame that wrote those timestamps
    // [0]=sprite-AS [1]=megakernel [2]=denoise+TAAU [3]=blit, then the DOOM-0144
    // sub-breakdown of [2]: [4]=temporal [5]=a-trous [6]=composite [7]=TAAU.
    // DOOM-0345 R3: ten slots, not eight — the RT chain APPENDS bloom (8) and rt_tonemap
    // (9) rather than inserting them, because its existing slots are already out of
    // chronological order (write order 0,1,2,5,6,7,3,4) and renumbering would break
    // profMs[4..7]. The raster chain still writes 0..6.
    double      profMs[kGpuTimerSlots] = {};
    int         profFrames      = 0;
    int         profLastReport  = 0;      // I_GetTimeMS of the last printf
    int         profSumKind     = -1;     // DOOM-0505: what profMs holds: 1 raster, 0 RT, -1 none
    bool        profWasOn       = false;  // DOOM-0505: rb_profile at the last present

    // DOOM-0170 perf: CPU-side wall-clock profiler (same `\` toggle). The GPU pass
    // timers above only see GPU execution; this measures the CPU side — the fence WAIT (CPU blocked on the
    // previous frame's GPU: large => GPU-bound, ~0 => CPU-bound), plus CPU prep
    // (sprite/emitter/point-light build) and command recording. Printed on the same
    // 1-second cadence as the GPU line so both land together.
    double      cpuMs[5]        = { 0, 0, 0, 0, 0 };  // fenceWait / build / record / submit / present-total
    // Sub-breakdown of cpuMs[1] (build): [0] sprite/sky/blob billboard builds,
    // [1] NEE emitter refill + per-subsector point-light cull, [2] moving-sector re-height.
    double      cpuBuildMs[3]   = { 0, 0, 0 };
    int         cpuFrames       = 0;
    int         cpuLastReport   = 0;
    bool        cprofWasOn      = false;  // the CPU timers at the last present

    VkDebugUtilsMessengerEXT debug = VK_NULL_HANDLE;

    rb_mesh_t* levelMesh = nullptr;   // current level's CPU geometry (DOOM-0008)
    int        labBaked  = -1;        // DOOM-0650: lab bits the bake holds; -1 new level

    // GPU vertex buffer for the level mesh (uploaded at BuildLevel).
    VkBuffer       vbuf       = VK_NULL_HANDLE;
    VkDeviceMemory vbufMemory = VK_NULL_HANDLE;
    void*          vbufMapped = nullptr;   // host-visible, kept mapped so moving
                                           // sectors re-height per frame (DOOM-0049)
    rb_vlive_t*    vbufLive   = nullptr;   // what this slot was last given (DOOM-0443)
    uint32_t       vertexCount = 0;

    // Per-frame billboard sprites (DOOM-0008): things move, so this host-visible
    // buffer is persistently mapped and refilled by RB_BuildSprites every frame,
    // then drawn after the static level mesh with the same pipeline. lastView is
    // the camera RenderView stashed, used to build the sprites in Present.
    VkBuffer       spriteVbuf       = VK_NULL_HANDLE;
    VkDeviceMemory spriteVbufMemory = VK_NULL_HANDLE;
    void*          spriteMapped     = nullptr;
    uint32_t       spriteVertCap    = 0;
    int            spriteCapWarned  = 0;   // DOOM-0573: RB_BuildSprites' latch for this buffer
    // BuildFrameInputs fills spriteVbuf in one of two ways:
    //   rasterised view: sky | things (the world sprites) | weapon | blob shadows, and
    //                    spriteVertCount is things + weapon;
    //   traced view:     the weapon alone, and spriteVertCount is the weapon's. The things go
    //                    to sprWorldBuf instead: RecordRtOverlay draws all of spriteVertCount
    //                    as the weapon, so a world sprite must not be added here.
    uint32_t       spriteVertCount  = 0;
    uint32_t       thingVertCount   = 0;   // rasterised view only (stale in the traced one)
    bool           thingSpectre     = false;   // a Spectre is among them (DOOM-0508)
    uint32_t       skyVertCount     = 0;   // sky verts at the front of spriteVbuf
    uint32_t       blobVertCount    = 0;   // DOOM-0170 L2d: blob-shadow verts...
    uint32_t       blobVertOffset   = 0;   // ...at this offset in spriteVbuf (after sprites)
    rb_view_t      lastView         = {};

    // Bindless material array (DOOM-0009 build step 1): one R8 palette-index image
    // per material (wall/flat/sprite), each sized to itself and REPEAT-addressed,
    // indexed by unified id in the shader. WAD-global and constant — built once,
    // reused across levels. All N images share one device allocation (a minimal
    // manual sub-allocator; VMA replaces it before the image count nears the
    // driver's per-allocation limit). Supersedes the single packed atlas + rect
    // buffer the Stage-1 raster path used.
    std::vector<VkImage>     matImages;
    std::vector<VkImageView> matViews;
    VkDeviceMemory           matMemory  = VK_NULL_HANDLE;  // one alloc, N images
    // DOOM-0273: one RGBA8 surface map per wall and flat, bound in the same bindless
    // array straight after the paletted images (slot RB_MaterialCount() + id).
    std::vector<VkImage>     surfImages;
    std::vector<VkImageView> surfViews;
    VkDeviceMemory           surfMemory = VK_NULL_HANDLE;
    bool                     surfMapsOn = false;   // uploaded and bound this session
    int                      matNumWall = 0;   // id offsets pushed to the shader
    int                      matNumFlat = 0;   // (flats at numWall, sprites after)
    VkImage        palImage    = VK_NULL_HANDLE;   // 256x1 PLAYPAL LUT
    VkDeviceMemory palMemory   = VK_NULL_HANDLE;
    VkImageView    palView     = VK_NULL_HANDLE;
    VkSampler      texSampler  = VK_NULL_HANDLE;   // nearest, REPEAT (native tiling)
    VkSampler hdSampler = VK_NULL_HANDLE;   // DOOM-0042: linear+mip+REPEAT for HD PBR maps
    VkSampler hdAnisoSampler = VK_NULL_HANDLE;   // DOOM-0600: hdSampler + 16x anisotropy, the hdTex[] maps
    bool      anisoSupported = false;            // DOOM-0600: samplerAnisotropy enabled
    bool      bcSupported    = false;            // DOOM-0632: textureCompressionBC enabled

    // DOOM-0042 HD PBR material path (parallel to the R8 matImages). A new descriptor
    // set (set 3 of the RT pipeline): binding 0 = the per-material control SSBO, binding
    // 1 = a variable-count bindless array of RGBA8 PBR maps. Built per level in Ultra by
    // EnsureHdMaterials; always valid there (even with no materials.csv) so the shader's
    // ctrl[] read is safe every dispatch.
    VkDescriptorSetLayout    hdSetLayout = VK_NULL_HANDLE;
    VkDescriptorPool         hdPool      = VK_NULL_HANDLE;
    VkDescriptorSet          hdSet       = VK_NULL_HANDLE;
    std::vector<VkImage>     hdImages;
    std::vector<VkImageView> hdViews;
    VkDeviceMemory           hdMemory    = VK_NULL_HANDLE;
    VkBuffer                 hdCtrlBuf   = VK_NULL_HANDLE;
    VkDeviceMemory           hdCtrlMem   = VK_NULL_HANDLE;
    bool                     hdBuilt     = false;   // per-level guard; reset on map change
    bool                     hdLoaded    = false;   // hdSet is an Ultra level's, not the default; outlives a map change
    int                      hdGrungeIdx = -1;      // DOOM-0179: slot in hdTex[] of the grunge
                                                    // texture (overlays/grunge.png), which the
                                                    // log and the shaders call the grime
                                                    // overlay (-1 = none loaded)
    int                      hdDirtIdx = -1;        // DOOM-0181: world-space dirt colour texture
                                                    // slot in hdTex[] (-1 = none loaded)
    int                      hdMaxImages = 1;       // DOOM-0410: kHdMaxImages clamped to the device

    VkDescriptorSetLayout dsLayout = VK_NULL_HANDLE;
    VkDescriptorPool      dsPool   = VK_NULL_HANDLE;
    VkDescriptorSet       ds       = VK_NULL_HANDLE;
    bool                  atlasReady = false;

    // 2D overlay (screens[0]) resources for the HUD/menu compositor. The image
    // is device-local R8 palette indices; a persistently-mapped staging buffer
    // streams the engine's 320x200 (HIRES-scaled) overlay into it each frame.
    VkImage        overlayImage   = VK_NULL_HANDLE;
    VkDeviceMemory overlayMemory  = VK_NULL_HANDLE;
    VkImageView    overlayView    = VK_NULL_HANDLE;
    VkBuffer       overlayStaging = VK_NULL_HANDLE;
    VkDeviceMemory overlayStagingMem = VK_NULL_HANDLE;
    void*          overlayMapped  = nullptr;
    const unsigned char* overlaySrc = nullptr;  // this frame's screens[0]
    int            overlayW = 0, overlayH = 0;
    int            overlayCapW = 0, overlayCapH = 0;   // size the resources were built at
    bool           overlayReady = false;

    // DOOM-0206 (L1b): display-resolution crisp menu text. A stb_truetype glyph atlas
    // (rb_text.c) baked ONCE at init into an R8 image, drawn as alpha-blended textured quads
    // by a dedicated 2D pipeline AFTER the paletted overlay, in the same present render pass.
    // Additive + 2D-only: no RT resource / push constant is touched (INV-5). The font keeps
    // the CPU-side glyph metrics for the whole session; its pixel buffer is freed right after
    // the one-time upload. The font, its ready flag and the queued quads live in menu_text.c
    // (DOOM-0211); a failed bake leaves mt_font_ready() false and disables every text entry —
    // the game still runs, text is a menu-only overlay. rb_menu_text_active gates the
    // per-frame flush so the paletted HUD/menu is untouched until m_menu opts in.
    VkImage         textAtlas       = VK_NULL_HANDLE;
    VkDeviceMemory  textAtlasMemory = VK_NULL_HANDLE;
    VkImageView     textAtlasView   = VK_NULL_HANDLE;
    VkSampler       textSampler     = VK_NULL_HANDLE;   // linear + clamp (smooth glyph edges)
    VkPipeline            textPipeline       = VK_NULL_HANDLE;
    VkPipelineLayout      textPipelineLayout = VK_NULL_HANDLE;
    VkDescriptorSetLayout textDsLayout       = VK_NULL_HANDLE;
    VkDescriptorPool      textDsPool         = VK_NULL_HANDLE;
    VkDescriptorSet       textDs             = VK_NULL_HANDLE;
    // Per-frame glyph-quad vertex buffer (host-visible, persistently mapped). rb_text_draw
    // appends to menu_text.c's text list during the frame; FlushMenuText memcpys it in
    // and draws it during command recording — after the top-of-frame fence, so the single copy
    // the GPU read last frame is finished (no double-buffering needed, unlike spriteVbuf).
    VkBuffer        textVbuf       = VK_NULL_HANDLE;
    VkDeviceMemory  textVbufMemory = VK_NULL_HANDLE;
    void*           textVbufMapped = nullptr;
    uint32_t        textVbufCap    = 0;   // capacity in vertices

    // DOOM-0206 v2: the crisp menu skull cursor — the real WAD M_SKULL1 lump decoded to RGBA
    // and drawn through its own RGBA-sampling pipeline (cursor.frag), sized to a text row and
    // brightened. Reuses the text pipeline layout/DS-layout/sampler/vbuf; the verts are queued
    // into menu_text.c's cursor list and appended after the glyph draw in FlushMenuText. A not-ready cursor
    // (decode/upload failed) makes m_menu fall back to the paletted skull.
    VkImage          cursorImage  = VK_NULL_HANDLE;
    VkDeviceMemory   cursorMemory = VK_NULL_HANDLE;
    VkImageView      cursorView   = VK_NULL_HANDLE;
    VkDescriptorPool cursorDsPool = VK_NULL_HANDLE;
    VkDescriptorSet  cursorDs     = VK_NULL_HANDLE;
    VkPipeline       cursorPipeline = VK_NULL_HANDLE;

    // DOOM-0206: the real M_DOOM logo lump, a SECOND RGBA menu sprite drawn on the main
    // menu only (bright, undimmed). Reuses g.cursorPipeline + textPipelineLayout/sampler —
    // only its own texture + descriptor + per-frame verts are new. A not-ready logo falls
    // back to the crisp "DOOM" text title.
    VkImage          logoImage  = VK_NULL_HANDLE;
    VkDeviceMemory   logoMemory = VK_NULL_HANDLE;
    VkImageView      logoView   = VK_NULL_HANDLE;
    VkDescriptorPool logoDsPool = VK_NULL_HANDLE;
    VkDescriptorSet  logoDs     = VK_NULL_HANDLE;

    // DOOM-0804: the weapon wheel's picture sheet, a third RGBA menu image, drawn like the logo.
    VkImage          wheelImage  = VK_NULL_HANDLE;
    VkDeviceMemory   wheelMemory = VK_NULL_HANDLE;
    VkImageView      wheelView   = VK_NULL_HANDLE;
    VkDescriptorPool wheelDsPool = VK_NULL_HANDLE;
    VkDescriptorSet  wheelDs     = VK_NULL_HANDLE;

    // column-major MVP from RB_Vulkan_RenderView; identity until the first
    // camera update so a frame drawn before then is well-defined (DOOM-0037).
    float viewProj[16] = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
    bool  haveCamera = false;

    static constexpr VkFormat kDepthFormat = VK_FORMAT_D32_SFLOAT;
    // DOOM-0170 L2a step 3: the off-screen scene canvas is 16-bit float so the world
    // shader's lighting can exceed 1.0 without clipping to flat white; the composite
    // pass then tone-maps it back into [0,1]. R16G16B16A16_SFLOAT has universal
    // colour-attachment + sampled + linear-filter support on desktop Vulkan.
    static constexpr VkFormat kSceneFormat = VK_FORMAT_R16G16B16A16_SFLOAT;
    // DOOM-0170 L2c — flashlight cast-shadow map (§4.4): a fixed 2048^2 D32 depth target,
    // sized independently of the swapchain/render-scale.
    static constexpr VkFormat kShadowFormat = VK_FORMAT_D32_SFLOAT;
    static constexpr uint32_t kShadowDim    = 2048;

    // Hardware ray tracing (DOOM-0009 build step 2). Enabled on the logical device
    // only when the chosen GPU advertises VK_KHR_acceleration_structure +
    // VK_KHR_ray_query *and* their feature bits + bufferDeviceAddress. Gates all
    // path-tracer work; the raster (Solid) path never touches it, so RT-off output
    // is unaffected (INV-10). False on a non-RT GPU, where Ultra is never offered
    // (INV-11).
    bool rtEnabled = false;

    // Ray-tracing acceleration structures (DOOM-0009 build step 2b), built once per
    // level from the static level mesh. The TLAS holds the world, the sky backdrop and
    // the sprites (rebuilt each traced frame); a moving sector refits the world BLAS in
    // place (RecordRefitAS). All RT-gated — untouched while rtEnabled is false.
    // DOOM-0808: the world is many. stillBlas holds the triangles on no plane known to move
    // (rb_mesh_t.numstill) and never updates, which makes it faster to trace; each of movers
    // holds one moving sector's and refits. stillBlas is null, or movers empty, on a level
    // with none of that kind.
    VkAccelerationStructureKHR stillBlas    = VK_NULL_HANDLE;
    VkBuffer                   stillBlasBuf = VK_NULL_HANDLE;
    VkDeviceMemory             stillBlasMem = VK_NULL_HANDLE;
    struct MoverBlas
    {
        VkAccelerationStructureKHR as = VK_NULL_HANDLE;
        uint32_t     first = 0, tris = 0;              // its triangles in the level mesh
        VkDeviceSize buildScratch = 0, updScratch = 0;
    };
    std::vector<MoverBlas>     movers;
    VkBuffer                   moverBuf     = VK_NULL_HANDLE;   // the storage of all of them
    VkDeviceMemory             moverMem     = VK_NULL_HANDLE;
    bool                       stillWrong   = false;   // a triangle of stillBlas moved: this level
                                                       // keeps the whole world in one mover
    bool                       asRebuild    = false;   // ...and the next present builds that
    uint32_t                   tlasStatics  = 0;       // TLAS slots filled at build; sprites follow
    VkAccelerationStructureKHR tlas        = VK_NULL_HANDLE;
    VkBuffer                   tlasBuf     = VK_NULL_HANDLE;
    VkDeviceMemory             tlasMem     = VK_NULL_HANDLE;
    VkBuffer                   tlasInstBuf = VK_NULL_HANDLE;  // room for the static instances and the sprites, host-visible
    VkDeviceMemory             tlasInstMem = VK_NULL_HANDLE;
    void*                      tlasInstMapped = nullptr;      // the static instances (tlasStatics), then sprites

    // Moving-sector AS refit (DOOM-0009 build step 5). The BLAS/TLAS are built
    // ALLOW_UPDATE so an open door/lift (DOOM-0049 patches the vertices each frame)
    // can be refit in place — far cheaper than a rebuild — instead of leaving the
    // traced geometry stale. Persistent update-scratch buffers (sized at build) feed
    // the in-place updates; blasDirty latches a moving-geometry frame so the refit
    // fires once the trace is active (even if the move happened under the raster path).
    VkBuffer       blasUpdScratch  = VK_NULL_HANDLE;
    VkDeviceMemory blasUpdScratchMem = VK_NULL_HANDLE;
    VkBuffer       tlasUpdScratch  = VK_NULL_HANDLE;
    VkDeviceMemory tlasUpdScratchMem = VK_NULL_HANDLE;
    bool           blasDirty       = false;
    // DOOM-0082: a switch press/revert (or an animated texture) swapped a face's
    // live texture id last frame; rebuild the NEE emitter set from the live vertex
    // buffer so a now-lit switch face pools light (and a reverted one stops).
    bool           worldEmitDirty  = false;
    bool           refitAnnounced  = false;   // the one-time "refit active" line printed

    // DOOM-0100: world sprites (monsters/items/barrels) in the traced view. Each
    // frame the billboards RB_BuildSprites already produces (the raster path) are
    // written into this host-visible buffer, a throwaway triangle-soup BLAS is
    // (re)built over them, and that BLAS is added to the TLAS as a 2nd instance so
    // primary rays hit the sprites with real depth + lighting. The geometry is
    // NON-opaque (palette index 0 alpha-tests in the trace's candidate loop) and
    // carries instance mask 0x02 — shadow/NEE rays cull to 0x01 (world only), so
    // sprites neither cast (rectangular) shadows nor block light this increment.
    // As-built note: the DOOM-0008/0009 spec describes one unit-quad BLAS reused
    // via per-instance transforms; this triangle-soup-per-frame variant is the
    // simpler reuse of the existing billboard build (same on-screen result). The
    // transform variant is a perf follow-up (DOOM-0107). Same rb_vertex_t layout
    // as the world mesh, so the megakernel decodes a sprite hit identically.
    VkBuffer       sprWorldBuf       = VK_NULL_HANDLE;   // billboard verts (BLAS input + shader attrs)
    void*          sprWorldMapped    = nullptr;
    // DOOM-0569: the billboards are built here, in ordinary memory, and the traced frame
    // copies them to sprWorldMapped. BuildDynamicEmitters reads this copy: reading the
    // mapped one back is a read from write-combined memory, which took 41% of the
    // process's CPU time in Solid's rasterised view on E1M6 (the DOOM-0170 trap).
    std::vector<rb_vertex_t> sprWorldCpu;
    uint32_t       sprWorldVertCap   = 0;
    int            sprWorldCapWarned = 0;               // DOOM-0573: its own overflow latch
    uint32_t       sprWorldVertCount = 0;              // this frame's verts (6 per billboard)
    VkAccelerationStructureKHR spriteBlas        = VK_NULL_HANDLE;
    VkBuffer                   spriteBlasBuf     = VK_NULL_HANDLE;
    VkDeviceMemory             spriteBlasMem     = VK_NULL_HANDLE;
    VkBuffer                   spriteBlasScratch    = VK_NULL_HANDLE;
    VkDeviceMemory             spriteBlasScratchMem = VK_NULL_HANDLE;
    VkDeviceAddress            spriteBlasAddr    = 0;
    uint32_t                   sprBlasMaxTris    = 0;
    VkBuffer                   tlasBuildScratch    = VK_NULL_HANDLE;  // persistent: per-frame TLAS rebuild
    VkDeviceMemory             tlasBuildScratchMem = VK_NULL_HANDLE;

    // DOOM-0141: RT-only sky backdrop. A STATIC BLAS over the level's sky ceilings/
    // borders (rb_mesh_t.sky), on a TLAS instance of its own (HIT_SKY, mask 0x04)
    // that ONLY primary rays see — so it occludes the view like classic DOOM's sky
    // without casting shadows or perturbing the GI bake (both cull to mask 0x01).
    // The vert buffer is created in RB_Vulkan_BuildLevel (with g.vbuf); the BLAS in
    // BuildAccelerationStructures. skyTexnum is the sky wall-texture bindless id
    // (passed to the trace in misc4.w for the panorama sample).
    VkBuffer                   skyMeshBuf   = VK_NULL_HANDLE;
    VkDeviceMemory             skyMeshMem   = VK_NULL_HANDLE;
    uint32_t                   skyMeshVerts = 0;   // distinct from the raster skyVertCount above
    int                        skyMeshTexnum = 0;
    VkAccelerationStructureKHR skyBlas      = VK_NULL_HANDLE;
    VkBuffer                   skyBlasBuf   = VK_NULL_HANDLE;
    VkDeviceMemory             skyBlasMem   = VK_NULL_HANDLE;
    VkDeviceAddress            skyBlasAddr  = 0;

    // VK_KHR_acceleration_structure entry points — not core, so loaded by name once
    // the device is up (LoadRtEntryPoints); null while rtEnabled is false.
    PFN_vkGetAccelerationStructureBuildSizesKHR    pfnGetASBuildSizes = nullptr;
    PFN_vkCreateAccelerationStructureKHR           pfnCreateAS        = nullptr;
    PFN_vkCmdBuildAccelerationStructuresKHR        pfnCmdBuildAS      = nullptr;
    PFN_vkGetAccelerationStructureDeviceAddressKHR pfnGetASAddress    = nullptr;
    PFN_vkDestroyAccelerationStructureKHR          pfnDestroyAS       = nullptr;
    VkDeviceSize                                  scratchAlign       = 256;

    // Path-tracer compute pass (DOOM-0009 build step 2c). A megakernel casts one
    // primary ray per pixel against the TLAS and writes a debug image (rtImage)
    // the present path blits to the swapchain when the rb_rtdebug toggle is on.
    // rtImage is swapchain-sized (recreated with it); the pipeline/descriptor are
    // built once. The compute descriptor binds the TLAS (b0) + storage image (b1)
    // and is rewritten whenever either changes (level load / swapchain rebuild).
    // All RT-gated — null/untouched while rtEnabled is false (INV-10/11).
    VkImage               rtImage    = VK_NULL_HANDLE;   // R8G8B8A8 storage target
    VkDeviceMemory        rtMemory   = VK_NULL_HANDLE;
    VkImageView           rtView     = VK_NULL_HANDLE;
    // DOOM-0345 R1 (§5) — the HDR intermediate the tone-map split writes. Same size as
    // rtImage (swapchain-sized, because rb_renderscale changes per frame from the menu and
    // a render-res allocation would have to be recreated mid-play), kSceneFormat so it can
    // hold radiance above white, STORAGE only — both readers use imageLoad, so it lives its
    // whole life in GENERAL and is never transitioned to SHADER_READ_ONLY_OPTIMAL. Written
    // ONLY on the split path (rb_bloom_rt > 0 && rb_rtdebug == 6): allocated either way,
    // because per-frame reallocation is not cheap and an allocation is.
    VkImage               rtHdrImage  = VK_NULL_HANDLE;
    VkDeviceMemory        rtHdrMemory = VK_NULL_HANDLE;
    VkImageView           rtHdrView   = VK_NULL_HANDLE;
    VkDescriptorSetLayout rtDsLayout = VK_NULL_HANDLE;
    VkDescriptorPool      rtDsPool   = VK_NULL_HANDLE;
    VkDescriptorSet       rtDs       = VK_NULL_HANDLE;
    VkPipelineLayout      rtPipeLayout = VK_NULL_HANDLE;
    // DOOM-0011 L1d: the outdoor-proximity seep field. A per-level RGBA16F image
    // holding, per grid cell, the through-open-space distance to outdoor air (.r), the
    // open-sky mask (.g, DOOM-0276) and the sun-clearance interval (.b/.a, DOOM-0289),
    // plus a 24-byte UBO turning a world XY into a texel. Set 0, bindings 4 and 5
    // (3 is reserved for L1c's noise volume and is simply absent until then --
    // descriptor bindings need not be contiguous, so nothing has to be made
    // partially-bound to hold the number). Rebuilt per level; a 1x1 placeholder
    // stands in from pipeline creation so the bindings are never unwritten.
    // DOOM-0011 L1c: the wisp noise volume (64^3 R8, synthesised once, level-independent).
    VkImage               fogNoiseImage  = VK_NULL_HANDLE;
    VkDeviceMemory        fogNoiseMemory = VK_NULL_HANDLE;
    VkImageView           fogNoiseView   = VK_NULL_HANDLE;
    VkImage               seepImage    = VK_NULL_HANDLE;
    VkDeviceMemory        seepMemory   = VK_NULL_HANDLE;
    VkImageView           seepView     = VK_NULL_HANDLE;
    // DOOM-0651: per cell, how much outdoor air it can see (RB_SkyVisCell), R16F on the
    // seep grid at binding 7. The seep image's four channels are full. Goes stale on the
    // fog lights' triggers (level load, a settled door) and is baked (BuildSkyVis) only
    // while the room light is off. It reaches the GPU through the tail of the seep staging
    // buffer.
    VkImage               skyVisImage  = VK_NULL_HANDLE;
    VkDeviceMemory        skyVisMemory = VK_NULL_HANDLE;
    VkImageView           skyVisView   = VK_NULL_HANDLE;
    std::vector<float>    seepVis;
    bool                  skyVisNeedsBake  = false;   // the map changed; bake before next use
    bool                  skyVisNeedsCopy  = false;   // baked; copy it when next traced
    // DOOM-0316: the mist over liquids (RB_BuildLiquidAir), RGBA16F on the seep grid at
    // binding 8. Rebuilt whenever a fog-light bake starts (BuildLiquidAir) and copied through
    // the seep staging buffer.
    VkImage               liquidAirImage  = VK_NULL_HANDLE;
    VkDeviceMemory        liquidAirMemory = VK_NULL_HANDLE;
    VkImageView           liquidAirView   = VK_NULL_HANDLE;
    std::vector<float>    liquidAir;                  // four floats a cell, as liquid_fog.h fills them
    bool                  liquidAirNeedsCopy = false; // built; copy it when next traced
    bool                  liquidMist = false;         // the level has a liquid: march with the mist
    VkBuffer              seepUbo      = VK_NULL_HANDLE;
    VkDeviceMemory        seepUboMem   = VK_NULL_HANDLE;
    void*                 seepUboMapped = nullptr;
    // DOOM-0281: the field is no longer write-once. A door that opens mid-play
    // changes the connectivity the flood was built from, so it is re-flooded and
    // re-uploaded in place. `cur` is what the GPU is sampling and `target` is the
    // freshly flooded answer; the fog EASES from one to the other rather than
    // snapping, because a mist bank that pops in over one frame reads as a bug and
    // the point of the feature is that it rolls in. `sky` is kept beside them only
    // so the two-channel texel pack has both halves without re-flooding for it.
    std::vector<float>    seepCur, seepTarget, seepSky;
    // DOOM-0289: the sun-clearance interval, riding the same grid on the .b/.a channels.
    // SNAPPED, not eased -- mist genuinely rolls in, light does not: a door opening admits
    // its beam in the same frame, which is both correct and simpler.
    std::vector<float>    seepZLo, seepZHi;
    // DOOM-0289: the built field is RETAINED, because it owns the per-cell geometry cache
    // the clearance-only rebuild marches over. Previously the caller freed it right after
    // UploadSeepField copied the two channels out.
    rb_seep_t*            seepField = nullptr;
    uint32_t              seepW = 0, seepH = 0;
    bool                  seepDirty  = false;   // an opening flipped; re-flood when next traced
    // DOOM-0289: a plane MOVED, flip or no flip. The clearance is baked from floorheight
    // and ceilingheight, so it is suspect whenever a plane moves at all -- a lift running
    // between two open heights flips no opening and would otherwise freeze its beam.
    bool                  clearanceDirty = false;
    bool                  seepEasing = false;   // cur has not caught up with target yet
    // DOOM-0296: the fog-light grid is baked from live door heights, so a plane that moves
    // invalidates it exactly as it does the clearance above. Armed on the same RB_UPD_MOVED
    // signal, but NOT serviced on the same frame: the bake is 3.6 ms and a 1.83 s door is
    // ~80 traced frames, so it waits for the planes to stop and re-bakes once, or bakes
    // anyway for a mover that never stops -- a crusher reverses at pastdest with no wait
    // state (fog_bake_timer.h). Spec DOOM-0011 4.4's DOOM-0296 amendment; INV-14.
    FogBakeTimer          fogTimer;
    // DOOM-0011 L3: the per-cell torch list, riding the SEEP GRID's cells (same origin,
    // same cell size, same dims -- so it reuses the seep UBO's transform and adds none of
    // its own). Set 0, binding 6. Baked at level load: which static emitters can actually
    // SEE each cell of air, answered once with the map's own BSP rather than with a ray
    // per sample per light. Two vec4s per light, RB_FOG_LIGHTS_PER_CELL lights per cell.
    VkBuffer              fogLightBuf    = VK_NULL_HANDLE;
    VkDeviceMemory        fogLightMem    = VK_NULL_HANDLE;
    void*                 fogLightMapped = nullptr;
    VkDeviceSize          fogLightBytes  = 0;
    VkBuffer              seepStaging    = VK_NULL_HANDLE;
    VkDeviceMemory        seepStagingMem = VK_NULL_HANDLE;
    void*                 seepStagingMapped = nullptr;
    // DOOM-0129: the megakernel's view-mode is a spec-constant, so each mode gets
    // its own specialised pipeline (the unused debug modes dead-strip out). The
    // module is kept alive to build variants lazily; rtPipeline is indexed by mode
    // value (slot 0 unused, slots 1..6 for views, the last two for fog).
    VkShaderModule        rtModule     = VK_NULL_HANDLE;
    VkPipeline            rtPipeline[kRtFogMistMode + 1] = {};

    // INV-6 verify accumulator (DOOM-0009 build step 4d). A fixed-size rgba32f
    // storage image (compute binding 2) the megakernel's mode-5 verify path sums
    // direct-only radiance into, plus a host-visible buffer the result is copied to
    // for the CPU rel-MSE / white-furnace check. Created once with the pipeline;
    // exercised only by RB_RtVerify (the `-rtverify` headless self-test), never the
    // display path. RT-gated.
    VkImage        rtAccum     = VK_NULL_HANDLE;   // rgba32f: rgb sum, a = sampleN
    VkDeviceMemory rtAccumMem  = VK_NULL_HANDLE;
    VkImageView    rtAccumView = VK_NULL_HANDLE;
    VkBuffer       rtReadback  = VK_NULL_HANDLE;   // host-visible copy target
    VkDeviceMemory rtReadbackMem = VK_NULL_HANDLE;

    // DOOM-0202: -shotverify headless screenshot / visual-regression capture (Ultra RT
    // first cut). A host-visible copy target for the RT finalImage + a small state
    // machine driven from the present path: arm from the parm, let the SVGF denoiser
    // settle for kShotWarmup rendered frames, capture the final display image on that
    // frame, then write a PNG and exit. shotCapture is set BEFORE RecordRtTrace records
    // this frame's copy; the PNG write + exit happen after the frame presents.
    VkBuffer       shotBuf     = VK_NULL_HANDLE;   // host-visible RGBA8 copy of the final image
    VkDeviceMemory shotBufMem  = VK_NULL_HANDLE;
    VkDeviceSize   shotBufSize = 0;
    int            shotFrame   = 0;                // rendered RT presents counted since arm
    bool           shotCapture = false;            // record the copy into THIS frame's cmd
    uint32_t       shotW = 0, shotH = 0;           // captured extent (display res)

#ifdef DOOM_DEV
    // DOOM-0294 developer screenshot. Deliberately NOT the buffer above: that one is
    // the -shotverify path's, which captures the ray-traced finalImage only and exits
    // after writing. This copies the SWAPCHAIN image instead -- the frame the screen
    // is about to show -- which both the raster and ray-traced paths leave in
    // PRESENT_SRC, so one capture covers every 3D view and whatever is drawn over it.
    VkBuffer       devShotBuf     = VK_NULL_HANDLE;
    VkDeviceMemory devShotBufMem  = VK_NULL_HANDLE;
    VkDeviceSize   devShotBufSize = 0;
    uint32_t       devShotW = 0, devShotH = 0;
#endif
    bool           swapTransferSrc = false;        // surface allows reading the swapchain back

    // SVGF denoiser (DOOM-0009 build step 6). Swapchain-sized G-buffer + history
    // images (recreated with the swapchain), one shared descriptor set, and three
    // compute pipelines (temporal accumulation 6a, edge-aware a-trous 6b, composite
    // 6a). The feed is pathtrace.comp mode 6 (writes set 2 = svgfDs). Only exercised
    // by the mode-6 display path (the `~` toggle's denoised view); RT-gated.
    VkImage        svImg[SV_COUNT]  = {};
    VkDeviceMemory svMem[SV_COUNT]  = {};
    VkImageView    svView[SV_COUNT] = {};
    VkDescriptorSetLayout svgfDsLayout   = VK_NULL_HANDLE;
    VkDescriptorPool      svgfDsPool     = VK_NULL_HANDLE;
    VkDescriptorSet       svgfDs         = VK_NULL_HANDLE;
    VkPipelineLayout      svgfPipeLayout = VK_NULL_HANDLE;
    VkPipeline            svgfTemporal   = VK_NULL_HANDLE;
    VkPipeline            svgfAtrous     = VK_NULL_HANDLE;
    VkPipeline            svgfAtrousTile = VK_NULL_HANDLE;   // DOOM-0678: hole steps 1, 2 and 4
    VkPipeline            svgfComposite  = VK_NULL_HANDLE;
    // On-screen path-tracer mode label (debug). Re-uses svgfDsLayout (binding 7 =
    // rtImage) with its own push range; stamps the mode title before the blit.
    VkPipelineLayout      labelPipeLayout = VK_NULL_HANDLE;
    VkPipeline            labelPipeline   = VK_NULL_HANDLE;
    // Second descriptor set on svgfDsLayout whose output (binding 7) points at the
    // TAAU output instead of rtImage, so the label can be stamped on the upscaled
    // image (build step 6-d). The other bindings reuse the SVGF views (unread by the
    // label shader). Allocated with svgfDs; its binding 7 is written by the TAAU
    // descriptor write (after the TAAU output exists).
    VkDescriptorSet       labelTaauDs     = VK_NULL_HANDLE;
    // DOOM-0345 R1 (§5) — the tone-map split. `svgfCompositeSplit` is the same
    // svgf_composite.comp built with -DBLOOM_SPLIT (stores unexposed linear radiance
    // instead of tone-mapping in place); `svgfSplitDs` is a THIRD set on the same layout
    // whose binding 7 points at rtHdrView rather than rtView — the labelTaauDs pattern, one
    // binding retargeted at a different image, layout-compatible with the same pipeline
    // layout. Both are used only while the bloom dial is on, so Off runs the un-split
    // pipeline exactly as before (INV-1).
    VkPipeline            svgfCompositeSplit = VK_NULL_HANDLE;
    VkDescriptorSet       svgfSplitDs        = VK_NULL_HANDLE;
    // DOOM-0345 R1 (§4.4) — rt_tonemap.comp: rtHdrImage + bloom -> expose -> tone-map ->
    // rtImage. Its own small set (b0 = rtHdrImage, b1 = rtImage, b2 = the blurred bloom
    // sampled through the composite sampler) and a 16-byte push.
    VkDescriptorSetLayout rtTonemapDsLayout   = VK_NULL_HANDLE;
    VkDescriptorPool      rtTonemapDsPool     = VK_NULL_HANDLE;
    VkDescriptorSet       rtTonemapDs         = VK_NULL_HANDLE;
    VkPipelineLayout      rtTonemapPipeLayout = VK_NULL_HANDLE;
    VkPipeline            rtTonemapPipeline   = VK_NULL_HANDLE;
    // DOOM-0345 R2 (§4.3) — the RT bright pass. Its own two-storage-image set (b0 =
    // rtHdrImage, b1 = bloomImage[0]); the blur that follows is DOOM-0331's, used
    // unmodified, because it reads and writes only bloom targets and knows nothing about
    // which chain filled them.
    VkDescriptorSetLayout bloomExtractRtDsLayout   = VK_NULL_HANDLE;
    VkDescriptorPool      bloomExtractRtDsPool     = VK_NULL_HANDLE;
    VkDescriptorSet       bloomExtractRtDs         = VK_NULL_HANDLE;
    VkPipelineLayout      bloomExtractRtPipeLayout = VK_NULL_HANDLE;
    VkPipeline            bloomExtractRtPipeline   = VK_NULL_HANDLE;

    // Temporal upscaler (DOOM-0009 build step 6-d). Display-resolution history +
    // output images, one descriptor set, one compute pipeline. Active only on the
    // mode-6 denoised path with the Upscaler setting on TAAU; otherwise the path
    // tracer + SVGF run at display resolution and the present path blits rtImage as
    // before (no behaviour change). RT-gated.
    VkImage        taImg[TA_COUNT]  = {};
    VkDeviceMemory taMem[TA_COUNT]  = {};
    VkImageView    taView[TA_COUNT] = {};
    VkDescriptorSetLayout taauDsLayout   = VK_NULL_HANDLE;
    VkDescriptorPool      taauDsPool     = VK_NULL_HANDLE;
    VkDescriptorSet       taauDs         = VK_NULL_HANDLE;
    VkPipelineLayout      taauPipeLayout = VK_NULL_HANDLE;
    VkPipeline            taauPipeline   = VK_NULL_HANDLE;
    VkPipeline            rcasPipeline   = VK_NULL_HANDLE;   // DOOM-0599: shares taau set + layout
    uint32_t svgfFrame = 0;                       // parity counter for the history ping-pong
    // Previous denoised frame's camera basis, for the temporal reprojection.
    float prevCamPos[4]   = {};                   // w = that frame's jitter x
    float prevCamDir[4]   = {};                   // w = that frame's jitter y
    float prevCamRight[4] = {};                   // w = tan(hFov/2)
    float prevCamUp[4]    = {};                   // w = tan(vFov/2)
    new_view::CameraRing newViewCameras;

    // GI bake compute pass (DOOM-0009 build step 4b-ii). Its own descriptor set
    // (TLAS only — no output image) + pipeline; set 1 (materials) is shared with
    // the megakernel. Created once; the dispatch runs at each level load.
    VkDescriptorSetLayout bakeDsLayout   = VK_NULL_HANDLE;
    VkDescriptorPool      bakeDsPool     = VK_NULL_HANDLE;
    VkDescriptorSet       bakeDs         = VK_NULL_HANDLE;
    VkPipelineLayout      bakePipeLayout = VK_NULL_HANDLE;
    VkPipeline            bakePipeline   = VK_NULL_HANDLE;

    // Direct-lighting emitters (DOOM-0009 build step 3b). matEmisBuf is the
    // WAD-global per-material Le table (3 floats/material, linear RGB) built with
    // the material array; matEmissive is the CPU mirror the per-level emitter
    // extraction reads to decide which triangles emit. emitBuf is this level's
    // emitter-triangle list (NEE_EMIT_STRIDE floats per record, laid out at
    // pt_common.glsl's emitter-list comment), rebuilt per level; emitCount is its
    // triangle count. Both are device-address storage buffers the
    // megakernel reads via buffer_reference (NEE, step 3c). RT-gated.
    std::vector<float> matEmissive;                 // CPU Le mirror, 3*matCount
    VkBuffer       matEmisBuf = VK_NULL_HANDLE;     // GPU Le table (device address)
    VkDeviceMemory matEmisMem = VK_NULL_HANDLE;
    VkBuffer       emitBuf    = VK_NULL_HANDLE;     // emitter list (host-visible, persistent)
    void*          emitMapped = nullptr;
    uint32_t       emitCount  = 0;                  // emitters this frame (static + sprites)
    uint32_t       emitCap    = 0;                  // record capacity of emitBuf
    // DOOM-0084: the static walls/flats emitters are extracted once at level load and
    // cached here (14 floats/record, cdf/pdf zeroed). Each traced frame the emissive
    // world sprites (lamps/torches/burning barrels — material Le > 0) are appended and
    // the merged list + CDF re-finalised into emitBuf, so those free-standing lights
    // pool light + cast shadows onto their surroundings via the same NEE path.
    std::vector<float> staticEmit;                  // cached static emitter records
    std::vector<float> staticWgt;                   // cached static power weights
    // DOOM-0316: each static emitter's fog-only gain (g.matFogGain of its material).
    // Parallel to staticWgt (same order, same length), read by ClusterStaticLights.
    std::vector<float> staticEmitFogGain;
    // DOOM-0497: each static emitter's subsector (the mesh's tri_ss), parallel to
    // staticWgt: the room each one's light faces (ClusterStaticLights).
    std::vector<int32_t> staticEmitSs;
    // DOOM-0258: each static emitter's mesh triangle (ascending, parallel to staticWgt) and
    // the light-lab kinds (bit 0 walls, bit 1 flats) the set was built with, so a retexture
    // can look at the changed triangles alone (RetexStaticEmitters).
    std::vector<int32_t> staticEmitTri;
    int                  staticEmitKinds = 0;
    // DOOM-0713: the mesh triangles that would be static emitters but for their zero area
    // (ascending): a lit lift side while the lift is down. RetexStaticEmitters checks them
    // each time, since a plane move can open one up without retexturing it.
    std::vector<int32_t> staticZeroLit;
    std::vector<float>   matFogGain;                // per unified material id (FillFogGains)

    // GI bake probes (DOOM-0009 build step 4, DOOM-0652 B3). The probes stand on a 3D
    // lattice (BuildProbes), baked once per level load; the buffer's layout is
    // light_grid.h's (header, index, records). A device-local device-address SSBO — the
    // CPU uploads the positions, the bake compute pass writes the SH and reach, and
    // mesh.frag and the megakernel blend it by world position (giIrradianceAt). RT-gated.
    VkBuffer       probeBuf   = VK_NULL_HANDLE;
    VkDeviceMemory probeMem   = VK_NULL_HANDLE;
    uint32_t       probeCount = 0;            // records on the lattice; 0 = no bake
    lgrid::ProbeLattice probeLattice = {};
    // Second probe buffer + per-triangle subsector-id buffer (step 4c). The bake
    // ping-pongs probeBuf <-> probeBuf2 across bounce passes (read the previous
    // pass, write the current); the final bounce lands in probeBuf. triSsBuf maps a
    // triangle to its subsector, which the megakernel's REJECT cull reads.
    VkBuffer       probeBuf2  = VK_NULL_HANDLE;
    VkDeviceMemory probeMem2  = VK_NULL_HANDLE;
    VkBuffer       triSsBuf   = VK_NULL_HANDLE;
    VkDeviceMemory triSsMem   = VK_NULL_HANDLE;

    // DOOM-0119 REJECT-lump light cull. subSecBuf maps subsector -> owning sector
    // (per level); rejectBuf is the WAD REJECT visibility bitmatrix packed as uint
    // words (per level); emitSecBuf is per-emitter sector, host-visible + refilled
    // each frame alongside emitBuf (0xFFFFFFFF = sector unknown, no cull).
    // rejectSectors gates the shader cull (0 = cull off, e.g. before any level).
    VkBuffer       subSecBuf     = VK_NULL_HANDLE;
    VkDeviceMemory subSecMem     = VK_NULL_HANDLE;
    VkBuffer       rejectBuf     = VK_NULL_HANDLE;
    VkDeviceMemory rejectMem     = VK_NULL_HANDLE;
    VkBuffer       emitSecBuf    = VK_NULL_HANDLE;
    void*          emitSecMapped = nullptr;
    uint32_t       emitSecWords  = 0;            // its size: emitCap sectors + kSprListWords (DOOM-0722)
    uint32_t       rejectSectors = 0;            // REJECT matrix dimension, not the map's sector
                                                 // count: 0 = cull off, on a map with sectors too

    // DOOM-0652: the rasterised view's light grid (RT-off raster). lightBuf is a
    // host-visible device-address SSBO, one per in-flight slot, laid out as the comment
    // above RASTER_LIGHT_FLOATS says and refilled each raster frame. Allocated
    // whenever probeCount>0, so mesh.frag's probeCount>0 guard also guarantees lightBuf
    // is bound; the header's RG_ON word says whether it holds a grid.
    VkBuffer       lightBuf    = VK_NULL_HANDLE;
    VkDeviceMemory lightMem    = VK_NULL_HANDLE;
    void*          lightMapped = nullptr;
    std::vector<int32_t>    subSecSector;        // per-subsector sector (raster light clusters)
    // The static part, rebuilt by RebuildStaticLightGrid only when the static set changes
    // (it is camera- and frame-invariant), and copied into a slot only when that slot
    // holds an older generation.
    lgrid::Grid             rasterGrid;          // the seep grid's shape, w 0 = no grid
    std::vector<uint32_t>   rasterStatic;        // static lights, polar maps, cells, indices
    std::vector<uint32_t>   rasterCells;         // the static (first, count) pairs, for the dynamic cap
    lgrid::FullLists        rasterFullLists;     // each cell's static lights before the cap (DOOM-0713)
    uint32_t                rasterLightsAt = 0, rasterPolarAt = 0, rasterStepsAt = 0, rasterCellsAt = 0, rasterIdxAt = 0;
    uint32_t                rasterStaticLights = 0;
    uint32_t                rasterGridGen = 0;
    uint32_t                rasterColourGen = 0; // bumped when only the colours changed
    uint32_t                rasterWallsGen = 0;  // bumped when a line's heights changed (DOOM-0679)
    uint32_t                rasterDynGen = 0;    // bumped when the moving lights' lists are rebuilt
    std::vector<int32_t>    rasterClusterLight;  // cluster -> static light index, -1 unlisted
    std::vector<lgrid::Light2D> rasterStaticL2;  // the static lights, for re-listing
    std::vector<float>      rasterStaticPolar;   // their polar wall maps, RASTER_POLAR_BINS each
    // DOOM-0652 B2: the map's linedefs as light blockers, and each grid cell's list of the
    // lines whose box overlaps it (cell c's are [rasterWallAt[c], rasterWallAt[c + 1])).
    // rasterWallsDirty is raised when a plane moved, so a door that shut or opened is
    // re-read before the next raster frame.
    std::vector<lgrid::Wall2D> rasterWalls;
    std::vector<lgrid::WallSides> rasterSides;   // each line's heights, for the step maps (DOOM-0869)
    std::vector<uint32_t>   rasterStepStale[kFramesInFlight];  // lights whose step map a slot lacks
    std::vector<uint32_t>   rasterWallAt, rasterWallIdx, rasterWallStamp, rasterCand;
    uint32_t                rasterWallTick = 0;
    bool                    rasterWallsDirty = false;
    // This frame's moving lights, kept between frames only to save reallocation.
    std::vector<uint32_t>       rasterDynRec, rasterDynCells, rasterDynIdx, rasterDynTouched;
    std::vector<lgrid::Light2D> rasterDynL2;
    std::vector<float>          rasterDynPolar;  // RASTER_POLAR_BINS per moving light
    std::vector<uint32_t>       rasterDynSteps, rasterDynSigned;  // its step map, and its polar map signed
    std::vector<float>          rasterDynZ;      // and its height
    // What the moving lights' lists were last built from, and that build's counts. Kept
    // here so that a renderer shutdown clears them with the lists they describe.
    std::vector<lgrid::Light2D> rasterPrevL2;
    std::vector<float>          rasterPrevZ;
    uint32_t                    rasterPrevGridGen = ~0u, rasterPrevWallsGen = ~0u;
    lgrid::ListStats            rasterPrevStats;
    bool                    staticLightsDirty = true;  // static emitter set changed -> rebuild
    // DOOM-0436: an animated flat or a switch swap changes an emitter's Le but moves no
    // vertex. BuildStaticEmitterSet then raises only this flag, and the grid rewrites
    // only its lights' colours (RefreshStaticLightColours).
    bool                    staticLightLeDirty = false;
    // DOOM-0713: a lit face on a moving floor or lift moved up or down only, so the lights'
    // 2D picture (clusters, wall maps, cell lists) stands and only their heights move
    // (RefreshStaticLightHeights).
    bool                    staticLightZDirty = false;
    std::vector<float>      prevStaticEmit;      // the previous build, for that comparison
    // DOOM-0653: the traced view's NEE cell lists (lgrid::BuildNeeCellLists). A static
    // grid rebuild keeps their inputs and raises neeDirty; the next traced frame builds
    // them (BuildNeeLists), so the rasterised view never pays for them. One host-visible
    // device-address buffer; the megakernel finds it through the seep UBO's neeAddr.
    // Written only with the device idle, since it is rebuilt rarely (a level load, a
    // light-lab switch, a switch press).
    bool                    neeDirty = false;
    std::vector<float>      neeCx, neeCy;        // the clusters' centres
    std::vector<int32_t>    neeEmitCluster;      // each static emitter's cluster, -1 none
    std::vector<uint32_t>   neeLists;
    VkBuffer                neeBuf    = VK_NULL_HANDLE;
    VkDeviceMemory          neeMem    = VK_NULL_HANDLE;
    void*                   neeMapped = nullptr;
    VkDeviceSize            neeBytes  = 0;
    // DOOM-0437: this frame's dynamic emitter records and sectors, kept in RAM beside the
    // mapped copies FinalizeEmitters writes. BuildRasterPointLights reads them once per
    // subsector per emitter; reading the mapped buffers there cost ~1.4 ms a frame.
    std::vector<float>      frameDynEmit;        // 14 floats per dynamic record
    std::vector<float>      frameDynReach;       // DOOM-0482: raster reach per dynamic record

    bool ready        = false;
    bool needRecreate = false;
};

VulkanState g;

// DOOM-0455 INV-9: each push block it grew has one size. These arrays and this struct
// hold it; the pipeline-layout ranges and the push calls take it as sizeof. Nothing
// checks the GLSL side against them.
static_assert(sizeof g.lastWeaponPc == 128,
              "mesh push block (mesh.vert/mesh.frag Push) is the guaranteed 128 B floor, full");
static_assert(sizeof g.lastCoPush == 20, "composite push block must match composite.frag's Push");
struct RtTonemapPC {
    uint32_t renderExtent[2];
    float    bloomIntensity;
    float    ev;
    uint32_t fixedMode;     // DOOM-0455: RB_FIXED_* (fixed_colormap.h)
};
static_assert(sizeof(RtTonemapPC) == 20,
              "rt_tonemap push-constant layout must match rt_tonemap.comp");
// Push constants shared by the three denoiser passes, declared for them in
// shaders/formulas/svgf_push.glsl (prefix-compatible: the temporal/a-trous shaders ignore the
// trailing matEmis address). One block is pushed three
// times, and several lanes change meaning on the way (RecordSvgfFilter, RecordSvgfComposite),
// so check every column before you give a lane a use. "-" is a lane the pass does not read;
// it may still hold the value of the pass before.
//
//   lane       temporal              a-trous                 composite
//   misc.x     this frame's parity   the same                the same
//   misc.yz    render width, height  the same                the same
//   misc.w     -                     hole step 1, 2, 4, 8    last a-trous output buffer
//   misc2.x    -                     source buffer           -
//   misc2.y    -                     iteration (0 writes     specular setting
//                                    the colour history)
//   misc2.zw   the history's width,  -                       camera x, y (float bits)
//              height
//   misc3.x    -                     -                       exposure EV (float bits)
//   misc3.y    specular setting      the same                fog strength (0 = off)
//   misc3.z    -                     -                       RB_FIXED_* mode
//   misc3.w    -                     -                       camera z (float bits)
//
// RecordRtBloom also takes misc3.x and misc3.z out of the block, after the composite.
struct SvgfPC {
    float    prevPos[4], prevDir[4], prevRight[4], prevUp[4];
    uint32_t misc[4], misc2[4], misc3[4];   // the table above
    float    curPos[4], curDir[4], curRight[4], curUp[4];   // this frame's, for gposUnpack
    uint64_t matEmis;
};
static_assert(sizeof(SvgfPC) == 184, "SVGF push-constant layout must match the shaders");
static constexpr int kAtrousIters = 4;   // a-trous passes a frame; hole steps 1, 2, 4 and 8

// The temporal upscaler's push block, shared by taau.comp and rcas.comp.
struct TaauPC {
    uint32_t misc[4];    // x = cur parity, y = display W, z = display H, w = 1: a sharpening pass writes the output
    uint32_t misc2[4];   // x = render W, y = render H, z,w reserved
    float    jitter[4];  // xy = render-pixel jitter, z = RCAS lobe scale
};
static_assert(sizeof(TaauPC) == 48, "TAAU push-constant layout must match taau.comp");
// The on-screen RT mode label's push block.
struct LabelPC { uint32_t w, h, count, scale; uint32_t chars[12]; };
static_assert(sizeof(LabelPC) == 64, "label push-constant layout must match label.comp");
// The GI bake's push block (bake.comp).
struct BakePush {
    uint32_t misc[4];       // probeCount, numWall, emitterCount, giEnabled
    uint64_t vertsAddr;
    uint64_t emitAddr;      // 0 if this level has no emitters (shader guards on count)
    uint64_t matEmisAddr;
    uint64_t probeAddr;     // write target (this pass's output)
    uint64_t prevProbeAddr; // read source (previous bounce's probes)
    uint64_t directAddr;    // DOOM-0652 B4: pass 1's direct-light SH, 12 floats a probe
    uint64_t emitSecAddr;   // DOOM-0119: always 0 (the bake's REJECT cull is dead);
    uint64_t rejectAddr;    // present only to match the shared shadeSurface signature.
    float    spotLo[4];     // DOOM-0658: the sky spot's box, xyz; w = its gain (1 = none)
    float    spotHi[4];
    uint32_t misc2[4];      // DOOM-0642 B3: x = omniStart, where the light Things begin;
                            // yzw = the level's sky tint as floats (DOOM-0509)
};
static_assert(sizeof(BakePush) == 128, "bake push-constant layout must match the shader");

// Defined below (after the AS build that first calls it): (re)point the compute
// descriptor at the current TLAS + storage image once both exist.
void UpdateRtComputeDescriptor();
// Defined further down; used by the path-tracer pipeline built above it.
VkShaderModule MakeShader(const unsigned char* code, unsigned len);

// DOOM-0170 L2b SSAO tuning dials (§4.3; §9 play-test). RADIUS is the hemisphere reach in
// world units (DOOM scale: 16 = player radius, 56 = player height) — how far a corner/contact
// darkens; INTENSITY how strong; POWER the contrast curve; BIAS kills self-occlusion acne.
// Play-test 2026-07-14: RADIUS dropped 64->40 so taps stay near genuine contacts (a wide reach
// amplified the normal-from-depth streak at convex wall corners and the view-dependent haloing);
// BIAS 1.5->2.0 to kill the vertical corner acne; INTENSITY 1.6->1.3 as the floor AO read a touch
// strong once it also weighted DIRECT (composite AO_DIRECT_WEIGHT).
static const float kSsaoRadius    = 40.0f;
static const float kSsaoBias      = 2.0f;
static const float kSsaoIntensity = 1.3f;
static const float kSsaoPower     = 1.5f;

extern "C" int I_GetTimeMS(void);   // i_system.c; for the rt_profile once-a-second report

constexpr uint32_t kSurfaceDetailOn = 1u;   // the lane value the shaders test for
// DOOM-0596: the render scale this frame draws at -- the controller's while the row
// says Dynamic, otherwise the row's own. RsRenderSize holds it to its range.
// A -frameledger run draws at the row's fixed size, so two runs compare the same work
// (performance.md, the comparison rule); the golden-image modes pin rb_drs off themselves.
// Dynamic steers by GPU frame time, so with no timestamp pool DrsOn is false.
static bool DrsOn()
{
    return rb_drs && !RL_Active() && g.gpuTimerPool;
}

static int RenderScalePct()
{
    return DrsOn() ? g.drs.pct : rb_renderscale;
}

// The GPU timer slots (DOOM-0090). Each holds the time stamped as a phase ENDS, so a
// phase's time is its slot minus the slot before it in frame order. Both paths share the
// pool with different meanings; profRasterFrame says which one the last timed frame was.
enum RasterTimerSlot : uint32_t {
    TS_RASTER_START, TS_SHADOW_END, TS_SCENE_END, TS_SSAO_END, TS_BLOOM_END,
    TS_COMPOSITE_END, TS_HUD_END, TS_RASTER_SLOTS
};
// The traced path's 5-9 split the span 2..3 (DOOM-0144, DOOM-0345), so in frame order
// its slots run 0 1 2 5 6 7 8 9 3 4.
enum TraceTimerSlot : uint32_t {
    TS_TRACE_START, TS_SPRITES_END, TS_TRACE_END, TS_POST_END, TS_BLIT_END,
    TS_TEMPORAL_END, TS_ATROUS_END, TS_SVGF_COMPOSITE_END, TS_RT_BLOOM_END, TS_TONEMAP_END,
    TS_TRACE_SLOTS
};
static_assert(TS_TRACE_SLOTS == VulkanState::kGpuTimerSlots, "the traced path uses every slot");

// DOOM-0596: Dynamic needs each frame's GPU time, so it keeps the DOOM-0090 timestamps on.
static bool GpuTimersWanted()
{
    return (rb_profile || RL_Active() || DrsOn()) && g.gpuTimerPool;
}

static uint32_t SurfaceDetailLane()
{
    return (rb_surface_detail && g.surfMapsOn) ? kSurfaceDetailOn : 0u;
}

static uint32_t SpecularLane() { return rb_specular ? 1u : 0u; }

// DOOM-0338: rb_fog comes straight from ~/.doomrc (rt_fog), and the shaders
// index their fog tables with it. The menu can only produce 0..3; a hand-edited
// config can produce anything, so it is clamped where it is handed over.
static uint32_t FogStrength()
{
    return (uint32_t)(rb_fog < 0 ? 0 : rb_fog > 3 ? 3 : rb_fog);
}

// DOOM-0331 §4.5: the ONE place the bright-pass tuning lives. Both chains read this
// table (INV-8) and no shader carries a threshold, knee or intensity literal.
//
// `ramp starts` is threshold - knee: the point where extraction actually begins, NOT
// the threshold (§4.2). It must clear the brightest non-emissive art in the scene, and
// that ceiling is MEASURED at L3 (§10 Q5) rather than assumed -- mesh.frag adds a GI
// bounce term on top of albedo*sect with nothing clamping the sum, so the old "paletted
// art tops out at 1.0" reasoning was false. These four rows are a provisional opening
// position pending that measurement, not a settled contract.
//
// Off carries real numbers rather than dashes: nothing reads them (no dispatch is
// recorded and the combine sits behind a branch), but the array needs a row 0 and
// INV-4's floor check reads every row without a special case.
//
// The intensity column was cut to 0.71x its shipped value on 2026-08-20, after the user's
// look call found the default (Medium) "a little too strong" and "blurry" on Ultra with
// the traced view. The whole ladder moves by one factor rather than Medium alone, so the
// ladder keeps its shape and Low does not collapse into Medium; the thresholds are
// untouched, because what changed is how bright the halo is and not what counts as a
// light. Both chains read this column, so the two stay in step with each other.
static const struct BloomPreset { float threshold, knee, intensity; } kBloomPresets[4] = {
    { 1.00f, 0.00f, 0.00f },   // Off     ramp starts 1.00
    { 1.80f, 0.30f, 0.14f },   // Low     ramp starts 1.50
    { 1.50f, 0.35f, 0.25f },   // Medium  ramp starts 1.15
    { 1.35f, 0.35f, 0.39f },   // High    ramp starts 1.00 (on the floor)
};

// DOOM-0331 §10 Q3, DOOM-0345 INV-8: the raster chain's two named constants; the traced
// chain is the reference and has none. kBloomRasterScale decides WHAT counts as a light:
// bloom_extract_raster.comp uses it to carry DIRECT light into the traced chain's units
// for the threshold test alone. kBloomRasterGain decides how BRIGHT the halo is: it
// multiplies the preset intensity at the combine and never touches the threshold.
// Change brightness with the gain, not the scale: a lower scale dims every pixel's weight
// as well as shrinking the population, and a higher one lights surfaces the traced view
// leaves dark. The response to the gain is sub-linear, because the halo lands on
// already-bright texels and clips, so do not extrapolate it linearly. No pair of values
// makes the rasterised halo as narrow as the traced one (the chains' dynamic ranges
// differ), and bloom_blur.comp's single Gaussian limits its reach (DOOM-0360).
// Measurements: docs/history/bloom-raster-constants.md.
static const float kBloomRasterScale = 1.5f;
static const float kBloomRasterGain  = 50.0f;

// DOOM-0331 §10 Q5 — the largest value mesh.frag's sector term can reach, and therefore the
// half of the AMBIENT ceiling that is not the GI bounce (RunGiBake prints their sum). It
// MIRRORS BASE_SECTOR_DIM in mesh.frag, because C++ cannot read a GLSL constant: `sect =
// horrorSectorShade * distLight * BASE_SECTOR_DIM` with both factors in [0,1]. A mirror that silently
// parts company with its original is how INV-4's floor was breached once already, so
// bloom_threshold_test.cpp scrapes both and reddens if they differ.
static const float kAmbientSectorMax = 0.75f;

// DOOM-0408 — the other half: mesh.frag scales the bounce by GI_BOUNCE_STRENGTH, and its
// comment offers that constant as the tuning dial. The printed bound must carry the same
// factor, or raising the dial lifts the true ceiling above a ramp start while the print
// and the preset table stay put. Mirrored for the same reason as above, and scraped by
// the same test.
static const float kGiBounceStrength = 1.0f;

// The most AMBIENT can hold where the bounce is at most giMax: bounce_shown.glsl's sum of the
// two halves above, at albedo 1. The bounce is linear light and the sector term a display
// value, so they are added in linear light (DOOM-0474).
static float AmbientBound(float giMax)
{
    const float lin = powf((kAmbientSectorMax + 0.055f) / 1.055f, 2.4f) + kGiBounceStrength * giMax;
    return 1.055f * powf(lin, 1.0f / 2.4f) - 0.055f;
}

// §4.5: a bloom dial (rb_bloom, rb_bloom_rt) is clamped at EVERY site that indexes an
// array with it -- ~/.doomrc is hand-editable and `rt_bloom 9` would otherwise read past kBloomPresets. The menu
// guards its own bloomNames[] lookup, the way fogNames does; this is the engine-side
// guard, and both bloom chains (the rasterised bright pass and DOOM-0345's traced chain)
// read the table only through it.
static const BloomPreset& BloomPresetFor(int dial)
{
    const int i = dial < 0 ? 0 : (dial > 3 ? 3 : dial);
    return kBloomPresets[i];
}

// INV-6 headless self-test latch (DOOM-0009 build step 4d). Set from the
// `-rtverify` command-line parm; the first ready present runs RB_RtVerify (the
// rel-MSE + white-furnace proof) and exits. -1 = unchecked, 0 = off, 1 = armed.
int rb_rtverify = -1;

// DOOM-0202: -shotverify headless screenshot / visual-regression latch. Set from the
// `-shotverify [path]` OR `-shotcompare <ref.png>` parm; renders the Ultra RT view for
// kShotWarmup frames (so the SVGF denoiser converges on the static spawn view), copies
// the final display image, and exits. -1 = unchecked, 0 = off, 1 = armed. First cut is
// Ultra-only (the raster/Solid path renders straight into the swapchain with no
// TRANSFER_SRC image to copy — a follow-up). A watchdog gives up if the RT view never
// becomes ready. -shotverify writes a full-res PNG (eyeballing); -shotcompare is the
// automated regression gate (downscaled golden + mean-abs-error threshold, below).
int rb_shotverify = -1;

static const int    kShotWarmup = 45;    // rendered RT frames before capture (denoiser settle)
static const int    kShotGiveUp = 600;   // presents while armed w/o an RT frame -> bail (misconfig)
static const int    kGoldenEdge = 640;   // -shotcompare: canonical golden longest edge (git-friendly)
static const double kGoldenMAE  = 3.0;   // -shotcompare: max mean-abs-error (0..255) before FAIL

// Verify accumulator resolution — small + fixed (independent of the swapchain) so
// the high-sample-count convergence runs in well under a second per estimator.
static const uint32_t kVerifyW = 320;
static const uint32_t kVerifyH = 200;

[[noreturn]] void Fail(const char* what, VkResult r)
{
    I_Error("R_Vulkan: %s failed (VkResult %d)", what, (int)r);
}

inline void Check(VkResult r, const char* what)
{
    if (r != VK_SUCCESS)
        Fail(what, r);
}

// The fill half of a Vulkan two-call enumeration (DOOM-0412, DOOM-0669). VK_INCOMPLETE
// is a success code: the list grew between the two calls, the array is full, and n says
// how much was written. Only a negative result is a failure; each caller then resizes
// its array to n.
inline void CheckFill(VkResult r, const char* what)
{
    if (r < 0)
        Fail(what, r);
}

// Is a named instance layer available? (Used to enable validation only when
// the Vulkan SDK's validation layer is actually installed — INV-8.)
bool HasInstanceLayer(const char* name)
{
    uint32_t n = 0;
    if (vkEnumerateInstanceLayerProperties(&n, nullptr) < 0)   // DOOM-0412: failed = absent
        return false;
    std::vector<VkLayerProperties> layers(n);
    if (n && vkEnumerateInstanceLayerProperties(&n, layers.data()) < 0)
        return false;
    layers.resize(n);
    for (const VkLayerProperties& l : layers)
        if (!strcmp(l.layerName, name))
            return true;
    return false;
}

VKAPI_ATTR VkBool32 VKAPI_CALL DebugCallback(
    VkDebugUtilsMessageSeverityFlagBitsEXT severity,
    VkDebugUtilsMessageTypeFlagsEXT,
    const VkDebugUtilsMessengerCallbackDataEXT* data,
    void*)
{
    if (severity >= VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT)
        printf("R_Vulkan [validation]: %s\n", data->pMessage);
    return VK_FALSE;
}

void CreateInstance()
{
    SDL_Window* window = (SDL_Window*)I_GetWindow();

    // SDL tells us which instance extensions the surface needs on this platform.
    unsigned extCount = 0;
    if (!SDL_Vulkan_GetInstanceExtensions(window, &extCount, nullptr))
        I_Error("R_Vulkan: SDL_Vulkan_GetInstanceExtensions: %s", SDL_GetError());
    std::vector<const char*> exts(extCount);
    if (!SDL_Vulkan_GetInstanceExtensions(window, &extCount, exts.data()))
        I_Error("R_Vulkan: SDL_Vulkan_GetInstanceExtensions: %s", SDL_GetError());
    exts.resize(extCount);

    // Enable validation + debug-utils only if the layer is present locally.
    const char* kValidation = "VK_LAYER_KHRONOS_validation";
    bool validate = HasInstanceLayer(kValidation);
    std::vector<const char*> layers;
    if (validate)
    {
        layers.push_back(kValidation);
        exts.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
    }

    VkApplicationInfo app = {};
    app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    app.pApplicationName = "DOOM_Ants";
    app.apiVersion = VK_API_VERSION_1_2;

    VkInstanceCreateInfo ici = {};
    ici.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    ici.pApplicationInfo = &app;
    ici.enabledExtensionCount = (uint32_t)exts.size();
    ici.ppEnabledExtensionNames = exts.data();
    ici.enabledLayerCount = (uint32_t)layers.size();
    ici.ppEnabledLayerNames = layers.empty() ? nullptr : layers.data();

    Check(vkCreateInstance(&ici, nullptr, &g.instance), "vkCreateInstance");

    if (validate)
    {
        auto create = (PFN_vkCreateDebugUtilsMessengerEXT)vkGetInstanceProcAddr(
            g.instance, "vkCreateDebugUtilsMessengerEXT");
        if (create)
        {
            VkDebugUtilsMessengerCreateInfoEXT dci = {};
            dci.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT;
            dci.messageSeverity =
                VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT |
                VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
            dci.messageType =
                VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT |
                VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
                VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
            dci.pfnUserCallback = DebugCallback;
            // DOOM-0073: the messenger is a debug-only convenience, so a failure is
            // non-fatal (unlike the load-bearing Check() calls) — capture the result
            // and warn rather than silently drop it or abort the app.
            VkResult dbg = create(g.instance, &dci, nullptr, &g.debug);
            if (dbg != VK_SUCCESS)
                std::fprintf(stderr, "R_Vulkan: vkCreateDebugUtilsMessengerEXT "
                             "failed (VkResult %d); continuing without validation logging\n",
                             (int)dbg);
        }
    }
}

// First queue family with graphics + present support for our surface, or -1.
int FindGraphicsPresentFamily(VkPhysicalDevice d)
{
    uint32_t n = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(d, &n, nullptr);
    std::vector<VkQueueFamilyProperties> fams(n);
    if (n)
        vkGetPhysicalDeviceQueueFamilyProperties(d, &n, fams.data());
    for (uint32_t i = 0; i < n; ++i)
    {
        // A failed query leaves present undefined, so it counts as "cannot present";
        // a lost surface fails every device alike, so it is named here instead of
        // surfacing as "no Vulkan device can present".
        VkBool32 present = VK_FALSE;
        const VkResult r = vkGetPhysicalDeviceSurfaceSupportKHR(d, i, g.surface, &present);
        if (r == VK_ERROR_SURFACE_LOST_KHR)
            I_Error("R_Vulkan: the window's Vulkan surface was lost while choosing a GPU.");
        if (r != VK_SUCCESS)
            present = VK_FALSE;
        if ((fams[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) && present)
            return (int)i;
    }
    return -1;
}

// Opens the device the 3D renderer runs on, or returns false, having said why, when
// no device can present to the window and run it. RB_VulkanProbe cannot ask about
// presenting (it runs before any window), so it can offer a 3D tier on a machine where
// the only capable GPU does not drive the window; RB_Vulkan_Init then falls back to
// Classic rather than end the game on every start.
bool PickPhysicalAndDevice()
{
    uint32_t n = 0;
    // DOOM-0073: device selection depends on this list; surface a failure precisely
    // rather than proceed with an empty/garbage device set (Check-wrap, INV init path).
    Check(vkEnumeratePhysicalDevices(g.instance, &n, nullptr), "vkEnumeratePhysicalDevices(count)");
    std::vector<VkPhysicalDevice> devs(n);
    if (n)
        CheckFill(vkEnumeratePhysicalDevices(g.instance, &n, devs.data()), "vkEnumeratePhysicalDevices(fill)");
    devs.resize(n);

    // DOOM-0225: judge every device on the three things that matter and let
    // RB_PickDevice (device_pick.h) choose: present + bindless + RT first, then
    // present + bindless, then anything that can present so the I_Error below
    // can name the missing feature.
    std::vector<rb_devcaps_t> caps(devs.size());
    std::vector<int> families(devs.size(), -1);
    for (size_t i = 0; i < devs.size(); i++)
    {
        families[i]      = FindGraphicsPresentFamily(devs[i]);
        caps[i].present  = families[i] >= 0;
        caps[i].bindless = DeviceCanRun3D(devs[i]);
        caps[i].rt       = DeviceHasRT(devs[i]);
    }
    const int pick = RB_PickDevice(caps.data(), (int)caps.size());
    if (pick < 0)
    {
        printf("R_Vulkan: no Vulkan device can present to the window.\n");
        return false;
    }
    VkPhysicalDevice chosen = devs[(size_t)pick];
    int chosenFamily = families[(size_t)pick];

    g.phys = chosen;
    g.queueFamily = (uint32_t)chosenFamily;

    float priority = 1.0f;
    VkDeviceQueueCreateInfo qci = {};
    qci.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
    qci.queueFamilyIndex = g.queueFamily;
    qci.queueCount = 1;
    qci.pQueuePriorities = &priority;

    // Swapchain is always required. The hardware-RT extension chain (acceleration
    // structure + ray query + their deferred-host-ops dependency) is appended below
    // only when the chosen GPU supports ray tracing (DOOM-0009 build step 2); on a
    // non-RT GPU the device stays raster-only.
    std::vector<const char*> devExts = { VK_KHR_SWAPCHAIN_EXTENSION_NAME };

    // Bindless materials (DOOM-0009 build step 1) index an array-of-textures by
    // material id. That needs descriptor indexing — core in Vulkan 1.2, which we
    // already target, so we enable it through VkPhysicalDeviceVulkan12Features
    // rather than the legacy VK_EXT_descriptor_indexing string. The materials
    // path is now bindless-only (no atlas fallback), so a device that lacks these
    // four features cannot run the 3D renderer, the same as a non-presenting device
    // above. RB_VulkanProbe gates the tier on the same test (DeviceCanRun3D,
    // DOOM-0059, DOOM-0669), but on every device, presenting or not, so this is
    // reached when the GPU that drives the window lacks them and another does not.
    // DOOM-0486 / DOOM-0170 L1a: mesh.vert / mesh.frag declare GL_EXT_buffer_reference
    // on every tier, and mesh.frag reads gl_PrimitiveID (SPIR-V's Geometry capability).
    if (const char* missing = Missing3DFeature(g.phys))
    {
        printf("R_Vulkan: GPU lacks %s\n", missing);
        return false;
    }
    // The optional features read below (wireframe, anisotropy, BC textures, ...).
    VkPhysicalDeviceVulkan12Features have12 = {};
    have12.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
    VkPhysicalDeviceFeatures2 have2 = {};
    have2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
    have2.pNext = &have12;
    vkGetPhysicalDeviceFeatures2(g.phys, &have2);

    // Ray tracing: DeviceHasRT, the same test the tier probe uses, checks the
    // extensions and their feature bits. Otherwise Ultra is silently unavailable
    // (INV-11) and only the raster 3D path runs.
    g.rtEnabled = DeviceHasRT(g.phys);
    // DOOM-0277: optional; the traced view's pacing falls back to a timer without it.
    g.presentWait = DeviceHasPresentWait(g.phys);

    VkPhysicalDeviceVulkan12Features enable12 = {};
    enable12.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
    enable12.runtimeDescriptorArray                     = VK_TRUE;
    enable12.shaderSampledImageArrayNonUniformIndexing  = VK_TRUE;
    enable12.descriptorBindingVariableDescriptorCount   = VK_TRUE;
    enable12.descriptorBindingPartiallyBound            = VK_TRUE;
    // DOOM-0486: mesh.vert / mesh.frag declare GL_EXT_buffer_reference on every tier, so
    // their modules need this feature even where ray tracing is off (where they never
    // dereference an address). These five and enableBase.geometryShader below are the
    // features Missing3DFeature checked above.
    enable12.bufferDeviceAddress = VK_TRUE;

    VkPhysicalDeviceAccelerationStructureFeaturesKHR enableAccel = {};
    enableAccel.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR;
    enableAccel.accelerationStructure = VK_TRUE;
    VkPhysicalDeviceRayQueryFeaturesKHR enableRayQuery = {};
    enableRayQuery.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR;
    enableRayQuery.rayQuery = VK_TRUE;

    if (g.rtEnabled)
    {
        devExts.push_back(VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME);
        devExts.push_back(VK_KHR_RAY_QUERY_EXTENSION_NAME);
        devExts.push_back(VK_KHR_DEFERRED_HOST_OPERATIONS_EXTENSION_NAME);
        printf("RB_Vulkan: hardware ray tracing enabled "
               "(acceleration structure + ray query).\n");
    }
    else
    {
        printf("RB_Vulkan: hardware ray tracing unavailable; raster 3D only.\n");
    }
    fflush(stdout);

    // Optional: fillModeNonSolid enables the polygonMode-LINE wireframe debug
    // pipeline (rb_wireframe / gamepad Share). Near-universal on desktop GPUs,
    // but strictly optional -- if absent we just skip building wirePipeline.
    g.wireSupported = have2.features.fillModeNonSolid;
    VkPhysicalDeviceFeatures enableBase = {};
    enableBase.fillModeNonSolid = g.wireSupported ? VK_TRUE : VK_FALSE;
    if (g.rtEnabled)    // DeviceHasRT found it: the denoiser's motion image is rg16f
        enableBase.shaderStorageImageExtendedFormats = VK_TRUE;
    // The SVGF denoiser (DOOM-0009 step 6) indexes storage-image ARRAYS by a
    // runtime (dynamically-uniform) parity — gpos[cur], atrous[ping], hcol[prev].
    // That needs shaderStorageImageArrayDynamicIndexing; without it the index
    // silently collapses to 0 on some drivers, degenerating the temporal + a-trous
    // ping-pong (the denoiser becomes a no-op). Near-universal on RT-class GPUs;
    // request it when present, warn (don't fail) if absent — only mode 6 needs it.
    if (have2.features.shaderStorageImageArrayDynamicIndexing)
        enableBase.shaderStorageImageArrayDynamicIndexing = VK_TRUE;
    else if (g.rtEnabled)
        printf("RB_Vulkan: WARNING — no shaderStorageImageArrayDynamicIndexing; "
               "the SVGF denoiser (~ mode 6) will not function.\n");

    // DOOM-0170 L1a: the raster fragment shader reads gl_PrimitiveID (triangle ->
    // subsector -> GI probe / point-light list), which SPIR-V exposes only under the
    // Geometry capability. Checked above.
    enableBase.geometryShader = VK_TRUE;
    // DOOM-0600: anisotropic filtering of the HD maps (g.hdAnisoSampler). Optional:
    // without it that sampler is plain trilinear, as before.
    g.anisoSupported = have2.features.samplerAnisotropy;
    enableBase.samplerAnisotropy = g.anisoSupported ? VK_TRUE : VK_FALSE;
    // DOOM-0632: the packed HD art is BC7 and BC4. Optional: without it those pictures
    // load from their PNGs, and the HD load says how many did.
    g.bcSupported = have2.features.textureCompressionBC;
    enableBase.textureCompressionBC = g.bcSupported ? VK_TRUE : VK_FALSE;
    // DOOM-0716: the in-place gamma pass reads and writes the BGRA swapchain, which GLSL has
    // no format qualifier for. Optional: without both, the gamma setting copies the frame.
    // These two features are the whole rule at API 1.2 without VK_KHR_format_feature_flags2;
    // asking for 1.3 would add per-format "without format" bits to check.
    g.storageNoFormat = have2.features.shaderStorageImageReadWithoutFormat
                     && have2.features.shaderStorageImageWriteWithoutFormat;
    enableBase.shaderStorageImageReadWithoutFormat  = g.storageNoFormat ? VK_TRUE : VK_FALSE;
    enableBase.shaderStorageImageWriteWithoutFormat = g.storageNoFormat ? VK_TRUE : VK_FALSE;

    VkPhysicalDevicePresentWaitFeaturesKHR enableWait = {};
    enableWait.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_WAIT_FEATURES_KHR;
    VkPhysicalDevicePresentIdFeaturesKHR enableId = {};
    enableId.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_ID_FEATURES_KHR;
    if (g.presentWait)
    {
        enableId.presentId     = VK_TRUE;
        enableWait.presentWait = VK_TRUE;
        devExts.push_back(VK_KHR_PRESENT_ID_EXTENSION_NAME);
        devExts.push_back(VK_KHR_PRESENT_WAIT_EXTENSION_NAME);
    }

    // The feature chain, built tail first: each link goes in front of the last. The 1.2
    // features are always there (a device without them was refused above); the
    // rest follow the extensions pushed onto devExts.
    void* features = nullptr;
    auto link = [&features](auto& f) { f.pNext = features; features = &f; };
    if (g.rtEnabled)   { link(enableRayQuery); link(enableAccel); }
    link(enable12);
    if (g.presentWait) { link(enableWait); link(enableId); }   // DOOM-0277

    VkDeviceCreateInfo dci = {};
    dci.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    dci.pNext = features;
    dci.queueCreateInfoCount = 1;
    dci.pQueueCreateInfos = &qci;
    dci.enabledExtensionCount = (uint32_t)devExts.size();
    dci.ppEnabledExtensionNames = devExts.data();
    dci.pEnabledFeatures = &enableBase;

    Check(vkCreateDevice(g.phys, &dci, nullptr, &g.device), "vkCreateDevice");
    vkGetDeviceQueue(g.device, g.queueFamily, 0, &g.queue);
    if (g.presentWait)
    {
        g.pfnWaitForPresent = (PFN_vkWaitForPresentKHR)
            vkGetDeviceProcAddr(g.device, "vkWaitForPresentKHR");
        g.presentWait = g.pfnWaitForPresent != nullptr;
    }
    g.presentWaitDevice = g.presentWait;
    return true;
}

// Present mode: prefer MAILBOX so the render loop runs flat-out and shows its
// true frame rate with the lowest input lag and no tearing -- on a high-refresh
// monitor this delivers the full rate, and on a 60 Hz panel the engine still
// runs ahead of the display (snappier controls, honest FPS number). FIFO (plain
// vsync, always supported) is the fallback when MAILBOX is unavailable. Neither
// caps below the monitor's refresh -- the old FIFO-only path already rose to
// whatever the display could show; MAILBOX just stops it blocking on vsync.
static VkPresentModeKHR ChoosePresentMode()
{
    uint32_t pmCount = 0;
    Check(vkGetPhysicalDeviceSurfacePresentModesKHR(g.phys, g.surface, &pmCount, nullptr),
          "vkGetPhysicalDeviceSurfacePresentModesKHR(count)");
    std::vector<VkPresentModeKHR> modes(pmCount);
    CheckFill(vkGetPhysicalDeviceSurfacePresentModesKHR(g.phys, g.surface, &pmCount, modes.data()),
              "vkGetPhysicalDeviceSurfacePresentModesKHR(modes)");
    modes.resize(pmCount);
    // DOOM-0277: the paced traced view keeps FIFO, which shows every frame it is
    // handed, each on a refresh; MAILBOX may replace a queued frame unseen.
    if (!g.paceWanted)
        for (VkPresentModeKHR m : modes)
            if (m == VK_PRESENT_MODE_MAILBOX_KHR) return m;
    return VK_PRESENT_MODE_FIFO_KHR;   // guaranteed present
}

// One image more than the surface's minimum, and at least three for MAILBOX, which holds a
// queued-but-not-presented frame in the third; never past the surface's maximum.
static uint32_t SwapImageCount(const VkSurfaceCapabilitiesKHR& caps, VkPresentModeKHR mode)
{
    uint32_t n = caps.minImageCount + 1;
    if (mode == VK_PRESENT_MODE_MAILBOX_KHR)
        n = std::max(n, 3u);
    return caps.maxImageCount ? std::min(n, caps.maxImageCount) : n;
}

// DOOM-0277: a new swapchain starts the traced view's pacing afresh.
static void ResetSwapPacing()
{
    g.swapPaced = g.paceWanted;
    g.presentId = 0;   // present ids count per swapchain
    g.shownId = 0;
    g.presentWait = g.presentWaitDevice;   // a new swapchain tries present wait again
    g.presentWaitMisses = 0;
    {
        // The pacing's refresh rate, read here because a rebuild follows a move to
        // another display. 0 when SDL cannot say; frame_pace.h reads that as 60 Hz.
        SDL_Window* win = (SDL_Window*)I_GetWindow();
        SDL_DisplayMode dm = {};
        const int di = win ? SDL_GetWindowDisplayIndex(win) : -1;
        g.refreshHz = (di >= 0 && SDL_GetCurrentDisplayMode(di, &dm) == 0) ? dm.refresh_rate : 0.0;
    }
    if (g.swapPaced)
        printf("RB_Vulkan: traced view paced: each frame shows for %d refreshes at %.0f Hz (%s).\n",
               FpRefreshes(g.refreshHz), g.refreshHz,
               g.presentWait ? "present wait" : "timer");
}

void CreateSwapchain()
{
    VkSurfaceCapabilitiesKHR caps = {};
    Check(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(g.phys, g.surface, &caps),
          "vkGetPhysicalDeviceSurfaceCapabilitiesKHR");

    // Surface format: prefer 8-bit BGRA *UNORM* (not _SRGB). Everything written here
    // is already display-encoded: DOOM's palette colours are sRGB values, and both 3D
    // views tonemap and encode their linear radiance first (rt_tonemap.comp,
    // composite.frag). A _SRGB swapchain would apply the sRGB transfer a second time
    // and wash the image out (and lift the dark background to a glowing grey). A
    // UNORM swapchain presents our bytes as-is, matching the software renderer's
    // output exactly.
    uint32_t fn = 0;
    Check(vkGetPhysicalDeviceSurfaceFormatsKHR(g.phys, g.surface, &fn, nullptr),
          "vkGetPhysicalDeviceSurfaceFormatsKHR(count)");
    if (fn == 0)
        I_Error("R_Vulkan: surface reports no formats");
    std::vector<VkSurfaceFormatKHR> formats(fn);
    CheckFill(vkGetPhysicalDeviceSurfaceFormatsKHR(g.phys, g.surface, &fn, formats.data()),
              "vkGetPhysicalDeviceSurfaceFormatsKHR");
    formats.resize(fn);
    // Any 8-bit UNORM layout will do, in this order. The old fallback was formats[0]
    // with no word, and formats[0] can be _SRGB -- the double-gamma case above, which the
    // RT blit also assumes away -- or a 10-bit format the dev screenshot cannot encode.
    // Falling back is still allowed (better an image than none), but it now says what it
    // got (DOOM-0412).
    static const VkFormat kWant[] = { VK_FORMAT_B8G8R8A8_UNORM, VK_FORMAT_R8G8B8A8_UNORM };
    VkSurfaceFormatKHR fmt = formats[0];
    bool preferred = false;
    for (VkFormat want : kWant)
    {
        for (const VkSurfaceFormatKHR& f : formats)
            if (f.format == want && f.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR)
            {
                fmt = f;
                preferred = true;
                break;
            }
        if (preferred) break;
    }
    if (!preferred)
    {
        const bool srgb = fmt.format == VK_FORMAT_B8G8R8A8_SRGB
                       || fmt.format == VK_FORMAT_R8G8B8A8_SRGB
                       || fmt.format == VK_FORMAT_A8B8G8R8_SRGB_PACK32;
        printf("R_Vulkan: no 8-bit UNORM surface format; using VkFormat %d%s.\n",
               (int)fmt.format, srgb ? " (sRGB: colours will look washed out)" : "");
    }
    g.format = fmt.format;

    // Extent: honour the surface's fixed size, else the window's drawable size.
    if (caps.currentExtent.width != UINT32_MAX)
    {
        g.extent = caps.currentExtent;
    }
    else
    {
        int w = 0, h = 0;
        SDL_Vulkan_GetDrawableSize((SDL_Window*)I_GetWindow(), &w, &h);
        g.extent.width  = (uint32_t)w;
        g.extent.height = (uint32_t)h;
        if (g.extent.width  < caps.minImageExtent.width)  g.extent.width  = caps.minImageExtent.width;
        if (g.extent.height < caps.minImageExtent.height) g.extent.height = caps.minImageExtent.height;
        if (g.extent.width  > caps.maxImageExtent.width)  g.extent.width  = caps.maxImageExtent.width;
        if (g.extent.height > caps.maxImageExtent.height) g.extent.height = caps.maxImageExtent.height;
    }
    mt_set_display((int)g.extent.width, (int)g.extent.height);   // DOOM-0211: rb_display_* read this

    const VkPresentModeKHR presentMode = ChoosePresentMode();

    VkSwapchainCreateInfoKHR sci = {};
    sci.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
    sci.surface = g.surface;
    sci.minImageCount = SwapImageCount(caps, presentMode);
    sci.imageFormat = fmt.format;
    sci.imageColorSpace = fmt.colorSpace;
    sci.imageExtent = g.extent;
    sci.imageArrayLayers = 1;
    // TRANSFER_DST for the traced view's blit and the clear path; COLOR_ATTACHMENT for
    // the render passes that draw into it (raster view, composite, 2D overlay).
    sci.imageUsage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    // DOOM-0491's gamma pass and DOOM-0294's developer screenshot read the finished
    // swapchain image back, which needs TRANSFER_SRC. The spec does not guarantee a surface
    // offers it, so ask only when it does -- requesting an unsupported usage fails swapchain
    // creation outright, i.e. it would cost the whole renderer. Without it the capture refuses
    // with a message, and so does the gamma setting unless STORAGE (below) is there instead.
    // DOOM-0716: STORAGE lets the gamma pass rewrite the frame in place, with no read-back.
    // Asked only where the surface offers it and the format can be a storage image, for the
    // reason above.
    VkFormatProperties swapFp = {};
    vkGetPhysicalDeviceFormatProperties(g.phys, fmt.format, &swapFp);
    g.swapStorage = g.storageNoFormat
                 && (caps.supportedUsageFlags & VK_IMAGE_USAGE_STORAGE_BIT)
                 && (swapFp.optimalTilingFeatures & VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT);
    if (g.swapStorage)
        sci.imageUsage |= VK_IMAGE_USAGE_STORAGE_BIT;
    g.swapTransferSrc = (caps.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_SRC_BIT) != 0;
    if (g.swapTransferSrc)
        sci.imageUsage |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    else if (!g.swapStorage)
    {
        // DOOM-0553: say so once, so a gamma setting that does nothing is not a mystery.
        static bool told = false;
        if (!told)
            printf("RB_Vulkan: this display cannot read frames back; the gamma setting has no "
                   "effect in the 3D views.\n");
        told = true;
    }
    sci.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;   // single graphics+present queue
    sci.preTransform = caps.currentTransform;
    // OPAQUE is what we want and what desktop drivers offer, but the spec only
    // guarantees that SOME mode is supported. Every pixel we present has alpha 1,
    // so any other mode shows the same picture; take the first one offered.
    sci.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    if (!(caps.supportedCompositeAlpha & VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR))
        for (VkCompositeAlphaFlagBitsKHR m : { VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR,
                                               VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR,
                                               VK_COMPOSITE_ALPHA_POST_MULTIPLIED_BIT_KHR })
            if (caps.supportedCompositeAlpha & m) { sci.compositeAlpha = m; break; }
    sci.presentMode = presentMode;
    g.presentVsync = presentMode == VK_PRESENT_MODE_FIFO_KHR;
    ResetSwapPacing();
    sci.clipped = VK_TRUE;
    sci.oldSwapchain = g.swapchain;

    VkSwapchainKHR created = VK_NULL_HANDLE;
    Check(vkCreateSwapchainKHR(g.device, &sci, nullptr, &created),
          "vkCreateSwapchainKHR");

    if (g.swapchain != VK_NULL_HANDLE)
        vkDestroySwapchainKHR(g.device, g.swapchain, nullptr);
    g.swapchain = created;

    uint32_t ic = 0;
    // DOOM-0073: the image count sizes every per-image resource; a dropped failure
    // here would resize g.images from a garbage count. Check-wrap both calls.
    Check(vkGetSwapchainImagesKHR(g.device, g.swapchain, &ic, nullptr),
          "vkGetSwapchainImagesKHR(count)");
    g.images.resize(ic);
    CheckFill(vkGetSwapchainImagesKHR(g.device, g.swapchain, &ic, g.images.data()),
              "vkGetSwapchainImagesKHR(fill)");
    g.images.resize(ic);
}

// (Re)create the per-swapchain-image renderFinished semaphores, sized to the
// current image count. Destroys any existing set first, so it is safe to call on
// swapchain recreate (the image count can change). Callers guarantee the queue is
// idle (init order, or vkDeviceWaitIdle in RecreateSwapchain) before the destroy.
void CreateRenderFinishedSemaphores()
{
    for (VkSemaphore s : g.renderFinished)
        vkDestroySemaphore(g.device, s, nullptr);
    g.renderFinished.assign(g.images.size(), VK_NULL_HANDLE);

    VkSemaphoreCreateInfo semci = {};
    semci.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
    for (VkSemaphore& s : g.renderFinished)
        Check(vkCreateSemaphore(g.device, &semci, nullptr, &s),
              "vkCreateSemaphore(renderFinished)");
}

void CreateCommandsAndSync()
{
    VkCommandPoolCreateInfo pci = {};
    pci.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    pci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    pci.queueFamilyIndex = g.queueFamily;
    Check(vkCreateCommandPool(g.device, &pci, nullptr, &g.cmdPool),
          "vkCreateCommandPool");

    VkCommandBufferAllocateInfo ai = {};
    ai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    ai.commandPool = g.cmdPool;
    ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    ai.commandBufferCount = 1;
    Check(vkAllocateCommandBuffers(g.device, &ai, &g.cmd),
          "vkAllocateCommandBuffers");

    VkSemaphoreCreateInfo semci = {};
    semci.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
    Check(vkCreateSemaphore(g.device, &semci, nullptr, &g.imageAvailable), "vkCreateSemaphore");
    CreateRenderFinishedSemaphores();   // one per swapchain image (g.images is up)

    // Created signalled so the first frame's wait passes. One fence, so the GPU runs one
    // frame at a time; kFramesInFlight's two slots are CPU build-ahead only (see there).
    VkFenceCreateInfo fci = {};
    fci.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    fci.flags = VK_FENCE_CREATE_SIGNALED_BIT;
    Check(vkCreateFence(g.device, &fci, nullptr, &g.inFlight), "vkCreateFence");
}

// DOOM-0090: timestamp query pool for the opt-in per-pass GPU profiler. Needs a
// non-zero timestampPeriod (the device can convert ticks to ns) and a queue that
// can write timestamps (timestampValidBits != 0); otherwise leave it null and the
// profiler stays a no-op. kGpuTimerSlots slots, so the reset and read stay simple.
void CreateGpuTimerPool()
{
    VkPhysicalDeviceProperties pdp = {};
    vkGetPhysicalDeviceProperties(g.phys, &pdp);
    g.timestampPeriod = pdp.limits.timestampPeriod;
    uint32_t nqf = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(g.phys, &nqf, nullptr);
    std::vector<VkQueueFamilyProperties> qfp(nqf);
    vkGetPhysicalDeviceQueueFamilyProperties(g.phys, &nqf, qfp.data());
    if (g.timestampPeriod > 0.0f && g.queueFamily < nqf &&
        qfp[g.queueFamily].timestampValidBits != 0)
    {
        g.timestampMask = ~0ull >> (64 - qfp[g.queueFamily].timestampValidBits);
        VkQueryPoolCreateInfo qpci = {};
        qpci.sType      = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO;
        qpci.queryType  = VK_QUERY_TYPE_TIMESTAMP;
        qpci.queryCount = VulkanState::kGpuTimerSlots;   // DOOM-0345 R3: + bloom (8) and rt_tonemap (9) on the RT chain
        Check(vkCreateQueryPool(g.device, &qpci, nullptr, &g.gpuTimerPool),
              "vkCreateQueryPool(timers)");
    }
}

// The Windows cross-compiler hides M_PI under a strict -std=c++ setting, which CXXSTD is;
// keep our own so the build doesn't depend on feature-test macros.
constexpr float kPi = 3.14159265358979323846f;

// The area of triangle v0 v1 v2 (x, y, z each). `n`, when asked for, gets its unnormalised
// normal, (v1 - v0) x (v2 - v0). One copy, so every light weight uses the same area.
static float TriArea(const float* v0, const float* v1, const float* v2, float* n = nullptr)
{
    const float ax = v1[0] - v0[0], ay = v1[1] - v0[1], az = v1[2] - v0[2];
    const float bx = v2[0] - v0[0], by = v2[1] - v0[1], bz = v2[2] - v0[2];
    const float nx = ay * bz - az * by, ny = az * bx - ax * bz, nz = ax * by - ay * bx;
    if (n) { n[0] = nx; n[1] = ny; n[2] = nz; }
    return 0.5f * std::sqrt(nx * nx + ny * ny + nz * nz);
}

// A level-mesh triangle's unified material id: walls first, then flats.
static int LevelMatId(const rb_vertex_t* tri)
{
    return (tri->flags & RB_MESH_FLAT) ? g.matNumWall + tri->texnum : tri->texnum;
}

// A memory type satisfying `typeBits` (from VkMemoryRequirements) with all the
// requested property flags (e.g. DEVICE_LOCAL, or HOST_VISIBLE|HOST_COHERENT).
// False when the device has no such type; FindMemoryType is the fatal form.
static bool TryFindMemoryType(uint32_t typeBits, VkMemoryPropertyFlags props, uint32_t* type)
{
    VkPhysicalDeviceMemoryProperties mem = {};
    vkGetPhysicalDeviceMemoryProperties(g.phys, &mem);
    for (uint32_t i = 0; i < mem.memoryTypeCount; ++i)
        if ((typeBits & (1u << i)) &&
            (mem.memoryTypes[i].propertyFlags & props) == props)
        {
            *type = i;
            return true;
        }
    return false;
}

uint32_t FindMemoryType(uint32_t typeBits, VkMemoryPropertyFlags props)
{
    uint32_t type = 0;
    if (!TryFindMemoryType(typeBits, props, &type))
        I_Error("R_Vulkan: no memory type with the required properties.");
    return type;
}

// A viewport and scissor covering `extent` from the origin, depth 0..1. The scene draw
// sets its own: it covers only the render-scaled corner of its target.
static void SetFullViewport(VkCommandBuffer cb, VkExtent2D extent)
{
    VkViewport vp = {};
    vp.width    = (float)extent.width;
    vp.height   = (float)extent.height;
    vp.maxDepth = 1.0f;
    vkCmdSetViewport(cb, 0, 1, &vp);
    VkRect2D scissor = { { 0, 0 }, extent };
    vkCmdSetScissor(cb, 0, 1, &scissor);
}

// A short-lived primary command buffer for one-off uploads (image staging
// copies, layout transitions). Recorded, submitted, and waited on inline — the
// per-level/atlas uploads are not on the frame hot path.
VkCommandBuffer BeginOneTime()
{
    VkCommandBufferAllocateInfo ai = {};
    ai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    ai.commandPool = g.cmdPool;
    ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    ai.commandBufferCount = 1;
    VkCommandBuffer cb = VK_NULL_HANDLE;
    Check(vkAllocateCommandBuffers(g.device, &ai, &cb), "vkAllocateCommandBuffers(oneTime)");

    VkCommandBufferBeginInfo bi = {};
    bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    Check(vkBeginCommandBuffer(cb, &bi), "vkBeginCommandBuffer(oneTime)");
    return cb;
}

void EndOneTime(VkCommandBuffer cb)
{
    Check(vkEndCommandBuffer(cb), "vkEndCommandBuffer(oneTime)");
    VkSubmitInfo si = {};
    si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    si.commandBufferCount = 1;
    si.pCommandBuffers = &cb;
    Check(vkQueueSubmit(g.queue, 1, &si, VK_NULL_HANDLE), "vkQueueSubmit(oneTime)");
    // Every one-shot upload and acceleration-structure build waits here; a
    // device loss during one of them was silently ignored, so the caller
    // carried on with a half-built resource.
    Check(vkQueueWaitIdle(g.queue), "vkQueueWaitIdle(oneTime)");
    vkFreeCommandBuffers(g.device, g.cmdPool, 1, &cb);
}

inline VkDeviceAddress AlignUp(VkDeviceAddress v, VkDeviceSize a)
{
    return a ? ((v + a - 1) / a) * a : v;
}

// GPU address of a buffer (core in Vulkan 1.2; the memory must have been allocated
// with VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT, which CreateRtBuffer ensures).
VkDeviceAddress BufferAddress(VkBuffer b)
{
    VkBufferDeviceAddressInfo i = {};
    i.sType  = VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO;
    i.buffer = b;
    return vkGetBufferDeviceAddress(g.device, &i);
}

// "call(tag)" for a Check message. The buffer is reused, so hand it straight to Check.
static const char* VkWhat(const char* call, const char* tag)
{
    static char msg[96];
    snprintf(msg, sizeof msg, "%s(%s)", call, tag);
    return msg;
}

// Buffer + dedicated allocation for ray-tracing use (AS storage, scratch, the TLAS
// instance array). When the usage includes SHADER_DEVICE_ADDRESS the allocation
// gets the device-address flag so BufferAddress works.
// `preferred` (DOOM-0611) names extra properties to take when the device offers them
// and the allocation fits; otherwise the buffer gets `props` alone, as before.
void CreateRtBuffer(VkDeviceSize size, VkBufferUsageFlags usage,
                    VkMemoryPropertyFlags props,
                    VkBuffer* buf, VkDeviceMemory* mem, const char* tag = "rt",
                    VkMemoryPropertyFlags preferred = 0)
{
    VkBufferCreateInfo bci = {};
    bci.sType       = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    bci.size        = size;
    bci.usage       = usage;
    bci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    Check(vkCreateBuffer(g.device, &bci, nullptr, buf), VkWhat("vkCreateBuffer", tag));

    VkMemoryRequirements req = {};
    vkGetBufferMemoryRequirements(g.device, *buf, &req);

    VkMemoryAllocateFlagsInfo flags = {};
    flags.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO;
    flags.flags = VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT;

    VkMemoryAllocateInfo mai = {};
    mai.sType           = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    mai.pNext           = (usage & VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT) ? &flags : nullptr;
    mai.allocationSize  = req.size;
    // The preferred heap can be small (the card's CPU-visible window) and full, so a
    // failed allocation there falls back instead of stopping the game.
    if (!preferred
        || !TryFindMemoryType(req.memoryTypeBits, props | preferred, &mai.memoryTypeIndex)
        || vkAllocateMemory(g.device, &mai, nullptr, mem) != VK_SUCCESS)
    {
        mai.memoryTypeIndex = FindMemoryType(req.memoryTypeBits, props);
        Check(vkAllocateMemory(g.device, &mai, nullptr, mem), VkWhat("vkAllocateMemory", tag));
    }
    Check(vkBindBufferMemory(g.device, *buf, *mem, 0), VkWhat("vkBindBufferMemory", tag));
}

// A device-local, single-mip image with its own allocation and a view over all of it:
// CreateRtBuffer's counterpart for images. A depth above 1 makes it 3-D.
static void CreateImage(VkExtent3D ext, VkFormat fmt, VkImageUsageFlags usage,
                        VkImageAspectFlags aspect, const char* tag,
                        VkImage* img, VkDeviceMemory* mem, VkImageView* view)
{
    VkImageCreateInfo ici = {};
    ici.sType         = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    ici.imageType     = (ext.depth > 1) ? VK_IMAGE_TYPE_3D : VK_IMAGE_TYPE_2D;
    ici.format        = fmt;
    ici.extent        = ext;
    ici.mipLevels     = 1;
    ici.arrayLayers   = 1;
    ici.samples       = VK_SAMPLE_COUNT_1_BIT;
    ici.tiling        = VK_IMAGE_TILING_OPTIMAL;
    ici.usage         = usage;
    ici.sharingMode   = VK_SHARING_MODE_EXCLUSIVE;
    ici.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    Check(vkCreateImage(g.device, &ici, nullptr, img), VkWhat("vkCreateImage", tag));

    VkMemoryRequirements req = {};
    vkGetImageMemoryRequirements(g.device, *img, &req);
    VkMemoryAllocateInfo mai = {};
    mai.sType           = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    mai.allocationSize  = req.size;
    mai.memoryTypeIndex = FindMemoryType(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    Check(vkAllocateMemory(g.device, &mai, nullptr, mem), VkWhat("vkAllocateMemory", tag));
    Check(vkBindImageMemory(g.device, *img, *mem, 0), VkWhat("vkBindImageMemory", tag));

    VkImageViewCreateInfo vci = {};
    vci.sType            = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    vci.image            = *img;
    vci.viewType         = (ext.depth > 1) ? VK_IMAGE_VIEW_TYPE_3D : VK_IMAGE_VIEW_TYPE_2D;
    vci.format           = fmt;
    vci.subresourceRange = { aspect, 0, 1, 0, 1 };
    Check(vkCreateImageView(g.device, &vci, nullptr, view), VkWhat("vkCreateImageView", tag));
}

// Create a host-visible device-address STORAGE buffer and fill it with `bytes` of
// `data`. The path tracer reads these (the per-material Le table, the per-level
// emitter list) by GPU address via buffer_reference, the same way it reads the
// vertex buffer. Host-visible + coherent so the one-shot upload is a plain memcpy
// (these are small and written once per level/session — no staging needed).
// `preferred` is CreateRtBuffer's: pass DEVICE_LOCAL for a buffer shaders read every frame.
void UploadAddressBuffer(const void* data, VkDeviceSize bytes,
                         VkBuffer* buf, VkDeviceMemory* mem,
                         VkMemoryPropertyFlags preferred = 0)
{
    CreateRtBuffer(bytes,
                   VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT
                   | VK_BUFFER_USAGE_TRANSFER_SRC_BIT,   // RunGiBake copies the probes out
                   VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                   buf, mem, "addr", preferred);
    void* mapped = nullptr;
    Check(vkMapMemory(g.device, *mem, 0, bytes, 0, &mapped), "vkMapMemory(addrBuf)");
    std::memcpy(mapped, data, (size_t)bytes);
    vkUnmapMemory(g.device, *mem);
}

// Resolve the VK_KHR_acceleration_structure entry points and query the scratch
// alignment. Called once after device creation; no-op without RT.
void LoadRtEntryPoints()
{
    if (!g.rtEnabled)
        return;
    g.pfnGetASBuildSizes = (PFN_vkGetAccelerationStructureBuildSizesKHR)
        vkGetDeviceProcAddr(g.device, "vkGetAccelerationStructureBuildSizesKHR");
    g.pfnCreateAS = (PFN_vkCreateAccelerationStructureKHR)
        vkGetDeviceProcAddr(g.device, "vkCreateAccelerationStructureKHR");
    g.pfnCmdBuildAS = (PFN_vkCmdBuildAccelerationStructuresKHR)
        vkGetDeviceProcAddr(g.device, "vkCmdBuildAccelerationStructuresKHR");
    g.pfnGetASAddress = (PFN_vkGetAccelerationStructureDeviceAddressKHR)
        vkGetDeviceProcAddr(g.device, "vkGetAccelerationStructureDeviceAddressKHR");
    g.pfnDestroyAS = (PFN_vkDestroyAccelerationStructureKHR)
        vkGetDeviceProcAddr(g.device, "vkDestroyAccelerationStructureKHR");
    if (!g.pfnGetASBuildSizes || !g.pfnCreateAS || !g.pfnCmdBuildAS
        || !g.pfnGetASAddress || !g.pfnDestroyAS)
        I_Error("R_Vulkan: ray-tracing entry points missing despite enabled extensions.");

    VkPhysicalDeviceAccelerationStructurePropertiesKHR asProps = {};
    asProps.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_PROPERTIES_KHR;
    VkPhysicalDeviceProperties2 p2 = {};
    p2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
    p2.pNext = &asProps;
    vkGetPhysicalDeviceProperties2(g.phys, &p2);
    g.scratchAlign = asProps.minAccelerationStructureScratchOffsetAlignment;
}

// DOOM-0812: point the traced frame's host-filled buffers at this frame slot's copies.
static void PointHostSlots()
{
    const uint32_t s = g.frameSlot;
    g.sprWorldBuf = g.sprWorldSlot[s].buf;  g.sprWorldMapped = g.sprWorldSlot[s].mapped;
    g.emitBuf     = g.emitSlot[s].buf;      g.emitMapped     = g.emitSlot[s].mapped;
    g.emitSecBuf  = g.emitSecSlot[s].buf;   g.emitSecMapped  = g.emitSecSlot[s].mapped;
}

// One of those, a copy per slot: `bytes` each, mapped for good, read on the GPU by address.
static void CreateHostSlots(VulkanState::HostSlot (&slots)[VulkanState::kFramesInFlight],
                            VkDeviceSize bytes, VkBufferUsageFlags usage, const char* what)
{
    for (VulkanState::HostSlot& h : slots)
    {
        CreateRtBuffer(bytes, usage | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
                       VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                       &h.buf, &h.mem);
        Check(vkMapMemory(g.device, h.mem, 0, VK_WHOLE_SIZE, 0, &h.mapped), what);
    }
    PointHostSlots();
}

static void DestroyHostSlots(VulkanState::HostSlot (&slots)[VulkanState::kFramesInFlight])
{
    for (VulkanState::HostSlot& h : slots)
    {
        if (h.buf) vkDestroyBuffer(g.device, h.buf, nullptr);
        if (h.mem) vkFreeMemory(g.device, h.mem, nullptr);
        h = {};
    }
    PointHostSlots();
}

// Tear down the per-level acceleration structures + their buffers. Safe when none
// exist (level rebuild, shutdown); caller guarantees the GPU is idle.
void DestroyAccelerationStructures()
{
    if (g.tlas)        { g.pfnDestroyAS(g.device, g.tlas, nullptr); g.tlas = VK_NULL_HANDLE; }
    if (g.tlasBuf)     { vkDestroyBuffer(g.device, g.tlasBuf, nullptr); g.tlasBuf = VK_NULL_HANDLE; }
    if (g.tlasMem)     { vkFreeMemory(g.device, g.tlasMem, nullptr); g.tlasMem = VK_NULL_HANDLE; }
    if (g.tlasInstBuf) { vkDestroyBuffer(g.device, g.tlasInstBuf, nullptr); g.tlasInstBuf = VK_NULL_HANDLE; }
    if (g.tlasInstMem) { vkFreeMemory(g.device, g.tlasInstMem, nullptr); g.tlasInstMem = VK_NULL_HANDLE; }
    if (g.stillBlas)    { g.pfnDestroyAS(g.device, g.stillBlas, nullptr); g.stillBlas = VK_NULL_HANDLE; }
    if (g.stillBlasBuf) { vkDestroyBuffer(g.device, g.stillBlasBuf, nullptr); g.stillBlasBuf = VK_NULL_HANDLE; }
    if (g.stillBlasMem) { vkFreeMemory(g.device, g.stillBlasMem, nullptr); g.stillBlasMem = VK_NULL_HANDLE; }
    g.tlasStatics = 0;
    for (const VulkanState::MoverBlas& m : g.movers) if (m.as) g.pfnDestroyAS(g.device, m.as, nullptr);
    g.movers.clear();
    if (g.moverBuf)    { vkDestroyBuffer(g.device, g.moverBuf, nullptr); g.moverBuf = VK_NULL_HANDLE; }
    if (g.moverMem)    { vkFreeMemory(g.device, g.moverMem, nullptr); g.moverMem = VK_NULL_HANDLE; }
    // Moving-sector refit scratch (build step 5).
    if (g.blasUpdScratch)    { vkDestroyBuffer(g.device, g.blasUpdScratch, nullptr); g.blasUpdScratch = VK_NULL_HANDLE; }
    if (g.blasUpdScratchMem) { vkFreeMemory(g.device, g.blasUpdScratchMem, nullptr); g.blasUpdScratchMem = VK_NULL_HANDLE; }
    if (g.tlasUpdScratch)    { vkDestroyBuffer(g.device, g.tlasUpdScratch, nullptr); g.tlasUpdScratch = VK_NULL_HANDLE; }
    if (g.tlasUpdScratchMem) { vkFreeMemory(g.device, g.tlasUpdScratchMem, nullptr); g.tlasUpdScratchMem = VK_NULL_HANDLE; }
    // DOOM-0100 sprite RT resources.
    if (g.spriteBlas)        { g.pfnDestroyAS(g.device, g.spriteBlas, nullptr); g.spriteBlas = VK_NULL_HANDLE; }
    if (g.spriteBlasBuf)     { vkDestroyBuffer(g.device, g.spriteBlasBuf, nullptr); g.spriteBlasBuf = VK_NULL_HANDLE; }
    if (g.spriteBlasMem)     { vkFreeMemory(g.device, g.spriteBlasMem, nullptr); g.spriteBlasMem = VK_NULL_HANDLE; }
    if (g.spriteBlasScratch)    { vkDestroyBuffer(g.device, g.spriteBlasScratch, nullptr); g.spriteBlasScratch = VK_NULL_HANDLE; }
    if (g.spriteBlasScratchMem) { vkFreeMemory(g.device, g.spriteBlasScratchMem, nullptr); g.spriteBlasScratchMem = VK_NULL_HANDLE; }

    // DOOM-0141: sky backdrop BLAS (the vert buffer is freed in RB_Vulkan_BuildLevel
    // and RB_Vulkan_Shutdown).
    if (g.skyBlas)    { g.pfnDestroyAS(g.device, g.skyBlas, nullptr); g.skyBlas = VK_NULL_HANDLE; }
    if (g.skyBlasBuf) { vkDestroyBuffer(g.device, g.skyBlasBuf, nullptr); g.skyBlasBuf = VK_NULL_HANDLE; }
    if (g.skyBlasMem) { vkFreeMemory(g.device, g.skyBlasMem, nullptr); g.skyBlasMem = VK_NULL_HANDLE; }
    g.skyBlasAddr = 0;
    if (g.tlasBuildScratch)    { vkDestroyBuffer(g.device, g.tlasBuildScratch, nullptr); g.tlasBuildScratch = VK_NULL_HANDLE; }
    if (g.tlasBuildScratchMem) { vkFreeMemory(g.device, g.tlasBuildScratchMem, nullptr); g.tlasBuildScratchMem = VK_NULL_HANDLE; }
    DestroyHostSlots(g.sprWorldSlot);
    g.tlasInstMapped = nullptr;
    g.spriteBlasAddr = 0; g.sprWorldVertCount = 0;
    g.sprWorldVertCap = 0; g.sprBlasMaxTris = 0;   // their buffers are gone (DOOM-0411)
}

// NON-opaque geometry: the trace candidate loop alpha-tests it against palette index 0 (a cutout wall: hdHole).
// The world BLAS takes it for two-sided masked mid-walls (DOOM-0163: grates/fences are
// see-through in the ray-traced view as in the raster path, mesh.frag FLAG_MASKED), and
// the sprite BLAS for the billboards. Opaque walls/flats still confirm on the first
// candidate (one flag read), so they keep vanilla occlusion. Shadow/NEE/muzzle/
// flashlight/GI-bake rays all force gl_RayFlagsOpaqueEXT, so this reaches only the
// primary ray: masked walls still cast solid shadows (patterned shadows deferred, cf.
// DOOM-0108 for sprites). The world build and its refit must pass the same flags.
static const VkGeometryFlagsKHR kNonOpaqueGeom = 0;

// DOOM-0084: per-frame budget of emissive-sprite emitter triangles appended to the
// static set (2 per emissive sprite quad, 1 per model light). Past it (rare) a frame keeps the
// nearest and the bake the strongest, and each says so (DOOM-0842).
static const uint32_t SPR_EMIT_MAX = 2048;

// The vertex buffers RB_BuildSprites fills: ~4096 billboards, 6 verts each, DOOM-0539's
// 12000 model triangles a frame, and the triangles of its lights.
static const uint32_t kThingVertCap = 4096u * 6u + 36000u + SPR_EMIT_MAX * 3u;

// DOOM-0128: the moving BLASes' build flags. An UPDATE must pass exactly the flags
// the AS was built with, so BuildAccelerationStructures and RecordRefitAS share
// this one constant. ALLOW_UPDATE lets a moving door/lift refit it in place (build
// step 5). It is deliberately NOT compacted (DOOM-0091 did): an update needs the
// full build size, and a compacted AS may not be updated at all, so every refit
// wrote past the end of it. Compaction saved about 90 KiB on E1M2.
static const VkBuildAccelerationStructureFlagsKHR kWorldBlasFlags =
    VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR
    | VK_BUILD_ACCELERATION_STRUCTURE_ALLOW_UPDATE_BIT_KHR;

// The sprite BLAS is rebuilt every traced frame, so it favours build speed. Like the world
// BLAS, its size query (BuildAccelerationStructures) and its per-frame build
// (RecordSpriteBlasAndTlas) must pass the same flags.
static const VkBuildAccelerationStructureFlagsKHR kSpriteBlasFlags =
    VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_BUILD_BIT_KHR;

// The TLAS's instance slots: the static ones first, only those the level has, then this
// frame's sprites straight after them (g.tlasStatics).
static uint32_t TlasInstanceCap() { return (uint32_t)g.movers.size() + 3u; }   // + still world, sky, sprites

// An instance's custom index: what a hit on it is, and the triangle its BLAS starts at in that
// kind's vertex buffer. pt_common.glsl's HIT_KIND and HIT_PRIM take it apart. The field is 24
// bits wide, so the start has 22 (kMaxInstanceStart).
enum { HIT_WORLD = 0, HIT_SPRITE = 1, HIT_SKY = 2 };
static const uint32_t kMaxInstanceStart = (1u << 22) - 1u;
static uint32_t TlasIndex(uint32_t kind, uint32_t firstTri = 0) { return kind | (firstTri << 2); }

// The TLAS, shared by its level-load build and its per-frame rebuild. No ALLOW_UPDATE: it
// is fully rebuilt each traced frame (cheap: a few instances and one per moving sector), so the sprite
// instance's BLAS extents are always current.
static const VkBuildAccelerationStructureFlagsKHR kTlasFlags =
    VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR;

// A build or update of one acceleration structure over one geometry. The caller sets the
// destination (and, for an update, the source) and the scratch address.
static VkAccelerationStructureBuildGeometryInfoKHR AsBuildInfo(
    VkAccelerationStructureTypeKHR type, VkBuildAccelerationStructureFlagsKHR flags,
    VkBuildAccelerationStructureModeKHR mode, const VkAccelerationStructureGeometryKHR* geom)
{
    VkAccelerationStructureBuildGeometryInfoKHR bgi = {};
    bgi.sType         = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR;
    bgi.type          = type;
    bgi.flags         = flags;
    bgi.mode          = mode;
    bgi.geometryCount = 1;
    bgi.pGeometries   = geom;
    return bgi;
}

// The storage and scratch sizes a build of bgi needs for up to maxPrims primitives.
static VkAccelerationStructureBuildSizesInfoKHR AsBuildSizes(
    const VkAccelerationStructureBuildGeometryInfoKHR* bgi, uint32_t maxPrims)
{
    VkAccelerationStructureBuildSizesInfoKHR sizes = {};
    sizes.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR;
    g.pfnGetASBuildSizes(g.device, VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR,
                         bgi, &maxPrims, &sizes);
    return sizes;
}

// Device-local storage of `size` bytes and the acceleration structure in it. `what` is the
// message Check prints if the create fails.
static void CreateAccelStructure(VkAccelerationStructureTypeKHR type, VkDeviceSize size,
                                 VkBuffer* buf, VkDeviceMemory* mem,
                                 VkAccelerationStructureKHR* as, const char* what)
{
    CreateRtBuffer(size,
                   VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR
                   | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
                   VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, buf, mem);
    VkAccelerationStructureCreateInfoKHR asci = {};
    asci.sType  = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR;
    asci.buffer = *buf;
    asci.size   = size;
    asci.type   = type;
    Check(g.pfnCreateAS(g.device, &asci, nullptr, as), what);
}

// A build scratch buffer: `size` bytes plus room to align its address up to g.scratchAlign.
static void CreateAsScratch(VkDeviceSize size, VkBuffer* buf, VkDeviceMemory* mem)
{
    CreateRtBuffer(size + g.scratchAlign,
                   VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
                   VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, buf, mem);
}

static VkDeviceAddress AsAddress(VkAccelerationStructureKHR as)
{
    VkAccelerationStructureDeviceAddressInfoKHR adi = {};
    adi.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_DEVICE_ADDRESS_INFO_KHR;
    adi.accelerationStructure = as;
    return g.pfnGetASAddress(g.device, &adi);
}

// The host-visible vertex buffer RB_BuildSprites fills with each frame's billboards, mapped
// for the level's life and sized to kThingVertCap, and its CPU-side copy (DOOM-0100).
static void CreateSpriteVertexBuffer()
{
    g.sprWorldVertCap = kThingVertCap;
    g.sprBlasMaxTris  = g.sprWorldVertCap / 3u;
    CreateHostSlots(g.sprWorldSlot, (VkDeviceSize)g.sprWorldVertCap * sizeof(rb_vertex_t),
                    VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR,
                    "vkMapMemory(sprWorld)");
    g.sprWorldCpu.resize(g.sprWorldVertCap);
}

// A non-indexed triangle list over rb_vertex_t, whose world position sits at byte 0:
// vertexCount vertices of vbuf from firstVertex on.
static VkAccelerationStructureGeometryKHR TriangleGeometry(VkBuffer vbuf, uint32_t vertexCount,
                                                           VkGeometryFlagsKHR flags,
                                                           uint32_t firstVertex = 0)
{
    VkAccelerationStructureGeometryKHR geom = {};
    geom.sType        = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR;
    geom.geometryType = VK_GEOMETRY_TYPE_TRIANGLES_KHR;
    geom.flags        = flags;
    geom.geometry.triangles.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_TRIANGLES_DATA_KHR;
    geom.geometry.triangles.vertexFormat = VK_FORMAT_R32G32B32_SFLOAT;
    geom.geometry.triangles.vertexData.deviceAddress =
        BufferAddress(vbuf) + (VkDeviceAddress)firstVertex * sizeof(rb_vertex_t);
    geom.geometry.triangles.vertexStride = sizeof(rb_vertex_t);
    geom.geometry.triangles.maxVertex    = vertexCount - 1;
    geom.geometry.triangles.indexType    = VK_INDEX_TYPE_NONE_KHR;
    return geom;
}

// Record a build (or, for UPDATE, an in-place refit) of every moving sector's BLAS from g.vbuf
// into cb. Each gets its own part of the scratch at scratchAddr. With no cb it records nothing;
// either way it returns the scratch bytes that needs.
static VkDeviceSize RecordMoverBlases(VkCommandBuffer cb, VkBuildAccelerationStructureModeKHR mode,
                                      VkDeviceAddress scratchAddr)
{
    const bool   update = mode == VK_BUILD_ACCELERATION_STRUCTURE_MODE_UPDATE_KHR;
    const size_t n      = g.movers.size();
    // Kept between frames so a refit allocates nothing.
    static std::vector<VkAccelerationStructureGeometryKHR>              geoms;
    static std::vector<VkAccelerationStructureBuildGeometryInfoKHR>     infos;
    static std::vector<VkAccelerationStructureBuildRangeInfoKHR>        ranges;
    static std::vector<const VkAccelerationStructureBuildRangeInfoKHR*> pRanges;
    geoms.resize(n); infos.resize(n); ranges.resize(n); pRanges.resize(n);
    VkDeviceSize at = 0;
    for (size_t i = 0; i < n; i++)
    {
        const VulkanState::MoverBlas& m = g.movers[i];
        geoms[i] = TriangleGeometry(g.vbuf, m.tris * 3u, kNonOpaqueGeom, m.first * 3u);
        // kWorldBlasFlags: an update must pass the build's flags (VUID-03759).
        infos[i] = AsBuildInfo(VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR, kWorldBlasFlags, mode, &geoms[i]);
        infos[i].srcAccelerationStructure  = update ? m.as : VK_NULL_HANDLE;
        infos[i].dstAccelerationStructure  = m.as;
        infos[i].scratchData.deviceAddress = scratchAddr + at;
        ranges[i]  = {};
        ranges[i].primitiveCount = m.tris;
        pRanges[i] = &ranges[i];
        at += AlignUp(update ? m.updScratch : m.buildScratch, g.scratchAlign);
    }
    if (cb && n)
        g.pfnCmdBuildAS(cb, (uint32_t)n, infos.data(), pRanges.data());
    return at;
}

// Build the BLAS of each moving sector's triangles, the lots mesh->movers names. With none
// named, every triangle from `still` on is one lot. Returns their storage in bytes.
static VkDeviceSize BuildMoverBlases(uint32_t still, uint32_t triCount)
{
    const bool lots = still && g.levelMesh->nummovers > 0;
    const int  n    = lots ? g.levelMesh->nummovers : 1;
    VkDeviceSize bytes = 0;
    std::vector<VkDeviceSize> at, size;
    for (int i = 0; i < n; i++)
    {
        VulkanState::MoverBlas m;
        m.first = lots ? (uint32_t)g.levelMesh->movers[i] : still;
        m.tris  = (i + 1 < n ? (uint32_t)g.levelMesh->movers[i + 1] : triCount) - m.first;
        const VkAccelerationStructureGeometryKHR geom =
            TriangleGeometry(g.vbuf, m.tris * 3u, kNonOpaqueGeom, m.first * 3u);
        const VkAccelerationStructureBuildGeometryInfoKHR bgi =
            AsBuildInfo(VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR, kWorldBlasFlags,
                        VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR, &geom);
        const VkAccelerationStructureBuildSizesInfoKHR sizes = AsBuildSizes(&bgi, m.tris);
        m.buildScratch = sizes.buildScratchSize;
        m.updScratch   = sizes.updateScratchSize;
        at.push_back(bytes);
        size.push_back(sizes.accelerationStructureSize);
        bytes += AlignUp(sizes.accelerationStructureSize, 256);   // an AS's offset in its buffer (VUID-03734)
        g.movers.push_back(m);
    }
    CreateRtBuffer(bytes,
                   VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR
                   | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
                   VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, &g.moverBuf, &g.moverMem, "mover blas");
    for (int i = 0; i < n; i++)
    {
        VkAccelerationStructureCreateInfoKHR asci = {};
        asci.sType  = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR;
        asci.buffer = g.moverBuf;
        asci.offset = at[i];
        asci.size   = size[i];
        asci.type   = VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR;
        Check(g.pfnCreateAS(g.device, &asci, nullptr, &g.movers[i].as),
              "vkCreateAccelerationStructureKHR(mover)");
    }

    VkBuffer scratchBuf = VK_NULL_HANDLE; VkDeviceMemory scratchMem = VK_NULL_HANDLE;
    const auto build = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;
    CreateAsScratch(RecordMoverBlases(VK_NULL_HANDLE, build, 0), &scratchBuf, &scratchMem);
    VkCommandBuffer cb = BeginOneTime();
    RecordMoverBlases(cb, build, AlignUp(BufferAddress(scratchBuf), g.scratchAlign));
    EndOneTime(cb);   // submits + waits: the builds are complete on return
    vkDestroyBuffer(g.device, scratchBuf, nullptr);
    vkFreeMemory(g.device, scratchMem, nullptr);

    // Persistent scratch for in-place refits (build step 5), kept for the level's lifetime.
    CreateAsScratch(RecordMoverBlases(VK_NULL_HANDLE, VK_BUILD_ACCELERATION_STRUCTURE_MODE_UPDATE_KHR, 0),
                    &g.blasUpdScratch, &g.blasUpdScratchMem);
    return bytes;
}

// The TLAS's one geometry: the instance array in g.tlasInstBuf.
static VkAccelerationStructureGeometryKHR TlasInstancesGeometry()
{
    VkAccelerationStructureGeometryKHR tgeom = {};
    tgeom.sType        = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR;
    tgeom.geometryType = VK_GEOMETRY_TYPE_INSTANCES_KHR;
    tgeom.flags        = VK_GEOMETRY_OPAQUE_BIT_KHR;
    tgeom.geometry.instances.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_INSTANCES_DATA_KHR;
    tgeom.geometry.instances.arrayOfPointers    = VK_FALSE;
    tgeom.geometry.instances.data.deviceAddress = BufferAddress(g.tlasInstBuf);
    return tgeom;
}

// An identity-transform (3x4 row-major), two-sided TLAS instance.
static void SetIdentityInstance(VkAccelerationStructureInstanceKHR& inst, uint32_t customIndex,
                                uint32_t mask, VkDeviceAddress blas)
{
    inst.transform.matrix[0][0] = 1.0f;
    inst.transform.matrix[1][1] = 1.0f;
    inst.transform.matrix[2][2] = 1.0f;
    inst.instanceCustomIndex = customIndex;
    inst.mask  = mask;
    inst.flags = VK_GEOMETRY_INSTANCE_TRIANGLE_FACING_CULL_DISABLE_BIT_KHR;
    inst.accelerationStructureReference = blas;
}

// Build one BLAS over `tris` triangles now: storage, a throwaway scratch, submit and wait.
// Returns its sizes (updateScratchSize is filled only when `flags` has ALLOW_UPDATE).
static VkAccelerationStructureBuildSizesInfoKHR BuildStaticBlas(
    const VkAccelerationStructureGeometryKHR& geom, uint32_t tris,
    VkBuildAccelerationStructureFlagsKHR flags, VkBuffer* buf, VkDeviceMemory* mem,
    VkAccelerationStructureKHR* as, const char* what)
{
    VkAccelerationStructureBuildGeometryInfoKHR bgi =
        AsBuildInfo(VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR, flags,
                    VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR, &geom);
    const VkAccelerationStructureBuildSizesInfoKHR sizes = AsBuildSizes(&bgi, tris);
    CreateAccelStructure(VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR,
                         sizes.accelerationStructureSize, buf, mem, as, what);

    VkBuffer scratchBuf = VK_NULL_HANDLE; VkDeviceMemory scratchMem = VK_NULL_HANDLE;
    CreateAsScratch(sizes.buildScratchSize, &scratchBuf, &scratchMem);
    bgi.dstAccelerationStructure  = *as;
    bgi.scratchData.deviceAddress = AlignUp(BufferAddress(scratchBuf), g.scratchAlign);

    VkAccelerationStructureBuildRangeInfoKHR range = {};
    range.primitiveCount = tris;
    const VkAccelerationStructureBuildRangeInfoKHR* pRange = &range;
    VkCommandBuffer cb = BeginOneTime();
    g.pfnCmdBuildAS(cb, 1, &bgi, &pRange);
    EndOneTime(cb);   // submits + waits: the build is complete on return

    vkDestroyBuffer(g.device, scratchBuf, nullptr);
    vkFreeMemory(g.device, scratchMem, nullptr);
    return sizes;
}

// Build the world's BLASes over every level-mesh triangle, the still ones and the rest
// (DOOM-0808), and the TLAS over them (DOOM-0009 build step 2b). Runs once per level load
// after the vertex buffer is uploaded, and once more if a triangle taken as still moves; the
// mesh is a non-indexed triangle list with the world position at byte offset 0 of
// rb_vertex_t. The moving BLAS keeps its full build size, because moving-sector refits
// update it in place (kWorldBlasFlags).
void BuildAccelerationStructures()
{
    DestroyAccelerationStructures();
    if (!g.vertexCount)
        return;

    const uint32_t triCount = g.vertexCount / 3;

    // ---- BLASes: the level triangles ----
    uint32_t still = g.stillWrong || !g.levelMesh ? 0u : (uint32_t)g.levelMesh->numstill;
    if (triCount > kMaxInstanceStart)
        still = 0u;                  // a lot could start past what a custom index holds
    VkDeviceSize worldAsBytes = 0;
    if (still)
        worldAsBytes += BuildStaticBlas(
            TriangleGeometry(g.vbuf, still * 3u, kNonOpaqueGeom), still,
            VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR,
            &g.stillBlasBuf, &g.stillBlasMem, &g.stillBlas,
            "vkCreateAccelerationStructureKHR(stillBlas)").accelerationStructureSize;
    if (triCount > still)
        worldAsBytes += BuildMoverBlases(still, triCount);

    // ---- Sprite BLAS storage (DOOM-0100): a throwaway triangle-soup BLAS over
    // this frame's billboards, rebuilt each frame in RecordRtTrace. Allocate it
    // (and a persistent build scratch + the host-visible vert buffer) once here,
    // sized to the sprite cap; the per-frame rebuild reuses the storage. NON-opaque
    // geometry so palette-0 alpha-tests in the trace candidate loop. ----
    CreateSpriteVertexBuffer();

    VkAccelerationStructureGeometryKHR sgeom =
        TriangleGeometry(g.sprWorldBuf, g.sprWorldVertCap, kNonOpaqueGeom);
    const VkAccelerationStructureBuildGeometryInfoKHR sbgi =
        AsBuildInfo(VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR, kSpriteBlasFlags,
                    VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR, &sgeom);
    const VkAccelerationStructureBuildSizesInfoKHR ssizes = AsBuildSizes(&sbgi, g.sprBlasMaxTris);
    CreateAccelStructure(VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR,
                         ssizes.accelerationStructureSize, &g.spriteBlasBuf, &g.spriteBlasMem,
                         &g.spriteBlas, "vkCreateAccelerationStructureKHR(spriteBlas)");
    CreateAsScratch(ssizes.buildScratchSize, &g.spriteBlasScratch, &g.spriteBlasScratchMem);
    g.spriteBlasAddr = AsAddress(g.spriteBlas);

    // ---- Sky BLAS (DOOM-0141): a STATIC, opaque backdrop BLAS over this level's sky
    // ceilings/borders (g.skyMeshBuf, built in RB_Vulkan_BuildLevel). Its TLAS instance has
    // mask 0x04 (primary rays only) so it occludes the view like classic DOOM's sky
    // while shadow rays + the GI bake (mask 0x01) never hit it. Sky planes don't move,
    // so it's built once here — no per-frame rebuild, no refit. Skipped if the level
    // has no sky surfaces (fully enclosed map). ----
    VkDeviceSize skyAsBytes = 0;   // for the AS total below (DOOM-0411: it used to omit this)
    if (g.skyMeshVerts >= 3 && g.skyMeshBuf != VK_NULL_HANDLE)
    {
        skyAsBytes = BuildStaticBlas(   // opaque: a solid backdrop auto-commits
            TriangleGeometry(g.skyMeshBuf, g.skyMeshVerts, VK_GEOMETRY_OPAQUE_BIT_KHR),
            g.skyMeshVerts / 3u, VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR,
            &g.skyBlasBuf, &g.skyBlasMem, &g.skyBlas,
            "vkCreateAccelerationStructureKHR(skyBlas)").accelerationStructureSize;
        g.skyBlasAddr = AsAddress(g.skyBlas);
    }
    const bool skyPresent = (g.skyBlas != VK_NULL_HANDLE);

    // ---- TLAS: the world BLASes, then the static sky BLAS (DOOM-0141, mask 0x04,
    // present only when the level has sky); the per-frame sprite BLAS (mask 0x02) is
    // appended each frame in RecordSpriteBlasAndTlas. Built here with the static
    // instance(s), then rebuilt every traced frame. ----
    CreateRtBuffer(sizeof(VkAccelerationStructureInstanceKHR) * TlasInstanceCap(),
                   VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR
                   | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
                   VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                   &g.tlasInstBuf, &g.tlasInstMem);
    Check(vkMapMemory(g.device, g.tlasInstMem, 0, VK_WHOLE_SIZE, 0, &g.tlasInstMapped), "vkMapMemory(tlasInst)");
    VkAccelerationStructureInstanceKHR* insts = (VkAccelerationStructureInstanceKHR*)g.tlasInstMapped;
    std::memset(insts, 0, sizeof(VkAccelerationStructureInstanceKHR) * TlasInstanceCap());
    // world: primary + shadow/NEE rays
    if (g.stillBlas)
        SetIdentityInstance(insts[g.tlasStatics++], TlasIndex(HIT_WORLD), 0x01, AsAddress(g.stillBlas));
    for (const VulkanState::MoverBlas& m : g.movers)
        SetIdentityInstance(insts[g.tlasStatics++], TlasIndex(HIT_WORLD, m.first), 0x01, AsAddress(m.as));
    // DOOM-0141: the static sky backdrop (mask 0x04 -> primary rays only;
    // HIT_SKY -> the megakernel shades it as sky). Set once; never per-frame.
    if (skyPresent)
        SetIdentityInstance(insts[g.tlasStatics++], TlasIndex(HIT_SKY), 0x04, g.skyBlasAddr);
    // The sprite slot is left zeroed until a frame fills it.

    VkAccelerationStructureGeometryKHR tgeom = TlasInstancesGeometry();

    VkAccelerationStructureBuildGeometryInfoKHR tbgi =
        AsBuildInfo(VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR, kTlasFlags,
                    VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR, &tgeom);
    const VkAccelerationStructureBuildSizesInfoKHR tsizes = AsBuildSizes(&tbgi, TlasInstanceCap());
    CreateAccelStructure(VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR,
                         tsizes.accelerationStructureSize, &g.tlasBuf, &g.tlasMem, &g.tlas,
                         "vkCreateAccelerationStructureKHR(tlas)");

    // Persistent TLAS build scratch (sized for the max instance count), reused by
    // the per-frame rebuild so a traced frame allocates nothing.
    CreateAsScratch(tsizes.buildScratchSize, &g.tlasBuildScratch, &g.tlasBuildScratchMem);

    tbgi.dstAccelerationStructure  = g.tlas;
    tbgi.scratchData.deviceAddress = AlignUp(BufferAddress(g.tlasBuildScratch), g.scratchAlign);

    VkAccelerationStructureBuildRangeInfoKHR trange = {};
    trange.primitiveCount = g.tlasStatics;   // world [+ sky] at level-load
    const VkAccelerationStructureBuildRangeInfoKHR* pTrange = &trange;

    VkCommandBuffer cb = BeginOneTime();
    g.pfnCmdBuildAS(cb, 1, &tbgi, &pTrange);
    EndOneTime(cb);
    g.blasDirty = false;        // freshly built from the current heights

    printf("RB_Vulkan: built BLAS (%u still + %u moving tris in %zu sectors, %.1f KiB) + sky BLAS (%u tris) + TLAS (%u-instance cap, world%s live); AS %.1f KiB.\n",
           still, triCount - still, g.movers.size(),
           (double)worldAsBytes / 1024.0,
           g.skyMeshVerts / 3u,
           TlasInstanceCap(),
           skyPresent ? "+sky" : "",
           (double)(worldAsBytes + tsizes.accelerationStructureSize
                    + ssizes.accelerationStructureSize + skyAsBytes) / 1024.0);
    fflush(stdout);

    // The path-tracer compute descriptor binds this TLAS; re-point it now that
    // the per-level TLAS exists (the storage image half is written at init /
    // swapchain rebuild). No-op until the compute pipeline is up.
    UpdateRtComputeDescriptor();
}

// Refit the moving BLASes in place from the just-patched vertex buffer (DOOM-0009
// build step 5). Called when RB_UpdateMeshHeights reports a moving door/lift, so
// the traced geometry (and its shadows) track the live world instead of the
// build-time snapshot. An in-place UPDATE re-reads the same vertex buffer and reuses
// the existing AS storage — far cheaper than a rebuild, and the persistent update
// scratch means it allocates nothing. It covers only the triangles that can move
// (DOOM-0808). Its first use prints one line with their count, not a time: the update is
// recorded into the frame's command buffer, so it has no CPU-side cost to print. The TLAS
// itself is rebuilt unconditionally each traced frame (for the sprite instance, DOOM-0100),
// so it picks up the refit BLAS extents there — no TLAS refit needed here.
// DOOM-0131: it records into the caller's command buffer (RecordRtTrace passes g.cmd,
// ahead of the TLAS rebuild) and submits nothing, so a door or lift frame does not
// stall the GPU mid-frame.
void RecordRefitAS(VkCommandBuffer cb)
{
    if (g.movers.empty() || g.tlas == VK_NULL_HANDLE || !g.vertexCount)
        return;

    RecordMoverBlases(cb, VK_BUILD_ACCELERATION_STRUCTURE_MODE_UPDATE_KHR,
                      AlignUp(BufferAddress(g.blasUpdScratch), g.scratchAlign));

    if (!g.refitAnnounced)
    {
        g.refitAnnounced = true;
        printf("RB_Vulkan: moving-sector world-BLAS refit active (%u tris, in-place update).\n",
               g.vertexCount / 3 - g.movers[0].first);
        fflush(stdout);
    }
}

// DOOM-0100: record this frame's sprite BLAS rebuild + TLAS rebuild into g.cmd,
// before the trace dispatch. The host has already filled g.sprWorldBuf (the
// billboards) and set g.sprWorldVertCount this frame. When sprites are present we
// (re)build the throwaway sprite BLAS over them and add it to the TLAS in the slot
// after the static instances (mask 0x02); otherwise the TLAS is rebuilt with the
// static instances only. A
// barrier orders each AS write before its reader (TLAS reads the BLAS extents; the
// compute trace reads the TLAS). Returns nothing: no caller needed the instance
// count it used to return (DOOM-0411).
void RecordSpriteBlasAndTlas()
{
    const uint32_t sprTris = g.sprWorldVertCount / 3u;
    const bool haveSpr = sprTris > 0u && g.spriteBlas != VK_NULL_HANDLE
                       && g.tlasBuildScratch != VK_NULL_HANDLE;

    auto asBarrier = [&]() {
        VkMemoryBarrier mb = {};
        mb.sType         = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
        mb.srcAccessMask = VK_ACCESS_ACCELERATION_STRUCTURE_WRITE_BIT_KHR;
        mb.dstAccessMask = VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR
                         | VK_ACCESS_ACCELERATION_STRUCTURE_WRITE_BIT_KHR;
        vkCmdPipelineBarrier(g.cmd, VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR,
                             VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR, 0,
                             1, &mb, 0, nullptr, 0, nullptr);
    };

    VkAccelerationStructureInstanceKHR* insts =
        (VkAccelerationStructureInstanceKHR*)g.tlasInstMapped;

    // DOOM-0141: the per-frame sprite instance lands right after the static ones. Their
    // slots are filled once in BuildAccelerationStructures and persist in the mapped
    // buffer, so the rebuild here only touches the sprite slot.
    const uint32_t base = g.tlasStatics;

    if (haveSpr)
    {
        // Sprite BLAS rebuild over this frame's billboards (non-opaque triangles).
        VkAccelerationStructureGeometryKHR sgeom =
            TriangleGeometry(g.sprWorldBuf, g.sprWorldVertCount, kNonOpaqueGeom);

        VkAccelerationStructureBuildGeometryInfoKHR sbgi =
            AsBuildInfo(VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR, kSpriteBlasFlags,
                        VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR, &sgeom);
        sbgi.dstAccelerationStructure  = g.spriteBlas;
        sbgi.scratchData.deviceAddress = AlignUp(BufferAddress(g.spriteBlasScratch), g.scratchAlign);

        VkAccelerationStructureBuildRangeInfoKHR srange = {};
        srange.primitiveCount = sprTris;
        const VkAccelerationStructureBuildRangeInfoKHR* pSr = &srange;
        g.pfnCmdBuildAS(g.cmd, 1, &sbgi, &pSr);
        asBarrier();   // TLAS rebuild below reads the sprite BLAS extents

        // HIT_SPRITE tells the megakernel "this hit is a sprite"; mask 0x02 is primary
        // rays only (shadow/NEE cull to 0x01).
        SetIdentityInstance(insts[base], TlasIndex(HIT_SPRITE), 0x02, g.spriteBlasAddr);
    }
    else
    {
        insts[base].mask = 0u;                      // no sprites this frame
    }

    const uint32_t instCount = haveSpr ? (base + 1u) : base;

    VkAccelerationStructureGeometryKHR tgeom = TlasInstancesGeometry();

    VkAccelerationStructureBuildGeometryInfoKHR tbgi =
        AsBuildInfo(VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR, kTlasFlags,
                    VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR, &tgeom);
    tbgi.dstAccelerationStructure  = g.tlas;
    tbgi.scratchData.deviceAddress = AlignUp(BufferAddress(g.tlasBuildScratch), g.scratchAlign);

    VkAccelerationStructureBuildRangeInfoKHR trange = {};
    trange.primitiveCount = instCount;
    const VkAccelerationStructureBuildRangeInfoKHR* pTr = &trange;
    g.pfnCmdBuildAS(g.cmd, 1, &tbgi, &pTr);

    // The compute trace reads the TLAS; order the build before it.
    VkMemoryBarrier toTrace = {};
    toTrace.sType         = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
    toTrace.srcAccessMask = VK_ACCESS_ACCELERATION_STRUCTURE_WRITE_BIT_KHR;
    toTrace.dstAccessMask = VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR | VK_ACCESS_SHADER_READ_BIT;
    vkCmdPipelineBarrier(g.cmd, VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR,
                         VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0,
                         1, &toTrace, 0, nullptr, 0, nullptr);
}

// ---------------------------------------------------------------------------
// Compute-pass builders (DOOM-0441): the steps every compute pass below repeats
// ---------------------------------------------------------------------------

// Check() with a "<call>(<pass>)" label, formatted only on failure.
static void CheckPass(VkResult r, const char* call, const char* pass)
{
    if (r == VK_SUCCESS)
        return;
    char what[96];
    std::snprintf(what, sizeof(what), "%s(%s)", call, pass);
    Fail(what, r);
}

// A set layout from `binds`, a pool sized FROM those bindings (each type's
// descriptors times the number of sets, so no pass derives its pool by hand), and
// one set per entry of `sets`.
static void CreatePassDescriptorSets(const VkDescriptorSetLayoutBinding* binds, uint32_t n,
                              const char* pass, VkDescriptorSetLayout* layout,
                              VkDescriptorPool* pool,
                              std::initializer_list<VkDescriptorSet*> sets)
{
    VkDescriptorSetLayoutCreateInfo dlci = {};
    dlci.sType        = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    dlci.bindingCount = n;
    dlci.pBindings    = binds;
    CheckPass(vkCreateDescriptorSetLayout(g.device, &dlci, nullptr, layout),
              "vkCreateDescriptorSetLayout", pass);

    const uint32_t nSets = (uint32_t)sets.size();
    std::vector<VkDescriptorPoolSize> sizes;
    for (uint32_t i = 0; i < n; i++) {
        auto it = std::find_if(sizes.begin(), sizes.end(), [&](const VkDescriptorPoolSize& s)
                               { return s.type == binds[i].descriptorType; });
        if (it == sizes.end())
            it = sizes.insert(sizes.end(), VkDescriptorPoolSize{ binds[i].descriptorType, 0 });
        it->descriptorCount += binds[i].descriptorCount * nSets;
    }
    VkDescriptorPoolCreateInfo pci = {};
    pci.sType         = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    pci.maxSets       = nSets;
    pci.poolSizeCount = (uint32_t)sizes.size();
    pci.pPoolSizes    = sizes.data();
    CheckPass(vkCreateDescriptorPool(g.device, &pci, nullptr, pool), "vkCreateDescriptorPool", pass);

    VkDescriptorSetAllocateInfo dai = {};
    dai.sType              = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    dai.descriptorPool     = *pool;
    dai.descriptorSetCount = 1;
    dai.pSetLayouts        = layout;
    for (VkDescriptorSet* s : sets)
        CheckPass(vkAllocateDescriptorSets(g.device, &dai, s), "vkAllocateDescriptorSets", pass);
}

// A compute pipeline layout: `nSets` set layouts plus one push range of `pushBytes`.
static void CreateComputeLayout(const VkDescriptorSetLayout* setLayouts, uint32_t nSets,
                                uint32_t pushBytes, const char* pass, VkPipelineLayout* out)
{
    VkPushConstantRange pcr = {};
    pcr.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
    pcr.offset     = 0;
    pcr.size       = pushBytes;
    VkPipelineLayoutCreateInfo plci = {};
    plci.sType                  = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    plci.setLayoutCount         = nSets;
    plci.pSetLayouts            = setLayouts;
    plci.pushConstantRangeCount = 1;
    plci.pPushConstantRanges    = &pcr;
    CheckPass(vkCreatePipelineLayout(g.device, &plci, nullptr, out), "vkCreatePipelineLayout", pass);
}

// A compute pipeline from a module the caller keeps (the megakernel's variants).
static void CreateComputePipe(VkShaderModule cs, VkPipelineLayout layout,
                              const VkSpecializationInfo* si, const char* pass, VkPipeline* out,
                              VkPipelineCreateFlags flags = 0)
{
    VkComputePipelineCreateInfo cpci = {};
    cpci.sType                     = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
    cpci.flags                     = flags;
    cpci.stage.sType               = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    cpci.stage.stage               = VK_SHADER_STAGE_COMPUTE_BIT;
    cpci.stage.module              = cs;
    cpci.stage.pName               = "main";
    cpci.stage.pSpecializationInfo = si;
    cpci.layout                    = layout;
    CheckPass(vkCreateComputePipelines(g.device, VK_NULL_HANDLE, 1, &cpci, nullptr, out),
              "vkCreateComputePipelines", pass);
}

// A compute pipeline from SPIR-V; the module lives only as long as the build.
static void CreateComputePipe(const unsigned char* code, unsigned len, VkPipelineLayout layout,
                              const char* pass, VkPipeline* out, VkPipelineCreateFlags flags = 0)
{
    VkShaderModule cs = MakeShader(code, len);
    CreateComputePipe(cs, layout, nullptr, pass, out, flags);
    vkDestroyShaderModule(g.device, cs, nullptr);
}

// ---------------------------------------------------------------------------
// Path-tracer compute pass (DOOM-0009 build step 2c)
// ---------------------------------------------------------------------------

// DOOM-0129: build (and cache) the megakernel pipeline variant for one mode.
// `mode` is pathtrace.comp's spec-constant 0, so the driver folds the other modes'
// branches to `if (false)` and dead-strips them — fewer VGPRs, higher RDNA2
// occupancy, pixel-identical output.
static VkPipeline BuildRtPipeline(uint32_t mode)
{
    if (g.rtPipeline[mode] != VK_NULL_HANDLE)
        return g.rtPipeline[mode];

    const uint32_t modeVal = mode;
    VkSpecializationMapEntry me = { 0u, 0u, sizeof(uint32_t) }; // constant_id 0
    VkSpecializationInfo     si = {};
    si.mapEntryCount = 1;
    si.pMapEntries   = &me;
    si.dataSize      = sizeof(modeVal);
    si.pData         = &modeVal;

    CreateComputePipe(g.rtModule, g.rtPipeLayout, &si, "rt", &g.rtPipeline[mode]);
    return g.rtPipeline[mode];
}

static VkPipeline RtPipelineForMode(uint32_t mode)
{
    if (mode >= kRtFogMode) mode = 6u;         // clamp to the play path defensively
    return BuildRtPipeline(mode);
}

static void CreateHdSetLayout();   // DOOM-0042: the HD set's layout, in the shadow, raster and RT pipeline layouts
static void InitHdDefault();       // DOOM-0042: seed an all-paletted set 3 at atlas time
static void FlagGlowMaterials(rb_matctrl_t* table, int N);   // DOOM-0659/0660
static void FlagLiquidFlats(rb_matctrl_t* table, int N);     // DOOM-0183 L1, DOOM-0661
// Starts up to `extra` threads running work. When the system refuses one, the caller goes
// on with those it got, and its own: an exception here would end the game (DOOM-0842).
template <class F> static void AddThreads(std::vector<std::thread>& pool, unsigned extra, const F& work)
{
    try {
        for (unsigned t = 0; t < extra; t++)
            pool.emplace_back(std::cref(work));
    } catch (const std::system_error&) {
    }
}

// DOOM-0170 perf: monotonic wall clock in milliseconds for the CPU-side frame
// profiler. steady_clock is immune to NTP/settimeofday jumps, unlike wall-time.
// Defined up here rather than beside the profiler because DOOM-0011 L1d's seep fill,
// which runs at level load, times itself against the same clock.
static inline double CpuNowMs()
{
    using namespace std::chrono;
    return duration<double, std::milli>(steady_clock::now().time_since_epoch()).count();
}

// The RT megakernel's push-constant range: the pipeline layout's size and the
// RtPushConstants struct RecordRtTrace fills must be the same number (DOOM-0669).
// (kRtPushBytes, the range's size, is up beside DeviceHasRT, which asks for it.)

// The megakernel's push block, member for member pathtrace.comp's PC. RecordRtTrace fills
// it (FillRtPushConstants); RB_RtVerify fills and pushes only its first kRtVerifyPushBytes.
struct RtPushConstants {
    float    camPos[4];
    float    camDir[4];
    float    camRight[4];   // w = tan(hFov/2)
    float    camUp[4];      // w = tan(vFov/2)
    uint32_t misc[4];       // mode, width, height, numWall (flat-id offset)
    uint32_t misc2[4];      // emitterCount, probeCount, muzzle-flash(z), flashlight(w)
    // misc3..misc7: each lane is listed in docs/standards/renderer.md's push-constant table.
    uint32_t misc3[4];      // x = seed base, w = SVGF parity
                           // y/z = spp/estimator in mode 5, packed new-view columns/strip spp in mode 6
    uint32_t misc4[4];      // x = sprite material base, y = omniStart, z = g.rejectSectors (0 = cull off), w = sky texnum
    uint32_t misc5[4];      // x = grime id, y = de-tile quality, z = dirt id, w = filth on
    uint64_t vertsAddr;
    uint64_t emitAddr;      // step-3b emitter list (0 if none)
    uint64_t matEmisAddr;   // per-material Le table
    uint64_t probeAddr;     // step-4 GI probe cache (0 if none)
    uint64_t triSsAddr;     // per-triangle subsector id (0 if none)
    uint64_t spriteVertsAddr; // DOOM-0100: per-frame billboard verts (0 if none)
    uint64_t subSecAddr;      // DOOM-0119: subsector -> sector (0 if cull off)
    uint64_t emitSecAddr;     // DOOM-0119: per-emitter sector (0 if cull off)
    uint64_t rejectAddr;      // DOOM-0119: REJECT bitmatrix words (0 if cull off)
    // DOOM-0183: ripple time + wet toggle. std430 aligns a uvec4 to 16 bytes, so the
    // shader places misc6 at offset 224 (padded from the 216-byte tail) — mirror that
    // pad here or the GLSL block and this struct disagree (INV-6). Appended AFTER the
    // 184-byte -rtverify prefix, so verify is unaffected; stays within the 256-byte limit.
    // DOOM-0011: the outdoor fog layer's base altitude (bit-cast float, world units,
    // from RB_BuildLevelMesh). It lives in the FIRST of the two pad words the misc6
    // alignment already forced, so it adds no bytes and -rtverify's 184-byte prefix is
    // untouched.
    uint32_t fogFloorZ;
    // DOOM-0300: this level's wisp drift heading (bit-cast float, radians, from
    // RB_BuildLevelMesh). Takes the SECOND of those two pad words -- misc6 is full --
    // so it adds no bytes and the 184-byte -rtverify prefix is untouched.
    uint32_t wispAngle;       // (with fogFloorZ, pads rejectAddr's 216 tail to 224)
    uint32_t misc6[4];        // x = EffectsSeconds() (float bits); y = the kRt...Bit switches;
                              // z = fog strength (rb_fog 0..3, DOOM-0011); w = hell-haze (L4)
    uint32_t misc7[4];        // DOOM-0273: x = surface detail (SurfaceDetailLane); y = the
                              // DOOM-0103 specular setting (SpecularLane); z = surface-map base
                              // (RB_MaterialCount()); w = HD mip bias, BIT-CAST float
                              // (DOOM-0598). 256 bytes, the device limit.
};
static_assert(sizeof(RtPushConstants) == kRtPushBytes, "RT push-constant layout must match the shader and the pipeline's range");
static_assert(offsetof(RtPushConstants, misc7) == 240, "misc7 follows misc6, as in pathtrace.comp");

// -rtverify's mode 5 reads the members up to triSsAddr and no further, so RB_RtVerify
// pushes that prefix alone. Members added after it leave -rtverify unaffected.
static constexpr uint32_t kRtVerifyPushBytes = (uint32_t)offsetof(RtPushConstants, spriteVertsAddr);
static_assert(kRtVerifyPushBytes == 184, "-rtverify's prefix ends after triSsAddr");

// One image's layout change: its first `levels` mips, one layer. Every barrier of the kind is
// built here, but for the swapchain pair in RecordFinalBlit and RecordMipChain's per-level
// ones. Use it where one vkCmdPipelineBarrier moves several images; TransitionImage moves one.
static VkImageMemoryBarrier ImageBarrier(VkImage image, VkImageLayout oldLayout, VkImageLayout newLayout,
                                         VkAccessFlags srcAccess, VkAccessFlags dstAccess,
                                         VkImageAspectFlags aspect = VK_IMAGE_ASPECT_COLOR_BIT,
                                         uint32_t levels = 1)
{
    VkImageMemoryBarrier b = {};
    b.sType               = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    b.srcAccessMask       = srcAccess;
    b.dstAccessMask       = dstAccess;
    b.oldLayout           = oldLayout;
    b.newLayout           = newLayout;
    b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image               = image;
    b.subresourceRange    = { aspect, 0, levels, 0, 1 };
    return b;
}

// Record one image's layout change into cb. The first stage is always the caller's to give:
// TOP_OF_PIPE waits for nothing, which is wrong where something earlier must finish first.
static void TransitionImage(VkCommandBuffer cb, VkImage image,
                            VkImageLayout oldLayout, VkImageLayout newLayout,
                            VkPipelineStageFlags srcStages, VkAccessFlags srcAccess,
                            VkPipelineStageFlags dstStages, VkAccessFlags dstAccess,
                            VkImageAspectFlags aspect = VK_IMAGE_ASPECT_COLOR_BIT)
{
    const VkImageMemoryBarrier b = ImageBarrier(image, oldLayout, newLayout, srcAccess, dstAccess, aspect);
    vkCmdPipelineBarrier(cb, srcStages, dstStages, 0, 0, nullptr, 0, nullptr, 1, &b);
}

// Move colour images (one mip, one layer) from UNDEFINED to GENERAL, discarding what
// they held, recorded into cb. dstAccess and dstStages name what touches
// them first, which is why the sites differ: a clear (TRANSFER_WRITE) where the caller
// clears them next, the shader's reads and writes where it may read before writing, or its
// writes alone where every texel is written before anything reads it.
template <size_t N>
static void ParkInGeneral(VkCommandBuffer cb, const VkImage (&images)[N],
                          VkAccessFlags dstAccess, VkPipelineStageFlags dstStages)
{
    VkImageMemoryBarrier toGen[N];
    for (size_t i = 0; i < N; i++)
        toGen[i] = ImageBarrier(images[i], VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL, 0, dstAccess);
    vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, dstStages,
                         0, 0, nullptr, 0, nullptr, (uint32_t)N, toGen);
}

static void ParkInGeneral(VkCommandBuffer cb, VkImage image,
                          VkAccessFlags dstAccess, VkPipelineStageFlags dstStages)
{
    const VkImage one[1] = { image };
    ParkInGeneral(cb, one, dstAccess, dstStages);
}

// INV-6 verify accumulator (build step 4d): a fixed-size rgba32f storage image
// (compute binding 2) + a host-visible readback buffer. Created once; mode 5
// (RB_RtVerify) sums radiance into it and copies it here for the CPU rel-MSE
// check. binding 2 is statically referenced by the shader, so it must hold a
// valid view even for the display dispatches that never touch it — written now.
static void CreateVerifyAccumulator()
{
    CreateImage({ kVerifyW, kVerifyH, 1 }, VK_FORMAT_R32G32B32A32_SFLOAT,
                VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT
                | VK_IMAGE_USAGE_TRANSFER_DST_BIT,   // DST for the clear
                VK_IMAGE_ASPECT_COLOR_BIT, "accum", &g.rtAccum, &g.rtAccumMem, &g.rtAccumView);

    // Park it in GENERAL once. The descriptor (binding 2) advertises GENERAL and the
    // shader statically references it, so even the display dispatches that never read
    // it expect the layout to match — transition now, then it stays GENERAL for life.
    {
        VkCommandBuffer cb = BeginOneTime();
        ParkInGeneral(cb, g.rtAccum, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT,
                      VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);
        EndOneTime(cb);
    }

    CreateRtBuffer((VkDeviceSize)kVerifyW * kVerifyH * 4 * sizeof(float),
                   VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                   VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                   &g.rtReadback, &g.rtReadbackMem);

    VkDescriptorImageInfo accInfo = {};
    accInfo.imageView   = g.rtAccumView;
    accInfo.imageLayout = VK_IMAGE_LAYOUT_GENERAL;
    VkWriteDescriptorSet accWrite = {};
    accWrite.sType           = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    accWrite.dstSet          = g.rtDs;
    accWrite.dstBinding      = 2;
    accWrite.descriptorCount = 1;
    accWrite.descriptorType  = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
    accWrite.pImageInfo      = &accInfo;
    vkUpdateDescriptorSets(g.device, 1, &accWrite, 0, nullptr);
}

// Build the once-per-run compute pipeline: four descriptor sets (listed below), a
// kRtPushBytes push-constant range, and the pathtrace.comp megakernel. RT-only;
// never called without it.

void CreateRtComputePipeline()
{
    VkDescriptorSetLayoutBinding binds[9] = {};
    binds[0].binding         = 0;   // TLAS
    binds[0].descriptorType  = VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR;
    binds[0].descriptorCount = 1;
    binds[0].stageFlags      = VK_SHADER_STAGE_COMPUTE_BIT;
    binds[1].binding         = 1;   // output storage image (display modes 1-4)
    binds[1].descriptorType  = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
    binds[1].descriptorCount = 1;
    binds[1].stageFlags      = VK_SHADER_STAGE_COMPUTE_BIT;
    binds[2].binding         = 2;   // rgba32f verify accumulator (mode 5; step 4d)
    binds[2].descriptorType  = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
    binds[2].descriptorCount = 1;
    binds[2].stageFlags      = VK_SHADER_STAGE_COMPUTE_BIT;
    // DOOM-0011 L1c. Binding 3 was reserved for this when L1d took 4 and 5, so neither
    // task had to renumber the other.
    binds[3].binding         = 3;   // fog wisp noise volume (64^3 R8, 3-D)
    binds[3].descriptorType  = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    binds[3].descriptorCount = 1;
    binds[3].stageFlags      = VK_SHADER_STAGE_COMPUTE_BIT;
    // DOOM-0011 L1d.
    binds[4].binding         = 4;   // seep field (RGBA16F: distance to outdoor air + sky mask
                                    //             + DOOM-0289's sun-clearance interval)
    binds[4].descriptorType  = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    binds[4].descriptorCount = 1;
    binds[4].stageFlags      = VK_SHADER_STAGE_COMPUTE_BIT;
    binds[5].binding         = 5;   // its world->texel transform
    binds[5].descriptorType  = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    binds[5].descriptorCount = 1;
    binds[5].stageFlags      = VK_SHADER_STAGE_COMPUTE_BIT;
    // DOOM-0011 L3. A storage buffer rather than a seventh channel on the seep image:
    // torch POSITIONS must not be interpolated (blending two cells' lights would place a
    // light where there is none), and the field's four half-float channels are full
    // anyway. It rides the seep grid's cells, so binding 5's transform serves both.
    binds[6].binding         = 6;   // per-cell torch list (2 vec4 per light)
    binds[6].descriptorType  = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    binds[6].descriptorCount = 1;
    binds[6].stageFlags      = VK_SHADER_STAGE_COMPUTE_BIT;
    binds[7].binding         = 7;   // DOOM-0651: outdoor air each seep cell can see (R16F)
    binds[7].descriptorType  = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    binds[7].descriptorCount = 1;
    binds[7].stageFlags      = VK_SHADER_STAGE_COMPUTE_BIT;
    binds[8].binding         = 8;   // DOOM-0316: the mist over liquids (RGBA16F)
    binds[8].descriptorType  = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    binds[8].descriptorCount = 1;
    binds[8].stageFlags      = VK_SHADER_STAGE_COMPUTE_BIT;

    CreatePassDescriptorSets(binds, 9, "rt", &g.rtDsLayout, &g.rtDsPool, { &g.rtDs });

    // Push constant: RtPushConstants (declared with kRtPushBytes, which its size is
    // static_asserted against — a short range silently drops the trailing fields).
    // RB_RtVerify's smaller push is a valid PREFIX of it. AT the 256-byte device limit.
    // Four sets: 0 = RT (TLAS + output image), 1 = the raster materials set
    // (g.dsLayout: PLAYPAL LUT + bindless material array), reused verbatim so the
    // textured trace (step 3a) decodes surfaces with no parallel material path,
    // 2 = the SVGF denoiser G-buffer (step 6; mode 6 writes its feed half). The
    // megakernel statically references set 2 (mode 6), so EVERY dispatch of this
    // pipeline must bind every set — RecordRtTrace + RB_RtVerify both do.
    // g.dsLayout + g.svgfDsLayout are created before this (Init order).
    // DOOM-0042: set 3 = the HD PBR material set (control SSBO + bindless RGBA8 array).
    VkDescriptorSetLayout setLayouts[4] = { g.rtDsLayout, g.dsLayout, g.svgfDsLayout, g.hdSetLayout };
    CreateComputeLayout(setLayouts, 4, kRtPushBytes, "rt", &g.rtPipeLayout);

    // DOOM-0316: pre-build the play view and its fog pass to avoid a compile hitch
    // on the first traced frame. Keep the module for the diagnostic modes (1-5).
    g.rtModule = MakeShader(pathtrace_comp_spv, pathtrace_comp_spv_len);
    BuildRtPipeline(6u);
    BuildRtPipeline(kRtFogMode);
    BuildRtPipeline(kRtFogMistMode);

    CreateVerifyAccumulator();
}

// Build the once-per-run GI bake pipeline (DOOM-0009 build step 4b-ii). Like the
// megakernel but its set 0 holds the TLAS alone (the bake writes the probe SSBO by
// address, not an image); set 1 reuses the raster materials set. The dispatch runs
// at each level load (RunGiBake), so the descriptor's TLAS half is (re)written
// there. RT-only; CreateRtComputePipeline (which makes g.dsLayout's sibling) and
// CreateDescriptors run before this.
void CreateBakePipeline()
{
    VkDescriptorSetLayoutBinding tlasBind = {};
    tlasBind.binding         = 0;   // TLAS
    tlasBind.descriptorType  = VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR;
    tlasBind.descriptorCount = 1;
    tlasBind.stageFlags      = VK_SHADER_STAGE_COMPUTE_BIT;

    CreatePassDescriptorSets(&tlasBind, 1, "bake", &g.bakeDsLayout, &g.bakeDsPool, { &g.bakeDs });

    // Push constant: uvec4 (probeCount/numWall/emitterCount/giEnabled) + 8 uint64
    // buffer addresses (verts, emit, matEmis, probes, prevProbes, direct, + DOOM-0119
    // emitSec/reject — always 0 here, but the shared shadeSurface references them so
    // the range must cover them) + DOOM-0658's two vec4s for the sky spot + DOOM-0642's
    // uvec4 (omniStart) = 128 bytes, the most every device must allow.
    VkDescriptorSetLayout setLayouts[2] = { g.bakeDsLayout, g.dsLayout };
    CreateComputeLayout(setLayouts, 2, sizeof(BakePush), "bake", &g.bakePipeLayout);
    CreateComputePipe(bake_comp_spv, bake_comp_spv_len, g.bakePipeLayout, "bake", &g.bakePipeline,
                      VK_PIPELINE_CREATE_DISPATCH_BASE_BIT);   // RunGiBake dispatches it in slices
}

// SVGF descriptor-set layout (DOOM-0009 build step 6). Created BEFORE the
// path-trace pipeline (whose layout references it as set 2). One set shared by the
// megakernel's mode-6 feed and all three denoiser passes: storage-image bindings
// only, the ping-pong targets as 2-element arrays the shaders index by parity.
// Descriptors per SVGF binding, by binding number: gpos,gnorm,albedo,illum,hcol,hmom,
// atrous,out,motion,fog,spec,hspec,satrous (binding 8 = 6-d MV; 9 = DOOM-0011 L1 half-res
// fog target; 10 and 11 = DOOM-0103's specular channel and its history, each added without
// disturbing the bindings before it; 12 = DOOM-0565's specular a-trous ping-pong). The
// layout and WriteSvgfSet both read it, so a new binding is added here and to
// WriteSvgfSet's view list, whose length is checked against the total.
constexpr uint32_t kSvgfBindingCounts[] = { 2, 2, 1, 1, 2, 2, 2, 1, 1, 1, 1, 2, 2 };
constexpr uint32_t kSvgfBindings = sizeof kSvgfBindingCounts / sizeof kSvgfBindingCounts[0];
constexpr uint32_t SvgfDescriptorTotal()
{
    uint32_t n = 0;
    for (uint32_t c : kSvgfBindingCounts) n += c;
    return n;
}

void CreateSvgfDescriptorLayout()
{
    VkDescriptorSetLayoutBinding b[kSvgfBindings] = {};
    for (uint32_t i = 0; i < kSvgfBindings; i++) {
        b[i].binding         = i;
        b[i].descriptorType  = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
        b[i].descriptorCount = kSvgfBindingCounts[i];
        b[i].stageFlags      = VK_SHADER_STAGE_COMPUTE_BIT;
    }
    // Three sets from this layout: svgfDs (the denoiser chain), labelTaauDs (the
    // label-on-upscaled-output variant, binding 7 retargeted in WriteTaauDescriptor) and
    // DOOM-0345 R1's svgfSplitDs (binding 7 retargeted at rtHdrImage for the -DBLOOM_SPLIT
    // composite; written in WriteSvgfDescriptor alongside svgfDs).
    CreatePassDescriptorSets(b, kSvgfBindings, "svgf", &g.svgfDsLayout, &g.svgfDsPool,
                      { &g.svgfDs, &g.labelTaauDs, &g.svgfSplitDs });
}

// The three SVGF compute pipelines (temporal accumulation, edge-aware a-trous,
// composite), sharing one pipeline layout: set 0 = svgfDsLayout + an SvgfPC push
// range. Created after the descriptor layout.
void CreateSvgfPipelines()
{
    CreateComputeLayout(&g.svgfDsLayout, 1, sizeof(SvgfPC), "svgf", &g.svgfPipeLayout);

    // DOOM-0345 R1: the fourth entry is the SAME composite source built with
    // -DBLOOM_SPLIT. Same pipeline layout and same push block — only the surface store and
    // binding 7's format qualifier differ — so it binds interchangeably with the third.
    // DOOM-0678: the fifth is svgf_atrous.comp built with -DATROUS_TILE, for the narrow
    // hole steps (RecordRtTrace).
    struct { const unsigned char* code; unsigned len; VkPipeline* out; } passes[5] = {
        { svgf_temporal_comp_spv,  svgf_temporal_comp_spv_len,  &g.svgfTemporal  },
        { svgf_atrous_comp_spv,    svgf_atrous_comp_spv_len,    &g.svgfAtrous    },
        { svgf_composite_comp_spv, svgf_composite_comp_spv_len, &g.svgfComposite },
        { svgf_composite_split_comp_spv, svgf_composite_split_comp_spv_len, &g.svgfCompositeSplit },
        { svgf_atrous_tile_comp_spv, svgf_atrous_tile_comp_spv_len, &g.svgfAtrousTile },
    };
    for (auto& p : passes)
        CreateComputePipe(p.code, p.len, g.svgfPipeLayout, "svgf", p.out);
}

// DOOM-0345 R1 (§4.4/§5) — rt_tonemap.comp's pipeline. Three bindings: b0 = rtHdrImage
// (storage, imageLoad), b1 = rtImage (storage, imageStore), b2 = the blurred bloom
// (bloomImage[2]) as a combined image sampler through the composite's linear+clamp sampler,
// so a quarter-res halo upscales smoothly — the same fetch the raster combine makes.
// Created once (the images behind it are re-pointed on resize by UpdateRtTonemapDescriptor).
void CreateRtTonemapPipeline()
{
    VkDescriptorSetLayoutBinding b[3] = {};
    for (uint32_t i = 0; i < 3; i++) {
        b[i].binding         = i;
        b[i].descriptorCount = 1;
        b[i].stageFlags      = VK_SHADER_STAGE_COMPUTE_BIT;
        b[i].descriptorType  = (i < 2) ? VK_DESCRIPTOR_TYPE_STORAGE_IMAGE
                                       : VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    }
    CreatePassDescriptorSets(b, 3, "rtTonemap", &g.rtTonemapDsLayout, &g.rtTonemapDsPool,
                      { &g.rtTonemapDs });
    // Push: uvec2 renderExtent + float intensity + float ev + uint fixedMode.
    CreateComputeLayout(&g.rtTonemapDsLayout, 1, sizeof(RtTonemapPC), "rtTonemap",
                        &g.rtTonemapPipeLayout);
    CreateComputePipe(rt_tonemap_comp_spv, rt_tonemap_comp_spv_len, g.rtTonemapPipeLayout,
                      "rtTonemap", &g.rtTonemapPipeline);
}

// DOOM-0345 R2 (§4.3) — bloom_extract_rt.comp's pipeline. Two storage-image bindings, both
// reached with imageLoad/imageStore, so neither image leaves GENERAL for this pass's sake
// (bloomImage[0]'s own SHADER_READ_ONLY cycle belongs to the blur that reads it next).
void CreateBloomExtractRtPipeline()
{
    VkDescriptorSetLayoutBinding b[2] = {};
    for (uint32_t i = 0; i < 2; i++) {
        b[i].binding         = i;
        b[i].descriptorCount = 1;
        b[i].descriptorType  = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
        b[i].stageFlags      = VK_SHADER_STAGE_COMPUTE_BIT;
    }
    CreatePassDescriptorSets(b, 2, "bloomExtractRt", &g.bloomExtractRtDsLayout,
                      &g.bloomExtractRtDsPool, { &g.bloomExtractRtDs });
    // Push: uvec2 renderExtent + threshold + knee.
    CreateComputeLayout(&g.bloomExtractRtDsLayout, 1, 16, "bloomExtractRt",
                        &g.bloomExtractRtPipeLayout);
    CreateComputePipe(bloom_extract_rt_comp_spv, bloom_extract_rt_comp_spv_len,
                      g.bloomExtractRtPipeLayout, "bloomExtractRt", &g.bloomExtractRtPipeline);
}

// On-screen RT mode label pipeline (debug). Re-uses svgfDsLayout (it already binds
// rtImage at binding 7); its own pipeline layout carries the LabelPC push.
void CreateLabelPipeline()
{
    CreateComputeLayout(&g.svgfDsLayout, 1, sizeof(LabelPC), "label", &g.labelPipeLayout);
    CreateComputePipe(label_comp_spv, label_comp_spv_len, g.labelPipeLayout, "label",
                      &g.labelPipeline);
}

// Temporal upscaler (build step 6-d): its own 5-binding descriptor set + compute
// pipeline. b0 = render-res denoised colour (rtImage), b1 = render-res motion vector
// (SV_MOTION), b2 = display-res history[2], b3 = display-res output, b4 = the history
// again, for filtered reads. The push range is TaauPC (parity + display/render dims +
// jitter). Built once with the SVGF pipelines; the image views are pointed in by WriteTaauDescriptor on (re)size.
void CreateTaauPipeline()
{
    const uint32_t counts[5] = { 1, 1, 2, 1, 2 };   // inColor, inMotion, hist[2], out, histTex[2]
    VkDescriptorSetLayoutBinding b[5] = {};
    for (uint32_t i = 0; i < 5; i++) {
        b[i].binding         = i;
        b[i].descriptorType  = (i < 4) ? VK_DESCRIPTOR_TYPE_STORAGE_IMAGE
                                       : VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        b[i].descriptorCount = counts[i];
        b[i].stageFlags      = VK_SHADER_STAGE_COMPUTE_BIT;
    }
    CreatePassDescriptorSets(b, 5, "taau", &g.taauDsLayout, &g.taauDsPool, { &g.taauDs });
    CreateComputeLayout(&g.taauDsLayout, 1, sizeof(TaauPC), "taau", &g.taauPipeLayout);
    CreateComputePipe(taau_comp_spv, taau_comp_spv_len, g.taauPipeLayout, "taau", &g.taauPipeline);
    // DOOM-0599: RCAS reads hist[cur] (b2) and writes the output (b3) through the same set.
    CreateComputePipe(rcas_comp_spv, rcas_comp_spv_len, g.taauPipeLayout, "rcas", &g.rcasPipeline);
}

// DOOM-0331 L2 (§5) — the raster bright pass: its own 4-binding descriptor set + compute
// pipeline. b0/b1/b2 are the three targets composite.frag samples (AMBIENT, DIRECT, the
// half-res AO), bound with the composite sampler; since DOOM-0409 the extract texelFetches
// the two scene targets (the sampler still serves its AO read). b3 is the half-res
// bloomImage[0] as a storage image. The push range is 24 bytes (uvScale, aoEnable,
// threshold, knee, chainScale), matching the shader's block.
// Size-INDEPENDENT: the image views change on resize, but they are re-pointed by
// RepointSceneTargetDescriptors, so this is built once with the other pipelines.
void CreateBloomPipeline()
{
    VkDescriptorSetLayoutBinding b[4] = {};
    for (uint32_t i = 0; i < 4; i++) {
        b[i].binding         = i;
        b[i].descriptorType  = (i < 3) ? VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER
                                       : VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
        b[i].descriptorCount = 1;
        b[i].stageFlags      = VK_SHADER_STAGE_COMPUTE_BIT;
    }
    CreatePassDescriptorSets(b, 4, "bloomExtract", &g.bloomExtractDsLayout, &g.bloomExtractDsPool,
                      { &g.bloomExtractDs });
    // Push: vec2 uvScale + aoEnable + threshold + knee + chainScale.
    CreateComputeLayout(&g.bloomExtractDsLayout, 1, 6 * sizeof(float), "bloomExtract",
                        &g.bloomExtractPipeLayout);
    CreateComputePipe(bloom_extract_raster_comp_spv, bloom_extract_raster_comp_spv_len,
                      g.bloomExtractPipeLayout, "bloomExtract", &g.bloomExtractRasterPipeline);

    // DOOM-0331 L3 (§4.3) — the blur: a 2-binding set (b0 = the target being read, through the
    // linear+clamp composite sampler so pass 1's half -> quarter downsample rides the bilinear
    // fetch; b1 = the target being written, as a storage image), TWO sets for the ping-pong,
    // one pipeline dispatched twice. The push range is 16 bytes (dir, srcTexelSize).
    {
        VkDescriptorSetLayoutBinding bb[2] = {};
        bb[0].binding         = 0;
        bb[0].descriptorType  = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        bb[0].descriptorCount = 1;
        bb[0].stageFlags      = VK_SHADER_STAGE_COMPUTE_BIT;
        bb[1] = bb[0];
        bb[1].binding        = 1;
        bb[1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
        CreatePassDescriptorSets(bb, 2, "bloomBlur", &g.bloomBlurDsLayout, &g.bloomBlurDsPool,
                          { &g.bloomBlurDs[0], &g.bloomBlurDs[1] });
        // Push: vec2 dir + vec2 srcTexelSize.
        CreateComputeLayout(&g.bloomBlurDsLayout, 1, 4 * sizeof(float), "bloomBlur",
                            &g.bloomBlurPipeLayout);
        CreateComputePipe(bloom_blur_comp_spv, bloom_blur_comp_spv_len, g.bloomBlurPipeLayout,
                          "bloomBlur", &g.bloomBlurPipeline);
    }
}

// label.comp's FONT, in its order: glyph i draws kLabelFont[i]. Keep the two in step.
static const char kLabelFont[] = " ACDEFHINORSTUXYPL";

// Write `text` (at most 12 characters, label.comp's chars[]) as label.comp glyph
// indices; a character the font lacks draws as a space. Returns the character count.
static uint32_t LabelGlyphs(const char* text, uint32_t* out)
{
    uint32_t n = 0;
    for (; text[n] && n < 12; n++) {
        const char* p = std::strchr(kLabelFont, text[n]);
        out[n] = p ? (uint32_t)(p - kLabelFont) : 0u;
    }
    return n;
}

// Map an RT debug mode to its on-screen title as label.comp glyph indices.
uint32_t ModeLabel(int mode, uint32_t* out)
{
    switch (mode) {
        case 1:  return LabelGlyphs("HITS", out);
        case 2:  return LabelGlyphs("FURNACE", out);
        case 3:  return LabelGlyphs("TEXTURED", out);
        case 4:  return LabelGlyphs("NOISY", out);
        case 6:  return LabelGlyphs("DENOISED", out);
        default: return LabelGlyphs("RT", out);
    }
}

// Write every binding of one set on svgfDsLayout, with binding 7 (the output) at
// `outView`. svgfDs, svgfSplitDs and labelTaauDs differ ONLY in binding 7, so each is
// written through here and the others can never drift apart; every binding is
// written, because a partially-written set is a validation error at bind time.
static void WriteSvgfSet(VkDescriptorSet ds, VkImageView outView)
{
    VkDescriptorImageInfo info[SvgfDescriptorTotal()] = {};
    const VkImageView views[] = {
        g.svView[SV_GPOS0],  g.svView[SV_GPOS1],            // b0 gpos[2]
        g.svView[SV_GNORM0], g.svView[SV_GNORM1],           // b1 gnorm[2]
        g.svView[SV_ALBEDO],                                // b2 albedo
        g.svView[SV_ILLUM],                                 // b3 illum
        g.svView[SV_HCOL0],  g.svView[SV_HCOL1],            // b4 hcol[2]
        g.svView[SV_HMOM0],  g.svView[SV_HMOM1],            // b5 hmom[2]
        g.svView[SV_ATROUS0],g.svView[SV_ATROUS1],          // b6 atrous[2]
        outView,                                            // b7 outColor
        g.svView[SV_MOTION],                                // b8 motion vector (6-d)
        g.svView[SV_FOG],                                   // b9 DOOM-0011 L1 fog target
        g.svView[SV_SPEC],                                  // b10 DOOM-0103 specular
        g.svView[SV_HSPEC0], g.svView[SV_HSPEC1],           // b11 DOOM-0103 hspec[2]
        g.svView[SV_SATROUS0], g.svView[SV_SATROUS1],       // b12 DOOM-0565 satrous[2]
    };
    static_assert(sizeof views / sizeof views[0] == SvgfDescriptorTotal(),
                  "one view per descriptor of kSvgfBindingCounts");
    for (uint32_t i = 0; i < SvgfDescriptorTotal(); i++) {
        info[i].imageView   = views[i];
        info[i].imageLayout = VK_IMAGE_LAYOUT_GENERAL;
    }
    // Binding i takes the next kSvgfBindingCounts[i] entries of info.
    VkWriteDescriptorSet wr[kSvgfBindings] = {};
    for (uint32_t i = 0, first = 0; i < kSvgfBindings; first += kSvgfBindingCounts[i], i++) {
        wr[i].sType           = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        wr[i].dstSet          = ds;
        wr[i].dstBinding      = i;
        wr[i].descriptorType  = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
        wr[i].descriptorCount = kSvgfBindingCounts[i];
        wr[i].pImageInfo      = &info[first];
    }
    vkUpdateDescriptorSets(g.device, kSvgfBindings, wr, 0, nullptr);
}

// Point the SVGF descriptor set at the current image views. Binding 7 (output)
// re-uses the megakernel's rtImage view — the composite writes the same image the
// present path already blits. Called from CreateSvgfTargets (init + each resize).
void WriteSvgfDescriptor()
{
    WriteSvgfSet(g.svgfDs, g.rtView);

    // DOOM-0345 R1 (§5) — svgfSplitDs: binding 7 pointed at rtHdrImage instead of
    // rtImage. rtHdrView is created in CreateRtTargets ahead of the CreateSvgfTargets
    // call that reaches this, so it is live by now — the guard is belt-and-braces for a
    // future reorder.
    if (g.svgfSplitDs && g.rtHdrView)
        WriteSvgfSet(g.svgfSplitDs, g.rtHdrView);
}

// DOOM-0345 R1 (§4.4) — point rt_tonemap's set at the current views. Its three images come
// out of two different create paths (rtHdrImage/rtImage with the swapchain, bloomImage[2]
// with the scene targets), so this is called from both and early-outs until all three
// exist — the UpdateRtComputeDescriptor pattern.
void UpdateRtTonemapDescriptor()
{
    if (!g.rtTonemapDs || !g.rtHdrView || !g.rtView || !g.bloomView[2] || !g.compositeSampler)
        return;

    VkDescriptorImageInfo ii[3] = {};
    ii[0].imageView   = g.rtHdrView;                             // b0: read, GENERAL
    ii[0].imageLayout = VK_IMAGE_LAYOUT_GENERAL;
    ii[1].imageView   = g.rtView;                                // b1: write, GENERAL
    ii[1].imageLayout = VK_IMAGE_LAYOUT_GENERAL;
    ii[2].sampler     = g.compositeSampler;                      // b2: the blurred bloom
    ii[2].imageView   = g.bloomView[2];
    ii[2].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

    VkWriteDescriptorSet w[3] = {};
    for (uint32_t i = 0; i < 3; i++) {
        w[i].sType           = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        w[i].dstSet          = g.rtTonemapDs;
        w[i].dstBinding      = i;
        w[i].descriptorCount = 1;
        w[i].descriptorType  = (i < 2) ? VK_DESCRIPTOR_TYPE_STORAGE_IMAGE
                                       : VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        w[i].pImageInfo      = &ii[i];
    }
    vkUpdateDescriptorSets(g.device, 3, w, 0, nullptr);

    // DOOM-0345 R2 — the RT bright pass rides the same re-point: it reads the same
    // rtHdrImage and writes bloomImage[0], so its two views come out of the same two create
    // paths this function already waits on.
    if (!g.bloomExtractRtDs || !g.bloomView[0])
        return;
    VkDescriptorImageInfo ei[2] = {};
    ei[0].imageView   = g.rtHdrView;
    ei[0].imageLayout = VK_IMAGE_LAYOUT_GENERAL;
    ei[1].imageView   = g.bloomView[0];
    ei[1].imageLayout = VK_IMAGE_LAYOUT_GENERAL;
    VkWriteDescriptorSet ew[2] = {};
    for (uint32_t i = 0; i < 2; i++) {
        ew[i].sType           = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        ew[i].dstSet          = g.bloomExtractRtDs;
        ew[i].dstBinding      = i;
        ew[i].descriptorCount = 1;
        ew[i].descriptorType  = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
        ew[i].pImageInfo      = &ei[i];
    }
    vkUpdateDescriptorSets(g.device, 2, ew, 0, nullptr);
}

void DestroySvgfTargets()
{
    for (uint32_t i = 0; i < SV_COUNT; i++) {
        if (g.svView[i]) { vkDestroyImageView(g.device, g.svView[i], nullptr); g.svView[i] = VK_NULL_HANDLE; }
        if (g.svImg[i])  { vkDestroyImage(g.device, g.svImg[i], nullptr);      g.svImg[i]  = VK_NULL_HANDLE; }
        if (g.svMem[i])  { vkFreeMemory(g.device, g.svMem[i], nullptr);        g.svMem[i]  = VK_NULL_HANDLE; }
    }
}

// Clear the denoiser's history images to "nothing seen yet", in GENERAL layout.
// CreateSvgfTargets and -svgfdump (DOOM-0712) share it.
static void ClearSvgfHistory(VkCommandBuffer cb)
{
    VkImageSubresourceRange range = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
    VkClearColorValue sky = {};  sky.uint32[1] = 0xFFFFu;   // gpos.glsl kGposSky -> never validates
    VkClearColorValue zero = {};
    // DOOM-0011 L1: neutral no-fog value (rgb=0 inscatter, a=1 transmittance) so any
    // half-res texel never written by this frame's megakernel (there is no rb_fog==0
    // gate on this clear — it just guarantees no uninitialised/NaN read ever occurs,
    // see fetchFogBilinear) reads as a no-op fold.
    VkClearColorValue fogNeutral = {}; fogNeutral.float32[3] = 1.0f;
    // Only these are cleared. The rest are written each frame before they are read: the
    // megakernel writes gnorm[cur], temporal and a-trous write atrous before reading it, and
    // the composite writes motion. The previous frame's gnorm is read only where gpos[prev]
    // validates, which the clear below rules out on a fresh history.
    const int clearSky[2]  = { SV_GPOS0, SV_GPOS1 };
    const int clearZero[9] = { SV_HCOL0, SV_HCOL1, SV_HMOM0, SV_HMOM1,
                               SV_SPEC, SV_HSPEC0, SV_HSPEC1, SV_SATROUS0, SV_SATROUS1 };
    const int clearFog[1]  = { SV_FOG };
    for (int i : clearSky)  vkCmdClearColorImage(cb, g.svImg[i], VK_IMAGE_LAYOUT_GENERAL, &sky,  1, &range);
    for (int i : clearZero) vkCmdClearColorImage(cb, g.svImg[i], VK_IMAGE_LAYOUT_GENERAL, &zero, 1, &range);
    for (int i : clearFog)  vkCmdClearColorImage(cb, g.svImg[i], VK_IMAGE_LAYOUT_GENERAL, &fogNeutral, 1, &range);
}

// DOOM-0768: clear the specular history (hspec) to "nothing seen", for a frame whose
// setting has just come back on. The passes left it alone while the setting was off.
static void ClearSvgfSpecHistory()
{
    VkMemoryBarrier toClear = { VK_STRUCTURE_TYPE_MEMORY_BARRIER };
    toClear.srcAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
    toClear.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    vkCmdPipelineBarrier(g.cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                         0, 1, &toClear, 0, nullptr, 0, nullptr);
    VkImageSubresourceRange range = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
    VkClearColorValue zero = {};
    for (int i : { SV_HSPEC0, SV_HSPEC1 })
        vkCmdClearColorImage(g.cmd, g.svImg[i], VK_IMAGE_LAYOUT_GENERAL, &zero, 1, &range);
    VkMemoryBarrier toRead = { VK_STRUCTURE_TYPE_MEMORY_BARRIER };
    toRead.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    toRead.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
    vkCmdPipelineBarrier(g.cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                         0, 1, &toRead, 0, nullptr, 0, nullptr);
}

// The frame parity and the previous camera, so the next denoised frame starts a fresh
// temporal history.
static void ResetSvgfCamera()
{
    g.svgfFrame = 0;
    g.newViewCameras.reset();
    std::memset(g.prevCamPos,   0, sizeof(g.prevCamPos));
    std::memset(g.prevCamDir,   0, sizeof(g.prevCamDir));
    std::memset(g.prevCamRight, 0, sizeof(g.prevCamRight));
    std::memset(g.prevCamUp,    0, sizeof(g.prevCamUp));
}

// Create the swapchain-sized SVGF G-buffer + history images, park them all in
// GENERAL (storage read+write for their whole life), clear the histories (gpos
// histories to matId = -1 so a stale prev pixel can never validate against this
// frame), and (re)point the descriptor set. Called from CreateRtTargets, so it
// rebuilds with the swapchain. Resets the frame parity + prev-camera so the first
// post-resize frame starts a fresh temporal history.
void CreateSvgfTargets()
{
    const uint32_t W = g.extent.width, H = g.extent.height;
    for (uint32_t i = 0; i < SV_COUNT; i++) {
        // hmom keeps a float mean beside a stddev as a half (svgf_temporal.comp packMom):
        // m2 = l*l itself overflows a half at l ~ 256 (DOOM-0409).
        VkFormat fmt = (i == SV_GPOS0 || i == SV_GPOS1
                        || i == SV_HMOM0 || i == SV_HMOM1) ? VK_FORMAT_R32G32_UINT
                     : (i == SV_MOTION)                    ? VK_FORMAT_R16G16_SFLOAT
                                                           : VK_FORMAT_R16G16B16A16_SFLOAT;
        // DOOM-0011 L1: the fog target is HALF the render extent — it is
        // low-frequency (§4.6), so a quarter of the pixels' worth of storage/bandwidth
        // is enough; the composite upsamples it back (fetchFogBilinear). Rounded UP:
        // pathtrace.comp stores each 2x2 block at texel px / 2, so an odd extent's last
        // partial block needs its texel.
        VkExtent3D ext = (i == SV_FOG) ? VkExtent3D{ (W + 1u) / 2u, (H + 1u) / 2u, 1u }
                                       : VkExtent3D{ W, H, 1u };
        // TRANSFER_SRC: -svgfdump copies them out (DOOM-0712).
        CreateImage(ext, fmt, VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT
                              | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                    VK_IMAGE_ASPECT_COLOR_BIT, "svgf", &g.svImg[i], &g.svMem[i], &g.svView[i]);
    }

    {
        VkCommandBuffer cb = BeginOneTime();
        ParkInGeneral(cb, g.svImg,
                      VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT,
                      VK_PIPELINE_STAGE_TRANSFER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);

        ClearSvgfHistory(cb);
        EndOneTime(cb);
    }

    WriteSvgfDescriptor();
    ResetSvgfCamera();
}

// Point the TAAU descriptor set at the current views (build step 6-d): the render-
// res denoised colour (rtImage) + motion vector feed it, the display-res history +
// output close it. Also repoint labelTaauDs's binding 7 at the TAAU output so the
// debug label stamps on the upscaled image (the rest mirror svgfDs, unread by the
// label shader). Called from CreateTaauTargets (init + each resize).
void WriteTaauDescriptor()
{
    VkDescriptorImageInfo info[7] = {};
    const VkImageView views[7] = {
        g.rtView,                 // b0 inColor  (render-res denoised)
        g.svView[SV_MOTION],      // b1 inMotion (render-res MV)
        g.taView[TA_HIST0], g.taView[TA_HIST1],   // b2 hist[2]
        g.taView[TA_OUT],         // b3 outColor (display-res)
        g.taView[TA_HIST0], g.taView[TA_HIST1],   // b4 histTex[2]: b2 again, filtered
    };
    for (uint32_t i = 0; i < 7; i++) {
        info[i].sampler     = (i < 5) ? VK_NULL_HANDLE : g.compositeSampler;   // linear + clamp
        info[i].imageView   = views[i];
        info[i].imageLayout = VK_IMAGE_LAYOUT_GENERAL;
    }
    struct { uint32_t binding, first, count; } map[5] = { {0,0,1},{1,1,1},{2,2,2},{3,4,1},{4,5,2} };
    VkWriteDescriptorSet wr[5] = {};
    for (int i = 0; i < 5; i++) {
        wr[i].sType           = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        wr[i].dstSet          = g.taauDs;
        wr[i].dstBinding      = map[i].binding;
        wr[i].descriptorType  = (i < 4) ? VK_DESCRIPTOR_TYPE_STORAGE_IMAGE
                                        : VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        wr[i].descriptorCount = map[i].count;
        wr[i].pImageInfo      = &info[map[i].first];
    }
    vkUpdateDescriptorSets(g.device, 5, wr, 0, nullptr);

    // sharpen.frag reads the same two histories as b4.
    wr[4].dstSet     = g.sharpenDs;
    wr[4].dstBinding = 0;
    vkUpdateDescriptorSets(g.device, 1, &wr[4], 0, nullptr);

    // labelTaauDs: the svgfDs bindings with binding 7 (output) = the upscaled TAAU output.
    WriteSvgfSet(g.labelTaauDs, g.taView[TA_OUT]);
}

void DestroyTaauTargets()
{
    for (uint32_t i = 0; i < TA_COUNT; i++) {
        if (g.taView[i]) { vkDestroyImageView(g.device, g.taView[i], nullptr); g.taView[i] = VK_NULL_HANDLE; }
        if (g.taImg[i])  { vkDestroyImage(g.device, g.taImg[i], nullptr);      g.taImg[i]  = VK_NULL_HANDLE; }
        if (g.taMem[i])  { vkFreeMemory(g.device, g.taMem[i], nullptr);        g.taMem[i]  = VK_NULL_HANDLE; }
    }
}

// Create the display-resolution TAAU history (rgba16f x2) + output (rgba8) images,
// park them in GENERAL for their whole life, clear the histories to zero, and point
// the descriptor sets. Called from CreateRtTargets, so it rebuilds with the swapchain.
void CreateTaauTargets()
{
    const uint32_t W = g.extent.width, H = g.extent.height;
    for (uint32_t i = 0; i < TA_COUNT; i++) {
        VkFormat fmt = (i == TA_OUT) ? VK_FORMAT_R8G8B8A8_UNORM : VK_FORMAT_R16G16B16A16_SFLOAT;
        // The output is also a blit source; the histories are cleared at init/
        // resize via vkCmdClearColorImage, which requires TRANSFER_DST (DOOM-0133).
        CreateImage({ W, H, 1 }, fmt,
                    VK_IMAGE_USAGE_STORAGE_BIT
                    | ((i == TA_OUT) ? VK_IMAGE_USAGE_TRANSFER_SRC_BIT
                                      : VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT),
                    VK_IMAGE_ASPECT_COLOR_BIT, "taau", &g.taImg[i], &g.taMem[i], &g.taView[i]);
    }

    {
        VkCommandBuffer cb = BeginOneTime();
        ParkInGeneral(cb, g.taImg,
                      VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT,
                      VK_PIPELINE_STAGE_TRANSFER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);
        VkImageSubresourceRange range = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
        VkClearColorValue zero = {};
        vkCmdClearColorImage(cb, g.taImg[TA_HIST0], VK_IMAGE_LAYOUT_GENERAL, &zero, 1, &range);
        vkCmdClearColorImage(cb, g.taImg[TA_HIST1], VK_IMAGE_LAYOUT_GENERAL, &zero, 1, &range);
        EndOneTime(cb);
    }

    WriteTaauDescriptor();
}

// (Re)create the swapchain-sized storage image the compute pass writes and the
// blit reads. R8G8B8A8_UNORM so vkCmdBlitImage matches components by name into
// the B8G8R8A8 swapchain with no red/blue swap. STORAGE (compute) + TRANSFER_SRC
// (blit). RT-only.
void CreateRtTargets()
{
    CreateImage({ g.extent.width, g.extent.height, 1 }, VK_FORMAT_R8G8B8A8_UNORM,
                VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, VK_IMAGE_ASPECT_COLOR_BIT,
                "rt", &g.rtImage, &g.rtMemory, &g.rtView);

    // DOOM-0345 R1 (§5) — the HDR intermediate, alongside rtImage and the same size.
    // STORAGE only: both readers use imageLoad, so it never needs SAMPLED and never leaves
    // GENERAL. Created BEFORE CreateSvgfTargets, whose descriptor write points the split
    // set's binding 7 at this view.
    CreateImage({ g.extent.width, g.extent.height, 1 }, VulkanState::kSceneFormat,
                VK_IMAGE_USAGE_STORAGE_BIT, VK_IMAGE_ASPECT_COLOR_BIT,
                "rtHdr", &g.rtHdrImage, &g.rtHdrMemory, &g.rtHdrView);

    // One-time UNDEFINED -> GENERAL park, the same shape as DOOM-0331's bloom targets. A
    // freshly created image is UNDEFINED and the first split frame's store into it would
    // otherwise be invalid — on a path INV-1 never exercises, since `bloom 0` never touches
    // this image at all.
    {
        VkCommandBuffer cb = BeginOneTime();
        ParkInGeneral(cb, g.rtHdrImage, VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT,
                      VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);
        EndOneTime(cb);
    }

    UpdateRtComputeDescriptor();   // re-point the storage-image half at the new view
    CreateSvgfTargets();           // SVGF G-buffer/history (binding 7 re-uses rtView)
    CreateTaauTargets();           // 6-d upscaler history/output (reads rtView + SV_MOTION)
    UpdateRtTonemapDescriptor();   // DOOM-0345 R1: rtHdrImage + rtImage half of that set
}

void DestroyRtTargets()
{
    DestroyTaauTargets();          // display-sized TAAU images, rebuilt with rtImage
    DestroySvgfTargets();          // swapchain-sized SVGF images, rebuilt with rtImage
    if (g.rtView)   { vkDestroyImageView(g.device, g.rtView, nullptr);  g.rtView = VK_NULL_HANDLE; }
    if (g.rtImage)  { vkDestroyImage(g.device, g.rtImage, nullptr);     g.rtImage = VK_NULL_HANDLE; }
    if (g.rtMemory) { vkFreeMemory(g.device, g.rtMemory, nullptr);      g.rtMemory = VK_NULL_HANDLE; }
    // DOOM-0345 R1 — the HDR intermediate rides rtImage's lifetime exactly.
    if (g.rtHdrView)   { vkDestroyImageView(g.device, g.rtHdrView, nullptr); g.rtHdrView = VK_NULL_HANDLE; }
    if (g.rtHdrImage)  { vkDestroyImage(g.device, g.rtHdrImage, nullptr);    g.rtHdrImage = VK_NULL_HANDLE; }
    if (g.rtHdrMemory) { vkFreeMemory(g.device, g.rtHdrMemory, nullptr);     g.rtHdrMemory = VK_NULL_HANDLE; }
}

void UpdateRtComputeDescriptor()
{
    // Needs the compute set, a TLAS (per level) and the storage image (per
    // swapchain). Called from each of their creation points; the first call with
    // all three present wires the set, later ones re-point it.
    if (g.rtDs == VK_NULL_HANDLE || g.tlas == VK_NULL_HANDLE || g.rtView == VK_NULL_HANDLE)
        return;

    VkWriteDescriptorSetAccelerationStructureKHR asInfo = {};
    asInfo.sType                      = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET_ACCELERATION_STRUCTURE_KHR;
    asInfo.accelerationStructureCount = 1;
    asInfo.pAccelerationStructures    = &g.tlas;

    VkDescriptorImageInfo imgInfo = {};
    imgInfo.imageView   = g.rtView;
    imgInfo.imageLayout = VK_IMAGE_LAYOUT_GENERAL;

    VkWriteDescriptorSet writes[2] = {};
    writes[0].sType           = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[0].pNext           = &asInfo;
    writes[0].dstSet          = g.rtDs;
    writes[0].dstBinding      = 0;
    writes[0].descriptorCount = 1;
    writes[0].descriptorType  = VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR;
    writes[1].sType           = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[1].dstSet          = g.rtDs;
    writes[1].dstBinding      = 1;
    writes[1].descriptorCount = 1;
    writes[1].descriptorType  = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
    writes[1].pImageInfo      = &imgInfo;
    vkUpdateDescriptorSets(g.device, 2, writes, 0, nullptr);
}

// Create a device-local sampled image of the given format and upload `pixels`
// through a staging buffer, leaving it in SHADER_READ_ONLY_OPTIMAL with a view.
void CreateSampledImage(uint32_t w, uint32_t h, VkFormat fmt,
                        const void* pixels, VkDeviceSize bytes,
                        VkImage* outImage, VkDeviceMemory* outMem,
                        VkImageView* outView, uint32_t depth = 1)
{
    // Staging buffer (host visible) holding the source texels.
    VkBuffer staging = VK_NULL_HANDLE;
    VkDeviceMemory stagingMem = VK_NULL_HANDLE;
    CreateRtBuffer(bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                   VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                   &staging, &stagingMem, "staging");

    void* mapped = nullptr;
    Check(vkMapMemory(g.device, stagingMem, 0, bytes, 0, &mapped), "vkMapMemory(staging)");
    std::memcpy(mapped, pixels, (size_t)bytes);
    vkUnmapMemory(g.device, stagingMem);

    // Device-local sampled image. DOOM-0011 L1c: depth > 1 makes it 3-D (the fog wisp
    // volume); every other caller leaves the default.
    CreateImage({ w, h, depth }, fmt, VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                VK_IMAGE_ASPECT_COLOR_BIT, "sampled", outImage, outMem, outView);

    // UNDEFINED -> TRANSFER_DST, copy, TRANSFER_DST -> SHADER_READ_ONLY.
    VkCommandBuffer cb = BeginOneTime();

    TransitionImage(cb, *outImage, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                    VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, 0,
                    VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);

    VkBufferImageCopy region = {};
    region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    region.imageSubresource.layerCount = 1;
    region.imageExtent = { w, h, depth };
    vkCmdCopyBufferToImage(cb, staging, *outImage,
                           VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);

    // Both stages: most of these images are sampled by fragment shaders, and the seep
    // field and the fog noise by the traced view's compute megakernel (DOOM-0574).
    TransitionImage(cb, *outImage, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                    VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                    VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT,
                    VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                    VK_ACCESS_SHADER_READ_BIT);

    EndOneTime(cb);

    vkDestroyBuffer(g.device, staging, nullptr);
    vkFreeMemory(g.device, stagingMem, nullptr);
}

// DOOM-0011 L1c: synthesise the fog's wisp noise volume and point set 0's binding 3 at
// it. The volume is level-INDEPENDENT, so unlike the seep field it is built once after
// the device exists and never rebuilt -- 64^3 R8 = 256 KB. Nothing enters the source
// tree; the bytes are generated, so docs/standards/assets.md does not apply.
//
// The seed is a compile-time constant on purpose. -shotcompare's golden gate is only a
// real pass/fail if these bytes are identical from run to run, so a clock- or
// address-seeded generator (rand() included) would quietly turn that gate into noise.
void BuildFogNoiseVolume()
{
    const uint32_t N = 64;

    if (!g.fogNoiseImage)
    {
        std::vector<uint8_t> texels((size_t)N * N * N);
        uint32_t s = 0x9E3779B9u;                 // xorshift32, fixed seed, no libc RNG
        for (size_t i = 0; i < texels.size(); i++)
        {
            s ^= s << 13; s ^= s >> 17; s ^= s << 5;
            texels[i] = (uint8_t)(s >> 24);
        }
        // White noise on the lattice becomes VALUE noise at sample time: the trilinear
        // sampler interpolates between neighbouring texels. Octave 1 repeats every
        // kWispTexels / kWispFreq1 world units, which a large map can exceed; octave 2's
        // frequency (kWispFreq2) is out of step with it there, so the summed fog does
        // not repeat at that distance.
        CreateSampledImage(N, N, VK_FORMAT_R8_UNORM, texels.data(),
                           (VkDeviceSize)texels.size(),
                           &g.fogNoiseImage, &g.fogNoiseMemory, &g.fogNoiseView, N);
    }

    if (g.rtDs == VK_NULL_HANDLE)
        return;

    // g.hdSampler is linear + REPEAT on all three axes -- exactly what the volume wants,
    // and its mip settings are inert on a single-level image. No second sampler needed.
    VkDescriptorImageInfo imgInfo = {};
    imgInfo.sampler     = g.hdSampler;
    imgInfo.imageView   = g.fogNoiseView;
    imgInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

    VkWriteDescriptorSet wr = {};
    wr.sType           = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    wr.dstSet          = g.rtDs;
    wr.dstBinding      = 3;
    wr.descriptorCount = 1;
    wr.descriptorType  = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    wr.pImageInfo      = &imgInfo;
    vkUpdateDescriptorSets(g.device, 1, &wr, 0, nullptr);
}

// float -> IEEE half: the mantissa is truncated, what would be a half denormal flushes
// to zero, and anything too large (inf and NaN included) saturates to the largest finite
// half rather than becoming an inf.
static uint16_t FloatToHalf(float f)
{
    uint32_t x;
    memcpy(&x, &f, sizeof(x));
    uint32_t sign = (x >> 16) & 0x8000u;
    int32_t  exp  = (int32_t)((x >> 23) & 0xFFu) - 127 + 15;
    uint32_t man  = x & 0x7FFFFFu;
    if (exp <= 0)  return (uint16_t)sign;                  // underflow -> signed zero
    if (exp >= 31) return (uint16_t)(sign | 0x7BFFu);      // saturate; never emit an inf
    return (uint16_t)(sign | ((uint32_t)exp << 10) | (man >> 13));
}

// DOOM-0281: pack the field the GPU should be sampling into its R16G16B16A16 texels.
// Split out of UploadSeepField because the mid-play re-upload path needs the same
// bytes without any of the image/UBO/descriptor work around them.
//
// FOUR facts on one grid, so the march's ONE existing tap answers all of them and both
// of its former per-sample rays can go. This function is where the channel layout is
// DEFINED, so the order below is the contract spec §4.4's channel table states:
//   .r  seep distance to outdoor air through open space          (L1d)
//   .g  open-sky mask, 0/1                                       (DOOM-0276)
//   .b  zLo -- lowest world z in this cell that reaches the sun  (DOOM-0289)
//   .a  zHi -- highest, before a solid ceiling stops it          (DOOM-0289)
// Swap .b and .a and every cell reads as never-sunlit, since the shader's test becomes
// `p.z >= zHi && p.z <= zLo`.
// Half-floats per cell: the four above, in the seep image and in the staging buffer. The
// liquid mist and the sky visibility are images of their own (g.liquidAirImage,
// g.skyVisImage). The staging buffer holds every cell's seep, then every cell's mist, then
// every cell's visibility: a copy must start on a whole texel, so the one-channel image
// goes last.
static constexpr size_t kSeepChannels         = 4;
static constexpr size_t kLiquidAirChannels    = 4;
static constexpr size_t kSkyVisStagingPerCell = 1;
static void PackSeepTexels(uint16_t* dst)
{
    const size_t n = (size_t)g.seepW * (size_t)g.seepH;
    for (size_t i = 0; i < n; i++)
    {
        uint16_t* t = dst + i * kSeepChannels;
        t[0] = FloatToHalf(g.seepCur[i]);   // RB_SEEP_DMAX = "unreachable"
        t[1] = FloatToHalf(g.seepSky[i]);   // 0 = "roofed"
        t[2] = FloatToHalf(g.seepZLo[i]);
        t[3] = FloatToHalf(g.seepZHi[i]);   // zHi < zLo = "the sun never gets here"
    }
}

// The seep, sky-visibility and liquid-mist images at this level's grid size (g.seepW x
// g.seepH), and the mapped staging buffer RecordSeepRefresh copies through. The
// sky-visibility image starts at 1, as g.seepVis does (UploadSeepField), and the mist at 0.
static void RecreateSeepImages()
{
    const uint32_t w = g.seepW, h = g.seepH;

    // R16G16B16A16_SFLOAT, and the 16 is load-bearing. Vulkan MANDATES SAMPLED_IMAGE_FILTER_LINEAR
    // for R16_SFLOAT, R16G16_SFLOAT and R16G16B16A16_SFLOAT alike, but leaves it OPTIONAL
    // for R32_SFLOAT (spec "Mandatory Format Support: 16-bit / 32-bit Components") -- so
    // sampling a 32-bit field with a linear sampler is undefined on any device that does
    // not advertise the bit, even though it works on the AMD card this was written
    // against. A half's step is 1/1024 of the power of two below its value: a few units at
    // the RB_SEEP_DMAX sentinel, 1 unit for |z| in 1024..2048, and 16 units at the +-32767
    // a WAD height can reach in the clearance channels -- each under one cell, whose side
    // starts at RB_SEEP_CELL0 and only grows.
    // 256x256 worst case x 4 channels x 2 B = 512 KB; E1M1's 75x47 grid is 28 KB.
    std::vector<uint16_t> texels((size_t)w * h * kSeepChannels, 0);
    PackSeepTexels(texels.data());

    // The image is per level, so the old one goes. The caller (level load, or
    // pipeline creation) has already drained the device, so nothing is reading it.
    // DOOM-0281's mid-play refresh deliberately does NOT come through here: it copies
    // into this image instead, because destroying one the last frame is still reading
    // needs a device wait, and a device wait mid-play is a visible hitch.
    if (g.seepView)   { vkDestroyImageView(g.device, g.seepView, nullptr);  g.seepView   = VK_NULL_HANDLE; }
    if (g.seepImage)  { vkDestroyImage(g.device, g.seepImage, nullptr);     g.seepImage  = VK_NULL_HANDLE; }
    if (g.seepMemory) { vkFreeMemory(g.device, g.seepMemory, nullptr);      g.seepMemory = VK_NULL_HANDLE; }
    if (g.skyVisView)   { vkDestroyImageView(g.device, g.skyVisView, nullptr); g.skyVisView   = VK_NULL_HANDLE; }
    if (g.skyVisImage)  { vkDestroyImage(g.device, g.skyVisImage, nullptr);    g.skyVisImage  = VK_NULL_HANDLE; }
    if (g.skyVisMemory) { vkFreeMemory(g.device, g.skyVisMemory, nullptr);     g.skyVisMemory = VK_NULL_HANDLE; }
    if (g.liquidAirView)   { vkDestroyImageView(g.device, g.liquidAirView, nullptr); g.liquidAirView   = VK_NULL_HANDLE; }
    if (g.liquidAirImage)  { vkDestroyImage(g.device, g.liquidAirImage, nullptr);    g.liquidAirImage  = VK_NULL_HANDLE; }
    if (g.liquidAirMemory) { vkFreeMemory(g.device, g.liquidAirMemory, nullptr);     g.liquidAirMemory = VK_NULL_HANDLE; }

    // Staging for that refresh, sized to this level's grid and left mapped. One copy
    // is enough: the RT path is single-frame-in-flight and records after waiting
    // g.inFlight, so no queued command buffer can still be reading these bytes.
    if (g.seepStagingMapped) { vkUnmapMemory(g.device, g.seepStagingMem); g.seepStagingMapped = nullptr; }
    if (g.seepStaging)    { vkDestroyBuffer(g.device, g.seepStaging, nullptr); g.seepStaging = VK_NULL_HANDLE; }
    if (g.seepStagingMem) { vkFreeMemory(g.device, g.seepStagingMem, nullptr); g.seepStagingMem = VK_NULL_HANDLE; }
    {
        const VkDeviceSize bytes = (VkDeviceSize)w * h
            * (kSeepChannels + kLiquidAirChannels + kSkyVisStagingPerCell) * sizeof(uint16_t);
        CreateRtBuffer(bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                       VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                       &g.seepStaging, &g.seepStagingMem, "seep staging");
        Check(vkMapMemory(g.device, g.seepStagingMem, 0, bytes, 0, &g.seepStagingMapped),
              "vkMapMemory(seep staging)");
    }

    // Not R8: normalising the distance against kSeepFalloff would cap what is
    // representable at kSeepFalloff, which floors exp(-d/kSeepFalloff) at 1/e and so
    // floors skyExposure at mix(kIndoorFogScale, kSeepMax, 1/e) -- several times the
    // intended indoor value kIndoorFogScale, on every sealed room in the game.
    CreateSampledImage(w, h, VK_FORMAT_R16G16B16A16_SFLOAT, texels.data(),
                       (VkDeviceSize)w * h * kSeepChannels * sizeof(uint16_t),
                       &g.seepImage, &g.seepMemory, &g.seepView);
    {
        std::vector<uint16_t> ones((size_t)w * h, FloatToHalf(1.0f));
        CreateSampledImage(w, h, VK_FORMAT_R16_SFLOAT, ones.data(),
                           (VkDeviceSize)w * h * sizeof(uint16_t),
                           &g.skyVisImage, &g.skyVisMemory, &g.skyVisView);
    }
    {
        std::vector<uint16_t> none((size_t)w * h * kLiquidAirChannels, 0);
        CreateSampledImage(w, h, VK_FORMAT_R16G16B16A16_SFLOAT, none.data(),
                           (VkDeviceSize)w * h * kLiquidAirChannels * sizeof(uint16_t),
                           &g.liquidAirImage, &g.liquidAirMemory, &g.liquidAirView);
    }
}

// SeepXform (pathtrace.comp): three vec2s, a uvec2 and a vec4.
static const VkDeviceSize kSeepXformBytes = 12 * sizeof(float);
static const int kSeepXformMist = 11;   // its skyTint.w: 1 when the level has liquid mist

// Point set 0's bindings 4, 5, 7 and 8 at the seep image, its transform, the sky-visibility
// image and the liquid mist. No-op until the set exists.
static void PointSeepDescriptors()
{
    if (g.rtDs == VK_NULL_HANDLE)
        return;

    VkDescriptorImageInfo imgInfo = {};
    imgInfo.sampler     = g.compositeSampler;   // linear + CLAMP_TO_EDGE, exactly what
    imgInfo.imageView   = g.seepView;           // the field wants; no second sampler
    imgInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    VkDescriptorBufferInfo bufInfo = {};
    bufInfo.buffer = g.seepUbo;
    bufInfo.offset = 0;
    bufInfo.range  = kSeepXformBytes;

    VkDescriptorImageInfo visInfo = imgInfo;
    visInfo.imageView = g.skyVisView;
    VkDescriptorImageInfo mistInfo = imgInfo;
    mistInfo.imageView = g.liquidAirView;

    VkWriteDescriptorSet writes[4] = {};
    writes[0].sType           = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[0].dstSet          = g.rtDs;
    writes[0].dstBinding      = 4;
    writes[0].descriptorCount = 1;
    writes[0].descriptorType  = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    writes[0].pImageInfo      = &imgInfo;
    writes[1].sType           = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[1].dstSet          = g.rtDs;
    writes[1].dstBinding      = 5;
    writes[1].descriptorCount = 1;
    writes[1].descriptorType  = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    writes[1].pBufferInfo     = &bufInfo;
    writes[2].sType           = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[2].dstSet          = g.rtDs;
    writes[2].dstBinding      = 7;
    writes[2].descriptorCount = 1;
    writes[2].descriptorType  = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    writes[2].pImageInfo      = &visInfo;
    writes[3].sType           = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[3].dstSet          = g.rtDs;
    writes[3].dstBinding      = 8;
    writes[3].descriptorCount = 1;
    writes[3].descriptorType  = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    writes[3].pImageInfo      = &mistInfo;
    vkUpdateDescriptorSets(g.device, 4, writes, 0, nullptr);
}

// DOOM-0509: the level's sky tint (rb_mesh_t::skyTint), three floats; white before the first
// level.
static const float* LevelSkyTint()
{
    static const float white[3] = { 1.0f, 1.0f, 1.0f };
    return g.levelMesh ? g.levelMesh->skyTint : white;
}

// DOOM-0011 L1d: (re)upload the outdoor-proximity seep field and re-point set 0's
// bindings 4 and 5 at it, binding 7 at DOOM-0651's sky-visibility image and binding 8 at
// the liquid mist's. Called once at pipeline creation with a 1x1 placeholder -- the
// descriptors have to be valid before the first dispatch, and the first level is not built
// until later -- then again from RB_Vulkan_BuildLevel with the real
// field. `f` may be null, which means "use the placeholder": every cell reads
// RB_SEEP_DMAX and "roofed", so the seep contributes nothing and every fog sample
// takes the indoor branch. DOOM-0276 made that second half load-bearing -- the mask
// now decides `openSky`, which the up-ray used to decide on its own -- so the
// placeholder would flatten the outdoor fog too. It cannot be observed: it is live
// only between pipeline creation and the first RB_Vulkan_BuildLevel, and there is no
// level to render in that window.
//
// DOOM-0289: takes OWNERSHIP of `f`. It is retained as g.seepField because it carries
// the per-cell geometry cache the clearance-only rebuild marches over; the caller must
// NOT free it afterwards. Passing nullptr (the placeholder path) clears the retained
// field, which is why RecordSeepRefresh's clearance block tests it.
void UploadSeepField(rb_seep_t* f)
{
    uint32_t   w = 1, h = 1;
    // Extended for DOOM-0289: without zLo/zHi here, a partially-built field would take
    // the has-a-field branch and read two null pointers.
    const bool haveField = (f && f->d && f->sky && f->zLo && f->zHi &&
                            f->w > 0 && f->h > 0);

    if (haveField)
    {
        w = (uint32_t)f->w;
        h = (uint32_t)f->h;
    }

    // Keep the CPU-side field: DOOM-0281 re-floods and eases it in place, and the
    // 1x1 placeholder case (no level yet) still needs well-formed arrays to pack --
    // "unreachable" and "roofed", which is what the placeholder always meant.
    g.seepW = w;
    g.seepH = h;
    if (haveField)
    {
        g.seepCur.assign(f->d,   f->d   + (size_t)w * h);
        g.seepSky.assign(f->sky, f->sky + (size_t)w * h);
        g.seepZLo.assign(f->zLo, f->zLo + (size_t)w * h);
        g.seepZHi.assign(f->zHi, f->zHi + (size_t)w * h);
    }
    else
    {
        g.seepCur.assign((size_t)w * h, RB_SEEP_DMAX);
        g.seepSky.assign((size_t)w * h, 0.0f);
        // The never-sentinel against a zero air column: nothing has sun before a level
        // exists, which is what the placeholder has always meant.
        g.seepZLo.assign((size_t)w * h,  RB_SUN_NEVER);
        g.seepZHi.assign((size_t)w * h, -RB_SUN_NEVER);
    }
    g.seepTarget = g.seepCur;
    g.seepEasing = false;
    g.seepDirty  = false;
    g.clearanceDirty = false;
    // DOOM-0296: a new level's grid is baked outright by BuildFogLightGrid further down the
    // load path, so nothing may be left armed from the previous map. This is the ONLY place
    // the timer is cleared from outside -- the other `g.seepDirty = false` is the mid-play re-flood in
    // RecordSeepRefresh, which fires on every door and where clearing them would disarm the
    // bake on exactly the event that should arm it.
    g.fogTimer = FogBakeTimer();
    CancelFogLightBake();                // DOOM-0359: its rows read the field freed below

    // Ownership transfer: the previous level's field (and its geometry cache) goes here.
    // g.seepField never keeps a field this function has just called unusable -- not
    // even when that field is the one already retained (DOOM-0411).
    rb_seep_t* old = g.seepField;
    g.seepField = haveField ? f : nullptr;
    if (old != f)
        RB_FreeSeepField(old);
    if (!haveField)
        RB_FreeSeepField(f);           // a malformed field still has to be released

    RecreateSeepImages();
    // DOOM-0651: 1 until BuildSkyVis has run, which leaves the fog as it was before.
    g.seepVis.assign((size_t)w * h, 1.0f);
    g.skyVisNeedsBake = haveField;
    g.skyVisNeedsCopy = false;
    g.liquidAirNeedsCopy = false;

    // The transform is per-level runtime data, so it can be neither a compile-time
    // const nor a push lane (that block is full -- INV-5). Created once.
    if (!g.seepUbo)
    {
        CreateRtBuffer(kSeepXformBytes, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                       VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                       &g.seepUbo, &g.seepUboMem, "seep ubo");
        Check(vkMapMemory(g.device, g.seepUboMem, 0, VK_WHOLE_SIZE, 0, &g.seepUboMapped),
              "vkMapMemory(seep ubo)");
        std::memset(g.seepUboMapped, 0, kSeepXformBytes);   // neeAddr 0: no NEE lists yet
    }

    {
        // Must match `SeepXform` in pathtrace.comp, in this order: three vec2s, then
        // DOOM-0653's neeAddr (UploadNeeLists writes it), then DOOM-0509's skyTint, a vec4
        // that std140 puts at byte 32.
        float* x = (float*)g.seepUboMapped;
        // `origin` is the PADDED grid's cell-(0,0) CENTRE, one full cell outside the
        // map's bounding box -- not the map's minimum corner. Feed it the un-padded
        // corner and every lookup is off by one cell, which reads on screen as fog
        // leaking at the map edges rather than as a bad transform.
        // haveField, not f (DOOM-0093): an unusable field was freed above, so testing
        // the pointer read its origin and cell size out of freed memory.
        x[0] = haveField ? f->originX : 0.0f;
        x[1] = haveField ? f->originY : 0.0f;
        x[2] = haveField ? 1.0f / f->cell : 1.0f;
        x[3] = haveField ? 1.0f / f->cell : 1.0f;
        x[4] = (float)w;
        x[5] = (float)h;
        // neeAddr 0 until UploadNeeLists lists this field's cells: the previous level's
        // lists index another grid, and a level whose lists are never rebuilt keeps none.
        x[6] = 0.0f;
        x[7] = 0.0f;
        std::memcpy(x + 8, LevelSkyTint(), 3 * sizeof(float));
        g.liquidMist = false;
        x[kSeepXformMist] = 0.0f;   // no liquid mist until BuildLiquidAir finds some
    }

    PointSeepDescriptors();
}

// DOOM-0281: keep the seep field honest while the map moves.
//
// Six jobs, in order: bake DOOM-0651's sky visibility (BuildSkyVis, CPU) when it is
// stale and the room light is off, and copy it to its image; re-flood when an opening
// has flipped since the last flood; re-march DOOM-0289's sun clearance when a plane
// moved without flipping anything; re-bake DOOM-0296's fog-light grid
// (StartFogLightBake, CPU) once the moving planes settle, which rebuilds DOOM-0316's
// liquid mist too, and copy the mist to its image; then ease what the GPU is sampling
// toward the new answer and copy it into the live image. The seep jobs are skipped outright on a map where nothing has moved, which is nearly every frame.
//
// The two halves have different triggers and different update rules, and mixing them
// up is the defect DOOM-0289 had to fix here: the seep is CONNECTIVITY-keyed and EASES
// (mist rolls in), the clearance is HEIGHT-keyed and SNAPS (light does not roll in).
//
// The ease is the feature, not a nicety. Swapping the field outright makes fog
// appear in a room between one frame and the next, which reads as a glitch; easing
// it over about a second makes the mist visibly drift in through the new opening,
// and "roll in" is what was actually asked for. The inverse works for free: a door
// that shuts eases the seep back out rather than snapping the room clear.
static const float kSeepEaseTau = 0.32f;   // seconds; ~95% of the way there in 1 s

// Copy `offset` onward in the seep staging buffer into one of the seep-grid images.
static void RecordSeepStagingCopy(VkCommandBuffer cb, VkImage image, VkDeviceSize offset)
{
    // Copy into the EXISTING image. Recreating it (the level-load path) would need the
    // device drained first, and a drain mid-play is a visible hitch; the grid cannot
    // change size within a level, so there is nothing to reallocate.
    TransitionImage(cb, image, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                    VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                    VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT,
                    VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);

    VkBufferImageCopy region = {};
    region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    region.imageSubresource.layerCount = 1;
    region.bufferOffset                = offset;
    region.imageExtent                 = { g.seepW, g.seepH, 1 };
    vkCmdCopyBufferToImage(cb, g.seepStaging, image,
                           VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);

    TransitionImage(cb, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                    VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                    VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT,
                    VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);
}

static bool RoomLightOff();

void RecordSeepRefresh(VkCommandBuffer cb)
{
    // The clock is read before any early-out, so `dt` is always one frame rather
    // than however long it has been since the last time fog needed to move.
    static auto prevTick = std::chrono::steady_clock::now();
    const auto  now      = std::chrono::steady_clock::now();
    float       dt       = std::chrono::duration<float>(now - prevTick).count();
    prevTick = now;
    if (dt > 0.25f) dt = 0.25f;     // a level load or an alt-tab must not snap the field

    if (!g.seepStaging || g.seepCur.empty())
        return;

    // DOOM-0651: only the room-light-off fog reads the visibility, so only it pays for the
    // bake; with the room light on, a settled door costs what it did. The new answer snaps
    // rather than eases, as the clearance does: a door opening lets the light in at once.
    if (g.skyVisNeedsBake && RoomLightOff())
    {
        g.skyVisNeedsBake = false;
        BuildSkyVis();
    }
    if (g.skyVisNeedsCopy && g.skyVisImage)
    {
        g.skyVisNeedsCopy = false;
        const size_t n   = (size_t)g.seepW * g.seepH;
        const size_t at  = n * (kSeepChannels + kLiquidAirChannels);
        uint16_t*    dst = (uint16_t*)g.seepStagingMapped + at;
        for (size_t i = 0; i < n; i++)
            dst[i] = FloatToHalf(g.seepVis[i]);
        RecordSeepStagingCopy(cb, g.skyVisImage, (VkDeviceSize)at * sizeof(uint16_t));
    }

    // DOOM-0289. Declared OUTSIDE the dirty block: a multi-frame ease still needs its
    // copy on frames where nothing newly changed, so declaring it inside would stop
    // DOOM-0281's roll-in after one frame.
    bool needUpload = g.seepEasing;
    // Latched BEFORE the block clears it -- the clearance-only guard below asks "did a
    // full re-flood just run?", and g.seepDirty is false by then either way.
    const bool didReflood = g.seepDirty;
    bool clearanceMoved = false;

    if (g.seepDirty)
    {
        g.seepDirty = false;
        const double t0 = CpuNowMs();
        rb_seep_t* sf = RB_BuildSeepField(g.seepField);
        // The grid is sized from the map's vertices, which do not move within a
        // level, so the dimensions always match; if they somehow do not, keeping the
        // old field is the safe answer -- a stale seep beats a mis-indexed one.
        if (sf && sf->w == (int)g.seepW && sf->h == (int)g.seepH)
        {
            g.seepTarget.assign(sf->d,   sf->d   + g.seepTarget.size());
            g.seepSky.assign   (sf->sky, sf->sky + g.seepSky.size());

            // DOOM-0289: COMPARE BEFORE ASSIGNING -- the other order makes this
            // trivially false and re-creates the very defect the gate below fixes.
            clearanceMoved =
                !std::equal(sf->zLo, sf->zLo + g.seepZLo.size(), g.seepZLo.begin()) ||
                !std::equal(sf->zHi, sf->zHi + g.seepZHi.size(), g.seepZHi.begin());
            g.seepZLo.assign(sf->zLo, sf->zLo + g.seepZLo.size());  // snapped, not eased
            g.seepZHi.assign(sf->zHi, sf->zHi + g.seepZHi.size());

            // A crusher cycling, or a door between two already-sealed rooms, flips an
            // opening without changing a single distance. Comparing here means those
            // cost one flood and no ease at all.
            g.seepEasing = (g.seepTarget != g.seepCur);
            // One line per re-flood, not per frame: the flip is the rare event. It
            // carries the sealed-cell count for the same reason the level-load line
            // carries the whole split -- it is the cheap proof the flood did what it
            // claims. Opening a door onto the outdoors must make that number FALL, and
            // a number that does not move is a detector firing on nothing. It also
            // carries the fill cost, because Q22 rejected doing this at run time by
            // reasoning from a budget rather than from a measurement.
            int nSealed = 0, nNoSun = 0;
            for (size_t c = 0; c < g.seepTarget.size(); c++)
                if (g.seepTarget[c] >= RB_SEEP_DMAX) nSealed++;
            for (size_t c = 0; c < g.seepZLo.size(); c++)
                if (g.seepZLo[c] > g.seepZHi[c]) nNoSun++;      // DOOM-0289
            printf("RB_Vulkan: DOOM-0281 seep re-flood (%.1f ms), %d sealed cells, "
                   "%d no-sun cells, fog %s.\n",
                   CpuNowMs() - t0, nSealed, nNoSun,
                   g.seepEasing ? "easing to the new opening" : "unchanged");
            fflush(stdout);

            // DOOM-0289: SWAP the retained field -- do not free the new one and keep the
            // old. g.seepField owns the geometry cache the clearance-only path below
            // marches over; leaving it pointing at the level-load build would describe
            // the pre-flood map forever, and its stale zLo/zHi would then overwrite the
            // correct ones this block just computed.
            RB_FreeSeepField(g.seepField);
            g.seepField = sf;                    // ownership transfers; do NOT free sf
            DropStaleFogLightBake();             // DOOM-0359: its rows may read the old field
            // The new field's zLo/zHi were built from live heights, so the clearance is
            // current: nothing is left for the clearance-only rebuild to do (DOOM-0669).
            g.clearanceDirty = false;
        }
        else
        {
            RB_FreeSeepField(sf);                // dimension mismatch: keep the old field
        }
    }

    // DOOM-0289: the clearance-only rebuild. A plane that moved WITHOUT flipping an
    // opening (a lift running between two open heights) cannot have changed a single
    // seep distance -- those are pure connectivity -- but the clearance is baked from
    // floorheight/ceilingheight, so it moves whenever a plane does. Re-run just the
    // march over the retained geometry cache: no portal graph, no Dijkstra.
    //
    // This block MUST sit before the `if (!needUpload) return;` below. Read in document
    // order the placement looks free, and it is not: a lift between two open heights sets
    // clearanceDirty but neither seepDirty nor seepEasing, so needUpload is false on
    // exactly the frames this block exists for.
    if (g.clearanceDirty && !didReflood && g.seepField)   // a re-flood already covered it
    {
        g.clearanceDirty = false;
        const double tc0 = CpuNowMs();
        if (RB_RefreshSunClearance(g.seepField))
        {
            // Pull the refreshed interval into the CPU-side mirrors PackSeepTexels reads.
            g.seepZLo.assign(g.seepField->zLo, g.seepField->zLo + g.seepZLo.size());
            g.seepZHi.assign(g.seepField->zHi, g.seepField->zHi + g.seepZHi.size());
            needUpload = true;
            // A lift rebuilds this every tic it moves, so the line is printed at most once
            // a second, counting the rebuilds since the last one (DOOM-0679).
            static uint32_t lastMs = 0, since = 0;
            since++;
            if (SDL_GetTicks() - lastMs >= 1000u)
            {
                int nNoSun = 0;
                for (size_t c = 0; c < g.seepZLo.size(); c++)
                    if (g.seepZLo[c] > g.seepZHi[c]) nNoSun++;
                printf("RB_Vulkan: DOOM-0289 clearance rebuild (%.2f ms, %u since the last line), "
                       "%d no-sun cells.\n", CpuNowMs() - tc0, since, nNoSun);
                fflush(stdout);
                lastMs = SDL_GetTicks();
                since  = 0;
            }
        }
    }

    // DOOM-0011 L3 / DOOM-0296: re-bake the fog-light grid once the planes have stopped.
    //
    // THIS BLOCK'S POSITION IS THE WHOLE FEATURE, and both halves of it are load-bearing.
    //
    // Before the `if (!needUpload) return;` below: a settle frame is by definition one
    // where nothing is dirty and nothing is easing, so needUpload is FALSE on exactly the
    // frames this exists for. Placed after that return it would never run at all -- the
    // same trap the clearance block above already had to argue its way out of.
    //
    // After the clearance block: RB_SeepCellAir reads the per-cell geometry cache on
    // g.seepField, and the two refresh paths are mutually exclusive per frame. A flip
    // SWAPS that pointer for a fresh flood; a plane that moved without flipping -- the
    // lift this trigger exists for -- is refreshed in place by RB_RefreshSunClearance
    // just above. On a settle frame neither has run (nothing has been dirty for
    // kFogLightSettle) and the cache is already current from the last moving frame, so
    // the ordering bites on the cap path rather than the settle path. Correct on both.
    //
    // Safe to bake the fog lights from here: we are past vkWaitForFences and ahead of
    // the megakernel's vkCmdBindDescriptorSets, which is what makes both the host write
    // to the mapped grid and UploadFogLightGrid's vkUpdateDescriptorSets legal. Its
    // P_CheckSightTrace runs on the render thread between tics -- the same window
    // RB_BuildSeepField uses two blocks up.
    ServiceFogLightBake(dt);                     // DOOM-0359 / DOOM-0806: a sliced bake carries on
    switch (FogBakeTick(g.fogTimer, dt, FogLightBakeHeld()))
    {
    case FOG_BAKE_NONE:
        break;
    case FOG_BAKE_SETTLED:
        StartFogLightBake(dt, false);
        break;
    case FOG_BAKE_OVERDUE:
        // The bake holds the map as it is now, because the mover goes on while its rows
        // are spread over frames (DOOM-0806).
        StartFogLightBake(dt, true);
        break;
    }

    // DOOM-0316: the mist a bake above, or the level load, built. It snaps, as the fog
    // lights do.
    if (g.liquidAirNeedsCopy)
    {
        g.liquidAirNeedsCopy = false;
        const size_t at  = (size_t)g.seepW * g.seepH * kSeepChannels;
        uint16_t*    dst = (uint16_t*)g.seepStagingMapped + at;
        for (size_t i = 0; i < g.liquidAir.size(); i++)
            dst[i] = FloatToHalf(g.liquidAir[i]);
        RecordSeepStagingCopy(cb, g.liquidAirImage, (VkDeviceSize)at * sizeof(uint16_t));
    }

    // Either half moving is enough. The eased half needs a copy every frame until it
    // settles; the snapped half needs exactly one, and it is not the eased half's job to
    // notice it. The shipped gate was `if (!g.seepEasing) return;`, which reached the
    // pack-and-copy ONLY when a seep distance changed -- so a door that changes what the
    // sun can reach without changing any distance-to-outdoor-air (a second route of the
    // same length) would recompute the clearance and never upload it (DOOM-0289).
    needUpload = needUpload || g.seepEasing || clearanceMoved;
    if (!needUpload)
        return;

    if (g.seepEasing)
    {
        float worst = 0.0f;
        const float k = 1.0f - std::exp(-dt / kSeepEaseTau);
        for (size_t i = 0; i < g.seepCur.size(); i++)
        {
            const float d = g.seepTarget[i] - g.seepCur[i];
            g.seepCur[i] += d * k;
            if (std::fabs(d) > worst) worst = std::fabs(d);
        }
        // Half-float resolves to about a unit at the RB_SEEP_DMAX sentinel and a cell is
        // 64 units wide, so anything finer than a unit cannot reach the texture anyway.
        if (worst < 1.0f)
        {
            g.seepCur    = g.seepTarget;
            g.seepEasing = false;
        }
    }

    PackSeepTexels((uint16_t*)g.seepStagingMapped);
    RecordSeepStagingCopy(cb, g.seepImage, 0);
}

//
// Minimal column-major 4x4 matrix math (matches GLSL mat4 layout, so the
// result uploads straight into the push constant with no transpose). Only the
// three operations the camera needs — no general matrix library (YAGNI).
//

// out = a * b  (both column-major; out[col*4+row]).
void Mat4Mul(const float a[16], const float b[16], float out[16])
{
    for (int col = 0; col < 4; ++col)
        for (int row = 0; row < 4; ++row)
        {
            float s = 0.0f;
            for (int k = 0; k < 4; ++k)
                s += a[k * 4 + row] * b[col * 4 + k];
            out[col * 4 + row] = s;
        }
}

// Right-handed look-at, column-major (glm::lookAtRH convention).
void Mat4LookAt(const float eye[3], const float fwd[3], const float up[3],
                float out[16])
{
    // s = right = normalize(fwd x up); u = up = s x fwd.
    float s[3] = { fwd[1]*up[2] - fwd[2]*up[1],
                   fwd[2]*up[0] - fwd[0]*up[2],
                   fwd[0]*up[1] - fwd[1]*up[0] };
    float sl = std::sqrt(s[0]*s[0] + s[1]*s[1] + s[2]*s[2]);
    s[0] /= sl; s[1] /= sl; s[2] /= sl;
    float u[3] = { s[1]*fwd[2] - s[2]*fwd[1],
                   s[2]*fwd[0] - s[0]*fwd[2],
                   s[0]*fwd[1] - s[1]*fwd[0] };

    out[0] = s[0]; out[4] = s[1]; out[8]  = s[2];  out[12] = -(s[0]*eye[0] + s[1]*eye[1] + s[2]*eye[2]);
    out[1] = u[0]; out[5] = u[1]; out[9]  = u[2];  out[13] = -(u[0]*eye[0] + u[1]*eye[1] + u[2]*eye[2]);
    out[2] = -fwd[0]; out[6] = -fwd[1]; out[10] = -fwd[2]; out[14] = (fwd[0]*eye[0] + fwd[1]*eye[1] + fwd[2]*eye[2]);
    out[3] = 0.0f; out[7] = 0.0f; out[11] = 0.0f;  out[15] = 1.0f;
}

// Perspective with a fixed horizontal FOV, Vulkan clip space (z in [0,1], and
// the Y axis flipped vs. OpenGL). Column-major.
void Mat4PerspectiveH(float hfovRad, float aspect, float zn, float zf,
                      float out[16])
{
    float tanH = std::tan(hfovRad * 0.5f);
    std::memset(out, 0, 16 * sizeof(float));
    out[0]  = 1.0f / tanH;                 // horizontal FOV fixed at hfov
    out[5]  = -aspect / tanH;              // negative => Vulkan Y-flip
    out[10] = zf / (zn - zf);
    out[11] = -1.0f;
    out[14] = -(zf * zn) / (zf - zn);
}

void CreateImageViews()
{
    g.imageViews.resize(g.images.size());
    for (size_t i = 0; i < g.images.size(); ++i)
    {
        VkImageViewCreateInfo ci = {};
        ci.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        ci.image = g.images[i];
        ci.viewType = VK_IMAGE_VIEW_TYPE_2D;
        ci.format = g.format;
        ci.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        ci.subresourceRange.levelCount = 1;
        ci.subresourceRange.layerCount = 1;
        Check(vkCreateImageView(g.device, &ci, nullptr, &g.imageViews[i]),
              "vkCreateImageView");
    }
}

void CreateDepthResources()
{
    CreateImage({ g.extent.width, g.extent.height, 1 }, VulkanState::kDepthFormat,
                VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, VK_IMAGE_ASPECT_DEPTH_BIT,
                "depth", &g.depthImage, &g.depthMemory, &g.depthView);
}

// DOOM-0170 L2a: (re)create the off-screen scene colour target the world renders into
// before the composite pass. Swapchain-sized, 16-bit float (kSceneFormat) so the world
// shader's HDR lighting survives to the composite tone-map (step 3). usage
// COLOR_ATTACHMENT (rendered into) + SAMPLED (read by the composite).
void CreateSceneTarget()
{
    const VkExtent3D full = { g.extent.width, g.extent.height, 1 };
    CreateImage(full, VulkanState::kSceneFormat,
                VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, VK_IMAGE_ASPECT_COLOR_BIT,
                "scene", &g.sceneImage, &g.sceneMemory, &g.sceneView);

    // DOOM-0170 L2b — the DIRECT target (attachment 1), identical to the AMBIENT one above.
    // Same format/usage/size so the two are interchangeable framebuffer attachments; the
    // composite samples both (ambient binding 0, direct binding 1).
    CreateImage(full, VulkanState::kSceneFormat,
                VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, VK_IMAGE_ASPECT_COLOR_BIT,
                "sceneDir", &g.sceneDirImage, &g.sceneDirMemory, &g.sceneDirView);

    // DOOM-0170 L2b — the half-res SSAO occlusion image (R8). Rendered by the ssao pass,
    // sampled by the composite. Half of the swapchain extent (the effect is cheap and low-
    // frequency, §4.3/§6). COLOR_ATTACHMENT (written) + SAMPLED (read by composite).
    // Rounded DOWN, unlike the fog target: it is read through a sampler at the
    // full-res UV, so no pixel needs a texel of its own.
    g.aoExtent = { g.extent.width / 2u  ? g.extent.width / 2u  : 1u,
                   g.extent.height / 2u ? g.extent.height / 2u : 1u };
    CreateImage({ g.aoExtent.width, g.aoExtent.height, 1 }, VK_FORMAT_R8_UNORM,
                VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, VK_IMAGE_ASPECT_COLOR_BIT,
                "ao", &g.aoImage, &g.aoMemory, &g.aoView);

    // DOOM-0331 L2 (§5) — the three bloom targets. [0] is half the display (the same
    // halving rule the AO image uses, so it is exactly aoExtent); [1] and [2] are quarter.
    g.bloomExtent[0] = g.aoExtent;
    g.bloomExtent[1] = { g.extent.width  / 4u ? g.extent.width  / 4u : 1u,
                         g.extent.height / 4u ? g.extent.height / 4u : 1u };
    g.bloomExtent[2] = g.bloomExtent[1];
    for (int i = 0; i < 3; i++)
        CreateImage({ g.bloomExtent[i].width, g.bloomExtent[i].height, 1 }, VulkanState::kSceneFormat,
                    VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, VK_IMAGE_ASPECT_COLOR_BIT,
                    "bloom", &g.bloomImage[i], &g.bloomMemory[i], &g.bloomView[i]);

    // Park the AO image in SHADER_READ so the composite may sample it even on a frame where
    // the SSAO pass is skipped (rb_ssao off). When the pass runs it re-clears via UNDEFINED.
    // DOOM-0331 L2: the three bloom targets are parked the same way and for the same reason
    // -- bloomImage[2] because the composite samples it even on a `bloom 0` frame where no
    // dispatch ran, and [0]/[1] so that every per-frame barrier ahead of an imageStore is
    // uniformly SHADER_READ_ONLY -> GENERAL, first bloomed frame included. Without the park
    // the very first frame's barrier would name a layout the image is not in.
    {
        VkCommandBuffer cb = BeginOneTime();
        const VkImage targets[4] = { g.aoImage, g.bloomImage[0], g.bloomImage[1], g.bloomImage[2] };
        VkImageMemoryBarrier bars[4];
        for (int i = 0; i < 4; i++)
            bars[i] = ImageBarrier(targets[i], VK_IMAGE_LAYOUT_UNDEFINED,
                                   VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, 0, VK_ACCESS_SHADER_READ_BIT);
        vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                             VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                             0, 0, nullptr, 0, nullptr, 4, bars);
        EndOneTime(cb);
    }
}

// Free the scene target (+ its framebuffer, built in CreateFramebuffers). Called from
// DestroyFramebufferResources so it rides the existing resize/teardown path.
void DestroySceneTarget()
{
    if (g.sceneFb)     { vkDestroyFramebuffer(g.device, g.sceneFb, nullptr); g.sceneFb = VK_NULL_HANDLE; }
    if (g.sceneView)   { vkDestroyImageView(g.device, g.sceneView, nullptr); g.sceneView = VK_NULL_HANDLE; }
    if (g.sceneImage)  { vkDestroyImage(g.device, g.sceneImage, nullptr);    g.sceneImage = VK_NULL_HANDLE; }
    if (g.sceneMemory) { vkFreeMemory(g.device, g.sceneMemory, nullptr);     g.sceneMemory = VK_NULL_HANDLE; }
    // DOOM-0170 L2b — the DIRECT target rides the same resize/teardown path.
    if (g.sceneDirView)   { vkDestroyImageView(g.device, g.sceneDirView, nullptr); g.sceneDirView = VK_NULL_HANDLE; }
    if (g.sceneDirImage)  { vkDestroyImage(g.device, g.sceneDirImage, nullptr);    g.sceneDirImage = VK_NULL_HANDLE; }
    if (g.sceneDirMemory) { vkFreeMemory(g.device, g.sceneDirMemory, nullptr);     g.sceneDirMemory = VK_NULL_HANDLE; }
    // DOOM-0170 L2b — the half-res AO image + its framebuffer, same resize path.
    if (g.aoFb)     { vkDestroyFramebuffer(g.device, g.aoFb, nullptr); g.aoFb = VK_NULL_HANDLE; }
    if (g.aoView)   { vkDestroyImageView(g.device, g.aoView, nullptr); g.aoView = VK_NULL_HANDLE; }
    if (g.aoImage)  { vkDestroyImage(g.device, g.aoImage, nullptr);    g.aoImage = VK_NULL_HANDLE; }
    if (g.aoMemory) { vkFreeMemory(g.device, g.aoMemory, nullptr);     g.aoMemory = VK_NULL_HANDLE; }
    // DOOM-0331 L2 — the three bloom targets, same resize path.
    for (int i = 0; i < 3; i++)
    {
        if (g.bloomView[i])   { vkDestroyImageView(g.device, g.bloomView[i], nullptr); g.bloomView[i] = VK_NULL_HANDLE; }
        if (g.bloomImage[i])  { vkDestroyImage(g.device, g.bloomImage[i], nullptr);    g.bloomImage[i] = VK_NULL_HANDLE; }
        if (g.bloomMemory[i]) { vkFreeMemory(g.device, g.bloomMemory[i], nullptr);     g.bloomMemory[i] = VK_NULL_HANDLE; }
    }
}

// The seconds clock the moving surface effects ride: DOOM-0183's ripples and DOOM-0011's
// wisps in the trace, DOOM-0619's bubbles in both views. -rippletime, named for the first of
// them, pins them all.
static float EffectsSeconds()
{
    // steady_clock is frame-rate-independent so kRippleSpeed has a fixed meaning, and immune
    // to NTP jumps; zeroed at first use and wrapped hourly so the seconds stay small (float
    // precision; effects_clock.h).
    static const auto effectsT0 = std::chrono::steady_clock::now();
    float effectsSec = EffectsClockWrap(
        std::chrono::duration<double>(std::chrono::steady_clock::now() - effectsT0).count());
    const double ticSec = RB_TicClockSeconds();
    if (ticSec >= 0.0) effectsSec = EffectsClockWrap(ticSec);   // DOOM-0519
    // DOOM-0011 L1c: the shot modes must be time-INDEPENDENT. L1c's wisps ride this same
    // clock and modulate the density of EVERY fog pixel, so a wall-clock reading would make
    // each capture a different image and -shotcompare's MAE gate meaningless -- the same
    // reason the noise volume itself is fixed-seed. Pin it to an arbitrary constant; the
    // DOOM-0183 ripples riding this clock get the same determinism for free.
    if (rb_shotverify == 1) effectsSec = 8.0f;
    // DOOM-0300: `-rippletime <sec>` moves that pin. The wisps' whole job is to change over
    // time, which is the one thing a single still frame cannot show -- measuring them means
    // capturing the SAME view at several chosen instants and diffing. Without this the only
    // way to move the pinned constant is a rebuild per sample. Verification affordance, in
    // the same family as -warpto and -shotverify; it changes nothing unless passed.
    {
        static const float overrideSec = []() -> float {
            int   p = M_CheckParm("-rippletime");
            float v;
            // A value that is not wholly a number is refused, not read as 0.0:
            // atof("fast") was 0.0, which passes the >= 0 test below and pinned
            // the ripple clock at zero.
            //
            // DOOM-0405: and the refusal is PRINTED. This flag exists to capture the
            // same view at chosen instants and diff them; a refused value silently
            // leaves the clock free-running, so the captures differ for a reason the
            // person diffing them cannot see. The lambda runs once, so does the line.
            if (!p)
                return -1.0f;
            if (p + 1 >= myargc) {
                printf("-rippletime: no value given; the ripple clock runs free.\n");
                return -1.0f;
            }
            if (!RB_ParseFloatArg(myargv[p + 1], &v)) {
                printf("-rippletime: \"%s\" is not a finite number; "
                       "the ripple clock runs free.\n", myargv[p + 1]);
                return -1.0f;
            }
            if (v < 0.0f) {
                printf("-rippletime: %g is negative; the ripple clock runs free.\n",
                       (double)v);
                return -1.0f;
            }
            return v;
        }();
        if (overrideSec >= 0.0f) effectsSec = overrideSec;
    }
    return effectsSec;
}

// DOOM-0642's test switch, `-sourcedlight`: both 3D views drop the light that comes from no
// source, so a look capture shows what the real emitters alone give. Dropped: the sector
// light on world surfaces and on sprites that are not lights themselves (with the muzzle
// flash's whole-view lift, which rides it) in the rasterised view; the ambient floor in
// the traced one; and the goo puddles' glow in both. Kept: the weapon's sector light, which stage 3
// removes, and the baked bounce, sky fill included. Changes nothing unless passed.
//
// `-skyonly` (user, 2026-11-21) goes further, to see the game lit by the sky alone: it
// implies -sourcedlight, builds no emitter list (so no point light, no NEE, and a bake
// of sky fill only), drops the torch, the muzzle flash, every surface's own glow and the
// sector light on light sprites too. The weapon keeps its sector light, or it is a
// black cut-out.
static bool SkyOnly()
{
    static const bool on = M_CheckParm("-skyonly") != 0;
    return on;
}

static bool SourcedLightOnly()
{
    static const bool on = M_CheckParm("-sourcedlight") != 0 || SkyOnly();
    return on;
}

// DOOM-0650: the light lab starts where -skyonly does, and rb_lightlab's LAB_* bits put
// each kind of light back live (rb_lightlab, defined after this namespace). Outside the
// lab a kind is on unless -skyonly took it.
static bool LightLab()
{
    static const bool on = M_CheckParm("-lightlab") != 0;
    return on;
}

static bool LightKindOn(int bit)
{
    return LightLab() ? (rb_lightlab & bit) != 0 : !SkyOnly();
}

// The two kinds the shaders drop themselves: mesh.frag's misc.y and pathtrace.comp's
// misc6.y bits 1 and 2.
static bool RoomLightOff() { return LightLab() ? !(rb_lightlab & LAB_ROOM) : SourcedLightOnly(); }
static bool GlowOff()      { return !LightKindOn(LAB_GLOW); }

// Those two switches reach the shaders in two layouts, so a new one needs a bit in each.
// The trace: uint bits in RtPushConstants::misc6[1], after the wet toggle (pathtrace.comp's
// wetOn, sourcedLightOnly and noSurfaceGlow).
static constexpr uint32_t kRtWetBit = 1u, kRtRoomLightOffBit = 2u, kRtGlowOffBit = 4u;
// The rasterised view: the same kind of bits, but summed as a float, in SceneUboData::misc[1]
// (mesh.frag's lightOff). Its wet toggle is misc[2].
static constexpr float kMeshRoomLightOffBit = 1.0f, kMeshGlowOffBit = 2.0f;

// mesh.frag's SceneUbo (set 1, binding 1), byte for byte. lightVP is written on
// torch-on frames; DOOM-0273's flags every raster frame: x = surface detail
// (SurfaceDetailLane), y = DOOM-0103's specular setting (SpecularLane), z = surface-map base,
// w = DOOM-0508's 35 Hz flicker count.
struct SceneUboData
{
    float    lightVP[16];
    uint32_t flags[4];
    uint32_t hd[4];      // DOOM-0182: mesh.frag's HD lane; see SceneUbo there
    float    misc[4];    // x = EffectsSeconds(), the trace's clock (DOOM-0619); y = the
                         // kMesh...Bit switches, summed (DOOM-0642); z = rb_wet; w unused
    uint64_t emis[2];    // DOOM-0867: [0] = the emission table's address; [1] unused
};
static_assert(offsetof(SceneUboData, flags) == 64, "flags follows lightVP, as in mesh.frag");
static_assert(offsetof(SceneUboData, misc) == 96, "misc follows hd, as in mesh.frag");
static_assert(offsetof(SceneUboData, emis) == 112, "emis follows misc, as in mesh.frag");

// DOOM-0170 L2c — build the flashlight cast-shadow map (§4.4): a fixed 2048^2 depth image
// the world renders into from the torch's viewpoint, plus its render pass, framebuffer,
// sampler, the lightVP uniform buffer mesh.frag reads, and the set-1 descriptor. All
// size-independent (never rebuilt on resize), so this runs once at init. The shadow
// PIPELINE is built in BuildShadowPipeline (from CreatePipeline's vertex-input state);
// this only needs g.shadowPass + g.shadowPipeLayout ready before then. Requires the
// command pool (the one-time layout park) + g.dsLayout and g.hdSetLayout (the shadow pipeline
// layout's sets 0 and 1), so RB_Vulkan_Init calls it after CreateDescriptors and CreateHdSetLayout.
void CreateShadowResources()
{
    const uint32_t dim = VulkanState::kShadowDim;

    // Depth image: DEPTH_STENCIL_ATTACHMENT (rendered into) + SAMPLED (mesh.frag PCF).
    CreateImage({ dim, dim, 1 }, VulkanState::kShadowFormat,
                VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                VK_IMAGE_ASPECT_DEPTH_BIT, "shadow", &g.shadowImage, &g.shadowMemory, &g.shadowView);

    // Depth sampler: a comparison sampler for mesh.frag's 3x3 PCF gathers, which pass the
    // fragment's depth as the reference: LESS_OR_EQUAL lights it where that is at or before
    // the map's depth. Clamped to a white border so samples outside the light frustum read
    // depth 1.0 (far) = "not shadowed" = lit.
    VkSamplerCreateInfo sci = {};
    sci.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    sci.magFilter = VK_FILTER_NEAREST;
    sci.minFilter = VK_FILTER_NEAREST;
    sci.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    sci.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
    sci.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
    sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
    sci.borderColor = VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE;
    sci.compareEnable = VK_TRUE;
    sci.compareOp = VK_COMPARE_OP_LESS_OR_EQUAL;
    Check(vkCreateSampler(g.device, &sci, nullptr, &g.shadowSampler), "vkCreateSampler(shadow)");

    // Depth-only render pass: one attachment, cleared to far, left in SHADER_READ_ONLY so
    // the scene pass samples it. Dependencies order the previous frame's sampling before
    // the write, and this write before mesh.frag's read.
    VkAttachmentDescription datt = {};
    datt.format = VulkanState::kShadowFormat;
    datt.samples = VK_SAMPLE_COUNT_1_BIT;
    datt.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    datt.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    datt.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    datt.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    datt.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    datt.finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    VkAttachmentReference dref = { 0, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL };
    VkSubpassDescription sub = {};
    sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    sub.pDepthStencilAttachment = &dref;
    VkSubpassDependency deps[2] = {};
    deps[0].srcSubpass = VK_SUBPASS_EXTERNAL;
    deps[0].dstSubpass = 0;
    deps[0].srcStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    deps[0].srcAccessMask = VK_ACCESS_SHADER_READ_BIT;
    deps[0].dstStageMask = VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT;
    deps[0].dstAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    deps[1].srcSubpass = 0;
    deps[1].dstSubpass = VK_SUBPASS_EXTERNAL;
    deps[1].srcStageMask = VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
    deps[1].srcAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    deps[1].dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    deps[1].dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    VkRenderPassCreateInfo rpci = {};
    rpci.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
    rpci.attachmentCount = 1;
    rpci.pAttachments = &datt;
    rpci.subpassCount = 1;
    rpci.pSubpasses = &sub;
    rpci.dependencyCount = 2;
    rpci.pDependencies = deps;
    Check(vkCreateRenderPass(g.device, &rpci, nullptr, &g.shadowPass), "vkCreateRenderPass(shadow)");

    VkFramebufferCreateInfo fci = {};
    fci.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
    fci.renderPass = g.shadowPass;
    fci.attachmentCount = 1;
    fci.pAttachments = &g.shadowView;
    fci.width = dim;
    fci.height = dim;
    fci.layers = 1;
    Check(vkCreateFramebuffer(g.device, &fci, nullptr, &g.shadowFb), "vkCreateFramebuffer(shadow)");

    // SceneUbo uniform buffer (lightVP + DOOM-0273's flags). Single-frame-in-flight (one
    // g.inFlight fence), so one persistently-mapped buffer is safe to overwrite each frame.
    CreateRtBuffer(sizeof(SceneUboData), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                   VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                   &g.sceneUbo, &g.sceneUboMemory);
    Check(vkMapMemory(g.device, g.sceneUboMemory, 0, sizeof(SceneUboData), 0, &g.sceneUboMapped),
          "vkMapMemory(sceneUbo)");

    // Shadow-pass pipeline layout: set 0 = the shared g.ds (material array for the cut-out
    // alpha test), set 1 = the HD set (DOOM-0855's cut-out pictures) + a push range carrying lightVP and the material-id offsets.
    VkPushConstantRange spcr = {};
    spcr.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    spcr.offset = 0;
    spcr.size = 16 * sizeof(float) + 2 * sizeof(int);   // mat4 lightVP + numWall/numFlat
    VkPipelineLayoutCreateInfo splci = {};
    splci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    const VkDescriptorSetLayout shadowSets[2] = { g.dsLayout, g.hdSetLayout };
    splci.setLayoutCount = 2;
    splci.pSetLayouts = shadowSets;
    splci.pushConstantRangeCount = 1;
    splci.pPushConstantRanges = &spcr;
    Check(vkCreatePipelineLayout(g.device, &splci, nullptr, &g.shadowPipeLayout),
          "vkCreatePipelineLayout(shadow)");

    // Set-1 descriptor for mesh.frag: the shadow map (binding 0) + lightVP UBO (binding 1).
    // Written once (image view + buffer are stable for life).
    VkDescriptorPoolSize sps[2] = {
        { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1 },
        { VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,         1 },
    };
    VkDescriptorPoolCreateInfo sdpci = {};
    sdpci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    sdpci.maxSets = 1;
    sdpci.poolSizeCount = 2;
    sdpci.pPoolSizes = sps;
    Check(vkCreateDescriptorPool(g.device, &sdpci, nullptr, &g.shadowDsPool),
          "vkCreateDescriptorPool(shadow)");

    VkDescriptorSetAllocateInfo sdsai = {};
    sdsai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    sdsai.descriptorPool = g.shadowDsPool;
    sdsai.descriptorSetCount = 1;
    sdsai.pSetLayouts = &g.shadowDsLayout;
    Check(vkAllocateDescriptorSets(g.device, &sdsai, &g.shadowDs), "vkAllocateDescriptorSets(shadow)");

    VkDescriptorImageInfo sii = { g.shadowSampler, g.shadowView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
    VkDescriptorBufferInfo sbi = { g.sceneUbo, 0, sizeof(SceneUboData) };
    VkWriteDescriptorSet sw[2] = {};
    sw[0].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    sw[0].dstSet = g.shadowDs; sw[0].dstBinding = 0; sw[0].descriptorCount = 1;
    sw[0].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    sw[0].pImageInfo = &sii;
    sw[1].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    sw[1].dstSet = g.shadowDs; sw[1].dstBinding = 1; sw[1].descriptorCount = 1;
    sw[1].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    sw[1].pBufferInfo = &sbi;
    vkUpdateDescriptorSets(g.device, 2, sw, 0, nullptr);

    // Park the depth image in SHADER_READ_ONLY once. mesh.frag statically references the
    // sampler (set 1), so on flashlight-off frames — when the shadow pass is skipped —
    // the descriptor must still point at a validly-laid-out image. The first torch-on
    // frame re-clears it via the render pass (initialLayout UNDEFINED).
    {
        VkCommandBuffer cb = BeginOneTime();
        TransitionImage(cb, g.shadowImage, VK_IMAGE_LAYOUT_UNDEFINED,
                        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                        VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, 0,
                        VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT,
                        VK_IMAGE_ASPECT_DEPTH_BIT);
        EndOneTime(cb);
    }
}

void CreateRenderPass()
{
    VkAttachmentDescription att[2] = {};
    att[0].format = g.format;                                  // colour (swapchain)
    att[0].samples = VK_SAMPLE_COUNT_1_BIT;
    att[0].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    att[0].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    att[0].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    att[0].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    att[0].initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    att[0].finalLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;       // present directly
    att[1].format = VulkanState::kDepthFormat;                 // depth
    att[1].samples = VK_SAMPLE_COUNT_1_BIT;
    att[1].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    att[1].storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    att[1].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    att[1].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    att[1].initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    att[1].finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;

    VkAttachmentReference colorRef = { 0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL };
    VkAttachmentReference depthRef = { 1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL };

    VkSubpassDescription sub = {};
    sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    sub.colorAttachmentCount = 1;
    sub.pColorAttachments = &colorRef;
    sub.pDepthStencilAttachment = &depthRef;

    // DOOM-0115 family 2: this ONE dependency is shared verbatim by renderPass,
    // scenePass, rtOverlayPass and wipePass (built from a copy of rpci). Render-pass
    // compatibility (Vulkan §8.2) covers the subpass dependencies too — only load/store
    // ops and image layouts are exempt — so rtOverlayPass, which is begun against g.framebuffers and drawn
    // with the pipelines built for g.renderPass, must carry an IDENTICAL dep or
    // every BeginRenderPass/Draw trips VUID-VkRenderPassBeginInfo-renderPass-00904
    // / VUID-vkCmdDraw-renderPass-02684. It therefore carries the UNION of what they
    // need: the TRANSFER src orders rtOverlay's incoming blit (unless the frame is rtDirect,
    // RecordRtTrace writes the swapchain image by transfer before the colour LOAD), and the
    // COLOR_ATTACHMENT_READ dst covers that same loadOp=LOAD. Both are inert for
    // renderPass/scenePass, whose colour is CLEARed and never transfer-written
    // beforehand — a wider EXTERNAL dependency is strictly more synchronisation,
    // never less, so widening cannot break them.
    //
    // The depth half: every one of these passes CLEARs g.depthImage from UNDEFINED, and
    // the raster frame runs two of them back to back on it (scenePass, then renderPass
    // for the composite + HUD). The clear and its layout transition are WRITES, and the
    // previous pass's depth writes and DONT_CARE store land at LATE_FRAGMENT_TESTS. A
    // write-after-write needs a memory dependency, not just an execution one, so the
    // source scope names that stage and DEPTH_STENCIL_ATTACHMENT_WRITE; without them
    // the clear was ordered after the earlier writes but not after their availability.
    VkSubpassDependency dep = {};
    dep.srcSubpass = VK_SUBPASS_EXTERNAL;
    dep.dstSubpass = 0;
    dep.srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
                       VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
                       VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT |
                       VK_PIPELINE_STAGE_TRANSFER_BIT;
    dep.dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
                       VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT;
    dep.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT |
                        VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    dep.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT |
                        VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
                        VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;

    VkRenderPassCreateInfo rpci = {};
    rpci.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
    rpci.attachmentCount = 2;
    rpci.pAttachments = att;
    rpci.subpassCount = 1;
    rpci.pSubpasses = &sub;
    rpci.dependencyCount = 1;
    rpci.pDependencies = &dep;
    Check(vkCreateRenderPass(g.device, &rpci, nullptr, &g.renderPass),
          "vkCreateRenderPass");

    // DOOM-0170 L2a: scene pass — like renderPass but its colour attachment is the
    // off-screen scene target in the 16-bit float kSceneFormat (step 3: HDR headroom for
    // the composite tone-map), left in COLOR_ATTACHMENT_OPTIMAL (an explicit barrier after
    // the pass transitions it to SHADER_READ_ONLY for the composite sample) instead of the
    // swapchain in PRESENT_SRC. Because the colour format now differs from renderPass, the
    // world/sky/wire pipelines (g.pipeline and its siblings) are built against THIS pass;
    // the 8-bit twin for the RT weapon overlay is g.rtWeaponPipeline, on renderPass. Built from copies so the
    // shared att/dep/rpci stay intact for the rtOverlayPass below.
    // DOOM-0170 L2b — the scene pass gains a SECOND colour attachment: attachment 0 =
    // AMBIENT (sceneImage), attachment 1 = DIRECT (sceneDirImage), attachment 2 = depth.
    // Both colour targets are the HDR float format, cleared + stored, and left in
    // COLOR_ATTACHMENT_OPTIMAL (the post-pass barrier transitions both to SHADER_READ for
    // the composite). Every pipeline drawn into this pass writes both colour outputs.
    {
        VkAttachmentDescription satt[3] = { att[0], att[0], att[1] };
        satt[0].format      = VulkanState::kSceneFormat;
        satt[0].finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        satt[1].format      = VulkanState::kSceneFormat;
        satt[1].finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        // satt[2] = depth (att[1]) unchanged.
        VkAttachmentReference scolorRefs[2] = {
            { 0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL },
            { 1, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL },
        };
        VkAttachmentReference sdepthRef = { 2, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL };
        VkSubpassDescription ssub = sub;
        ssub.colorAttachmentCount = 2;
        ssub.pColorAttachments    = scolorRefs;
        ssub.pDepthStencilAttachment = &sdepthRef;
        VkRenderPassCreateInfo srpci = rpci;
        srpci.attachmentCount = 3;
        srpci.pAttachments    = satt;
        srpci.pSubpasses      = &ssub;
        Check(vkCreateRenderPass(g.device, &srpci, nullptr, &g.scenePass),
              "vkCreateRenderPass(scene)");
    }

    // DOOM-0170 L2b — the SSAO pass: a single R8 colour attachment (the half-res occlusion
    // image), no depth. Contents are fully written by the full-screen ssao.frag, so loadOp is
    // DONT_CARE; it is left in SHADER_READ_ONLY for the composite to sample. The subpass->
    // EXTERNAL dependency publishes the AO write to the composite's fragment read.
    {
        VkAttachmentDescription aatt = {};
        aatt.format         = VK_FORMAT_R8_UNORM;
        aatt.samples        = VK_SAMPLE_COUNT_1_BIT;
        aatt.loadOp         = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        aatt.storeOp        = VK_ATTACHMENT_STORE_OP_STORE;
        aatt.stencilLoadOp  = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        aatt.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        aatt.initialLayout  = VK_IMAGE_LAYOUT_UNDEFINED;
        aatt.finalLayout    = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        VkAttachmentReference aref = { 0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL };
        VkSubpassDescription asub = {};
        asub.pipelineBindPoint    = VK_PIPELINE_BIND_POINT_GRAPHICS;
        asub.colorAttachmentCount = 1;
        asub.pColorAttachments    = &aref;
        VkSubpassDependency adep[2] = {};
        adep[0].srcSubpass = VK_SUBPASS_EXTERNAL;   // DIRECT target read is ordered by the
        adep[0].dstSubpass = 0;                     // explicit barrier in Present; this just
        adep[0].srcStageMask  = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;   // chains the colour write
        adep[0].dstStageMask  = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        adep[0].srcAccessMask = VK_ACCESS_SHADER_READ_BIT;
        adep[0].dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        adep[1].srcSubpass = 0;                     // publish the AO write to the composite read
        adep[1].dstSubpass = VK_SUBPASS_EXTERNAL;
        adep[1].srcStageMask  = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        adep[1].dstStageMask  = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
        adep[1].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        adep[1].dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        VkRenderPassCreateInfo arpci = {};
        arpci.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
        arpci.attachmentCount = 1;
        arpci.pAttachments    = &aatt;
        arpci.subpassCount    = 1;
        arpci.pSubpasses      = &asub;
        arpci.dependencyCount = 2;
        arpci.pDependencies   = adep;
        Check(vkCreateRenderPass(g.device, &arpci, nullptr, &g.aoPass),
              "vkCreateRenderPass(ao)");
    }

    // DOOM-0379: the melt's capture pass, renderPass's twin drawn into g.wipeImage, so the
    // composite and weapon pipelines built for renderPass draw in it. Colour stays in
    // COLOR_ATTACHMENT on both sides and RecordWipeCapture moves it, explicitly, before
    // and after: PRESENT_SRC is not a legal layout for an image that is not the
    // swapchain's. LOAD keeps a traced world blitted in first. `dep` is untouched, as below.
    {
        VkAttachmentDescription watt[2] = { att[0], att[1] };
        watt[0].loadOp        = VK_ATTACHMENT_LOAD_OP_LOAD;
        watt[0].initialLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        watt[0].finalLayout   = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        VkRenderPassCreateInfo wrpci = rpci;
        wrpci.pAttachments = watt;
        Check(vkCreateRenderPass(g.device, &wrpci, nullptr, &g.wipePass),
              "vkCreateRenderPass(wipe)");
    }

    // DOOM-0094: a LOAD-variant for the path-traced present path. RecordRtTrace blits
    // the traced world to the swapchain and leaves it in PRESENT_SRC; this pass LOADs
    // that colour (loadOp=LOAD, initialLayout PRESENT_SRC) and draws the weapon + the
    // 2D overlay on top, handing the image back in PRESENT_SRC. On an rtDirect frame there
    // is nothing to keep, and sharpen.frag draws the world first. Depth is still cleared
    // (the weapon is a screen-space psprite that always sits on top). Same attachment
    // formats, so it is render-pass-compatible with g.framebuffers and the pipelines.
    // DOOM-0115 family 2: only the loadOp/initialLayout may differ here — those two
    // are the exemptions compatibility allows. `dep` is deliberately left UNTOUCHED
    // (it already carries the TRANSFER src that orders the incoming blit); mutating
    // it here is what made this pass incompatible with the framebuffers/pipelines
    // it is used with.
    // att[0] is changed IN PLACE, on purpose: this is the last pass built from it.
    att[0].loadOp        = VK_ATTACHMENT_LOAD_OP_LOAD;
    att[0].initialLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;   // keep the blitted trace
    Check(vkCreateRenderPass(g.device, &rpci, nullptr, &g.rtOverlayPass),
          "vkCreateRenderPass(rtOverlay)");
}

void CreateFramebuffers()
{
    g.framebuffers.resize(g.imageViews.size());
    for (size_t i = 0; i < g.imageViews.size(); ++i)
    {
        VkImageView attach[2] = { g.imageViews[i], g.depthView };
        VkFramebufferCreateInfo fci = {};
        fci.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
        fci.renderPass = g.renderPass;
        fci.attachmentCount = 2;
        fci.pAttachments = attach;
        fci.width = g.extent.width;
        fci.height = g.extent.height;
        fci.layers = 1;
        Check(vkCreateFramebuffer(g.device, &fci, nullptr, &g.framebuffers[i]),
              "vkCreateFramebuffer");
    }

    // DOOM-0170 L2a: the single off-screen scene framebuffer (scene colour + the shared
    // depth), bound by scenePass. CreateSceneTarget (which makes g.sceneView) runs before
    // this in both the init and resize paths.
    // DOOM-0170 L2b — attachment order matches g.scenePass: AMBIENT, DIRECT, depth.
    VkImageView sattach[3] = { g.sceneView, g.sceneDirView, g.depthView };
    VkFramebufferCreateInfo sfci = {};
    sfci.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
    sfci.renderPass = g.scenePass;
    sfci.attachmentCount = 3;
    sfci.pAttachments = sattach;
    sfci.width = g.extent.width;
    sfci.height = g.extent.height;
    sfci.layers = 1;
    Check(vkCreateFramebuffer(g.device, &sfci, nullptr, &g.sceneFb),
          "vkCreateFramebuffer(scene)");

    // DOOM-0170 L2b — the half-res SSAO framebuffer (one R8 colour attachment, no depth).
    VkFramebufferCreateInfo afci = {};
    afci.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
    afci.renderPass = g.aoPass;
    afci.attachmentCount = 1;
    afci.pAttachments = &g.aoView;
    afci.width = g.aoExtent.width;
    afci.height = g.aoExtent.height;
    afci.layers = 1;
    Check(vkCreateFramebuffer(g.device, &afci, nullptr, &g.aoFb),
          "vkCreateFramebuffer(ao)");
}

VkShaderModule MakeShader(const unsigned char* code, unsigned len)
{
    VkShaderModuleCreateInfo ci = {};
    ci.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    ci.codeSize = len;
    ci.pCode = reinterpret_cast<const uint32_t*>(code);
    VkShaderModule m = VK_NULL_HANDLE;
    Check(vkCreateShaderModule(g.device, &ci, nullptr, &m), "vkCreateShaderModule");
    return m;
}

// The most sampled images one stage, and one set, may bind on this device.
static uint64_t SampledImageRoom()
{
    VkPhysicalDeviceProperties pdp = {};
    vkGetPhysicalDeviceProperties(g.phys, &pdp);
    const VkPhysicalDeviceLimits& lim = pdp.limits;
    uint64_t room = lim.maxPerStageDescriptorSampledImages;
    room = std::min<uint64_t>(room, lim.maxPerStageDescriptorSamplers);
    room = std::min<uint64_t>(room, lim.maxDescriptorSetSampledImages);
    room = std::min<uint64_t>(room, lim.maxDescriptorSetSamplers);
    return room;
}

// DOOM-0273 §4.2: the bindless material array's size. The paletted images always; the
// walls' and flats' surface maps after them only where the device can bind those too
// (with the two fixed bindings). Where it cannot, the array keeps its old size and the
// feature is off for the session -- the game never stops for it. CreateDescriptors,
// InitPaletteAndDescriptorSet and CreateHdSetLayout all size from this one answer.
static uint32_t BindlessMaterialCount()
{
    const uint64_t pal  = (uint64_t)RB_MaterialCount();
    const uint64_t surf = (uint64_t)RB_SurfaceMapCount();
    return (uint32_t)(pal + surf + 2 <= SampledImageRoom() ? pal + surf : pal);
}

// Creates the raster materials set layout (g.dsLayout: PLAYPAL LUT, HUD overlay, the
// bindless material array), four samplers (nearest/repeat texSampler, linear hdSampler
// and hdAnisoSampler, linear/clamp compositeSampler), the composite and SSAO descriptor
// layouts with their sets and pipeline layouts, and the shadow-map descriptor layout.
void CreateDescriptors()
{
    // Three bindings: PLAYPAL LUT (0) + HUD/menu overlay (1) are single images the
    // title screen needs before any level; the bindless material array (2) is a
    // variable-count array of every wall/flat/sprite image, written once the atlas
    // is built (UploadAtlas). The variable-count binding must be the highest, and
    // PARTIALLY_BOUND lets the set be valid at the title screen with the material
    // slot still unwritten (the overlay pass never samples it).
    const uint32_t paletteMaterialCount = (uint32_t)RB_MaterialCount();   // without the surface maps

    // DOOM-0221: the count is every texture, flat and sprite the WAD declares. A layout
    // asking for more sampled images than the device allows is invalid usage, not a
    // failure the driver must report, so compare first and stop with the numbers. The
    // two fixed bindings count against the same limits. CreateHdSetLayout clamps the HD
    // array the same way (DOOM-0410); this array cannot be clamped, because every
    // material id the level mesh carries indexes it.
    {
        const uint64_t room = SampledImageRoom();
        if ((uint64_t)paletteMaterialCount + 2 > room)
            I_Error("R_Vulkan: the WAD declares %u textures, flats and sprites; this "
                    "graphics device can bind %llu images at once",
                    paletteMaterialCount, (unsigned long long)room);
    }

    VkDescriptorSetLayoutBinding binds[3] = {};
    // PLAYPAL LUT (0) and the bindless material array (2) are also read by the
    // path-tracer compute megakernel (DOOM-0009 step 3a, pathtrace.comp set 1),
    // which binds this very set, so they carry COMPUTE as well as FRAGMENT. The
    // HUD/menu overlay (1) is fragment-only (the trace never samples it). Adding a
    // stage is permissive — it does not alter the raster pass (INV-10).
    binds[0].binding = 0;   // PLAYPAL LUT
    binds[0].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    binds[0].descriptorCount = 1;
    binds[0].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT | VK_SHADER_STAGE_COMPUTE_BIT;
    binds[1].binding = 1;   // 2D HUD/menu overlay (R8 screens[0] indices)
    binds[1].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    binds[1].descriptorCount = 1;
    binds[1].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    binds[2].binding = 2;   // bindless material array (R8 palette-index images, then
                            // DOOM-0273's RGBA8 surface maps where they fit)
    binds[2].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    binds[2].descriptorCount = BindlessMaterialCount();
    binds[2].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT | VK_SHADER_STAGE_COMPUTE_BIT;

    VkDescriptorBindingFlags flags[3] = {
        0, 0,
        VK_DESCRIPTOR_BINDING_VARIABLE_DESCRIPTOR_COUNT_BIT |
        VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT,
    };
    VkDescriptorSetLayoutBindingFlagsCreateInfo bfci = {};
    bfci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO;
    bfci.bindingCount = 3;
    bfci.pBindingFlags = flags;

    VkDescriptorSetLayoutCreateInfo dlci = {};
    dlci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    dlci.pNext = &bfci;
    dlci.bindingCount = 3;
    dlci.pBindings = binds;
    Check(vkCreateDescriptorSetLayout(g.device, &dlci, nullptr, &g.dsLayout),
          "vkCreateDescriptorSetLayout");

    VkSamplerCreateInfo sci = {};
    sci.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    sci.magFilter = VK_FILTER_NEAREST;          // paletted art: point sampling
    sci.minFilter = VK_FILTER_NEAREST;
    sci.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    sci.addressModeU = VK_SAMPLER_ADDRESS_MODE_REPEAT;   // per-image native tiling
    sci.addressModeV = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    Check(vkCreateSampler(g.device, &sci, nullptr, &g.texSampler), "vkCreateSampler");

    // DOOM-0042: HD material sampler — linear filtering + full mip chain + REPEAT
    // tiling (walls tile U 0..N). Distinct from the nearest paletted g.texSampler.
    VkSamplerCreateInfo hsci = {};
    hsci.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    hsci.magFilter = VK_FILTER_LINEAR;
    hsci.minFilter = VK_FILTER_LINEAR;
    hsci.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
    hsci.addressModeU = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    hsci.addressModeV = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    hsci.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    hsci.maxLod = VK_LOD_CLAMP_NONE;
    Check(vkCreateSampler(g.device, &hsci, nullptr, &g.hdSampler), "vkCreateSampler(hd)");
    // DOOM-0600: the hdTex[] maps get anisotropic filtering, so a grazing floor or wall reads
    // the mip its narrow footprint axis wants instead of its wide one. The raster view's
    // derivatives and the traced view's ray-cone gradients (pathtrace.comp HD_TEX) both
    // drive it. surfViews and the fog volume keep hdSampler.
    if (g.anisoSupported) {
        VkPhysicalDeviceProperties pdp = {};
        vkGetPhysicalDeviceProperties(g.phys, &pdp);
        hsci.anisotropyEnable = VK_TRUE;
        hsci.maxAnisotropy    = std::min(16.0f, pdp.limits.maxSamplerAnisotropy);
    }
    Check(vkCreateSampler(g.device, &hsci, nullptr, &g.hdAnisoSampler), "vkCreateSampler(hd aniso)");

    // DOOM-0170 L2a step 2: the composite samples a render-scaled scene target and
    // upscales it to the swapchain, so it wants linear filtering (smooth, not blocky)
    // and clamp-to-edge (the scene fills only the [0,scale] corner of a full-size
    // image -- repeat would fold the far edge back in at the seam).
    VkSamplerCreateInfo lci = {};
    lci.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    lci.magFilter = VK_FILTER_LINEAR;
    lci.minFilter = VK_FILTER_LINEAR;
    lci.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    lci.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    lci.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    lci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    Check(vkCreateSampler(g.device, &lci, nullptr, &g.compositeSampler),
          "vkCreateSampler(composite)");

    // DOOM-0170 L2a composite descriptor: its own layout/pool/set of combined-image-
    // samplers (listed below) + a pipeline layout binding only it. Separate from
    // g.dsLayout so the variable-count material array there stays the last binding.
    {
        // DOOM-0170 L2b — three combined-image-samplers: binding 0 = AMBIENT scene target,
        // binding 1 = DIRECT scene target, binding 2 = the half-res SSAO factor. The composite
        // outputs DIRECT + AO×AMBIENT.
        // DOOM-0331 L3 (§5) — binding 3 = the blurred bloom (bloomImage[2]). It is bound on
        // every frame, bloom Off included: the combine is gated by the intensity push being
        // 0, not by the descriptor, which is why the target is parked SHADER_READ_ONLY at
        // creation rather than left UNDEFINED on a frame where no dispatch ran.
        VkDescriptorSetLayoutBinding compositeBinds[4] = {};
        compositeBinds[0].binding = 0;
        compositeBinds[0].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        compositeBinds[0].descriptorCount = 1;
        compositeBinds[0].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
        compositeBinds[1] = compositeBinds[0]; compositeBinds[1].binding = 1;
        compositeBinds[2] = compositeBinds[0]; compositeBinds[2].binding = 2;
        compositeBinds[3] = compositeBinds[0]; compositeBinds[3].binding = 3;
        VkDescriptorSetLayoutCreateInfo clci = {};
        clci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
        clci.bindingCount = 4;
        clci.pBindings = compositeBinds;
        Check(vkCreateDescriptorSetLayout(g.device, &clci, nullptr, &g.compositeDsLayout),
              "vkCreateDescriptorSetLayout(composite)");

        VkDescriptorPoolSize cps = { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 4 };
        VkDescriptorPoolCreateInfo cdpci = {};
        cdpci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
        cdpci.maxSets = 1;
        cdpci.poolSizeCount = 1;
        cdpci.pPoolSizes = &cps;
        Check(vkCreateDescriptorPool(g.device, &cdpci, nullptr, &g.compositeDsPool),
              "vkCreateDescriptorPool(composite)");

        VkDescriptorSetAllocateInfo cdsai = {};
        cdsai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
        cdsai.descriptorPool = g.compositeDsPool;
        cdsai.descriptorSetCount = 1;
        cdsai.pSetLayouts = &g.compositeDsLayout;
        Check(vkAllocateDescriptorSets(g.device, &cdsai, &g.compositeDs),
              "vkAllocateDescriptorSets(composite)");

        // DOOM-0170 L2a step 2: the push block (g.lastCoPush) leads with a vec2, the
        // fraction of the scene target the render-scaled world actually filled, so composite.frag
        // samples only that [0,scale] corner and upscales it to the full swapchain.
        VkPushConstantRange cpc = {};
        cpc.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
        cpc.offset = 0;
        cpc.size = sizeof g.lastCoPush;   // vec2 uvScale + aoEnable + bloomIntensity
                                          // + DOOM-0455 fixedMode
        VkPipelineLayoutCreateInfo cplci = {};
        cplci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
        cplci.setLayoutCount = 1;
        cplci.pSetLayouts = &g.compositeDsLayout;
        cplci.pushConstantRangeCount = 1;
        cplci.pPushConstantRanges = &cpc;
        Check(vkCreatePipelineLayout(g.device, &cplci, nullptr, &g.compositePipeLayout),
              "vkCreatePipelineLayout(composite)");
    }

    // DOOM-0170 L2b — the SSAO pass descriptor + pipeline layout: one combined-image-sampler
    // (the DIRECT scene target, whose alpha carries the packed depth) + an 8-float push block
    // (uvScale, tanH, aspect, radius, bias, intensity, power). Separate small set/pool/layout,
    // like the composite's, so it stays independent of the material set's variable-count array.
    {
        VkDescriptorSetLayoutBinding sb = {};
        sb.binding = 0;
        sb.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        sb.descriptorCount = 1;
        sb.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
        VkDescriptorSetLayoutCreateInfo slci = {};
        slci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
        slci.bindingCount = 1;
        slci.pBindings = &sb;
        Check(vkCreateDescriptorSetLayout(g.device, &slci, nullptr, &g.ssaoDsLayout),
              "vkCreateDescriptorSetLayout(ssao)");

        VkDescriptorPoolSize sps = { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1 };
        VkDescriptorPoolCreateInfo sdpci = {};
        sdpci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
        sdpci.maxSets = 1;
        sdpci.poolSizeCount = 1;
        sdpci.pPoolSizes = &sps;
        Check(vkCreateDescriptorPool(g.device, &sdpci, nullptr, &g.ssaoDsPool),
              "vkCreateDescriptorPool(ssao)");

        VkDescriptorSetAllocateInfo sdsai = {};
        sdsai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
        sdsai.descriptorPool = g.ssaoDsPool;
        sdsai.descriptorSetCount = 1;
        sdsai.pSetLayouts = &g.ssaoDsLayout;
        Check(vkAllocateDescriptorSets(g.device, &sdsai, &g.ssaoDs),
              "vkAllocateDescriptorSets(ssao)");

        VkPushConstantRange spc = {};
        spc.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
        spc.offset = 0;
        spc.size = 8 * sizeof(float);
        VkPipelineLayoutCreateInfo splci = {};
        splci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
        splci.setLayoutCount = 1;
        splci.pSetLayouts = &g.ssaoDsLayout;
        splci.pushConstantRangeCount = 1;
        splci.pPushConstantRanges = &spc;
        Check(vkCreatePipelineLayout(g.device, &splci, nullptr, &g.aoPipeLayout),
              "vkCreatePipelineLayout(ssao)");
    }

    // DOOM-0170 L2c — the flashlight shadow map's set-1 layout for the world pipeline:
    // the depth map (binding 0) + the lightVP uniform buffer (binding 1), both read by
    // mesh.frag. Kept a separate set (not appended to g.dsLayout) because that set's
    // variable-count material array must stay its last binding. The descriptor SET, image
    // and buffer are created later in CreateShadowResources; only the layout is needed
    // here so CreatePipeline can put it at set 1 of the world pipeline layout.
    {
        VkDescriptorSetLayoutBinding sb[2] = {};
        sb[0].binding = 0;   // shadow depth map
        sb[0].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        sb[0].descriptorCount = 1;
        sb[0].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
        sb[1].binding = 1;   // lightVP
        sb[1].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        sb[1].descriptorCount = 1;
        sb[1].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
        VkDescriptorSetLayoutCreateInfo slci = {};
        slci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
        slci.bindingCount = 2;
        slci.pBindings = sb;
        Check(vkCreateDescriptorSetLayout(g.device, &slci, nullptr, &g.shadowDsLayout),
              "vkCreateDescriptorSetLayout(shadow)");
    }
}

// DOOM-0170 L2a: point every set that reads the scene targets at their current views: the
// composite and SSAO sets, then the RT tone-map set (UpdateRtTonemapDescriptor), the bloom
// bright pass and the two bloom blurs. The scene images are recreated on every resize, so
// this runs after each CreateSceneTarget. Each group after the first has its own guard and
// returns early while its set or views do not exist yet, which skips the groups after it.
void RepointSceneTargetDescriptors()
{
    // DOOM-0331 L3: bloomView[2] joins the guard because it is now composite binding 3, and a
    // partially-written set is a validation error at bind time. All of these views come out of
    // CreateSceneTarget together, so this is one condition, not a new failure mode.
    if (!g.compositeDs || !g.sceneView || !g.sceneDirView || !g.aoView || !g.ssaoDs
        || !g.bloomView[2])
        return;
    // DOOM-0170 L2b — composite: binding 0 = AMBIENT, 1 = DIRECT, 2 = the half-res AO factor.
    // The SSAO set samples the DIRECT target (its alpha carries the packed depth). All use the
    // linear+clamp composite sampler (smooth upscale). Recreated on every resize.
    // ii[3] is DOOM-0331 L3's addition: the blurred bloom, sampled through the same
    // linear+clamp sampler so its quarter-res halo upscales smoothly to the swapchain.
    VkDescriptorImageInfo ii[4] = {};
    ii[0].sampler = g.compositeSampler;
    ii[0].imageView = g.sceneView;
    ii[0].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    ii[1] = ii[0]; ii[1].imageView = g.sceneDirView;
    ii[2] = ii[0]; ii[2].imageView = g.aoView;
    ii[3] = ii[0]; ii[3].imageView = g.bloomView[2];
    VkWriteDescriptorSet w[5] = {};
    w[0].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    w[0].dstSet = g.compositeDs;
    w[0].dstBinding = 0;
    w[0].descriptorCount = 1;
    w[0].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    w[0].pImageInfo = &ii[0];
    w[1] = w[0]; w[1].dstBinding = 1; w[1].pImageInfo = &ii[1];
    w[2] = w[0]; w[2].dstBinding = 2; w[2].pImageInfo = &ii[2];
    w[3] = w[0]; w[3].dstBinding = 3; w[3].pImageInfo = &ii[3];
    // The SSAO pass's own set samples the DIRECT target for the packed depth.
    w[4] = w[0]; w[4].dstSet = g.ssaoDs; w[4].dstBinding = 0; w[4].pImageInfo = &ii[1];
    vkUpdateDescriptorSets(g.device, 5, w, 0, nullptr);

    // DOOM-0345 R1: bloomImage[2] is rt_tonemap's third binding and is recreated here, on
    // the scene-target path, while its other two come from CreateRtTargets. Re-point from
    // both; the write early-outs until every view exists.
    UpdateRtTonemapDescriptor();

    // DOOM-0331 L2 — the bright pass reads the same three targets through the same sampler
    // (bindings 0/1/2, so its fetches match the composite's) and writes bloomImage[0] as a
    // storage image (binding 3). All four views are recreated on resize, so this rides the
    // same re-point. Its own guard, mirroring the early-out above: the set and the views
    // come from different create paths, and neither may be written before it exists.
    if (!g.bloomExtractDs || !g.bloomView[0])
        return;
    VkDescriptorImageInfo bi[4] = { ii[0], ii[1], ii[2], {} };
    bi[3].imageView   = g.bloomView[0];
    bi[3].imageLayout = VK_IMAGE_LAYOUT_GENERAL;
    VkWriteDescriptorSet bw[4] = {};
    for (uint32_t i = 0; i < 4; i++)
    {
        bw[i].sType           = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        bw[i].dstSet          = g.bloomExtractDs;
        bw[i].dstBinding      = i;
        bw[i].descriptorCount = 1;
        bw[i].descriptorType  = (i < 3) ? VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER
                                        : VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
        bw[i].pImageInfo      = &bi[i];
    }
    vkUpdateDescriptorSets(g.device, 4, bw, 0, nullptr);

    // DOOM-0331 L3 — the two blur sets, the ping-pong written out explicitly: set 0 reads
    // bloomImage[0] (half) and writes [1] (quarter); set 1 reads [1] and writes [2]. The read
    // binding declares SHADER_READ_ONLY_OPTIMAL and the write binding GENERAL, which is the
    // layout each image is actually in at the moment that dispatch runs -- the per-frame
    // barriers in RB_Vulkan_Present move them there and back.
    if (!g.bloomBlurDs[0] || !g.bloomView[1])
        return;
    VkDescriptorImageInfo blri[2] = { ii[0], ii[0] };   // read: sampler + SHADER_READ layout
    blri[0].imageView = g.bloomView[0];
    blri[1].imageView = g.bloomView[1];
    VkDescriptorImageInfo blwi[2] = {};                 // write: storage image, GENERAL
    blwi[0].imageView   = g.bloomView[1];
    blwi[0].imageLayout = VK_IMAGE_LAYOUT_GENERAL;
    blwi[1] = blwi[0]; blwi[1].imageView = g.bloomView[2];
    VkWriteDescriptorSet blw[4] = {};
    for (uint32_t p = 0; p < 2; p++)
    {
        blw[2 * p].sType           = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        blw[2 * p].dstSet          = g.bloomBlurDs[p];
        blw[2 * p].dstBinding      = 0;
        blw[2 * p].descriptorCount = 1;
        blw[2 * p].descriptorType  = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        blw[2 * p].pImageInfo      = &blri[p];
        blw[2 * p + 1] = blw[2 * p];
        blw[2 * p + 1].dstBinding     = 1;
        blw[2 * p + 1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
        blw[2 * p + 1].pImageInfo     = &blwi[p];
    }
    vkUpdateDescriptorSets(g.device, 4, blw, 0, nullptr);
}

// The world pipeline, its mesh.frag variants and the weapon's twin, compiled together.
static void BuildWorldPipelines(const VkGraphicsPipelineCreateInfo& pci,
                                const VkPipelineShaderStageCreateInfo* stages,
                                const VkPipelineRasterizationStateCreateInfo& rs,
                                const VkPipelineDepthStencilStateCreateInfo& ds,
                                const VkPipelineDepthStencilStateCreateInfo& skyDs,
                                const VkPipelineColorBlendAttachmentState& cba,
                                const VkPipelineColorBlendStateCreateInfo& cbScene,
                                const VkPipelineColorBlendStateCreateInfo& cb,
                                VkShaderModule fragOverlay)
{
    // DOOM-0769: the world pipeline, its variants and the weapon's twin each compile
    // mesh.frag, about 100 ms apiece with no shader cache and 15 ms from the driver's. Each
    // is queued here and built on a worker thread below. Everything a queued info points at
    // must keep its value until those threads have joined. pci itself is never changed: each
    // variant copies it and sets what differs.
    struct QueuedPipeline { VkGraphicsPipelineCreateInfo info; VkPipeline* out; const char* what; VkResult result; };
    std::vector<QueuedPipeline> queued;
    auto queue = [&](const VkGraphicsPipelineCreateInfo& info, VkPipeline* out, const char* what) {
        queued.push_back({ info, out, what, VK_ERROR_UNKNOWN });
    };
    queue(pci, &g.pipeline, "vkCreateGraphicsPipelines");

    // mesh.frag's bool specialization constants, by constant_id. A variant turns on a run of
    // specOnEntries; the rest keep the shader's default, off.
    enum : uint32_t { SPEC_HD_PIPELINE = 0, SPEC_SPECTRE_MASK = 1, SPEC_NO_SPECULAR = 2,
                    SPEC_SOLID_LEVEL = 3 };
    const VkBool32 specOn = VK_TRUE;
    const VkSpecializationMapEntry specOnEntries[5] = {
        { SPEC_SPECTRE_MASK, 0, sizeof specOn },
        { SPEC_NO_SPECULAR,  0, sizeof specOn },
        { SPEC_HD_PIPELINE,  0, sizeof specOn },
        { SPEC_SOLID_LEVEL,  0, sizeof specOn },
        { SPEC_NO_SPECULAR,  0, sizeof specOn },   // again, to stand beside SOLID_LEVEL alone
    };
    auto specRun = [&](uint32_t first, uint32_t count) {
        return VkSpecializationInfo{ count, &specOnEntries[first], sizeof specOn, &specOn };
    };

    // DOOM-0182: the same, with mesh.frag's kHdPipeline on. Sky, weapon and sprites never
    // read an HD map, so only the world gets a twin.
    const VkSpecializationInfo hdSi = specRun(2, 1);
    VkPipelineShaderStageCreateInfo hdStages[2] = { stages[0], stages[1] };
    hdStages[1].pSpecializationInfo = &hdSi;
    VkGraphicsPipelineCreateInfo hdPci = pci;
    hdPci.pStages = hdStages;
    queue(hdPci, &g.hdPipeline, "vkCreateGraphicsPipelines(hd)");

    // DOOM-0680: both again with mesh.frag's kNoSpecular on, drawn while the Specular
    // setting is off. The setting is uniform for the frame, so the shader would skip the
    // highlight anyway, but compiled out the light loop runs about 8% faster.
    const VkSpecializationInfo nsPlain = specRun(1, 1);
    const VkSpecializationInfo nsHd = specRun(1, 2);
    VkPipelineShaderStageCreateInfo nsStages[2] = { stages[0], stages[1] };
    VkPipelineShaderStageCreateInfo hdNsStages[2] = { stages[0], stages[1] };
    nsStages[1].pSpecializationInfo = &nsPlain;
    hdNsStages[1].pSpecializationInfo = &nsHd;
    VkGraphicsPipelineCreateInfo nsPci = pci, hdNsPci = pci;
    nsPci.pStages = nsStages;
    hdNsPci.pStages = hdNsStages;
    queue(nsPci, &g.noSpecPipeline, "vkCreateGraphicsPipelines(no spec)");
    queue(hdNsPci, &g.hdNoSpecPipeline, "vkCreateGraphicsPipelines(hd, no spec)");

    // DOOM-0718: the same four with kSolidLevel on, in both stages: mesh.vert drops the
    // cut-outs and back faces, which mesh.frag would otherwise have to discard. A stage ignores a constant it does not have.
    const VkSpecializationInfo solidSi[2][2] = { { specRun(3, 1), specRun(3, 2) },
                                                 { specRun(2, 2), specRun(1, 3) } };
    VkPipelineShaderStageCreateInfo solidStages[2][2][2];
    for (int hd = 0; hd < 2; hd++)
        for (int ns = 0; ns < 2; ns++)
        {
            for (int s = 0; s < 2; s++)
            {
                solidStages[hd][ns][s] = stages[s];
                solidStages[hd][ns][s].pSpecializationInfo = &solidSi[hd][ns];
            }
            VkGraphicsPipelineCreateInfo solidPci = pci;
            solidPci.pStages = solidStages[hd][ns];
            queue(solidPci, &g.solidPipeline[hd][ns], "vkCreateGraphicsPipelines(solid)");
        }

    // DOOM-0508: mesh.frag's kSpectreMask on, writing alpha and nothing else. Both targets
    // take the same mask because differing ones need the independentBlend feature. No depth
    // write, so what stands behind a Spectre was drawn and stays bendable. Alpha blends by
    // MAX: AMBIENT's mark (2 + phase) beats every alpha behind it, and DIRECT's -1.0 loses
    // to every depth tag but a world sprite's, so the sky keeps its far tag (DOOM-0550).
    const VkSpecializationInfo maskSi = specRun(0, 1);
    VkPipelineShaderStageCreateInfo maskStages[2] = { stages[0], stages[1] };
    maskStages[1].pSpecializationInfo = &maskSi;
    VkPipelineColorBlendAttachmentState cbaMask[2] = { cba, cba };
    for (VkPipelineColorBlendAttachmentState& a : cbaMask)
    {
        a.colorWriteMask      = VK_COLOR_COMPONENT_A_BIT;
        a.blendEnable         = VK_TRUE;
        a.srcColorBlendFactor = a.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        a.dstColorBlendFactor = a.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        a.colorBlendOp        = a.alphaBlendOp        = VK_BLEND_OP_MAX;
    }
    VkPipelineColorBlendStateCreateInfo cbMask = cbScene;
    cbMask.pAttachments = cbaMask;
    VkPipelineDepthStencilStateCreateInfo dsMask = ds;
    dsMask.depthWriteEnable = VK_FALSE;
    VkGraphicsPipelineCreateInfo maskPci = pci;
    maskPci.pStages = maskStages;
    maskPci.pColorBlendState = &cbMask;
    maskPci.pDepthStencilState = &dsMask;
    queue(maskPci, &g.spectrePipeline, "vkCreateGraphicsPipelines(spectre)");

    // Sky variant: identical, but with depth test + write off so the full-screen
    // backdrop always paints and never occludes the world drawn over it.
    VkGraphicsPipelineCreateInfo skyPci = pci;
    skyPci.pDepthStencilState = &skyDs;
    queue(skyPci, &g.skyPipeline, "vkCreateGraphicsPipelines(sky)");

    // Wireframe variant of the world pipeline (debug view). Same mesh shaders and
    // depth-tested state, only polygonMode LINE, in its own copy of rs. Skipped without
    // the feature.
    VkPipelineRasterizationStateCreateInfo wireRs = rs;
    wireRs.polygonMode = VK_POLYGON_MODE_LINE;
    if (g.wireSupported)
    {
        VkGraphicsPipelineCreateInfo wirePci = pci;
        wirePci.pRasterizationState = &wireRs;
        queue(wirePci, &g.wirePipeline, "vkCreateGraphicsPipelines(wire)");
    }

    // DOOM-0170 L2a step 3: 8-bit twin of the world pipeline for the RT weapon overlay.
    // The scene pipelines above target the float g.scenePass, so they cannot draw onto the
    // 8-bit swapchain; RecordRtOverlay draws the weapon over the traced world and needs a
    // renderPass-compatible pipeline. Identical state (FILL, depth-on) — only the pass
    // differs.
    VkGraphicsPipelineCreateInfo rwPci = pci;
    rwPci.pColorBlendState = &cb;   // DOOM-0170 L2b: 1 attachment for the swapchain renderPass
    rwPci.renderPass = g.renderPass;
    // DOOM-0170 L2b — the weapon overlay uses the SINGLE_TARGET mesh.frag (combined colour to
    // location 0) so it matches this 1-attachment pass.
    VkPipelineShaderStageCreateInfo rwStages[2] = { stages[0], stages[1] };
    rwStages[1].module = fragOverlay;
    rwPci.pStages = rwStages;
    queue(rwPci, &g.rtWeaponPipeline, "vkCreateGraphicsPipelines(rtWeapon)");

    {
        // Up to four at once, as the surface-map derive runs (DOOM-0681).
        std::atomic<int> next{ 0 };
        auto build = [&]() {
            for (int i; (i = next++) < (int)queued.size();)
                queued[i].result = vkCreateGraphicsPipelines(g.device, VK_NULL_HANDLE, 1, &queued[i].info,
                                                             nullptr, queued[i].out);
        };
        const unsigned extra = std::min(3u, std::max(1u, std::thread::hardware_concurrency()) - 1);
        std::vector<std::thread> builders;
        AddThreads(builders, extra, build);
        build();
        for (std::thread& t : builders)
            t.join();
#ifdef __GLIBC__
        // What the driver's compiler allocated on each builder thread stays in that thread's
        // malloc arena after the thread ends; hand it back, or the game holds it all session.
        malloc_trim(0);
#endif
        for (const QueuedPipeline& q : queued)
            Check(q.result, q.what);
    }
}

// DOOM-0170 L2c: flashlight cast-shadow map depth pass (Pass A). Same mesh vertex
// layout (reuses `vin`), but shadow shaders, no colour attachment (depth-only), a
// depth bias against shadow acne, and the g.shadowPass/g.shadowPipeLayout built in
// CreateShadowResources. Rendered each torch-on frame before the scene pass.
static void BuildShadowPipeline(const VkGraphicsPipelineCreateInfo& pci,
                                const VkPipelineShaderStageCreateInfo* stages,
                                const VkVertexInputAttributeDescription* attrs,
                                const VkPipelineVertexInputStateCreateInfo& vin,
                                const VkPipelineRasterizationStateCreateInfo& rs,
                                const VkPipelineDepthStencilStateCreateInfo& ds)
{
    VkShaderModule svVert = MakeShader(shadow_vert_spv, shadow_vert_spv_len);
    VkShaderModule svFrag = MakeShader(shadow_frag_spv, shadow_frag_spv_len);
    VkPipelineShaderStageCreateInfo svStages[2] = { stages[0], stages[1] };
    svStages[0].module = svVert;
    svStages[1].module = svFrag;

    VkPipelineRasterizationStateCreateInfo svRs = rs;   // FILL, cull-none
    svRs.depthBiasEnable = VK_TRUE;
    svRs.depthBiasConstantFactor = 1.25f;   // push casters slightly further from the
    svRs.depthBiasSlopeFactor    = 1.75f;   // light so self-shadow acne does not creep

    VkPipelineColorBlendStateCreateInfo svCb = {};   // depth-only: zero colour attachments
    svCb.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    svCb.attachmentCount = 0;

    // shadow.vert consumes only position/UV/texnum/flags (no normal, no sector light),
    // so describe just those 4 attributes — same binding/stride, fewer locations — to
    // keep the validator quiet about unconsumed inputs.
    VkVertexInputAttributeDescription svAttrs[4] = { attrs[0], attrs[2], attrs[4], attrs[5] };
    VkPipelineVertexInputStateCreateInfo svVin = vin;
    svVin.vertexAttributeDescriptionCount = 4;
    svVin.pVertexAttributeDescriptions = svAttrs;

    VkGraphicsPipelineCreateInfo svPci = pci;
    svPci.pStages = svStages;
    svPci.pVertexInputState = &svVin;
    svPci.pRasterizationState = &svRs;
    svPci.pColorBlendState = &svCb;
    svPci.pDepthStencilState = &ds;
    svPci.layout = g.shadowPipeLayout;
    svPci.renderPass = g.shadowPass;
    svPci.subpass = 0;
    Check(vkCreateGraphicsPipelines(g.device, VK_NULL_HANDLE, 1, &svPci, nullptr,
                                    &g.shadowPipeline), "vkCreateGraphicsPipelines(shadow)");

    // DOOM-0718: the level's solid faces need depth alone, so no fragment stage.
    const VkBool32 on = VK_TRUE;
    const VkSpecializationMapEntry solidLevel = { 0, 0, sizeof on };   // shadow.vert's kSolidLevel
    const VkSpecializationInfo solidSi = { 1, &solidLevel, sizeof on, &on };
    svStages[0].pSpecializationInfo = &solidSi;
    svPci.stageCount = 1;
    Check(vkCreateGraphicsPipelines(g.device, VK_NULL_HANDLE, 1, &svPci, nullptr,
                                    &g.shadowSolidPipeline), "vkCreateGraphicsPipelines(shadow solid)");
    vkDestroyShaderModule(g.device, svVert, nullptr);
    vkDestroyShaderModule(g.device, svFrag, nullptr);
}

// DOOM-0811: predepth.vert alone, into the scene pass's depth. Its depth is pushed a hair
// further away, so the shaded draw's own LESS test passes where the two draws meet and
// still settles which of two coplanar faces wins.
static void BuildPreDepthPipeline(const VkGraphicsPipelineCreateInfo& pci,
                                  const VkPipelineShaderStageCreateInfo* stages,
                                  const VkVertexInputAttributeDescription* attrs,
                                  const VkPipelineVertexInputStateCreateInfo& vin,
                                  const VkPipelineRasterizationStateCreateInfo& rs,
                                  const VkPipelineColorBlendStateCreateInfo& cbScene)
{
    VkShaderModule vert = MakeShader(predepth_vert_spv, predepth_vert_spv_len);
    VkPipelineShaderStageCreateInfo stage = stages[0];
    stage.module = vert;

    VkPipelineRasterizationStateCreateInfo pdRs = rs;
    pdRs.depthBiasEnable         = VK_TRUE;
    pdRs.depthBiasConstantFactor = 8.0f;
    pdRs.depthBiasSlopeFactor    = 0.1f;

    // No fragment stage, so nothing may reach the colour targets.
    const VkPipelineColorBlendAttachmentState none[2] = {};
    VkPipelineColorBlendStateCreateInfo pdCb = cbScene;
    pdCb.pAttachments = none;

    // predepth.vert reads only the position, normal and flags.
    const VkVertexInputAttributeDescription pdAttrs[3] = { attrs[0], attrs[1], attrs[5] };
    VkPipelineVertexInputStateCreateInfo pdVin = vin;
    pdVin.vertexAttributeDescriptionCount = 3;
    pdVin.pVertexAttributeDescriptions = pdAttrs;

    VkGraphicsPipelineCreateInfo pdPci = pci;
    pdPci.stageCount          = 1;
    pdPci.pStages             = &stage;
    pdPci.pVertexInputState   = &pdVin;
    pdPci.pRasterizationState = &pdRs;
    pdPci.pColorBlendState    = &pdCb;
    Check(vkCreateGraphicsPipelines(g.device, VK_NULL_HANDLE, 1, &pdPci, nullptr,
                                    &g.preDepthPipeline), "vkCreateGraphicsPipelines(predepth)");
    vkDestroyShaderModule(g.device, vert, nullptr);
}

// DOOM-0170 L2d: blob-shadow decal pipeline. Reuses mesh.vert (world MVP path) + the
// world pipeline layout/push, but blob.frag paints a soft dark oval and the state
// ALPHA-BLENDS it onto the floor: depth test ON (a wall in front occludes it; it sits
// on the floor it is emitted 1 unit above) but depth WRITE OFF, so blobs never occlude
// the billboards or each other and only darken what is already drawn. Same g.scenePass.
static void BuildBlobPipeline(const VkGraphicsPipelineCreateInfo& pci,
                              const VkPipelineShaderStageCreateInfo* stages,
                              const VkVertexInputAttributeDescription* attrs,
                              const VkPipelineVertexInputStateCreateInfo& vin,
                              const VkPipelineRasterizationStateCreateInfo& rs,
                              const VkPipelineDepthStencilStateCreateInfo& ds)
{
    VkShaderModule blVert = MakeShader(blob_vert_spv, blob_vert_spv_len);
    VkShaderModule blFrag = MakeShader(blob_frag_spv, blob_frag_spv_len);
    VkPipelineShaderStageCreateInfo blStages[2] = { stages[0], stages[1] };
    blStages[0].module = blVert;
    blStages[1].module = blFrag;

    // blob.vert consumes only position/UV/light; describe just those 3 attributes
    // (same binding/stride) so the validator sees no unconsumed vertex inputs.
    VkVertexInputAttributeDescription blAttrs[3] = { attrs[0], attrs[2], attrs[3] };
    VkPipelineVertexInputStateCreateInfo blVin = vin;
    blVin.vertexAttributeDescriptionCount = 3;
    blVin.pVertexAttributeDescriptions    = blAttrs;

    VkPipelineDepthStencilStateCreateInfo blDs = ds;
    blDs.depthWriteEnable = VK_FALSE;   // decals don't occlude; overlapping blobs blend

    // DOOM-0170 L2b — two attachments (AMBIENT + DIRECT), both the SAME alpha-blend state
    // (the independentBlend feature is not enabled, so all attachments must be identical).
    // blob.frag writes the SAME darkening alpha to both attachments, so the shared blend
    // darkens ambient and direct alike and the total floor light drops. (Darkening only
    // AMBIENT was the first cut; blobs then vanished on emitter-lit floors where DIRECT
    // dominates — see blob.frag's header.)
    VkPipelineColorBlendAttachmentState blAtt = {};
    blAtt.blendEnable         = VK_TRUE;
    blAtt.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
    blAtt.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    blAtt.colorBlendOp        = VK_BLEND_OP_ADD;   // out = 0*a + dst*(1-a) = darkened floor
    blAtt.srcAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
    blAtt.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    blAtt.alphaBlendOp        = VK_BLEND_OP_ADD;
    blAtt.colorWriteMask      = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT
                              | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    VkPipelineColorBlendAttachmentState blAtts[2] = { blAtt, blAtt };
    VkPipelineColorBlendStateCreateInfo blCb = {};
    blCb.sType           = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    blCb.attachmentCount  = 2;
    blCb.pAttachments     = blAtts;

    VkGraphicsPipelineCreateInfo blPci = pci;
    blPci.pStages             = blStages;
    blPci.pVertexInputState   = &blVin;   // trimmed to pos/uv/light
    blPci.pRasterizationState = &rs;    // FILL, cull-none
    blPci.pDepthStencilState  = &blDs;
    blPci.pColorBlendState    = &blCb;
    blPci.layout              = g.pipelineLayout;
    blPci.renderPass          = g.scenePass;
    blPci.subpass             = 0;
    Check(vkCreateGraphicsPipelines(g.device, VK_NULL_HANDLE, 1, &blPci, nullptr,
                                    &g.blobPipeline), "vkCreateGraphicsPipelines(blob)");
    vkDestroyShaderModule(g.device, blVert, nullptr);
    vkDestroyShaderModule(g.device, blFrag, nullptr);
}

// The 2D overlay: the HUD and menus, drawn over the finished 3D view.
static void BuildOverlayPipeline(const VkGraphicsPipelineCreateInfo& ovPci)
{
    Check(vkCreateGraphicsPipelines(g.device, VK_NULL_HANDLE, 1, &ovPci, nullptr,
                                    &g.overlayPipeline), "vkCreateGraphicsPipelines(overlay)");
}

// DOOM-0379 palette flash: the overlay's full-screen triangle, blended as
// out = bias + scale * dst. The shader writes bias (factor ONE); the blend
// constants carry scale (factor CONSTANT_COLOR), set per frame. Alpha is kept.
static void BuildTintPipeline(const VkGraphicsPipelineCreateInfo& ovPci,
                              const VkPipelineShaderStageCreateInfo* ovStages,
                              const VkPipelineColorBlendAttachmentState& cba,
                              const VkPipelineColorBlendStateCreateInfo& cb,
                              const VkPipelineDynamicStateCreateInfo& dynState)
{
    VkPushConstantRange tpcr = {};
    tpcr.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    tpcr.size       = 4 * sizeof(float);
    VkPipelineLayoutCreateInfo tplci = {};
    tplci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    tplci.pushConstantRangeCount = 1;
    tplci.pPushConstantRanges    = &tpcr;
    Check(vkCreatePipelineLayout(g.device, &tplci, nullptr, &g.tintPipeLayout),
          "vkCreatePipelineLayout(tint)");

    VkShaderModule tFrag = MakeShader(tint_frag_spv, tint_frag_spv_len);
    VkPipelineShaderStageCreateInfo tStages[2] = { ovStages[0], ovStages[1] };
    tStages[1].module = tFrag;

    VkPipelineColorBlendAttachmentState tcba = cba;
    tcba.blendEnable         = VK_TRUE;
    tcba.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
    tcba.dstColorBlendFactor = VK_BLEND_FACTOR_CONSTANT_COLOR;
    tcba.colorBlendOp        = VK_BLEND_OP_ADD;
    tcba.srcAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
    tcba.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    tcba.alphaBlendOp        = VK_BLEND_OP_ADD;
    VkPipelineColorBlendStateCreateInfo tcb = cb;
    tcb.pAttachments = &tcba;

    VkDynamicState tdyn[3] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR,
                               VK_DYNAMIC_STATE_BLEND_CONSTANTS };
    VkPipelineDynamicStateCreateInfo tdynState = dynState;
    tdynState.dynamicStateCount = 3;
    tdynState.pDynamicStates    = tdyn;

    VkGraphicsPipelineCreateInfo tpci = ovPci;
    tpci.pStages          = tStages;
    tpci.pColorBlendState = &tcb;
    tpci.pDynamicState    = &tdynState;
    tpci.layout           = g.tintPipeLayout;
    Check(vkCreateGraphicsPipelines(g.device, VK_NULL_HANDLE, 1, &tpci, nullptr,
                                    &g.tintPipeline), "vkCreateGraphicsPipelines(tint)");
    vkDestroyShaderModule(g.device, tFrag, nullptr);
}

// DOOM-0379 screen melt: the overlay's full-screen triangle, opaque, drawing the old
// world (binding 0) moved down by the column offsets (binding 1). Push: cols, rows.
// The offsets buffer is written by vkCmdUpdateBuffer in the frame that uses it, so no
// host write can land while an earlier frame still reads it.
static void BuildWipePipeline(const VkGraphicsPipelineCreateInfo& ovPci,
                              const VkPipelineShaderStageCreateInfo* ovStages,
                              const VkPipelineColorBlendStateCreateInfo& cb,
                              const VkPipelineDynamicStateCreateInfo& dynState)
{
    VkDescriptorSetLayoutBinding wb[2] = {};
    wb[0].binding         = 0;
    wb[0].descriptorType  = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    wb[0].descriptorCount = 1;
    wb[0].stageFlags      = VK_SHADER_STAGE_FRAGMENT_BIT;
    wb[1] = wb[0];
    wb[1].binding         = 1;
    wb[1].descriptorType  = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    CreatePassDescriptorSets(wb, 2, "wipe", &g.wipeDsLayout, &g.wipeDsPool, { &g.wipeDs });

    CreateRtBuffer(sizeof g.wipeY,
                   VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                   VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, &g.wipeColBuf, &g.wipeColMem, "wipe");
    VkDescriptorBufferInfo bi = { g.wipeColBuf, 0, VK_WHOLE_SIZE };
    VkWriteDescriptorSet w = {};
    w.sType           = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    w.dstSet          = g.wipeDs;
    w.dstBinding      = 1;
    w.descriptorCount = 1;
    w.descriptorType  = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    w.pBufferInfo     = &bi;
    vkUpdateDescriptorSets(g.device, 1, &w, 0, nullptr);

    VkPushConstantRange wpcr = {};
    wpcr.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    wpcr.size       = 2 * sizeof(int32_t);
    VkPipelineLayoutCreateInfo wplci = {};
    wplci.sType                  = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    wplci.setLayoutCount         = 1;
    wplci.pSetLayouts            = &g.wipeDsLayout;
    wplci.pushConstantRangeCount = 1;
    wplci.pPushConstantRanges    = &wpcr;
    Check(vkCreatePipelineLayout(g.device, &wplci, nullptr, &g.wipePipeLayout),
          "vkCreatePipelineLayout(wipe)");

    VkShaderModule wFrag = MakeShader(wipe_frag_spv, wipe_frag_spv_len);
    VkPipelineShaderStageCreateInfo wStages[2] = { ovStages[0], ovStages[1] };
    wStages[1].module = wFrag;
    VkGraphicsPipelineCreateInfo wpci = ovPci;
    wpci.pStages          = wStages;
    wpci.pColorBlendState = &cb;
    wpci.pDynamicState    = &dynState;
    wpci.layout           = g.wipePipeLayout;
    wpci.renderPass       = g.renderPass;
    Check(vkCreateGraphicsPipelines(g.device, VK_NULL_HANDLE, 1, &wpci, nullptr,
                                    &g.wipePipeline), "vkCreateGraphicsPipelines(wipe)");
    vkDestroyShaderModule(g.device, wFrag, nullptr);
}

// DOOM-0491 gamma: the overlay's full-screen triangle, opaque, drawing the finished
// frame's copy (binding 0) through the curve. Push: the exponent.
static void BuildGammaPipeline(const VkGraphicsPipelineCreateInfo& ovPci,
                               const VkPipelineShaderStageCreateInfo* ovStages,
                               const VkPipelineColorBlendStateCreateInfo& cb,
                               const VkPipelineDynamicStateCreateInfo& dynState)
{
    VkDescriptorSetLayoutBinding gb = {};
    gb.binding         = 0;
    gb.descriptorType  = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    gb.descriptorCount = 1;
    gb.stageFlags      = VK_SHADER_STAGE_FRAGMENT_BIT;
    CreatePassDescriptorSets(&gb, 1, "gamma", &g.gammaDsLayout, &g.gammaDsPool, { &g.gammaDs });

    VkPushConstantRange gpcr = {};
    gpcr.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    gpcr.size       = sizeof(float);
    VkPipelineLayoutCreateInfo gplci = {};
    gplci.sType                  = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    gplci.setLayoutCount         = 1;
    gplci.pSetLayouts            = &g.gammaDsLayout;
    gplci.pushConstantRangeCount = 1;
    gplci.pPushConstantRanges    = &gpcr;
    Check(vkCreatePipelineLayout(g.device, &gplci, nullptr, &g.gammaPipeLayout),
          "vkCreatePipelineLayout(gamma)");

    VkShaderModule gFrag = MakeShader(gamma_frag_spv, gamma_frag_spv_len);
    VkPipelineShaderStageCreateInfo gStages[2] = { ovStages[0], ovStages[1] };
    gStages[1].module = gFrag;
    VkGraphicsPipelineCreateInfo gpci = ovPci;
    gpci.pStages          = gStages;
    gpci.pColorBlendState = &cb;
    gpci.pDynamicState    = &dynState;
    gpci.layout           = g.gammaPipeLayout;
    gpci.renderPass       = g.renderPass;
    Check(vkCreateGraphicsPipelines(g.device, VK_NULL_HANDLE, 1, &gpci, nullptr,
                                    &g.gammaPipeline), "vkCreateGraphicsPipelines(gamma)");
    vkDestroyShaderModule(g.device, gFrag, nullptr);
}

// DOOM-0279: sharpen.frag, the traced world drawn to the swapchain. Binding 0 is TAAU's two
// histories, pointed in by WriteTaauDescriptor.
static void BuildSharpenPipeline(const VkGraphicsPipelineCreateInfo& ovPci,
                                 const VkPipelineShaderStageCreateInfo* ovStages)
{
    VkDescriptorSetLayoutBinding sb = {};
    sb.binding         = 0;
    sb.descriptorType  = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    sb.descriptorCount = 2;
    sb.stageFlags      = VK_SHADER_STAGE_FRAGMENT_BIT;
    CreatePassDescriptorSets(&sb, 1, "sharpen", &g.sharpenDsLayout, &g.sharpenDsPool, { &g.sharpenDs });

    VkPushConstantRange spcr = {};
    spcr.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    spcr.size       = sizeof g.sharpenPush;
    VkPipelineLayoutCreateInfo splci = {};
    splci.sType                  = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    splci.setLayoutCount         = 1;
    splci.pSetLayouts            = &g.sharpenDsLayout;
    splci.pushConstantRangeCount = 1;
    splci.pPushConstantRanges    = &spcr;
    Check(vkCreatePipelineLayout(g.device, &splci, nullptr, &g.sharpenPipeLayout),
          "vkCreatePipelineLayout(sharpen)");

    VkShaderModule sFrag = MakeShader(sharpen_frag_spv, sharpen_frag_spv_len);
    VkPipelineShaderStageCreateInfo sStages[2] = { ovStages[0], ovStages[1] };
    sStages[1].module = sFrag;
    VkGraphicsPipelineCreateInfo spci = ovPci;
    spci.pStages = sStages;
    spci.layout  = g.sharpenPipeLayout;
    Check(vkCreateGraphicsPipelines(g.device, VK_NULL_HANDLE, 1, &spci, nullptr,
                                    &g.sharpenPipeline), "vkCreateGraphicsPipelines(sharpen)");
    vkDestroyShaderModule(g.device, sFrag, nullptr);
}

// DOOM-0716: the in-place gamma pass. Push: the exponent.
static void BuildGammaInPlacePipeline()
{
    if (g.storageNoFormat)
    {
        VkDescriptorSetLayoutBinding gb = {};
        gb.binding         = 0;
        gb.descriptorType  = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
        gb.descriptorCount = 1;
        gb.stageFlags      = VK_SHADER_STAGE_COMPUTE_BIT;
        VkDescriptorSet* s = g.gammaInPlaceDs;
        static_assert(VulkanState::kGammaSets == 8, "one set per entry below");
        CreatePassDescriptorSets(&gb, 1, "gammaInPlace", &g.gammaInPlaceDsLayout, &g.gammaInPlacePool,
                                 { &s[0], &s[1], &s[2], &s[3], &s[4], &s[5], &s[6], &s[7] });
        CreateComputeLayout(&g.gammaInPlaceDsLayout, 1, sizeof(float), "gammaInPlace",
                            &g.gammaInPlaceLayout);
        CreateComputePipe(gamma_inplace_comp_spv, gamma_inplace_comp_spv_len, g.gammaInPlaceLayout,
                          "gammaInPlace", &g.gammaInPlacePipe);
    }
}

// The composite: the off-screen scene drawn into the swapchain.
static void BuildCompositePipeline(const VkGraphicsPipelineCreateInfo& ovPci,
                                   const VkPipelineShaderStageCreateInfo* coStages)
{
    VkGraphicsPipelineCreateInfo coPci = ovPci;
    coPci.pStages = coStages;
    coPci.layout = g.compositePipeLayout;
    Check(vkCreateGraphicsPipelines(g.device, VK_NULL_HANDLE, 1, &coPci, nullptr,
                                    &g.compositePipeline), "vkCreateGraphicsPipelines(composite)");
}

// DOOM-0170 L2b — the SSAO pass pipeline: reuses composite.vert (the same full-screen
// triangle) with ssao.frag, into the half-res g.aoPass, binding only g.aoPipeLayout (the
// 1-sampler SSAO set + its push block). Vertexless, depth off, 1 opaque R8 attachment.
static void BuildSsaoPipeline(const VkGraphicsPipelineCreateInfo& ovPci,
                              const VkPipelineShaderStageCreateInfo* coStages)
{
    VkShaderModule ssaoFrag = MakeShader(ssao_frag_spv, ssao_frag_spv_len);
    VkPipelineShaderStageCreateInfo aoStages[2] = { coStages[0], coStages[1] };
    aoStages[1].module = ssaoFrag;
    VkGraphicsPipelineCreateInfo aoPci = ovPci;
    aoPci.pStages = aoStages;
    aoPci.layout = g.aoPipeLayout;
    aoPci.renderPass = g.aoPass;
    Check(vkCreateGraphicsPipelines(g.device, VK_NULL_HANDLE, 1, &aoPci, nullptr,
                                    &g.aoPipeline), "vkCreateGraphicsPipelines(ssao)");
    vkDestroyShaderModule(g.device, ssaoFrag, nullptr);
}

void CreatePipeline()
{
    VkShaderModule vert = MakeShader(mesh_vert_spv, mesh_vert_spv_len);
    VkShaderModule frag = MakeShader(mesh_frag_spv, mesh_frag_spv_len);
    // DOOM-0170 L2b — 1-output build of mesh.frag for the RT weapon overlay (below), which
    // targets the single-attachment swapchain pass; the 2-output `frag` would leave its
    // location-1 write attachmentless there.
    VkShaderModule fragOverlay = MakeShader(mesh_overlay_frag_spv, mesh_overlay_frag_spv_len);

    VkPipelineShaderStageCreateInfo stages[2] = {};
    stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = vert;
    stages[0].pName = "main";
    stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = frag;
    stages[1].pName = "main";

    // Vertex layout: position, normal, texel UV, sector light, texture id, and
    // mesh flags — everything the per-texel materials pass samples with.
    VkVertexInputBindingDescription bind = {};
    bind.binding = 0;
    bind.stride = sizeof(rb_vertex_t);
    bind.inputRate = VK_VERTEX_INPUT_RATE_VERTEX;

    VkVertexInputAttributeDescription attrs[6] = {};
    attrs[0] = { 0, 0, VK_FORMAT_R32G32B32_SFLOAT, (uint32_t)offsetof(rb_vertex_t, x) };
    attrs[1] = { 1, 0, VK_FORMAT_R32G32B32_SFLOAT, (uint32_t)offsetof(rb_vertex_t, nx) };
    attrs[2] = { 2, 0, VK_FORMAT_R32G32_SFLOAT,    (uint32_t)offsetof(rb_vertex_t, u) };
    attrs[3] = { 3, 0, VK_FORMAT_R32_SFLOAT,       (uint32_t)offsetof(rb_vertex_t, light) };
    attrs[4] = { 4, 0, VK_FORMAT_R32_SINT,         (uint32_t)offsetof(rb_vertex_t, texnum) };
    attrs[5] = { 5, 0, VK_FORMAT_R32_SINT,         (uint32_t)offsetof(rb_vertex_t, flags) };

    VkPipelineVertexInputStateCreateInfo vin = {};
    vin.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    vin.vertexBindingDescriptionCount = 1;
    vin.pVertexBindingDescriptions = &bind;
    vin.vertexAttributeDescriptionCount = 6;
    vin.pVertexAttributeDescriptions = attrs;

    VkPipelineInputAssemblyStateCreateInfo ia = {};
    ia.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

    VkPipelineViewportStateCreateInfo vp = {};
    vp.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    vp.viewportCount = 1;
    vp.scissorCount = 1;   // viewport + scissor are dynamic (survive resize)

    VkPipelineRasterizationStateCreateInfo rs = {};
    rs.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    rs.polygonMode = VK_POLYGON_MODE_FILL;
    rs.cullMode = VK_CULL_MODE_NONE;   // both wall faces visible; winding-agnostic
    rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    rs.lineWidth = 1.0f;

    VkPipelineMultisampleStateCreateInfo ms = {};
    ms.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

    VkPipelineDepthStencilStateCreateInfo ds = {};
    ds.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    ds.depthTestEnable = VK_TRUE;
    ds.depthWriteEnable = VK_TRUE;
    ds.depthCompareOp = VK_COMPARE_OP_LESS;

    VkPipelineColorBlendAttachmentState cba = {};
    cba.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                         VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    // 1-attachment blend for the swapchain-targeted pipelines (rtWeapon/overlay/composite).
    VkPipelineColorBlendStateCreateInfo cb = {};
    cb.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    cb.attachmentCount = 1;
    cb.pAttachments = &cba;
    // DOOM-0170 L2b — the scene pass now has TWO colour attachments (AMBIENT + DIRECT), so
    // the pipelines drawn into it (world/sky/wire) need a matching 2-attachment blend state;
    // both are opaque (blend off). A pipeline's blend-attachment count must equal its render
    // pass's colour-attachment count, so the swapchain pipelines keep the 1-attachment `cb`.
    VkPipelineColorBlendAttachmentState cbaScene[2] = { cba, cba };
    VkPipelineColorBlendStateCreateInfo cbScene = cb;
    cbScene.attachmentCount = 2;
    cbScene.pAttachments = cbaScene;

    VkDynamicState dyn[2] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
    VkPipelineDynamicStateCreateInfo dynState = {};
    dynState.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dynState.dynamicStateCount = 2;
    dynState.pDynamicStates = dyn;

    VkPushConstantRange pcr = {};
    pcr.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    pcr.offset = 0;
    pcr.size = sizeof g.lastWeaponPc;   // mat4 MVP + extralight + sky yaw + camera xyz
                                        // + numWall/numFlat (material-id offsets)
                                        // + flashlight on/off (DOOM-0044)
                                        // + DOOM-0170 L1a/L1b: probes and lights device
                                        //   addrs (u64 each), DOOM-0509 skyTint (u32) and a
                                        //   spare u32 between them, probeCount (u32)
                                        // + DOOM-0455 fixedMode (u32) = 128 B, full

    // DOOM-0170 L2c: set 0 = the shared g.ds (palette/materials/overlay); set 1 = the
    // flashlight shadow map + lightVP (g.shadowDsLayout) that mesh.frag samples for the
    // cast-shadow PCF. sky/wire/overlay/rtWeapon share this layout; only mesh.frag reads
    // set 1, so the raster scene draw and RecordRtOverlay bind g.shadowDs at set 1.
    // DOOM-0182: set 2 = the HD set, the same g.hdSetLayout the RT pipeline layout binds at
    // set 3. In this layout only the two-target mesh.frag reads it, so only the raster scene draw binds it.
    VkDescriptorSetLayout worldSets[3] = { g.dsLayout, g.shadowDsLayout, g.hdSetLayout };
    VkPipelineLayoutCreateInfo plci = {};
    plci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    plci.setLayoutCount = 3;
    plci.pSetLayouts = worldSets;
    plci.pushConstantRangeCount = 1;
    plci.pPushConstantRanges = &pcr;
    Check(vkCreatePipelineLayout(g.device, &plci, nullptr, &g.pipelineLayout),
          "vkCreatePipelineLayout");

    VkGraphicsPipelineCreateInfo pci = {};
    pci.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    pci.stageCount = 2;
    pci.pStages = stages;
    pci.pVertexInputState = &vin;
    pci.pInputAssemblyState = &ia;
    pci.pViewportState = &vp;
    pci.pRasterizationState = &rs;
    pci.pMultisampleState = &ms;
    pci.pDepthStencilState = &ds;
    pci.pColorBlendState = &cbScene;   // DOOM-0170 L2b: world/sky/wire target the 2-target scene pass
    pci.pDynamicState = &dynState;
    pci.layout = g.pipelineLayout;
    // DOOM-0170 L2a step 3: the world/sky/wire pipelines render into the HDR off-screen
    // scene target, so they are built against the float g.scenePass (not the 8-bit
    // swapchain renderPass). BuildWorldPipelines rebuilds this config against renderPass
    // for the RT weapon overlay.
    pci.renderPass = g.scenePass;
    pci.subpass = 0;

    // Depth test + write off, for the sky backdrop and every full-screen pipeline below.
    VkPipelineDepthStencilStateCreateInfo skyDs = ds;
    skyDs.depthTestEnable  = VK_FALSE;
    skyDs.depthWriteEnable = VK_FALSE;

    BuildWorldPipelines(pci, stages, rs, ds, skyDs, cba, cbScene, cb, fragOverlay);

    BuildPreDepthPipeline(pci, stages, attrs, vin, rs, cbScene);

    BuildShadowPipeline(pci, stages, attrs, vin, rs, ds);

    BuildBlobPipeline(pci, stages, attrs, vin, rs, ds);

    // 2D HUD/menu compositor: own shaders, no vertex input (a full-screen
    // triangle generated from gl_VertexIndex), depth off, drawn last over the
    // 3D scene. Shares this pipeline layout (descriptor set 0 + push range),
    // sampling the overlay image (binding 1) and PLAYPAL LUT (binding 0).
    VkShaderModule ovVert = MakeShader(overlay_vert_spv, overlay_vert_spv_len);
    VkShaderModule ovFrag = MakeShader(overlay_frag_spv, overlay_frag_spv_len);
    VkPipelineShaderStageCreateInfo ovStages[2] = { stages[0], stages[1] };
    ovStages[0].module = ovVert;
    ovStages[1].module = ovFrag;
    VkPipelineVertexInputStateCreateInfo ovVin = {};
    ovVin.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    // Every full-screen pipeline below starts from this one.
    VkGraphicsPipelineCreateInfo ovPci = pci;
    ovPci.pStages = ovStages;
    ovPci.pVertexInputState = &ovVin;        // vertexless
    ovPci.pDepthStencilState = &skyDs;       // depth test + write off
    ovPci.pColorBlendState = &cb;
    ovPci.renderPass = g.renderPass;
    BuildOverlayPipeline(ovPci);

    BuildTintPipeline(ovPci, ovStages, cba, cb, dynState);

    BuildWipePipeline(ovPci, ovStages, cb, dynState);

    BuildGammaPipeline(ovPci, ovStages, cb, dynState);
    BuildGammaInPlacePipeline();
    BuildSharpenPipeline(ovPci, ovStages);
    vkDestroyShaderModule(g.device, ovVert, nullptr);
    vkDestroyShaderModule(g.device, ovFrag, nullptr);

    // DOOM-0170 L2a composite pipeline: vertexless full-screen tri (composite.vert) that
    // samples the off-screen scene target (composite.frag) into the swapchain via
    // renderPass. Depth off (reuse skyDs + the overlay's empty vertex input); binds only
    // g.compositePipeLayout (the composite set), not g.pipelineLayout.
    VkShaderModule coVert = MakeShader(composite_vert_spv, composite_vert_spv_len);
    VkShaderModule coFrag = MakeShader(composite_frag_spv, composite_frag_spv_len);
    VkPipelineShaderStageCreateInfo coStages[2] = { ovStages[0], ovStages[1] };
    coStages[0].module = coVert;
    coStages[1].module = coFrag;
    BuildCompositePipeline(ovPci, coStages);

    BuildSsaoPipeline(ovPci, coStages);

    vkDestroyShaderModule(g.device, coVert, nullptr);
    vkDestroyShaderModule(g.device, coFrag, nullptr);

    vkDestroyShaderModule(g.device, vert, nullptr);
    vkDestroyShaderModule(g.device, frag, nullptr);
    vkDestroyShaderModule(g.device, fragOverlay, nullptr);   // DOOM-0170 L2b
}

// Destroy the size-dependent resources (framebuffers, depth, image views) so
// the swapchain can be rebuilt on a resize. Render pass + pipeline are size-
// independent (viewport/scissor are dynamic) and outlive a recreate.
void DestroyFramebufferResources()
{
    for (VkFramebuffer fb : g.framebuffers)
        vkDestroyFramebuffer(g.device, fb, nullptr);
    g.framebuffers.clear();

    if (g.depthView)   { vkDestroyImageView(g.device, g.depthView, nullptr); g.depthView = VK_NULL_HANDLE; }
    if (g.depthImage)  { vkDestroyImage(g.device, g.depthImage, nullptr);    g.depthImage = VK_NULL_HANDLE; }
    if (g.depthMemory) { vkFreeMemory(g.device, g.depthMemory, nullptr);     g.depthMemory = VK_NULL_HANDLE; }

    for (VkImageView v : g.imageViews)
        vkDestroyImageView(g.device, v, nullptr);
    g.imageViews.clear();
    // DOOM-0716: a new view can reuse a destroyed one's handle, so forget them all and let
    // RecordGammaInPlace write each set again.
    std::fill(std::begin(g.gammaInPlaceView), std::end(g.gammaInPlaceView), VkImageView(VK_NULL_HANDLE));

    DestroySceneTarget();   // DOOM-0170 L2a off-screen colour + its framebuffer

    // DOOM-0379: the melt's image is display-sized, and the world it would be rebuilt
    // from goes with these targets, so a melt right after this cuts instead.
    if (g.wipeFb)     { vkDestroyFramebuffer(g.device, g.wipeFb, nullptr); g.wipeFb = VK_NULL_HANDLE; }
    if (g.wipeView)   { vkDestroyImageView(g.device, g.wipeView, nullptr); g.wipeView = VK_NULL_HANDLE; }
    if (g.wipeImage)  { vkDestroyImage(g.device, g.wipeImage, nullptr);    g.wipeImage = VK_NULL_HANDLE; }
    if (g.wipeMemory) { vkFreeMemory(g.device, g.wipeMemory, nullptr);     g.wipeMemory = VK_NULL_HANDLE; }
    if (g.gammaView)  { vkDestroyImageView(g.device, g.gammaView, nullptr); g.gammaView = VK_NULL_HANDLE; }
    if (g.gammaImage) { vkDestroyImage(g.device, g.gammaImage, nullptr);   g.gammaImage = VK_NULL_HANDLE; }
    if (g.gammaMemory) { vkFreeMemory(g.device, g.gammaMemory, nullptr);   g.gammaMemory = VK_NULL_HANDLE; }
    g.wipeHave  = false;
    g.lastWorld = 0;
}

// DOOM-0390: does the surface have any area to draw into right now? A minimised window
// reports currentExtent {0,0} on some platforms, and a swapchain (and every target sized
// from it) may not be created with a zero extent -- vkCreateSwapchainKHR fails, Check()
// reaches I_Error, and minimising the window ended the game. The same zero reached the
// aspect and 1/extent push constants DOOM-0311 reported. Mirrors CreateSwapchain's own
// choice of extent, so the two cannot disagree about which size is meant.
static bool SurfaceHasArea()
{
    VkSurfaceCapabilitiesKHR caps = {};
    // An error is not a minimised window: taken for one, a lost surface froze the picture
    // for good with no message (DOOM-0842).
    Check(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(g.phys, g.surface, &caps),
          "vkGetPhysicalDeviceSurfaceCapabilitiesKHR(area)");
    if (caps.currentExtent.width != UINT32_MAX)
        return caps.currentExtent.width > 0 && caps.currentExtent.height > 0;
    int w = 0, h = 0;
    SDL_Vulkan_GetDrawableSize((SDL_Window*)I_GetWindow(), &w, &h);
    return w > 0 && h > 0;
}

// Rebuilds the swapchain and everything sized from it, or returns false and touches
// nothing while the window has no area (DOOM-0390). The area is checked after the idle
// wait, which can be long, so a window minimised during it is still caught.
bool RecreateSwapchain()
{
    Check(vkDeviceWaitIdle(g.device), "vkDeviceWaitIdle(recreate swapchain)");
    if (!SurfaceHasArea())
        return false;
    DestroyFramebufferResources();
    if (g.rtEnabled) DestroyRtTargets();   // swapchain-sized; rebuilt below
    CreateSwapchain();   // reuses g.swapchain as oldSwapchain, then replaces it
    CreateImageViews();
    CreateDepthResources();
    CreateSceneTarget();                // DOOM-0170 L2a off-screen colour (before its framebuffer)
    CreateFramebuffers();
    RepointSceneTargetDescriptors();        // re-point the composite sampler at the new scene view
    CreateRenderFinishedSemaphores();   // image count may have changed; resize set
    if (g.rtEnabled) CreateRtTargets();    // re-point the compute descriptor too
    return true;
}

// The largest width or height this device accepts for a 2D image. An image whose size
// comes out of a WAD lump's own header (DOOM-0221) is compared with this before it is
// created: past it vkCreateImage is invalid usage rather than a clean failure.
static uint32_t DeviceMaxImage2D()
{
    VkPhysicalDeviceProperties pdp = {};
    vkGetPhysicalDeviceProperties(g.phys, &pdp);
    return pdp.limits.maxImageDimension2D;
}

// Persistently-mapped, host-visible vertex buffer for the per-frame billboard
// sprites. Sized once for a generous cap; RB_BuildSprites refills it each frame.
void CreateSpriteBuffer()
{
    g.spriteVertCap = kThingVertCap;
    VkDeviceSize size = (VkDeviceSize)g.spriteVertCap * sizeof(rb_vertex_t);

    // DOOM-0074: one copy per in-flight slot so the next frame's build-ahead billboard
    // fill can't clobber the copy the GPU is still drawing from.
    for (uint32_t s = 0; s < VulkanState::kFramesInFlight; s++)
    {
        CreateRtBuffer(size, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                       VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                       &g.spriteVbufSlot[s], &g.spriteVbufMemSlot[s], "sprites");
        Check(vkMapMemory(g.device, g.spriteVbufMemSlot[s], 0, size, 0, &g.spriteMappedSlot[s]), "vkMapMemory(sprites)");
    }
    // Point the g.<name> aliases at the active slot so a frame drawn before the first
    // RB_Vulkan_Present re-point has valid handles.
    g.spriteVbuf       = g.spriteVbufSlot[g.frameSlot];
    g.spriteVbufMemory = g.spriteVbufMemSlot[g.frameSlot];
    g.spriteMapped     = g.spriteMappedSlot[g.frameSlot];
}

// Build the WAD-global PLAYPAL colour LUT and the descriptor set at init, BEFORE
// any level/atlas exists, so the 2D HUD/menu overlay composites from the very
// first frame (the title/demo screen in Solid/Ultra) instead of only after a
// level is built (DOOM-0045). The set's bindless material array (binding 2) is
// filled later by UploadAtlas; the overlay image (binding 1) by
// CreateOverlayResources. overlay.frag samples only the palette (0) and overlay
// (1) bindings, so the title-screen draw is valid with the material array (2)
// still unwritten — its PARTIALLY_BOUND flag makes that legal.
// Needs the command pool (CreateSampledImage stages through a one-time buffer),
// so RB_Vulkan_Init calls this after CreateCommandsAndSync.
void InitPaletteAndDescriptorSet()
{
    // PLAYPAL as a 256x1 RGBA LUT (UNORM: raw palette colours, decoded straight
    // like the world path — no extra colour conversion). Sourced from the cached
    // WAD lump via the C seam, so no level/atlas is needed.
    const unsigned char* playpal = RB_PlayPal();
    unsigned char lut[256 * 4];
    for (int i = 0; i < 256; ++i)
    {
        lut[i * 4 + 0] = playpal[i * 3 + 0];
        lut[i * 4 + 1] = playpal[i * 3 + 1];
        lut[i * 4 + 2] = playpal[i * 3 + 2];
        lut[i * 4 + 3] = 255;
    }
    CreateSampledImage(256, 1, VK_FORMAT_R8G8B8A8_UNORM, lut, sizeof(lut),
                       &g.palImage, &g.palMemory, &g.palView);

    // Descriptor pool + set: every binding is a combined-image-sampler — PLAYPAL
    // (1) + HUD overlay (1) + the bindless material array (N). The material slots
    // are reserved now (variable-count = the WAD's material total) but written
    // when the atlas is built (UploadAtlas); the overlay (binding 1) arrives via
    // CreateOverlayResources. PLAYPAL (binding 0) is written here so the title
    // screen composites from the first frame. DOOM-0273: N includes the surface maps
    // where they fit (BindlessMaterialCount).
    const uint32_t matCount = BindlessMaterialCount();

    VkDescriptorPoolSize sizes[1] = {};
    sizes[0].type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    sizes[0].descriptorCount = 2 + matCount;
    VkDescriptorPoolCreateInfo dpci = {};
    dpci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    dpci.maxSets = 1;
    dpci.poolSizeCount = 1;
    dpci.pPoolSizes = sizes;
    Check(vkCreateDescriptorPool(g.device, &dpci, nullptr, &g.dsPool), "vkCreateDescriptorPool");

    // The variable-count binding (2) needs its actual size declared at allocation.
    VkDescriptorSetVariableDescriptorCountAllocateInfo varCount = {};
    varCount.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_VARIABLE_DESCRIPTOR_COUNT_ALLOCATE_INFO;
    varCount.descriptorSetCount = 1;
    varCount.pDescriptorCounts = &matCount;

    VkDescriptorSetAllocateInfo dsai = {};
    dsai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    dsai.pNext = &varCount;
    dsai.descriptorPool = g.dsPool;
    dsai.descriptorSetCount = 1;
    dsai.pSetLayouts = &g.dsLayout;
    Check(vkAllocateDescriptorSets(g.device, &dsai, &g.ds), "vkAllocateDescriptorSets");

    // Write the palette LUT (binding 0) now; the overlay needs only this + the
    // overlay image (binding 1), so the title screen composites immediately.
    VkDescriptorImageInfo palInfo = { g.texSampler, g.palView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
    VkWriteDescriptorSet write = {};
    write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    write.dstSet = g.ds; write.dstBinding = 0; write.descriptorCount = 1;
    write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    write.pImageInfo = &palInfo;
    vkUpdateDescriptorSets(g.device, 1, &write, 0, nullptr);
}

// DOOM-0183 L2: forced-constant glow Le (linear RGB) for the liquid flats. Start faint —
// the goo should TINT a room, not floodlight it (§4.3); tune on hardware (DOOM-0193 look).
// DOOM-0302 re-tune. These were set when the per-texel emissive mask (DOOM-0084) still
// applied to liquids, which on NUKAGE's mottled flat left most of the surface BELOW the
// mask's 0.30 threshold and emitting nothing -- so the tuned number was really the peak
// of a few bright ridges, not the pool's brightness. With the whole surface now emitting
// (emisWeight), the same constants measured 51x brighter in linear green at the E1M1
// courtyard and blew out to a flat white-green slab. Scaled to put the pool at ~0.12
// linear green there: clearly self-lit sludge that still reads as a TINT on the room
// rather than a floodlight. MEASURED, not guessed; expect the user's eye to move it.
// These set the light a pool casts. Of it the pool itself shows only liquid.glsl's
// kLiquidGlowShare, on top of its art (DOOM-0860).
// liquid.glsl's kNukageGlow and kLavaGlow copy both (shader_guards_test checks).
static const float kNukageLe[3] = { 0.05f, 0.19f, 0.02f };   // green toxic-sludge glow
static const float kLavaLe[3]   = { 0.55f, 0.19f, 0.03f };   // hot orange lava glow

// The liquid flats, by NAME: surf::kLiquidFlats (surface_derive.h), which also gives
// them a flat surface map (DOOM-0273). The per-level flag (FlagLiquidFlats) and the
// forced emission (ForceLiquidEmissive) both read that one list.
using surf::kLiquidFlats;

// DOOM-0660: the red teleporter flats. Their lines are drawn in dark red, so the derive
// finds no light in them; they get a faint forced Le, and RB_FLAG_GLOW_LINES shows it on
// the lines only. GATE4 is grey and stays out.
static const char* const kGlowLineFlats[] = { "GATE1", "GATE2", "GATE3" };
static const float kGlowLineLe[3] = { 0.12f, 0.01f, 0.01f };

// DOOM-0850: flesh, not light. A few of their texels are near-white, which is all the
// derive asks of a flat, and it gave them about 17 times lava's Le.
static const char* const kUnlitFlats[] = { "SFLR6_1", "SFLR7_1", "SFLR7_4" };

// DOOM-0851: the hell levels' living flesh, whose thin skin glows softly from behind
// (formulas/skin_glow.glsl). The glow is shown only: kUnlitFlats above still holds, and no
// name here is a light. SLOPPY1/2 and SP_FACE2 are gore and bone, and stay out.
static const char* const kSkinWalls[] = {
    "SKIN2",    "SKINCUT",  "SKINEDGE", "SKINFACE", "SKINLOW",  "SKINMET1", "SKINMET2", "SKINSCAB",
    "SKINSYMB", "SKSNAKE1", "SKSNAKE2", "SKSPINE1", "SKSPINE2", "SP_FACE1", "SW1SKIN",  "SW2SKIN" };
static const char* const kSkinFlats[] = { "SFLR6_1", "SFLR6_4", "SFLR7_1", "SFLR7_4" };

// A flat's unified material id -- numWall + (lump - firstflat), the textured-decode id
// ordering -- or -1 when this WAD lacks the flat.
static int FlatMaterialId(const char* name, int numWall, int numFlat)
{
    char nm[9]; strncpy(nm, name, 8); nm[8] = '\0';
    int lump = W_CheckNumForName(nm);
    if (lump < 0) return -1;
    int fi = lump - firstflat;
    return (fi < 0 || fi >= numFlat) ? -1 : numWall + fi;
}

// DOOM-0183 L2: force a guaranteed, tunable emissive Le on the nukage/lava flats by NAME,
// OVERWRITING whatever the peak-gated derive produced. This is the whole cast-light
// mechanism (INV-7): a material with Le>0 enters the NEE emitter set (BuildStaticEmitterSet)
// and self-glows on the primary ray, with no new light type. Delivers DOOM-0083.
static void ForceLiquidEmissive(const rb_atlas_t* a, std::vector<float>& out)
{
    for (const auto& e : kLiquidFlats) {
        int id = FlatMaterialId(e.name, a->numwall, a->numflat);
        if (id < 0) continue;
        const float* le = (e.bit == RB_FLAG_LIQUID_LAVA) ? kLavaLe : kNukageLe;
        if ((size_t)(id * 3 + 2) < out.size()) {
            out[id * 3 + 0] = le[0];
            out[id * 3 + 1] = le[1];
            out[id * 3 + 2] = le[2];
        }
    }
}

// Fill g.matFogGain: what each material's light is multiplied by on its way into the fog
// grid only (liquid_fog.h's glow; 1 for a material that is no liquid).
static void FillFogGains(const rb_atlas_t* a)
{
    g.matFogGain.assign((size_t)(a->numwall + a->numflat + a->numsprite), 1.0f);
    for (int id = a->numwall; id < a->numwall + a->numflat; id++)
        if (const rb_liquid_fog_t* liquid = RB_LiquidFog(a->names[id]))
            g.matFogGain[(size_t)id] = liquid->glow;
}

// Fill out[3*n] with each material's emitted radiance Le (linear RGB). The per-tile
// derivation (bright-texel colour + the near-fullbright peak-region emitter gate)
// lives in emissive_derive.h so it is shared with tests/emissive_derive_test.cpp;
// this decodes the palette once and walks every atlas tile through it. On the way it
// applies the overrides: walls emit only if on the curated wall-light list (DOOM-0307),
// scaled by their cast strength (DOOM-0511); then nukage/lava get their forced glow
// (ForceLiquidEmissive), the GATE1-3 teleporter
// flats theirs (DOOM-0660), and the flesh floors none (DOOM-0850). It fills g.matFogGain too. The id ordering matches RB_BuildAtlas (walls, then flats,
// then sprites), so the shader indexes Le by the same unified id the textured decode uses.
static void ComputeMaterialEmissive(const rb_atlas_t* a, std::vector<float>& out)
{
    const int n = a->numwall + a->numflat + a->numsprite;
    out.assign((size_t)n * 3, 0.0f);

    // Pre-decode the 256 palette entries to linear RGB once (not per texel).
    float palLin[256][3];
    for (int i = 0; i < 256; i++)
    {
        palLin[i][0] = emis::srgb2lin(a->playpal[i * 3 + 0] / 255.0f);
        palLin[i][1] = emis::srgb2lin(a->playpal[i * 3 + 1] / 255.0f);
        palLin[i][2] = emis::srgb2lin(a->playpal[i * 3 + 2] / 255.0f);
    }

    const int spriteBase = a->numwall + a->numflat;
    for (int id = 0; id < n; id++)
    {
        const int ox = (int)a->rects[id].ox, oy = (int)a->rects[id].oy;
        const int w  = (int)a->rects[id].w,  h  = (int)a->rects[id].h;
        // DOOM-0307: for a WALL, the curated wall-light list is the whole answer — the
        // peak gate cannot tell fire from pale cement (see r_mesh.c wall_light_tex), so
        // an unlisted wall is not a light whatever its texels look like, and a listed one
        // bypasses the gate (derive_listed_wall_le passes allowFaint) because DOOM's own light
        // panels sit below it.
        if (id < a->numwall && !RB_WallTexEmits(id))
            continue;                       // not a light: Le stays {0,0,0}
        // DOOM-0157: a glowing-collectible sprite lump (skull eyes, armour gleam) has
        // too few bright texels to clear the room-lighting peak gate, so grant it a
        // faint self-emission floor; flats and other sprites keep the strict gate.
        const bool faint = id >= spriteBase &&
                           RB_SpriteLumpGlows(id - spriteBase) != 0;
        if (id < a->numwall)
            emis::derive_listed_wall_le(a->pixels, (int)a->atlasw, ox, oy, w, h,
                                        palLin, &out[(size_t)id * 3],
                                        RB_WallTexDimLight(id) != 0);
        else if (faint)
            emis::derive_glow_sprite_le(a->pixels, (int)a->atlasw, ox, oy, w, h,
                                        palLin, &out[(size_t)id * 3]);
        else
            emis::derive_material_le(a->pixels, (int)a->atlasw, ox, oy, w, h,
                                     palLin, &out[(size_t)id * 3]);
        if (id < a->numwall) {              // DOOM-0511: per-texture cast strength
            const float k = RB_WallTexCastScale(id);
            for (int c = 0; c < 3; c++)
                out[(size_t)id * 3 + c] *= k;
        }
    }

    ForceLiquidEmissive(a, out);   // DOOM-0183 L2: forced glow Le on nukage/lava (delivers DOOM-0083)
    FillFogGains(a);
    for (const char* name : kGlowLineFlats) {   // DOOM-0660: the teleporters' faint glow
        const int id = FlatMaterialId(name, a->numwall, a->numflat);
        if (id >= 0 && (size_t)(id * 3 + 2) < out.size())
            for (int c = 0; c < 3; c++) out[(size_t)id * 3 + c] = kGlowLineLe[c];
    }
    for (const char* name : kUnlitFlats) {      // DOOM-0850
        const int id = FlatMaterialId(name, a->numwall, a->numflat);
        if (id >= 0 && (size_t)(id * 3 + 2) < out.size())
            for (int c = 0; c < 3; c++) out[(size_t)id * 3 + c] = 0.0f;
    }
}

// One image of an UploadImageBatch batch.
// mips: blit a full chain from the top level (DOOM-0182). The format must allow blits and
// linear filtering; RGBA8 always does.
// levelBytes: non-empty for an image that arrives with every mip level already made
// (DOOM-0632), one size per level. fill is asked for each level and none is blitted, so the
// format need not allow blits; texelBytes and mips are not read.
// fillOrder: fills run in ascending fillOrder, ties in batch order. A packed image gives its
// place in the file, so a hard drive reads forward instead of seeking per image.
struct BatchImage { uint32_t w, h, texelBytes; VkFormat format; bool mips = false;
                    std::vector<uint32_t> levelBytes; uint64_t fillOrder = 0; };

// DOOM-0257: a host-visible transfer-source buffer that reports failure instead
// of ending the game. CreateRtBuffer is the fatal twin every other caller uses.
static bool TryCreateStagingBuffer(VkDeviceSize size, VkBuffer* buf, VkDeviceMemory* mem)
{
    VkBufferCreateInfo bci = {};
    bci.sType       = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    bci.size        = size;
    bci.usage       = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    bci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    if (vkCreateBuffer(g.device, &bci, nullptr, buf) != VK_SUCCESS)
        return false;

    VkMemoryRequirements req = {};
    vkGetBufferMemoryRequirements(g.device, *buf, &req);
    VkMemoryAllocateInfo mai = {};
    mai.sType           = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    mai.allocationSize  = req.size;
    mai.memoryTypeIndex = FindMemoryType(req.memoryTypeBits,
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    if (vkAllocateMemory(g.device, &mai, nullptr, mem) != VK_SUCCESS
        || vkBindBufferMemory(g.device, *buf, *mem, 0) != VK_SUCCESS)
    {
        if (*mem) { vkFreeMemory(g.device, *mem, nullptr); *mem = VK_NULL_HANDLE; }
        vkDestroyBuffer(g.device, *buf, nullptr);
        *buf = VK_NULL_HANDLE;
        return false;
    }
    return true;
}

// DOOM-0182: blit an uploaded image's mip chain, each level from the one above. Every level
// but the last ends as a blit source and goes to reading here; the last is still a blit
// target, so `toRead`, the image's own move to reading, is narrowed to that one level.
static void RecordMipChain(VkCommandBuffer cb, uint32_t topW, uint32_t topH, uint32_t levels,
                           VkPipelineStageFlags readStage, VkImageMemoryBarrier& toRead)
{
    VkImageMemoryBarrier b = toRead;
    b.subresourceRange.levelCount = 1;
    int32_t w = (int32_t)topW, h = (int32_t)topH;
    for (uint32_t l = 1; l < levels; l++)
    {
        b.subresourceRange.baseMipLevel = l - 1;
        b.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        b.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        b.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        b.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                             0, 0, nullptr, 0, nullptr, 1, &b);
        const int32_t nw = std::max(w / 2, 1), nh = std::max(h / 2, 1);
        VkImageBlit blit = {};
        blit.srcSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, l - 1, 0, 1 };
        blit.srcOffsets[1]  = { w, h, 1 };
        blit.dstSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, l, 0, 1 };
        blit.dstOffsets[1]  = { nw, nh, 1 };
        vkCmdBlitImage(cb, toRead.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                       toRead.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit, VK_FILTER_LINEAR);
        w = nw;
        h = nh;
    }
    b.subresourceRange.baseMipLevel = 0;
    b.subresourceRange.levelCount = levels - 1;
    b.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    b.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    b.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    b.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, readStage,
                         0, 0, nullptr, 0, nullptr, 1, &b);
    toRead.subresourceRange.baseMipLevel = levels - 1;
    toRead.subresourceRange.levelCount = 1;
}

// A batch of independent sampled 2D images, uploaded in one go. Every image is
// backed by ONE device allocation -- a minimal sub-allocator, each image bound at
// its own aligned offset, which keeps the allocation count at 1 instead of N, well
// clear of the driver's limit on big WADs (ADR 0001 tracks replacing it with VMA).
// The copies ride a ring of two staging buffers, one submission per chunk (DOOM-0681): a
// per-image submit+wait would be thousands of GPU stalls at level load. fill(i, level, dst) writes one level of
// image i, tightly packed, and returns false if it could not. level is 0 except for an image
// with levelBytes.
// DOOM-0257: returns false only in mayFail mode, when one of the two large
// allocations (the images' device memory, the staging buffers) is refused. It
// has then destroyed everything it made, and `images`, `views` and `memory`
// are empty. In the default mode a refused allocation is fatal, as before.
// injectFail makes the first allocation report failure without asking the
// driver, so the fallback can be exercised on a machine with memory to spare.
// DOOM-0632: it also returns false, in either mode and as cleanly, when fill does.
template <class Fill>
static bool UploadImageBatch(const std::vector<BatchImage>& imgs, Fill fill,
                             VkPipelineStageFlags readStage, const char* tag,
                             std::vector<VkImage>& images,
                             std::vector<VkImageView>& views, VkDeviceMemory& memory,
                             bool mayFail = false, bool injectFail = false)
{
    auto what = [&](const char* call) { return VkWhat(call, tag); };
    const int n = (int)imgs.size();
    auto prebuilt = [&](int i) { return !imgs[i].levelBytes.empty(); };
    auto levelsOf = [&](int i) {
        if (prebuilt(i))
            return (uint32_t)imgs[i].levelBytes.size();
        uint32_t levels = 1;
        if (imgs[i].mips)
            for (uint32_t edge = std::max(imgs[i].w, imgs[i].h); edge > 1; edge >>= 1)
                levels++;
        return levels;
    };
    images.assign(n, VK_NULL_HANDLE);
    views.assign(n, VK_NULL_HANDLE);
    memory = VK_NULL_HANDLE;
    // Nothing to upload is not a failure, but a zero-size allocation and staging
    // buffer are both invalid Vulkan, so stop before asking for them.
    if (n == 0)
        return true;
    auto giveUp = [&]() {
        for (VkImage im : images) if (im) vkDestroyImage(g.device, im, nullptr);
        images.clear();
        views.clear();
        if (memory) { vkFreeMemory(g.device, memory, nullptr); memory = VK_NULL_HANDLE; }
        return false;
    };

    std::vector<VkDeviceSize> imgOffset(n);
    VkDeviceSize memBytes = 0;
    uint32_t memTypeBits = 0xffffffffu;
    for (int i = 0; i < n; i++)
    {
        VkImageCreateInfo ici = {};
        ici.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
        ici.imageType = VK_IMAGE_TYPE_2D;
        ici.format = imgs[i].format;
        ici.extent = { imgs[i].w, imgs[i].h, 1 };
        ici.mipLevels = levelsOf(i);
        ici.arrayLayers = 1;
        ici.samples = VK_SAMPLE_COUNT_1_BIT;
        ici.tiling = VK_IMAGE_TILING_OPTIMAL;
        ici.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT
                  | (imgs[i].mips && !prebuilt(i) ? VK_IMAGE_USAGE_TRANSFER_SRC_BIT : 0u);
        ici.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        ici.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        Check(vkCreateImage(g.device, &ici, nullptr, &images[i]), what("vkCreateImage"));

        VkMemoryRequirements req = {};
        vkGetImageMemoryRequirements(g.device, images[i], &req);
        memBytes = (memBytes + req.alignment - 1) & ~(req.alignment - 1);
        imgOffset[i] = memBytes;
        memBytes += req.size;
        memTypeBits &= req.memoryTypeBits;
    }
    VkMemoryAllocateInfo mai = {};
    mai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    mai.allocationSize = memBytes;
    mai.memoryTypeIndex = FindMemoryType(memTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    {
        const VkResult ar = injectFail ? VK_ERROR_OUT_OF_DEVICE_MEMORY
                                       : vkAllocateMemory(g.device, &mai, nullptr, &memory);
        if (ar != VK_SUCCESS)
        {
            memory = VK_NULL_HANDLE;
            if (mayFail) return giveUp();
            Check(ar, what("vkAllocateMemory"));
        }
    }
    for (int i = 0; i < n; i++)
        Check(vkBindImageMemory(g.device, images[i], memory, imgOffset[i]), what("vkBindImageMemory"));

    // One staged copy per uploaded level: level 0 alone, or every level of a prebuilt
    // image. Each offset is 4-byte aligned (vkCmdCopyBufferToImage requires
    // bufferOffset % 4 == 0), and 16 for a prebuilt image: the offset must also be a
    // multiple of the format's block size, and a BC7 block is 16 bytes.
    struct Staged { int img; uint32_t level; VkDeviceSize bytes, offset; };
    std::vector<Staged> staged;
    VkDeviceSize total = 0, biggest = 0;   // each with room for its alignment
    for (int i = 0; i < n; i++)
        for (uint32_t l = 0; l < (prebuilt(i) ? levelsOf(i) : 1u); l++)
        {
            const VkDeviceSize sz = prebuilt(i)
                ? imgs[i].levelBytes[l]
                : (VkDeviceSize)imgs[i].w * imgs[i].h * imgs[i].texelBytes;
            const VkDeviceSize room = ((sz + 3) & ~(VkDeviceSize)3) + 16;
            staged.push_back({ i, l, sz, 0 });
            total += room;
            biggest = std::max(biggest, room);
        }
    std::stable_sort(staged.begin(), staged.end(), [&](const Staged& a, const Staged& b) {
        return imgs[a.img].fillOrder < imgs[b.img].fillOrder;
    });

    // DOOM-0681: the copies ride a ring of two staging buffers, a chunk of the batch each,
    // so the next chunk fills while the GPU copies the last, and the staging memory is two
    // chunks rather than the whole batch. A batch that fits one chunk takes one buffer and
    // one submission, as before.
    const VkDeviceSize kStageChunk = 16u << 20;
    const VkDeviceSize chunk = std::min(total, std::max(kStageChunk, biggest));
    const int nbuf = total > chunk ? 2 : 1;
    VkBuffer        stg[2]    = {};
    VkDeviceMemory  stgMem[2] = {};
    unsigned char*  stgPtr[2] = {};
    VkFence         fence[2]  = {};
    VkCommandBuffer inFlight[2] = {};
    auto waitSlot = [&](int b) {
        if (!inFlight[b]) return;
        Check(vkWaitForFences(g.device, 1, &fence[b], VK_TRUE, UINT64_MAX), what("vkWaitForFences staging"));
        Check(vkResetFences(g.device, 1, &fence[b]), what("vkResetFences staging"));
        vkFreeCommandBuffers(g.device, g.cmdPool, 1, &inFlight[b]);
        inFlight[b] = VK_NULL_HANDLE;
    };
    auto freeRing = [&]() {
        for (int b = 0; b < 2; b++)
        {
            waitSlot(b);
            if (fence[b]) vkDestroyFence(g.device, fence[b], nullptr);
            if (stgPtr[b]) vkUnmapMemory(g.device, stgMem[b]);
            if (stg[b]) vkDestroyBuffer(g.device, stg[b], nullptr);
            if (stgMem[b]) vkFreeMemory(g.device, stgMem[b], nullptr);
        }
    };
    for (int b = 0; b < nbuf; b++)
    {
        if (mayFail)
        {
            if (!TryCreateStagingBuffer(chunk, &stg[b], &stgMem[b]))
            {
                freeRing();
                return giveUp();
            }
        }
        else
            CreateRtBuffer(chunk, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                           VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                           &stg[b], &stgMem[b], "batch staging");
        Check(vkMapMemory(g.device, stgMem[b], 0, chunk, 0, (void**)&stgPtr[b]), what("vkMapMemory staging"));
        VkFenceCreateInfo fci = {};
        fci.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
        Check(vkCreateFence(g.device, &fci, nullptr, &fence[b]), what("vkCreateFence staging"));
    }

    // The first submission moves every image to TRANSFER_DST, the last makes the mips and
    // moves every image to reading. Submissions run in order on the one queue, so each
    // barrier covers the copies submitted before and after it.
    std::vector<VkImageMemoryBarrier> toDst(n), toRead(n);
    for (int i = 0; i < n; i++)
    {
        toDst[i] = ImageBarrier(images[i], VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                0, VK_ACCESS_TRANSFER_WRITE_BIT, VK_IMAGE_ASPECT_COLOR_BIT, levelsOf(i));
        toRead[i] = ImageBarrier(images[i], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                 VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_ACCESS_TRANSFER_WRITE_BIT,
                                 VK_ACCESS_SHADER_READ_BIT, VK_IMAGE_ASPECT_COLOR_BIT, levelsOf(i));
    }
    bool filled = true;
    for (size_t k = 0, b = 0; k < staged.size(); b = (b + 1) % nbuf)
    {
        waitSlot((int)b);   // the GPU is done with this buffer's last chunk
        const size_t k0 = k;
        VkDeviceSize at = 0;
        for (; k < staged.size(); k++)
        {
            Staged& s = staged[k];
            const VkDeviceSize align = prebuilt(s.img) ? 16 : 4;
            const VkDeviceSize o = (at + align - 1) & ~(align - 1);
            if (k > k0 && o + s.bytes > chunk)
                break;
            s.offset = o;
            at = o + ((s.bytes + 3) & ~(VkDeviceSize)3);
            if (!fill(s.img, s.level, stgPtr[b] + o)) { filled = false; break; }
        }
        if (!filled)
            break;

        VkCommandBuffer cb = BeginOneTime();
        if (k0 == 0)
            vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                                 0, 0, nullptr, 0, nullptr, (uint32_t)n, toDst.data());
        for (size_t c = k0; c < k; c++)
        {
            const Staged& s = staged[c];
            VkBufferImageCopy region = {};
            region.bufferOffset = s.offset;
            region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            region.imageSubresource.mipLevel = s.level;
            region.imageSubresource.layerCount = 1;
            region.imageExtent = { std::max(imgs[s.img].w >> s.level, 1u),
                                   std::max(imgs[s.img].h >> s.level, 1u), 1 };
            vkCmdCopyBufferToImage(cb, stg[b], images[s.img],
                                   VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
        }
        if (k == staged.size())
        {
            for (int i = 0; i < n; i++)
            {
                const uint32_t levels = levelsOf(i);
                if (levels > 1 && !prebuilt(i))
                    RecordMipChain(cb, imgs[i].w, imgs[i].h, levels, readStage, toRead[i]);
            }
            vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, readStage,
                                 0, 0, nullptr, 0, nullptr, (uint32_t)n, toRead.data());
        }
        Check(vkEndCommandBuffer(cb), what("vkEndCommandBuffer staging"));
        VkSubmitInfo si = {};
        si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
        si.commandBufferCount = 1;
        si.pCommandBuffers = &cb;
        Check(vkQueueSubmit(g.queue, 1, &si, fence[b]), what("vkQueueSubmit staging"));
        inFlight[b] = cb;
    }
    freeRing();   // waits for every submission
    if (!filled)
        return giveUp();

    for (int i = 0; i < n; i++)
    {
        VkImageViewCreateInfo vci = {};
        vci.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        vci.image = images[i];
        vci.viewType = VK_IMAGE_VIEW_TYPE_2D;
        vci.format = imgs[i].format;
        vci.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, levelsOf(i), 0, 1 };
        Check(vkCreateImageView(g.device, &vci, nullptr, &views[i]), what("vkCreateImageView"));
    }
    return true;
}

// DOOM-0273 §4.2: derive every wall's and flat's surface map from its atlas tile and
// bind each, as an RGBA8 image, at bindless slot RB_MaterialCount() + id. Runs once per
// WAD, with the atlas; a device without the room or the memory turns the feature off
// for the session with one log line and the game carries on.
static void UploadSurfaceMaps(const rb_atlas_t* a)
{
    const uint32_t base = (uint32_t)RB_MaterialCount();
    const int n = a->numwall + a->numflat;
    if (BindlessMaterialCount() == base)
    {
        printf("DOOM-0273: this device cannot bind %d surface maps beside %u materials - "
               "surface detail is off.\n", n, base);
        return;
    }

    const auto t0 = std::chrono::steady_clock::now();
    std::vector<BatchImage> imgs(n);
    size_t bytes = 0, maxTexels = 0;
    for (int i = 0; i < n; i++)
    {
        const uint32_t w = (uint32_t)(int)a->rects[i].w, h = (uint32_t)(int)a->rects[i].h;
        imgs[i] = { w, h, 4, VK_FORMAT_R8G8B8A8_UNORM };
        bytes += (size_t)w * h * 4;
        maxTexels = std::max<size_t>(maxTexels, (size_t)w * h);
    }

    // DOOM-0681: every tile is derived first, on up to four threads (each tile is
    // independent and surf::derive keeps no state), then copied into staging.
    std::vector<size_t> at0(n + 1, 0);
    for (int i = 0; i < n; i++)
        at0[i + 1] = at0[i] + (size_t)imgs[i].w * imgs[i].h * 4;
    // Memory refused here, on this thread or a worker, takes the same no-memory way out as a
    // refused upload below: a bad_alloc escaping a std::thread would end the game instead.
    std::vector<uint8_t> derived;
    std::vector<char> holed(n, 0);   // walls with an uncovered texel: kept flat (§4.1)
    std::atomic<bool> noMemory{ false };
    try { derived.resize(at0[n]); } catch (const std::bad_alloc&) { noMemory = true; }
    if (!noMemory)
    {
        std::atomic<int> next{ 0 };
        auto work = [&]() { try {
            std::vector<uint8_t> rgb(maxTexels * 3);
            std::unique_ptr<bool[]> transparent(new bool[maxTexels]);
            for (int i; (i = next++) < n;)
            {
                const int ox = (int)a->rects[i].ox, oy = (int)a->rects[i].oy;
                const int w  = (int)a->rects[i].w,  h  = (int)a->rects[i].h;
                for (int row = 0; row < h; row++)
                    for (int col = 0; col < w; col++)
                    {
                        const size_t at = (size_t)(oy + row) * a->atlasw + ox + col;
                        const size_t t  = (size_t)row * w + col;
                        std::memcpy(&rgb[t * 3], &a->playpal[a->pixels[at] * 3], 3);
                        transparent[t] = !a->covered[at];
                    }
                // Only a wall can have holes: a flat is a solid 64x64 block (§4.1).
                holed[i] = i < a->numwall && std::find(transparent.get(), transparent.get() + w * h, true)
                                                != transparent.get() + w * h;
                surf::derive(rgb.data(), i < a->numwall ? transparent.get() : nullptr,
                             w, h, a->names[i], &derived[at0[i]]);
            }
        } catch (const std::bad_alloc&) {
            noMemory = true;
            next = n;   // the other workers stop at their next tile
        } };
        const unsigned extra = std::min(3u, std::max(1u, std::thread::hardware_concurrency()) - 1);
        std::vector<std::thread> pool;
        AddThreads(pool, extra, work);
        work();
        for (std::thread& t : pool) t.join();
    }
    if (noMemory)
    {
        printf("DOOM-0273: no memory to derive %d surface maps - surface detail is off.\n", n);
        return;
    }
    const int seeThrough = (int)std::count(holed.begin(), holed.end(), 1);
    const bool ok = UploadImageBatch(imgs, [&](int i, uint32_t, unsigned char* dst) {
        std::memcpy(dst, &derived[at0[i]], at0[i + 1] - at0[i]);
        return true;
    }, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
       "surface map", g.surfImages, g.surfViews, g.surfMemory, /*mayFail=*/true);
    if (!ok)
    {
        printf("DOOM-0273: no memory for %d surface maps - surface detail is off.\n", n);
        return;
    }

    // Linear, REPEAT: the relief is smooth between texels while the colour stays
    // point-sampled (§4.6). hdSampler is exactly that.
    std::vector<VkDescriptorImageInfo> infos(n);
    for (int i = 0; i < n; i++)
        infos[i] = { g.hdSampler, g.surfViews[i], VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
    VkWriteDescriptorSet w = {};
    w.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    w.dstSet = g.ds;
    w.dstBinding = 2;
    w.dstArrayElement = base;
    w.descriptorCount = (uint32_t)n;
    w.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    w.pImageInfo = infos.data();
    vkUpdateDescriptorSets(g.device, 1, &w, 0, nullptr);
    g.surfMapsOn = true;

    const double ms = std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - t0).count();
    printf("DOOM-0273: %d surface maps (%d walls + %d flats; %d see-through walls kept "
           "flat), %.1f MB, derived and uploaded in %.0f ms.\n",
           n, a->numwall, a->numflat, seeThrough, bytes / 1048576.0, ms);
    fflush(stdout);
}

void UploadAtlas()
{
    // Reuse the Stage-1 packer purely as a pixel source: it composites each
    // material (walls, flats, sprites) into one packed buffer and hands back each
    // tile's origin+size. We re-cut every tile into its own R8 image for the
    // bindless array; the packed image itself is never uploaded.
    rb_atlas_t* a = RB_BuildAtlas();
    int n = a->numwall + a->numflat + a->numsprite;
    printf("RB_Vulkan: %d bindless materials (%d walls + %d flats + %d sprites).\n",
           n, a->numwall, a->numflat, a->numsprite);
    fflush(stdout);

    g.matNumWall = a->numwall;
    g.matNumFlat = a->numflat;
    // Re-cut every tile into its own R8 image, row by row out of the packed atlas.
    std::vector<BatchImage> imgs(n);
    for (int i = 0; i < n; i++)
        imgs[i] = { (uint32_t)(int)a->rects[i].w, (uint32_t)(int)a->rects[i].h, 1, VK_FORMAT_R8_UNORM };
    UploadImageBatch(imgs, [&](int i, uint32_t, unsigned char* dst) {
        int ox = (int)a->rects[i].ox, oy = (int)a->rects[i].oy;
        int w  = (int)a->rects[i].w,  h  = (int)a->rects[i].h;
        for (int row = 0; row < h; row++)
            std::memcpy(dst + (size_t)row * w,
                        a->pixels + (size_t)(oy + row) * a->atlasw + ox,
                        (size_t)w);
        return true;
    }, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
       "material", g.matImages, g.matViews, g.matMemory);

    // One array write filling the bindless binding (2) slots [0,n).
    std::vector<VkDescriptorImageInfo> infos(n);
    for (int i = 0; i < n; i++)
        infos[i] = { g.texSampler, g.matViews[i], VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
    VkWriteDescriptorSet warr = {};
    warr.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    warr.dstSet = g.ds;
    warr.dstBinding = 2;
    warr.dstArrayElement = 0;
    warr.descriptorCount = (uint32_t)n;
    warr.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    warr.pImageInfo = infos.data();
    if (n > 0)   // descriptorCount must be non-zero
        vkUpdateDescriptorSets(g.device, 1, &warr, 0, nullptr);

    UploadSurfaceMaps(a);   // DOOM-0273: needs a->pixels/covered/names, freed below

    // Per-material emission table (DOOM-0009 build step 3b). Computed from the
    // packed atlas (needs a->pixels/playpal, freed just below) into a CPU mirror the
    // per-level emitter extraction reads, plus a GPU device-address buffer the
    // megakernel samples for a hit surface's own self-emission. RT-only; WAD-global,
    // built once with the material array.
    if (g.rtEnabled)
    {
        ComputeMaterialEmissive(a, g.matEmissive);
        UploadAddressBuffer(g.matEmissive.data(),
                            (VkDeviceSize)g.matEmissive.size() * sizeof(float),
                            &g.matEmisBuf, &g.matEmisMem);
        int emis = 0;
        for (size_t i = 0; i < g.matEmissive.size(); i += 3)
            if (g.matEmissive[i] + g.matEmissive[i + 1] + g.matEmissive[i + 2] > 0.0f)
                emis++;
        printf("RB_Vulkan: %d emissive materials (of %d).\n", emis, n);
        fflush(stdout);
    }

    CreateSpriteBuffer();   // per-frame billboard buffer (uses the material array)

    RB_FreeAtlas(a);
    g.atlasReady = true;

    // DOOM-0042: the material array is live -> seed set 3 with an all-paletted default so
    // every RT dispatch (verify + first frame) has a valid set 3 before a level's HD maps
    // load. EnsureHdMaterials replaces it per level in Ultra.
    InitHdDefault();
}

// Create the HUD/menu overlay's GPU resources (device-local R8 image + a
// persistently-mapped staging buffer) sized to the engine's screens[0], and
// point descriptor binding 1 at it. Lazy and one-shot: called the first time an
// overlay arrives (RB_Vulkan_SetOverlay) once the descriptor set exists. The
// image is left UNDEFINED here; the per-frame copy in Present fills + transitions
// it. screens[0] is a fixed size for the session, so this runs exactly once.
void CreateOverlayResources(int w, int h)
{
    VkDeviceSize bytes = (VkDeviceSize)w * h;

    // Persistent host-visible staging buffer, mapped for the whole session.
    CreateRtBuffer(bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                   VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                   &g.overlayStaging, &g.overlayStagingMem, "overlay staging");
    Check(vkMapMemory(g.device, g.overlayStagingMem, 0, bytes, 0, &g.overlayMapped), "vkMapMemory(overlay)");

    // Device-local R8 image (palette indices), sampled by overlay.frag.
    CreateImage({ (uint32_t)w, (uint32_t)h, 1 }, VK_FORMAT_R8_UNORM,
                VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, VK_IMAGE_ASPECT_COLOR_BIT,
                "overlay", &g.overlayImage, &g.overlayMemory, &g.overlayView);

    // Point descriptor binding 1 at the overlay image (the set already exists).
    VkDescriptorImageInfo ovInfo = { g.texSampler, g.overlayView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
    VkWriteDescriptorSet write = {};
    write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    write.dstSet = g.ds; write.dstBinding = 1; write.descriptorCount = 1;
    write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    write.pImageInfo = &ovInfo;
    vkUpdateDescriptorSets(g.device, 1, &write, 0, nullptr);

    g.overlayReady = true;
}

// DOOM-0206: one combined-image-sampler set in a pool of its own, on the text layout
// (binding 0, fragment stage) with the text sampler. The glyph atlas, the cursor skull
// the M_DOOM logo and the weapon pictures each get one.
static void CreateMenuImageSet(VkImageView view, const char* tag,
                               VkDescriptorPool* pool, VkDescriptorSet* set)
{
    VkDescriptorPoolSize ps = { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1 };
    VkDescriptorPoolCreateInfo dpci = {};
    dpci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    dpci.maxSets = 1;
    dpci.poolSizeCount = 1;
    dpci.pPoolSizes = &ps;
    Check(vkCreateDescriptorPool(g.device, &dpci, nullptr, pool), VkWhat("vkCreateDescriptorPool", tag));

    VkDescriptorSetAllocateInfo dsai = {};
    dsai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    dsai.descriptorPool = *pool;
    dsai.descriptorSetCount = 1;
    dsai.pSetLayouts = &g.textDsLayout;
    Check(vkAllocateDescriptorSets(g.device, &dsai, set), VkWhat("vkAllocateDescriptorSets", tag));

    VkDescriptorImageInfo info = { g.textSampler, view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
    VkWriteDescriptorSet w = {};
    w.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    w.dstSet = *set; w.dstBinding = 0; w.descriptorCount = 1;
    w.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    w.pImageInfo = &info;
    vkUpdateDescriptorSets(g.device, 1, &w, 0, nullptr);
}

// DOOM-0206: the menu's textured-quad pipeline. TextVertex input, alpha blend ON, depth off,
// viewport + scissor dynamic, into g.renderPass (the 8-bit swapchain pass; format-compatible
// with g.rtOverlayPass, so one pipeline draws in BOTH the raster and the RT-overlay present
// paths), on g.textPipelineLayout. The glyph text and the RGBA cursor/logo differ only in
// the fragment shader: text.frag samples the R8 atlas, cursor.frag an RGBA image.
static VkPipeline CreateMenuQuadPipeline(const unsigned char* fragSpv, unsigned fragLen,
                                         const char* tag)
{
    VkShaderModule vert = MakeShader(text_vert_spv, text_vert_spv_len);
    VkShaderModule frag = MakeShader(fragSpv, fragLen);
    VkPipelineShaderStageCreateInfo stages[2] = {};
    stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;   stages[0].module = vert; stages[0].pName = "main";
    stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT; stages[1].module = frag; stages[1].pName = "main";

    VkVertexInputBindingDescription bind = {};
    bind.binding = 0;
    bind.stride = sizeof(TextVertex);
    bind.inputRate = VK_VERTEX_INPUT_RATE_VERTEX;
    VkVertexInputAttributeDescription attrs[3] = {};
    attrs[0] = { 0, 0, VK_FORMAT_R32G32_SFLOAT,  (uint32_t)offsetof(TextVertex, x) };
    attrs[1] = { 1, 0, VK_FORMAT_R32G32_SFLOAT,  (uint32_t)offsetof(TextVertex, u) };
    attrs[2] = { 2, 0, VK_FORMAT_R8G8B8A8_UNORM, (uint32_t)offsetof(TextVertex, r) };
    VkPipelineVertexInputStateCreateInfo vin = {};
    vin.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    vin.vertexBindingDescriptionCount = 1;
    vin.pVertexBindingDescriptions = &bind;
    vin.vertexAttributeDescriptionCount = 3;
    vin.pVertexAttributeDescriptions = attrs;

    VkPipelineInputAssemblyStateCreateInfo ia = {};
    ia.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

    VkPipelineViewportStateCreateInfo vp = {};
    vp.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    vp.viewportCount = 1; vp.scissorCount = 1;   // viewport + scissor dynamic

    VkPipelineRasterizationStateCreateInfo rs = {};
    rs.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    rs.polygonMode = VK_POLYGON_MODE_FILL;
    rs.cullMode = VK_CULL_MODE_NONE;
    rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    rs.lineWidth = 1.0f;

    VkPipelineMultisampleStateCreateInfo ms = {};
    ms.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

    VkPipelineDepthStencilStateCreateInfo dsst = {};   // depth test + write off (2D over all)
    dsst.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;

    // Premultiplied-alpha blend: both fragment shaders output (rgb*a, a), so src factor is ONE.
    VkPipelineColorBlendAttachmentState cba = {};
    cba.blendEnable = VK_TRUE;
    cba.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
    cba.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    cba.colorBlendOp = VK_BLEND_OP_ADD;
    cba.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    cba.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    cba.alphaBlendOp = VK_BLEND_OP_ADD;
    cba.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT
                       | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    VkPipelineColorBlendStateCreateInfo cb = {};
    cb.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    cb.attachmentCount = 1;
    cb.pAttachments = &cba;

    VkDynamicState dyn[2] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
    VkPipelineDynamicStateCreateInfo dynState = {};
    dynState.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dynState.dynamicStateCount = 2;
    dynState.pDynamicStates = dyn;

    VkGraphicsPipelineCreateInfo pci = {};
    pci.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    pci.stageCount = 2;
    pci.pStages = stages;
    pci.pVertexInputState = &vin;
    pci.pInputAssemblyState = &ia;
    pci.pViewportState = &vp;
    pci.pRasterizationState = &rs;
    pci.pMultisampleState = &ms;
    pci.pDepthStencilState = &dsst;
    pci.pColorBlendState = &cb;
    pci.pDynamicState = &dynState;
    pci.layout = g.textPipelineLayout;
    pci.renderPass = g.renderPass;
    pci.subpass = 0;
    VkPipeline pipe = VK_NULL_HANDLE;
    Check(vkCreateGraphicsPipelines(g.device, VK_NULL_HANDLE, 1, &pci, nullptr, &pipe),
          VkWhat("vkCreateGraphicsPipelines", tag));
    vkDestroyShaderModule(g.device, vert, nullptr);
    vkDestroyShaderModule(g.device, frag, nullptr);
    return pipe;
}

// DOOM-0206 (L4): bake the menu glyph atlas and build the display-resolution text pipeline.
// Called once from RB_Vulkan_Init after InitPaletteAndDescriptorSet (so the command pool +
// g.renderPass exist). The font is the bundled Oxanium SemiBold (OFL), embedded as the
// oxanium_ttf[] byte array (assets/Oxanium-SemiBold.ttf.h) so the game ships self-contained —
// no system font dependency. If the bake fails the whole path is left disabled (mt_font_ready()
// stays false) and the game runs without crisp text — it is a menu-only overlay.
void CreateTextResources()
{
    // Glyph pixel height scaled to the display so text stays crisp at any resolution (~24 at
    // 1080p, ~48 at 2160p), floored at 24 so low-res stays legible.
    int px = mt_glyph_px((int)g.extent.height);
    rb_atlas_font_t& menuFont = *mt_font();
    int baked = rb_text_bake(oxanium_ttf, (int)oxanium_ttf_len, px, &menuFont);
    printf("RB_Vulkan: menu font = Oxanium SemiBold (bundled OFL), %u bytes, glyph px=%d\n",
           oxanium_ttf_len, px);
    fflush(stdout);
    if (!baked)
    {
        fprintf(stderr, "RB_Vulkan: menu font bake failed — crisp menu text disabled.\n");
        return;
    }

    // Reserve atlas texel (0,0) = full coverage: rb_menu_dim draws its solid dark quad by
    // sampling it. stbtt leaves row 0 / column 0 empty, so this clobbers no glyph.
    menuFont.pixels[0] = 255;

    // Upload the R8 atlas once (static for the whole session), then free the CPU pixels —
    // rb_text_free_font keeps the glyph metrics rb_text_draw / rb_text_measure still need.
    CreateSampledImage((uint32_t)menuFont.w, (uint32_t)menuFont.h, VK_FORMAT_R8_UNORM,
                       menuFont.pixels, (VkDeviceSize)menuFont.w * menuFont.h,
                       &g.textAtlas, &g.textAtlasMemory, &g.textAtlasView);
    rb_text_free_font(&menuFont);

    // Linear + clamp sampler: the atlas is baked at ~display glyph size (scale ~1), so linear
    // gives smooth edges without the paletted art's nearest blockiness.
    VkSamplerCreateInfo sci = {};
    sci.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    sci.magFilter = VK_FILTER_LINEAR;
    sci.minFilter = VK_FILTER_LINEAR;
    sci.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    sci.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sci.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    Check(vkCreateSampler(g.device, &sci, nullptr, &g.textSampler), "vkCreateSampler(text)");

    // Descriptor set: one combined-image-sampler (the atlas), its own layout/pool/set.
    VkDescriptorSetLayoutBinding b = {};
    b.binding = 0;
    b.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    b.descriptorCount = 1;
    b.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    VkDescriptorSetLayoutCreateInfo dlci = {};
    dlci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    dlci.bindingCount = 1;
    dlci.pBindings = &b;
    Check(vkCreateDescriptorSetLayout(g.device, &dlci, nullptr, &g.textDsLayout),
          "vkCreateDescriptorSetLayout(text)");

    CreateMenuImageSet(g.textAtlasView, "text", &g.textDsPool, &g.textDs);

    // Pipeline layout: the atlas set + a vec2 invDisplay push constant (vertex stage).
    VkPushConstantRange pcr = {};
    pcr.stageFlags = VK_SHADER_STAGE_VERTEX_BIT;
    pcr.offset = 0;
    pcr.size = 2 * sizeof(float);
    VkPipelineLayoutCreateInfo plci = {};
    plci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    plci.setLayoutCount = 1;
    plci.pSetLayouts = &g.textDsLayout;
    plci.pushConstantRangeCount = 1;
    plci.pPushConstantRanges = &pcr;
    Check(vkCreatePipelineLayout(g.device, &plci, nullptr, &g.textPipelineLayout),
          "vkCreatePipelineLayout(text)");

    g.textPipeline = CreateMenuQuadPipeline(text_frag_spv, text_frag_spv_len, "text");

    // Per-frame glyph-quad vertex buffer (host-visible, persistently mapped). Single copy:
    // FlushMenuText memcpys + draws it after the fence, so no in-flight double-buffering.
    g.textVbufCap = MT_TEXT_CAP;   // up to ~4096 glyphs/frame, 6 verts each
    VkDeviceSize vbytes = (VkDeviceSize)g.textVbufCap * sizeof(TextVertex);
    CreateRtBuffer(vbytes, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                   VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                   &g.textVbuf, &g.textVbufMemory, "text");
    Check(vkMapMemory(g.device, g.textVbufMemory, 0, vbytes, 0, &g.textVbufMapped), "vkMapMemory(text)");

    mt_set_font_ready(1);
    printf("RB_Vulkan: menu text ready (%dpx glyphs, %dx%d atlas).\n",
           menuFont.px_height, menuFont.w, menuFont.h);
    fflush(stdout);

    // DOOM-0206 v2: the crisp menu skull cursor. Decode the real WAD M_SKULL1 lump to a
    // brightened RGBA buffer (M_CursorSkullRGBA, m_menu.c), upload it as an RGBA texture, and
    // build a second pipeline that reuses the text vertex format + layout but samples RGBA
    // (cursor.frag) instead of the R8 glyph atlas. On any failure the cursor stays not ready and
    // m_menu falls back to the paletted skull.
    {
        int sw = 0, sh = 0;
        const unsigned char* pixels = M_CursorSkullRGBA(&sw, &sh);
        // DOOM-0221: the size is the patch header's own, and M_SKULL1 is a lump a PWAD
        // may replace.
        if (!pixels || sw <= 0 || sh <= 0
            || (uint32_t)sw > DeviceMaxImage2D() || (uint32_t)sh > DeviceMaxImage2D())
        {
            fprintf(stderr, "RB_Vulkan: menu cursor skull decode failed — using the paletted skull.\n");
        }
        else
        {
            // Upload the RGBA skull once (static for the session), same helper as the atlas.
            CreateSampledImage((uint32_t)sw, (uint32_t)sh, VK_FORMAT_R8G8B8A8_UNORM,
                               pixels, (VkDeviceSize)sw * sh * 4,
                               &g.cursorImage, &g.cursorMemory, &g.cursorView);

            // Its own set on the text layout + sampler, and the text pipeline's twin with
            // cursor.frag, which samples RGBA instead of the R8 glyph atlas.
            CreateMenuImageSet(g.cursorView, "cursor", &g.cursorDsPool, &g.cursorDs);
            g.cursorPipeline = CreateMenuQuadPipeline(cursor_frag_spv, cursor_frag_spv_len, "cursor");

            mt_set_cursor(1, sw, sh);
            printf("RB_Vulkan: menu cursor = real WAD skull M_SKULL1 (%dx%d RGBA, crisp).\n", sw, sh);
            fflush(stdout);
        }
    }

    // DOOM-0206: the real M_DOOM logo lump, a SECOND RGBA menu sprite (main-menu crisp title).
    // Only a texture + descriptor are new — it reuses g.cursorPipeline (identical RGBA sampling)
    // and the text layout/sampler. On any failure the logo stays not ready and the main menu falls
    // back to the crisp "DOOM" text title.
    if (rb_menu_cursor_ready())   // cursorPipeline exists only if the cursor block succeeded
    {
        int lw = 0, lh = 0;
        const unsigned char* pixels = M_MenuLogoRGBA(&lw, &lh);
        if (!pixels || lw <= 0 || lh <= 0   // DOOM-0221: as for the skull above
            || (uint32_t)lw > DeviceMaxImage2D() || (uint32_t)lh > DeviceMaxImage2D())
        {
            fprintf(stderr, "RB_Vulkan: menu logo M_DOOM decode failed — using the crisp text title.\n");
        }
        else
        {
            CreateSampledImage((uint32_t)lw, (uint32_t)lh, VK_FORMAT_R8G8B8A8_UNORM,
                               pixels, (VkDeviceSize)lw * lh * 4,
                               &g.logoImage, &g.logoMemory, &g.logoView);

            CreateMenuImageSet(g.logoView, "logo", &g.logoDsPool, &g.logoDs);

            mt_set_logo(1, lw, lh);
            printf("RB_Vulkan: menu logo = real WAD M_DOOM (%dx%d RGBA, crisp).\n", lw, lh);
            fflush(stdout);
        }
    }

    // DOOM-0804: the weapon wheel's pictures. Without them the wheel writes the names.
    if (rb_menu_cursor_ready())   // as the logo: cursorPipeline must exist
    {
        int ww = 0, wh = 0;
        const unsigned char* pixels = M_WheelSheetRGBA(&ww, &wh);
        if (pixels && (uint32_t)ww <= DeviceMaxImage2D() && (uint32_t)wh <= DeviceMaxImage2D())
        {
            CreateSampledImage((uint32_t)ww, (uint32_t)wh, VK_FORMAT_R8G8B8A8_UNORM,
                               pixels, (VkDeviceSize)ww * wh * 4,
                               &g.wheelImage, &g.wheelMemory, &g.wheelView);
            CreateMenuImageSet(g.wheelView, "wheel", &g.wheelDsPool, &g.wheelDs);
            mt_set_wheel(1);
        }
    }
}

// DOOM-0211: the extern-"C" menu-text batch API m_menu.c drives (rb_text_* / rb_menu_* /
// rb_display_*) lives in menu_text.c. CreateTextResources feeds it the font, the skull and the
// logo; FlushMenuText below draws what it queued.

// Draw one of the menu's RGBA images, the skull or the logo: n queued verts, sampling ds. They
// go into the shared vertex buffer (bound by FlushMenuText) at `used`, which moves past them.
static void DrawMenuImage(const TextVertex* src, int n, const VkDescriptorSet& ds, uint32_t& used)
{
    uint32_t verts = (uint32_t)n;
    if (used + verts > g.textVbufCap) verts = g.textVbufCap - used;   // clip if no room
    if (verts > 0)
    {
        std::memcpy((unsigned char*)g.textVbufMapped + (size_t)used * sizeof(TextVertex),
                    src, (size_t)verts * sizeof(TextVertex));
        vkCmdBindPipeline(g.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, g.cursorPipeline);
        vkCmdBindDescriptorSets(g.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                                g.textPipelineLayout, 0, 1, &ds, 0, nullptr);
        vkCmdDraw(g.cmd, verts, 1, used, 0);
        used += verts;
    }
}

// DOOM-0206 (L1b): draw this frame's queued glyph quads (rb_text_draw / rb_menu_dim) over the
// paletted 2D overlay, in the same present render pass. Self-contained: sets its own full-
// display viewport/scissor, binds the text pipeline + atlas set, and pushes invDisplay so the
// vertex shader maps display-pixel positions to NDC. The host vector is memcpy'd into the
// mapped vertex buffer here — after the top-of-frame fence — so the single copy the GPU read
// last frame is finished (no double-buffering). No-op unless the menu opted in this frame.
static void FlushMenuText()
{
    // Draw if the menu opted in AND queued anything this frame. The cursor/logo ride separate
    // vectors (their own pipeline/descriptor), so a frame that queued ONLY a cursor -- e.g. the
    // Game Select screen's brightened skull with no crisp text -- must not early-return here.
    int nText = 0, nCursor = 0, nLogo = 0, nWheel = 0;
    const TextVertex* wheelVerts  = mt_wheel_verts(&nWheel);
    const TextVertex* textVerts   = mt_text_verts(&nText);
    const TextVertex* cursorVerts = mt_cursor_verts(&nCursor);
    const TextVertex* logoVerts   = mt_logo_verts(&nLogo);
    if (!mt_font_ready() || !rb_menu_text_active || (nText == 0 && nCursor == 0 && nLogo == 0))
        return;
    uint32_t verts = (uint32_t)nText;
    if (verts > g.textVbufCap) verts = g.textVbufCap;   // over-cap frame just clips the tail
    if (verts)   // a cursor-only frame (Game Select skull) has no glyph verts to copy
        std::memcpy(g.textVbufMapped, textVerts, (size_t)verts * sizeof(TextVertex));

    SetFullViewport(g.cmd, g.extent);

    float invDisplay[2] = { 2.0f / (float)g.extent.width, 2.0f / (float)g.extent.height };
    vkCmdPushConstants(g.cmd, g.textPipelineLayout, VK_SHADER_STAGE_VERTEX_BIT,
                       0, sizeof(invDisplay), invDisplay);
    vkCmdBindDescriptorSets(g.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                            g.textPipelineLayout, 0, 1, &g.textDs, 0, nullptr);
    vkCmdBindPipeline(g.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, g.textPipeline);
    VkDeviceSize off = 0;
    vkCmdBindVertexBuffers(g.cmd, 0, 1, &g.textVbuf, &off);
    vkCmdDraw(g.cmd, verts, 1, 0, 0);

    // DOOM-0206 v2: the skull cursor. It shares the vertex buffer (already bound) but needs its
    // own RGBA pipeline + descriptor. Its verts pack right after the glyph verts; the pushed
    // constant + viewport/scissor already set above apply (same layout). The dim/glyph verts drew
    // first, so the bright skull composites on top.
    uint32_t used = verts;   // running vertex offset into the shared buffer
    if (rb_menu_cursor_ready() && nCursor > 0)
        DrawMenuImage(cursorVerts, nCursor, g.cursorDs, used);

    // DOOM-0206: the M_DOOM logo (main-menu crisp title), after whatever the cursor wrote.
    if (rb_menu_logo_ready() && nLogo > 0)
        DrawMenuImage(logoVerts, nLogo, g.logoDs, used);

    // DOOM-0804: the weapon pictures, over the wheel.
    if (rb_menu_wheel_ready() && nWheel > 0)
        DrawMenuImage(wheelVerts, nWheel, g.wheelDs, used);

    // DOOM-0206: rb_menu_text_active is a per-frame gate. M_Drawer clears it at the top of
    // every call and sets it to 1 only on a frame that queues a dim/text draw, so a frame
    // whose early return above skips this reset cannot leave it armed: the next M_Drawer
    // clears it, and a closed menu's dim disappears at once instead of sticking.
    rb_menu_text_active = 0;
}

// ===========================================================================
// DOOM-0042 — Ultra HD PBR material loader: walls and flats, plus DOOM-0539's pickup
// models, which take control rows of their own. Other sprites stay paletted.
//
// A bindless RGBA8 PBR image array (each image with its mip chain, the whole set held
// under kHdBudgetMB) and a per-material control SSBO live in their own descriptor set,
// beside the R8 paletted array: set 3 of the RT pipeline, set 2 of the raster world
// pipeline and set 1 of the torch's shadow pass. The shaders read the control SSBO to branch paletted-vs-HD per material.
// ===========================================================================

static const int   kHdMaxImages = 4096;    // bindless image-array upper bound
// Per-map longest-edge clamp (px). As large as the source limit since DOOM-0537: art that spans
// several tiles so a long wall stops repeating needs the width, and 1024 halved it silently.
// kHdBudgetMB still bounds the total.
static const int   kHdMaxEdge   = 4096;
// Largest HD source image edge decoded at all. The clamp above runs AFTER the decode,
// which allocates the full image first, and stb's own limits (2^24 px per edge, an
// int-sized total) would let one PNG ask for up to ~2 GB for a moment. 4096 per edge
// bounds the decoded image at 64 MB (4096 x 4096 x 4 bytes) and still admits 4K source
// art (user decision 2026-10-27). rb_image_load_capped also bounds each of stb's working
// buffers by the header's size, so a small header cannot inflate to more (DOOM-0755).
static const int   kHdSourceMaxEdge = 4096;
static const float kHdBudgetMB  = 1024.0f; // per-map VRAM ceiling (DOOM-0042 spec; DOOM-0626)

// Every map is uploaded. Roughness and metallic land in MatCtrl.maps[2] and [3], read by
// DOOM-0103's lobe and DOOM-0517's metal in the traced view. hdpack.cpp's formatFor keeps
// its own list of these suffixes and their sRGB choice: a map added here must be added
// there too, or the baker leaves it as a PNG.
struct HdMapSpec { int k; const char* suffix; bool srgb; };
static const HdMapSpec kHdMaps[] = {
    { RB_ALB,  "alb",  true  },   // sRGB (hardware de-gammas)
    { RB_NRM,  "nrm",  false },   // linear
    { RB_RGH,  "rgh",  false },
    { RB_MET,  "met",  false },
    { RB_AO,   "ao",   false },
    { RB_EMIS, "emis", true  },
    { RB_HGT,  "hgt",  false },
};

// A picture handed to BuildHdSet: raw RGBA8 pixels (owned by the caller), or, with `packed`,
// an entry of the open pack, whose levels BuildHdSet reads from the file (DOOM-0632).
struct HdSrc { const unsigned char* px; int w, h; bool srgb;
               const rb_hdpack_entry_t* packed = nullptr; };

// DOOM-0632: ultra.hdpack, open for one HD load. `f` is null when there is no usable pack.
// readFailed is set when a level would not read during the upload, which is how the load
// tells that from refused video memory. failRead makes the first read report failure
// without touching the file, so the retry can be exercised (-hdpackfail).
struct HdPackFile
{
    FILE*       f = nullptr;
    rb_hdpack_t index = {};
    bool        readFailed = false, failRead = false;
    rb_hdpack_reader_t reader = {};   // one load's unpack buffers and file position (DOOM-0769)
    HdPackFile() = default;
    HdPackFile(const HdPackFile&) = delete;   // a copy would close the file twice
    HdPackFile& operator=(const HdPackFile&) = delete;
    ~HdPackFile() { if (f) fclose(f); RB_HdPackFree(&index); RB_HdPackReaderFree(&reader); }
};

static_assert(RB_HDPACK_MAX_EDGE == kHdMaxEdge, "the pack reader's size cap is the loader's clamp");

static VkFormat HdPackVkFormat(unsigned format)
{
    switch (format)
    {
        case RB_HDPACK_BC7_SRGB:   return VK_FORMAT_BC7_SRGB_BLOCK;
        case RB_HDPACK_BC7_UNORM:  return VK_FORMAT_BC7_UNORM_BLOCK;
        case RB_HDPACK_BC4_UNORM:  return VK_FORMAT_BC4_UNORM_BLOCK;
        case RB_HDPACK_R8_UNORM:   return VK_FORMAT_R8_UNORM;
        case RB_HDPACK_RGBA8_SRGB: return VK_FORMAT_R8G8B8A8_SRGB;
        default:                   return VK_FORMAT_R8G8B8A8_UNORM;   // the reader refused the rest
    }
}

// Video memory a packed picture takes, in MB: its levels' exact bytes.
static float HdPackMB(const rb_hdpack_entry_t* e)
{
    uint64_t bytes = 0;
    for (uint32_t l = 0; l < e->mipLevels; l++)
        bytes += RB_HdPackLevelBytes(e->format, e->width, e->height, l);
    return bytes / (1024.0f * 1024.0f);
}

// Video memory a picture loaded from its PNG takes, in MB: its RGBA8 levels' exact bytes,
// a full chain as UploadImageBatch builds it (DOOM-0182; DOOM-0632 § 4.4, DOOM-0669).
static float HdRgbaMB(int w, int h)
{
    uint64_t bytes = 0;
    const uint32_t levels = RB_HdPackLevels((uint32_t)w, (uint32_t)h);
    for (uint32_t l = 0; l < levels; l++)
        bytes += RB_HdPackLevelBytes(RB_HDPACK_RGBA8_UNORM, (uint32_t)w, (uint32_t)h, l);
    return bytes / (1024.0f * 1024.0f);
}

// Resolve a DOOM material name to its unified bindless id (walls direct, flats after
// numWall), the same id order as RB_BuildAtlas. A sprite name resolves to nothing; models
// get their rows in LoadHdMaterials.
// Every match, not the first (DOOM-0410): a name that is both a wall texture and a flat
// gets HD on both, as the spec says. Returns the count; 0 = not in this WAD.
static int ResolveDoomName(const char* name, int* out_ids, int max_ids)
{
    char n[9];
    std::strncpy(n, name, 8); n[8] = '\0';
    int cnt = 0;
    int t = R_CheckTextureNumForName(n);
    if (t >= 0 && cnt < max_ids) out_ids[cnt++] = t;             // wall
    int lump = W_CheckNumForName(n);
    if (lump >= 0 && cnt < max_ids) {
        int flatIdx = lump - firstflat;
        if (flatIdx >= 0 && flatIdx < numflats) out_ids[cnt++] = g.matNumWall + flatIdx;  // flat
    }
    return cnt;                                                  // 0: not in this WAD, or a sprite
}

// Free the per-level HD GPU resources (pool/set, images, control buffer). Keeps
// g.hdSetLayout (created once, referenced by the RT pipeline layout). Idempotent.
static void FreeHdMaterials()
{
    if (g.device == VK_NULL_HANDLE) return;
    // Unchecked on purpose (DOOM-0412): I_Error runs I_ShutdownGraphics, which reaches
    // here, so a Check() failing on a lost device would re-enter I_Error forever.
    vkDeviceWaitIdle(g.device);
    for (VkImageView v : g.hdViews) if (v) vkDestroyImageView(g.device, v, nullptr);
    for (VkImage im : g.hdImages)   if (im) vkDestroyImage(g.device, im, nullptr);
    g.hdViews.clear(); g.hdImages.clear();
    if (g.hdMemory)  { vkFreeMemory(g.device, g.hdMemory, nullptr);    g.hdMemory  = VK_NULL_HANDLE; }
    if (g.hdCtrlBuf) { vkDestroyBuffer(g.device, g.hdCtrlBuf, nullptr); g.hdCtrlBuf = VK_NULL_HANDLE; }
    if (g.hdCtrlMem) { vkFreeMemory(g.device, g.hdCtrlMem, nullptr);    g.hdCtrlMem = VK_NULL_HANDLE; }
    if (g.hdPool)    { vkDestroyDescriptorPool(g.device, g.hdPool, nullptr); g.hdPool = VK_NULL_HANDLE; }
    g.hdSet = VK_NULL_HANDLE;   // freed with the pool
}

// Create the HD descriptor SET LAYOUT once (before the RT pipeline layout). Binding
// 0 = control SSBO; binding 1 = the variable-count bindless PBR image array (the
// highest binding), VARIABLE_DESCRIPTOR_COUNT + PARTIALLY_BOUND — mirrors the R8
// material array in CreateDescriptors. Read by the RT megakernel and, in Ultra's
// rasterised view, by mesh.frag (DOOM-0182) and shadow.frag, so it exists with or without RT.
static void CreateHdSetLayout()
{
    // DOOM-0410: kHdMaxImages is a design cap, not a device fact. A layout declaring more
    // sampled images than the device allows fails to create, and Check() then ends the
    // process -- where a smaller array would merely mean fewer HD materials. The RT
    // pipeline's compute stage also sees the paletted material array (set 1), so leave
    // room for it and a little headroom for the fixed bindings.
    uint64_t room = SampledImageRoom();
    const uint64_t others = (uint64_t)BindlessMaterialCount() + 64;   // + DOOM-0273's maps
    room = room > others ? room - others : 1;
    g.hdMaxImages = (int)std::min<uint64_t>(room, (uint64_t)kHdMaxImages);
    if (g.hdMaxImages < kHdMaxImages)
        printf("DOOM-0042: device allows %d HD images (design cap %d).\n",
               g.hdMaxImages, kHdMaxImages);

    VkDescriptorSetLayoutBinding binds[2] = {};
    binds[0].binding = 0;
    binds[0].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    binds[0].descriptorCount = 1;
    binds[0].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    binds[1].binding = 1;
    binds[1].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    binds[1].descriptorCount = (uint32_t)g.hdMaxImages;   // upper bound; the set alloc picks the actual count
    binds[1].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;

    VkDescriptorBindingFlags flags[2] = {
        0,
        VK_DESCRIPTOR_BINDING_VARIABLE_DESCRIPTOR_COUNT_BIT |
        VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT,
    };
    VkDescriptorSetLayoutBindingFlagsCreateInfo bfci = {};
    bfci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO;
    bfci.bindingCount = 2;
    bfci.pBindingFlags = flags;

    VkDescriptorSetLayoutCreateInfo dlci = {};
    dlci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    dlci.pNext = &bfci;
    dlci.bindingCount = 2;
    dlci.pBindings = binds;
    Check(vkCreateDescriptorSetLayout(g.device, &dlci, nullptr, &g.hdSetLayout),
          "vkCreateDescriptorSetLayout(hd)");
}

// (Re)build the HD descriptor pool + set: upload the given maps into a fresh
// bindless image array (with mips, for the rasterised view, DOOM-0182; a packed map brings
// its own, read from `pack`) and the control table into a device-local
// SSBO, then write both bindings. An empty srcs list still creates one 1x1 dummy so
// binding 1 is never a zero-length array. Frees any prior HD resources first. The
// caller still owns srcs[].px and may free it once this returns (copied to staging).
// DOOM-0257: returns false only with mayFail, when the image upload could not
// get its memory. Nothing of the set then exists; the caller builds a smaller
// one. Without mayFail a refused allocation is fatal.
// DOOM-0632: it also returns false, with nothing built, when a packed level would not
// read; pack->readFailed then says so. `pack` is needed only when a src is packed.
static bool BuildHdSet(const std::vector<HdSrc>& srcsIn, const rb_matctrl_t* table, int nmat,
                       bool mayFail = false, bool injectFail = false, HdPackFile* pack = nullptr)
{
    FreeHdMaterials();

    static const unsigned char kDummyPx[4] = { 0, 0, 0, 255 };
    std::vector<HdSrc> srcs = srcsIn;
    if (srcs.empty()) srcs.push_back({ kDummyPx, 1, 1, false });
    const int nimg = (int)srcs.size();

    // 1-4. The images, uploaded and viewed.
    std::vector<BatchImage> imgs(nimg);
    for (int i = 0; i < nimg; i++)
    {
        imgs[i] = { (uint32_t)srcs[i].w, (uint32_t)srcs[i].h, 4,
                    srcs[i].srgb ? VK_FORMAT_R8G8B8A8_SRGB : VK_FORMAT_R8G8B8A8_UNORM, true };
        if (const rb_hdpack_entry_t* e = srcs[i].packed)
        {
            imgs[i].format    = HdPackVkFormat(e->format);
            imgs[i].fillOrder = pack->index.mips[e->firstMip].offset;
            for (uint32_t l = 0; l < e->mipLevels; l++)
                imgs[i].levelBytes.push_back(RB_HdPackLevelBytes(e->format, e->width, e->height, l));
        }
    }
    if (!UploadImageBatch(imgs, [&](int i, uint32_t level, unsigned char* dst) {
            if (!srcs[i].packed)
            {
                std::memcpy(dst, srcs[i].px, (size_t)srcs[i].w * srcs[i].h * 4);
                return true;
            }
            // Into staging, which is write-combined memory (the DOOM-0170 trap): the
            // reader only ever writes it, unpacking a compressed level elsewhere first.
            if (pack->failRead
                || !RB_HdPackReadLevelWith(pack->f, &pack->index, srcs[i].packed, level, dst,
                                           &pack->reader))
            {
                pack->readFailed = true;
                return false;
            }
            return true;
        }, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
        "hd", g.hdImages, g.hdViews, g.hdMemory,
        mayFail, injectFail))
        return false;

    // 5. Control SSBO (device-local), staged upload.
    VkDeviceSize ctrlBytes = (VkDeviceSize)nmat * sizeof(rb_matctrl_t);
    {
        VkBuffer cs = VK_NULL_HANDLE;
        VkDeviceMemory csMem = VK_NULL_HANDLE;
        CreateRtBuffer(ctrlBytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                       VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                       &cs, &csMem, "hd ctrl staging");
        void* cp = nullptr;
        Check(vkMapMemory(g.device, csMem, 0, ctrlBytes, 0, &cp), "vkMapMemory(hd ctrl staging)");
        std::memcpy(cp, table, (size_t)ctrlBytes);
        vkUnmapMemory(g.device, csMem);

        CreateRtBuffer(ctrlBytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                       VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, &g.hdCtrlBuf, &g.hdCtrlMem, "hd ctrl");
        VkCommandBuffer ccb = BeginOneTime();
        VkBufferCopy cpy = { 0, 0, ctrlBytes };
        vkCmdCopyBuffer(ccb, cs, g.hdCtrlBuf, 1, &cpy);
        EndOneTime(ccb);
        vkDestroyBuffer(g.device, cs, nullptr);
        vkFreeMemory(g.device, csMem, nullptr);
    }

    // 6. Pool + set (variable image count).
    VkDescriptorPoolSize psizes[2] = {};
    psizes[0].type = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;         psizes[0].descriptorCount = 1;
    psizes[1].type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER; psizes[1].descriptorCount = (uint32_t)nimg;
    VkDescriptorPoolCreateInfo pci = {};
    pci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    pci.maxSets = 1;
    pci.poolSizeCount = 2;
    pci.pPoolSizes = psizes;
    Check(vkCreateDescriptorPool(g.device, &pci, nullptr, &g.hdPool), "vkCreateDescriptorPool(hd)");

    uint32_t varCount = (uint32_t)nimg;
    VkDescriptorSetVariableDescriptorCountAllocateInfo vcai = {};
    vcai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_VARIABLE_DESCRIPTOR_COUNT_ALLOCATE_INFO;
    vcai.descriptorSetCount = 1;
    vcai.pDescriptorCounts = &varCount;
    VkDescriptorSetAllocateInfo dai = {};
    dai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    dai.pNext = &vcai;
    dai.descriptorPool = g.hdPool;
    dai.descriptorSetCount = 1;
    dai.pSetLayouts = &g.hdSetLayout;
    Check(vkAllocateDescriptorSets(g.device, &dai, &g.hdSet), "vkAllocateDescriptorSets(hd)");

    // 7. Write binding 0 (SSBO) + binding 1 (image array).
    VkDescriptorBufferInfo bufInfo = { g.hdCtrlBuf, 0, ctrlBytes };
    std::vector<VkDescriptorImageInfo> imgInfos(nimg);
    for (int i = 0; i < nimg; i++)
        imgInfos[i] = { g.hdAnisoSampler, g.hdViews[i], VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
    VkWriteDescriptorSet writes[2] = {};
    writes[0].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[0].dstSet = g.hdSet; writes[0].dstBinding = 0; writes[0].descriptorCount = 1;
    writes[0].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    writes[0].pBufferInfo = &bufInfo;
    writes[1].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[1].dstSet = g.hdSet; writes[1].dstBinding = 1; writes[1].dstArrayElement = 0;
    writes[1].descriptorCount = (uint32_t)nimg;
    writes[1].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    writes[1].pImageInfo = imgInfos.data();
    vkUpdateDescriptorSets(g.device, 2, writes, 0, nullptr);
    return true;
}

// DOOM-0042: seed set 3 with an all-paletted control table (usePBR=0 everywhere) and a
// 1x1 dummy image, so the shader's ctrl[] read + set-3 bind are valid for EVERY RT
// dispatch — including the -rtverify headless path (gated on g.rtEnabled, not the tier)
// and the first frame before EnsureHdMaterials runs in Ultra. Called once at atlas time;
// EnsureHdMaterials later frees this and rebuilds the real per-level set. No-op without an
// RT pipeline (g.hdSetLayout unset -> set 3 is never bound, so nothing to seed).
static void InitHdDefault()
{
    if (g.hdSetLayout == VK_NULL_HANDLE) return;
    const int N = RB_MaterialCount();
    std::vector<rb_matctrl_t> table(N);
    rb_build_ctrl_table(nullptr, 0, N, &ResolveDoomName, table.data(), nullptr);   // no rows: defaults
    FlagLiquidFlats(table.data(), N);     // DOOM-0661: Solid traced gets the liquid effects too
    FlagGlowMaterials(table.data(), N);   // DOOM-0659/0660: Solid shows the same glows
    g.hdGrungeIdx = -1;               // DOOM-0179: no grime on the default all-paletted set
    g.hdDirtIdx = -1;                   // DOOM-0181: no dirt-colour texture on the paletted set
    BuildHdSet({}, table.data(), N);   // empty srcs -> 1x1 dummy image; all paletted
}

// DOOM-0183 L1: flag the liquid flats (nukage/lava) by NAME on the per-level control table
// so the shader has a surface-true "is this liquid?" signal (§4.2), replacing DOOM-0181's
// crude albedo-green guess as the effect trigger. Name-derived, not CSV: the bit rides
// MatCtrl.flags even on a paletted flat (usePBR=0), so nukage/lava need no HD hero. The
// set is kLiquidFlats.
static void FlagLiquidFlats(rb_matctrl_t* table, int N)
{
    for (const auto& e : kLiquidFlats) {
        int id = FlatMaterialId(e.name, g.matNumWall, g.matNumFlat);
        if (id >= 0 && id < N) table[id].flags |= e.bit;
    }
    for (const char* name : surf::kUnpaintedFlats) {   // DOOM-0832
        const int id = FlatMaterialId(name, g.matNumWall, g.matNumFlat);
        if (id >= 0 && id < N) table[id].flags |= RB_FLAG_NO_FILTH;
    }
    for (const char* name : surf::kUnpaintedWalls) {   // a wall's unified id is its texnum
        char nm[9]; strncpy(nm, name, 8); nm[8] = '\0';
        const int id = R_CheckTextureNumForName(nm);
        if (id >= 0 && id < N) table[id].flags |= RB_FLAG_NO_FILTH;
    }
}

// DOOM-0659/0660: flag the materials whose glow shows by a rule of its own: walls whose
// whole face glows, and flats whose lines glow. Both control tables take it (Solid's
// all-paletted default and Ultra's), so the two tiers show the same glow. A wall's
// unified id is its texnum.
static void FlagGlowMaterials(rb_matctrl_t* table, int N)
{
    for (int id = 0; id < N && (size_t)id * 3 + 2 < g.matEmissive.size(); id++) {   // DOOM-0867
        const float* le = &g.matEmissive[(size_t)id * 3];
        if (le[0] + le[1] + le[2] > 0.0f &&
            !(table[id].flags & (RB_FLAG_LIQUID_NUKAGE | RB_FLAG_LIQUID_LAVA)))
            table[id].flags |= RB_FLAG_LAMP;
    }
    for (int t = 0; t < g.matNumWall && t < N; t++)
        if (RB_WallTexGlowsWhole(t)) table[t].flags |= RB_FLAG_GLOW_WHOLE;
    for (const char* name : kGlowLineFlats) {   // DOOM-0660
        const int id = FlatMaterialId(name, g.matNumWall, g.matNumFlat);
        if (id >= 0 && id < N) table[id].flags = (table[id].flags & ~RB_FLAG_LAMP) | RB_FLAG_GLOW_LINES;
    }
    for (const char* name : kSkinWalls) {       // DOOM-0851
        char nm[9]; strncpy(nm, name, 8); nm[8] = '\0';
        const int id = R_CheckTextureNumForName(nm);
        if (id >= 0 && id < N) table[id].flags |= RB_FLAG_SKIN;
    }
    for (const char* name : kSkinFlats) {
        const int id = FlatMaterialId(name, g.matNumWall, g.matNumFlat);
        if (id >= 0 && id < N) table[id].flags |= RB_FLAG_SKIN;
    }
}

// Where the HD assets are (DOOM-0410). The default used to be the launch directory, so
// starting the game from anywhere else rendered Ultra paletted with one easily missed
// line of warning. Now the executable's location decides. Runs once.
static void SetHdAssetExeDir()
{
    static bool done = false;
    if (done) return;
    done = true;
    if (char* base = SDL_GetBasePath()) { rb_asset_set_exe_dir(base); SDL_free(base); }
}

// DOOM-0810: reads ultra.hdpack once, in the background, so the system holds it in spare memory
// before a level or a tier switch asks for it. From a hard drive that first read stops the
// picture for a second or more; from memory it is a fraction of that. It keeps nothing and
// touches only its own statics, so it may outlive the renderer and be cut off at exit. It
// waits while a load runs, so the two do not pull the drive's head apart.
static std::atomic<bool> hdLoading{ false };
static void StartHdPackReadAhead()
{
    static bool started = false;
    static char path[RB_ASSET_PATH_MAX], buf[1 << 20];
    if (started) return;
    started = true;
    SetHdAssetExeDir();
    if (!rb_asset_path(path, sizeof(path), RB_HDPACK_NAME)) return;
    try {
        std::thread([] {
            FILE* f = fopen(path, "rb");
            if (!f) return;
            for (size_t at = 0; at < RB_HDPACK_MAX_FILE && fread(buf, 1, sizeof(buf), f) == sizeof(buf);
                 at += sizeof(buf))
                while (hdLoading)
                    std::this_thread::sleep_for(std::chrono::milliseconds(5));
            fclose(f);
        }).detach();
    } catch (const std::system_error&) {   // no thread to be had: the load reads it, as before
    }
}

// One pickup model whose .dmdl loaded; LoadHdMaterials keeps it only if its art survives.
struct HdLoadedModel { int sprite; int id; rb_model_t model; std::string name; };

// Every models.csv row may load a file, so a runaway list stops here (DOOM-0840).
static constexpr size_t kMaxHdModels = 1024;

// Step 2b of LoadHdMaterials, DOOM-0539: pickup models. Each models.csv row loads its
// .dmdl and takes the control row of its sprite's first lump, which is the id its triangles carry. Sprites the WAD lacks
// are the other game's and are skipped; a bad .dmdl leaves its sprite a billboard (INV-4).
// DOOM-0626: so are sprites this level cannot show, so unused models cost no memory.
// Each model's sprite gains a control row (rows, rowForId, table) and is marked in
// isModel, which the traffic and budget steps after it read.
static void LoadHdModelRows(int N, std::vector<rb_matrow_t>& rows, std::vector<int>& rowForId,
                            std::vector<rb_matctrl_t>& table, std::vector<char>& isModel,
                            std::vector<HdLoadedModel>& models)
{
    RB_ClearSpriteModels();
    RB_MarkLevelSprites();
    char modelCsv[RB_ASSET_PATH_MAX];
    FILE* mf = rb_asset_path(modelCsv, sizeof(modelCsv), "models.csv") ? fopen(modelCsv, "r") : nullptr;
    if (mf) {
        char line[256];
        int  got;
        while ((got = rb_read_csv_line(mf, line, sizeof(line))) != 0) {
            char spr[5], file[192], full[RB_ASSET_PATH_MAX];
            int       bubbles;
            const int rc = got < 0 ? -1 : RB_ModelCsvLine(line, spr, file, sizeof(file), &bubbles);
            if (rc < 0) printf("DOOM-0539: %s: malformed row - skipped.\n", modelCsv);
            if (rc != 1) continue;
            int sprite;
            const int lump = RB_SpriteFirstLump(spr, &sprite);
            const int id   = g.matNumWall + g.matNumFlat + lump;
            if (lump < 0 || id >= N || !RB_LevelShowsSprite(sprite)) continue;
            rb_model_t model = {};
            FILE* df = rb_asset_path(full, sizeof(full), file) ? fopen(full, "rb") : nullptr;
            const bool ok = df && RB_ModelRead(df, &model);
            if (df) fclose(df);
            if (!ok) { printf("DOOM-0539: %s: refused - %s stays a sprite.\n", file, spr); continue; }
            if (models.size() >= kMaxHdModels) {
                printf("DOOM-0840: %s: over %d models - the rest are not loaded.\n", modelCsv, (int)kMaxHdModels);
                RB_ModelFree(&model);
                break;
            }
            if (!isModel[id]) {     // a sprite's later rows are variants on the same maps (DOOM-0641)
                rb_matrow_t row = {};
                std::strcpy(row.name, spr);
                rows.push_back(row);
                rowForId[id]        = (int)rows.size() - 1;
                isModel[id]         = 1;
                table[id].usePBR    = 1u;
                // De-tiling would scramble an atlas. A sprite's first row decides its bubbles.
                // Its far sprite still glows (DOOM-0867).
                table[id].flags     = RB_FLAG_NO_DETILE | (table[id].flags & RB_FLAG_LAMP)
                                    | (bubbles ? RB_FLAG_BUBBLES : 0u);
            }
            models.push_back({ sprite, id, model, spr });
        }
        fclose(mf);
    }
}

// DOOM-0632: open the pack, validated whole before any entry is used. Absent or refused,
// pack.f stays null and every picture loads from its PNG, as before there was a pack.
static void OpenHdPack(HdPackFile& pack)
{
    char pp[RB_ASSET_PATH_MAX];
    pack.f = rb_asset_path(pp, sizeof(pp), RB_HDPACK_NAME) ? fopen(pp, "rb") : nullptr;
    if (!pack.f)
        printf("DOOM-0632: no %s - HD art loads from PNGs.\n", RB_HDPACK_NAME);
    else if (RB_HdPackOpen(pack.f, &pack.index))
        printf("DOOM-0632: %s holds %u picture(s).\n", RB_HDPACK_NAME, pack.index.entryCount);
    else {
        printf("DOOM-0632: %s refused - HD art loads from PNGs.\n", RB_HDPACK_NAME);
        fclose(pack.f);
        pack.f = nullptr;
    }
#ifdef DOOM_DEV
    pack.failRead = M_CheckParm("-hdpackfail") != 0;   // exercise the retry on demand
#endif
}

// materials.csv's rows, in file order. Absent, or a path that does not fit, leaves none.
static void LoadHdRows(std::vector<rb_matrow_t>& rows)
{
    char csvPath[RB_ASSET_PATH_MAX];
    const bool csvPathFits = rb_asset_path(csvPath, sizeof(csvPath), "materials.csv");
    if (!csvPathFits) {
        // DOOM-0669: said apart from "no materials.csv", which would send the user
        // looking for a file that is there.
        printf("DOOM-0042: the HD asset path (%s) is too long - Ultra uses paletted art.\n",
               rb_asset_root());
    } else if (FILE* f = fopen(csvPath, "r")) {
        char line[1024]; int lineno = 0, got;
        while ((got = rb_read_csv_line(f, line, sizeof(line))) != 0) {
            lineno++;
            rb_matrow_t r;
            int rc = got < 0 ? -1 : rb_parse_material_line(line, &r);
            if (rc == 1) rows.push_back(r);
            else if (rc == -1) printf("DOOM-0042: %s:%d malformed row - skipped.\n", csvPath, lineno);
        }
        fclose(f);
    } else {
        // Name the cause, not just the missing path. This fallback is silent in every
        // way that matters -- Ultra still renders, just with the 1997 art -- and a
        // screenshot of it looks like a lighting regression rather than a missing
        // asset dir. An unset DOOMASSETDIR has already invalidated a measurement set
        // once, so the message says which knob to turn.
        printf("DOOM-0042: no %s - Ultra uses paletted art. "
               "(Set DOOMASSETDIR to the HD asset directory to load it.)\n", csvPath);
    }
}

// The same rows, read once: the file cannot change mid-run. Needs SetHdAssetExeDir first.
static const std::vector<rb_matrow_t>& HdRows()
{
    static std::vector<rb_matrow_t> rows;
    static bool read = false;
    if (!read) LoadHdRows(rows);
    read = true;
    return rows;
}

// DOOM-0851: tells the mesh builder which of Ultra's walls carry their picture round a bend.
static void SetFlowWalls()
{
    std::vector<int> flow;
    if (rendermode == TIER_RT3D)
        for (rb_matrow_t r : HdRows())
            if (r.flags & RB_FLAG_FLOW) flow.push_back(R_CheckTextureNumForName(r.name));
    RB_SetFlowWalls(flow.data(), (int)flow.size());
}

// Per unified id over the level mesh: the world area it covers, and whether any triangle
// names it (a zero-height face has no area but still counts).
static void SumLevelTraffic(int N, std::vector<float>& traffic, std::vector<char>& used)
{
    const rb_vertex_t* v = g.levelMesh->verts;
    int ntri = g.levelMesh->numverts / 3;
    for (int t = 0; t < ntri; t++) {
        const rb_vertex_t* tri = &v[t * 3];
        const float area = TriArea(&tri[0].x, &tri[1].x, &tri[2].x);
        const int id = LevelMatId(tri);
        if (id >= 0 && id < N) { traffic[id] += area; used[id] = 1; }
    }
}

// DOOM-0854: the mesh names a switch's one face and an animation's one frame. Mark the rest of
// each set the level shows, so their art is loaded before the game swaps it in.
static void MarkSwappedArt(int N, std::vector<float>& traffic, std::vector<char>& used)
{
    for (int i = 0; i < numswitches; i++)
        rb_mark_swaps(used.data(), traffic.data(), N, &switchlist[i * 2], 2);
    int istexture, first;
    for (int i = 0, frames; (frames = P_AnimCycle(i, &istexture, &first)) > 0; i++) {
        std::vector<int> ids(frames);
        for (int k = 0; k < frames; k++)
            ids[k] = (istexture ? 0 : g.matNumWall) + first + k;
        rb_mark_swaps(used.data(), traffic.data(), N, ids.data(), frames);
    }
}

// Decode one PNG, no larger than kHdMaxEdge a side. False, with a log line, when it is over
// the source limit, will not decode, or cannot be shrunk; `what` names it in the log.
static bool DecodeHdImage(const char* path, const char* what, rb_image_t* img)
{
    // The planning pass already refused oversized maps; this re-check guards a file
    // replaced since then, because the limit exists to bound the decode itself. One
    // open sizes and decodes it, so no swap can slip between the two (DOOM-0669).
    int iw = 0, ih = 0;
    const int rc = rb_image_load_capped(path, kHdSourceMaxEdge, img, &iw, &ih);
    if (rc == RB_IMG_TOO_BIG) {
        printf("DOOM-0042: %s: %s is %dx%d, over the %d px source limit - skipped.\n",
               what, path, iw, ih, kHdSourceMaxEdge);
        return false;
    }
    if (rc != RB_IMG_OK) {
        printf("DOOM-0042: %s: %s would not decode - skipped.\n", what, path);
        return false;
    }
    const int w0 = img->w, h0 = img->h;
    const int ds = rb_image_downscale_max(img, kHdMaxEdge);
    if (ds == RB_DS_OOM) {
        printf("DOOM-0042: %s: %dx%d over the %d px clamp and no memory to shrink it - skipped.\n",
               what, w0, h0, kHdMaxEdge);
        rb_image_free(img);
        return false;
    }
    if (ds == RB_DS_DONE)
        printf("DOOM-0042: %s: downscaled %dx%d -> %dx%d.\n", what, w0, h0, img->w, img->h);
    return true;
}

// Load the current map's HD material sets and rebuild the HD descriptor set. Any
// per-material failure leaves that material paletted; a missing materials.csv leaves
// everything paletted. Each picture comes from ultra.hdpack where usePack allows and the
// pack has it, else from its PNG (DOOM-0632). Returns false only with usePack, when a
// packed level would not read: no set exists then, and the caller loads again without the
// pack. Otherwise it ends with a valid g.hdSet.
static bool LoadHdMaterials(bool usePack)
{
    const int N = RB_MaterialCount();

    // 0. Where the assets are, and the log says which root was used and why.
    SetHdAssetExeDir();
    {
        const char* env = getenv("DOOMASSETDIR");
        printf("DOOM-0042: HD asset root %s (%s).\n", rb_asset_root(),
               (env && *env) ? "DOOMASSETDIR"
               : rb_asset_exe_root[0] ? "beside the executable" : "launch directory");
    }

    HdPackFile pack;
    if (usePack)
        OpenHdPack(pack);
    // The pack's entry for a picture when the loader may use it (spec § 4.4 Probe), else
    // null and the picture takes its PNG. An entry whose PNG is present with another length
    // or date is stale: the edited PNG wins (INV-4).
    int stale = 0, needBc = 0;
    auto packEntry = [&](const char* rel, const char* full, bool srgb) -> const rb_hdpack_entry_t* {
        const rb_hdpack_entry_t* e = pack.f ? RB_HdPackFind(&pack.index, rel) : nullptr;
        if (!e) return nullptr;
        struct stat st;
        const bool     png   = stat(full, &st) == 0;
        const uint64_t bytes = png ? (uint64_t)st.st_size : 0;
        const int64_t  mtime = png ? (int64_t)st.st_mtime : 0;
        if (png && (bytes != e->srcBytes || mtime != e->srcMtime)) stale++;
        if (RB_HdPackFormatBlock(e->format) && !g.bcSupported) needBc++;
        return RB_HdPackUsable(&pack.index, e, srgb, g.bcSupported, RB_HDPACK_CODECS,
                               png, bytes, mtime) ? e : nullptr;
    };

    // 1. Load the sidecar (absent => all paletted; not an error).
    std::vector<rb_matrow_t> rows = HdRows();

    // 2. Resolve names -> unified ids into the control table.
    std::vector<rb_matctrl_t> table(N);
    int dups = 0;
    rb_build_ctrl_table(rows.data(), (int)rows.size(), N, &ResolveDoomName, table.data(), &dups);
    if (dups) printf("DOOM-0042: %d duplicate doom_name row(s) - last wins.\n", dups);
    FlagLiquidFlats(table.data(), N);   // DOOM-0183 L1: name-derived liquid bit (nukage/lava)
    FlagGlowMaterials(table.data(), N);

    // last-wins row per id (matches rb_build_ctrl_table's overwrite policy).
    // A row naming nothing in this WAD is the likeliest mistake in a hand-edited CSV and
    // used to vanish (DOOM-0410). Counted with a sample rather than one line each: the
    // sidecar is shared across IWADs, so the other game's names are expected here.
    std::vector<int> rowForId(N, -1);
    int unresolved = 0; std::string sample;
    for (int ri = 0; ri < (int)rows.size(); ri++) {
        int ids[RB_MAX_NAME_IDS];
        int nid = ResolveDoomName(rows[ri].name, ids, RB_MAX_NAME_IDS);
        if (nid == 0 && unresolved++ < 5) { sample += ' '; sample += rows[ri].name; }
        for (int k = 0; k < nid; k++) if (ids[k] >= 0 && ids[k] < N) rowForId[ids[k]] = ri;
    }
    if (unresolved)
        printf("DOOM-0042: %d sidecar row(s) name no wall texture or flat in this WAD -"
               " ignored:%s%s\n", unresolved, sample.c_str(), unresolved > 5 ? " ..." : "");

    // 2b. Pickup models (DOOM-0539): extra rows, and isModel, for the steps below.
    std::vector<HdLoadedModel> models;
    std::vector<char> isModel(N, 0);
    LoadHdModelRows(N, rows, rowForId, table, isModel, models);

    // 3. Traffic (world surface area per unified id) from the level mesh.
    std::vector<float> traffic(N, 0.0f);
    std::vector<char>  used(N, 0);      // named by the level mesh at any size, zero-height included
    const bool haveMesh = g.levelMesh && g.levelMesh->verts;
    if (haveMesh) {
        SumLevelTraffic(N, traffic, used);
        MarkSwappedArt(N, traffic, used);
        // Load only what this level shows; a model's atlas is on no wall, so it is exempt.
        int unused = rb_drop_unused(table.data(), N, used.data(), isModel.data());
        if (unused)
            printf("DOOM-0606: %d HD material(s) not on this level - not loaded.\n", unused);
    }

    // 4. Probe each HD material's v1 maps from their FILE HEADERS -- existence and the
    //    post-clamp size, no decode. The budget runs on these, so only what it keeps is
    //    ever decoded and peak host RAM is bounded by the budget (DOOM-0410; before, every
    //    sidecar row was decoded first). Missing ALBEDO -> that material is paletted; a
    //    missing non-albedo map -> that slot stays default.
    struct Planned { int id; int k; bool srgb; std::string path; const rb_hdpack_entry_t* packed; };
    std::vector<Planned> planned;
    std::vector<float> estMB(N, 0.0f);
    std::vector<int>   isHero(N, 0);
    auto mbOf = [](int w, int h) {
        int fw, fh; rb_image_fit_max(w, h, kHdMaxEdge, &fw, &fh);
        return HdRgbaMB(fw, fh);
    };

    for (int id = 0; id < N; id++) {
        if (!table[id].usePBR || rowForId[id] < 0) continue;
        const rb_matrow_t& r = rows[rowForId[id]];
        isHero[id] = r.is_hero;

        std::vector<Planned> mine;
        bool albedoOk = false;
        for (const HdMapSpec& ms : kHdMaps) {
            char rel[192]; const char* relPath = nullptr;
            if (r.is_hero) {
                if (r.maps[ms.k][0] == '\0') continue;      // empty hero cell = no map (default)
                relPath = r.maps[ms.k];
            } else {
                snprintf(rel, sizeof(rel), isModel[id] ? "models/%s_%s.png" : "derived/%s_%s.png",
                         r.name, ms.suffix);
                relPath = rel;
            }
            char full[RB_ASSET_PATH_MAX];
            int w = 0, h = 0;
            if (!rb_asset_path(full, sizeof(full), relPath)) {
                printf("DOOM-0042: %s: %s map path too long - skipped.\n", r.name, ms.suffix);
                continue;
            }
            const rb_hdpack_entry_t* pe = packEntry(relPath, full, ms.srgb);
            if (!pe && !rb_image_info(full, &w, &h)) {
                if (ms.k != RB_ALB && !isModel[id])   // a model bakes only the maps it needs
                    printf("DOOM-0042: %s: no %s map (%s) - default.\n", r.name, ms.suffix, full);
                continue;
            }
            // Refused here, before the budget counts it: a map the decode would skip
            // must not crowd valid materials out of kHdBudgetMB.
            if (w > kHdSourceMaxEdge || h > kHdSourceMaxEdge) {
                printf("DOOM-0042: %s: %s is %dx%d, over the %d px source limit - skipped.\n",
                       r.name, full, w, h, kHdSourceMaxEdge);
                continue;
            }
            if (ms.k == RB_ALB) albedoOk = true;
            estMB[id] += pe ? HdPackMB(pe) : mbOf(w, h);   // a packed picture's exact bytes
            mine.push_back({ id, ms.k, ms.srgb, full, pe });
        }
        if (!albedoOk) {
            table[id].usePBR = 0;
            estMB[id] = 0.0f;
            printf("DOOM-0042: %s: no usable albedo - paletted.\n", r.name);
            continue;
        }
        for (Planned& pm : mine) planned.push_back(pm);
    }

    // 4b. The two global overlays (grime, dirt) are loaded after the materials and used to sit
    // outside the budget and the reported total (DOOM-0410). Probe them now and reserve
    // their share, so the ceiling covers everything uploaded.
    struct Overlay { const char* rel; const char* tag; bool srgb; bool present; float mb;
                     const rb_hdpack_entry_t* packed; int* slotOut; };   // slotOut: where its image slot goes
    Overlay overlays[2] = {
        { "overlays/grunge.png", "DOOM-0179: grime overlay", false, false, 0.0f, nullptr, &g.hdGrungeIdx },
        { "overlays/dirt.png",   "DOOM-0181: dirt overlay",  true,  false, 0.0f, nullptr, &g.hdDirtIdx },
    };
    float overlayMB = 0.0f;
    for (Overlay& o : overlays) {
        char op[RB_ASSET_PATH_MAX]; int w = 0, h = 0;
        if (!rb_asset_path(op, sizeof(op), o.rel)) continue;
        o.packed = packEntry(o.rel, op, o.srgb);
        if (o.packed || (rb_image_info(op, &w, &h)
                         && w <= kHdSourceMaxEdge && h <= kHdSourceMaxEdge)) {
            o.present = true; o.mb = o.packed ? HdPackMB(o.packed) : mbOf(w, h); overlayMB += o.mb;
        }
    }
    if (stale)
        printf("DOOM-0632: %d picture(s) changed since %s was baked - those load from PNGs.\n",
               stale, RB_HDPACK_NAME);
    // Spec § 3: a card without block compression is logged, not silent.
    if (needBc)
        printf("DOOM-0632: this GPU cannot sample block-compressed textures - %d packed "
               "picture(s) load from PNGs, or paletted art where there is no PNG.\n", needBc);

    // 5. Budget: drop lowest-traffic over the ceiling; returns kept ids in upload order.
    int wanted = 0;
    for (int id = 0; id < N; id++) if (table[id].usePBR) wanted++;
    std::vector<int> order(N, -1); int nLoaded = 0;
    const float ceilingMB = kHdBudgetMB - overlayMB;
    rb_apply_budget(table.data(), N, traffic.data(), estMB.data(), isHero.data(),
                    ceilingMB, order.data(), &nLoaded);
    if (nLoaded < wanted)   // rb_apply_budget flips these to paletted silently (DOOM-0410)
        printf("DOOM-0042: %d material(s) dropped to paletted (over the %.0f MB the overlays "
               "leave of the %.0f MB budget).\n", wanted - nLoaded, ceilingMB, kHdBudgetMB);

    // 6. Decode ONLY what the budget kept, in descending-traffic order, and assign map
    //    slots. Cap the total image count at the bindless-array bound: if a material's
    //    maps won't fit, drop the whole material to paletted (never a partial upload).
    //    Every downscale is logged with both sizes -- "no silent truncation" -- and one
    //    that could not allocate drops the map rather than uploading it oversized.
    const int maxImages = g.hdMaxImages;
    std::vector<rb_image_t> decoded;            // freed after BuildHdSet copies them
    std::vector<HdSrc> srcs;
    float usedMB = 0.0f;
    int   capDropped = 0;
    auto srcMB = [&](const HdSrc& s) { return s.packed ? HdPackMB(s.packed) : HdRgbaMB(s.w, s.h); };
    for (int oi = 0; oi < nLoaded; oi++) {
        int id = order[oi];
        const char* nm = rows[rowForId[id]].name;
        int cnt = 0;
        for (Planned& pm : planned) if (pm.id == id) cnt++;
        if ((int)srcs.size() + cnt > maxImages) {
            table[id].usePBR = 0;               // no room in the array -> paletted
            capDropped++;
            continue;
        }
        const size_t firstSrc = srcs.size(), firstDec = decoded.size();
        bool albedoOk = true;
        for (Planned& pm : planned) {
            if (pm.id != id) continue;
            if (pm.packed) {                    // no decode: BuildHdSet reads its levels
                table[id].maps[pm.k] = (int)srcs.size();
                srcs.push_back({ nullptr, pm.packed->width, pm.packed->height, pm.srgb, pm.packed });
                continue;
            }
            char what[64]; snprintf(what, sizeof(what), "%s map[%d]", nm, pm.k);
            rb_image_t img;
            if (!DecodeHdImage(pm.path.c_str(), what, &img)) {
                if (pm.k == RB_ALB) albedoOk = false;
                continue;
            }
            table[id].maps[pm.k] = (int)srcs.size();
            decoded.push_back(img);
            srcs.push_back({ img.pixels, img.w, img.h, pm.srgb });
        }
        if (!albedoOk) {                        // header lied or OOM: undo this material
            for (size_t i = firstDec; i < decoded.size(); i++) rb_image_free(&decoded[i]);
            decoded.resize(firstDec); srcs.resize(firstSrc);
            for (int m = 0; m < RB_MAP_COUNT; m++) table[id].maps[m] = -1;
            table[id].usePBR = 0;
            printf("DOOM-0042: %s: no usable albedo - paletted.\n", nm);
            continue;
        }
        for (size_t i = firstSrc; i < srcs.size(); i++) {
            usedMB += srcMB(srcs[i]);
            printf("DOOM-0042: id %d %dx%d  (%.1f MB)\n", id, srcs[i].w, srcs[i].h, usedMB);
        }
    }
    if (capDropped)
        printf("DOOM-0042: %d material(s) dropped to paletted (> %d-image bindless cap).\n",
               capDropped, maxImages);

    // 6b. DOOM-0179 / DOOM-0181: the two global overlays, one extra bindless image each -- a
    // single map (not per-material) the shader samples by WORLD position, grime to break
    // the base tiling and dirt for the filth-stain colour. Loaded only when at least one
    // HD material exists (nothing else samples them); their slots ride to the trace in
    // pc.misc5.x / .z. A missing or undecodable file just leaves that overlay off (-1).
    g.hdGrungeIdx = -1;
    g.hdDirtIdx   = -1;
    for (Overlay& o : overlays) {
        char op[RB_ASSET_PATH_MAX];
        if (srcs.empty() || (int)srcs.size() >= maxImages) break;   // no HD, or no room
        if (!o.present || !rb_asset_path(op, sizeof(op), o.rel)) {
            printf("%s: no %s - off.\n", o.tag, o.rel);
            continue;
        }
        const int slot = (int)srcs.size();
        if (o.packed)
            srcs.push_back({ nullptr, o.packed->width, o.packed->height, o.srgb, o.packed });
        else {
            rb_image_t img;
            if (!DecodeHdImage(op, o.tag, &img)) continue;
            decoded.push_back(img);
            srcs.push_back({ img.pixels, img.w, img.h, o.srgb });   // grime UNORM, dirt sRGB
        }
        *o.slotOut = slot;
        usedMB += srcMB(srcs.back());
        printf("%s id %d  %dx%d.\n", o.tag, slot, srcs.back().w, srcs.back().h);
    }

    // 7. Build the set (uploads images + SSBO), then free every decoded image (kept
    //    ones were copied to staging; dropped ones were never uploaded).
    //    DOOM-0257: if the video memory for it is refused, drop every material to
    //    paletted and build the set that always fits, which is what "always ends
    //    with a valid g.hdSet" above promises. The liquid flags stay: they ride the
    //    table whether or not a material has HD art.
    {
        bool injectFail = false;
#ifdef DOOM_DEV
        injectFail = M_CheckParm("-hdallocfail") != 0;   // exercise the fallback on demand
#endif
        if (!BuildHdSet(srcs, table.data(), N, true, injectFail, &pack))
        {
            if (pack.readFailed)
            {
                printf("DOOM-0632: %s would not read - loading the HD art again from PNGs.\n",
                       RB_HDPACK_NAME);
                for (rb_image_t& img : decoded) rb_image_free(&img);
                for (HdLoadedModel& lm : models) RB_ModelFree(&lm.model);
                return false;
            }
            printf("DOOM-0042: not enough video memory for the HD set (%.1f MB) - "
                   "Ultra uses paletted art.\n", usedMB);
            for (int id = 0; id < N; id++) {
                for (int m = 0; m < RB_MAP_COUNT; m++) table[id].maps[m] = -1;
                table[id].usePBR = 0u;
            }
            g.hdGrungeIdx = -1;
            g.hdDirtIdx   = -1;
            srcs.clear();
            usedMB = 0.0f;
            BuildHdSet(srcs, table.data(), N);
        }
    }
    for (rb_image_t& img : decoded) rb_image_free(&img);

    // 7b. DOOM-0539: only now is it known which models kept their albedo through the budget, the
    // image cap and the video memory. The rest draw as their sprites.
    for (HdLoadedModel& lm : models) {
        if (!table[lm.id].usePBR || table[lm.id].maps[RB_ALB] < 0) RB_ModelFree(&lm.model);
        else if (!RB_AddSpriteModel(lm.sprite, &lm.model))
            printf("DOOM-0641: %s has more models than a sprite can hold - one ignored.\n",
                   lm.name.c_str());
    }

    int nHd = 0;                                // after cap and decode drops, not the budget's count
    for (int id = 0; id < N; id++) if (table[id].usePBR) nHd++;
    const int nPacked = (int)std::count_if(srcs.begin(), srcs.end(),
                                           [](const HdSrc& s) { return s.packed != nullptr; });
    printf("DOOM-0042: HD load done - %d material(s), %d image(s) (%d packed, %d from PNGs), "
           "%.1f MB.\n", nHd, (int)srcs.size(), nPacked, (int)srcs.size() - nPacked, usedMB);
    return true;
}

// Per-level (Ultra only): build the level's HD set. Idempotent (guarded by g.hdBuilt).
// Nothing to build on the title screen: with no level it loaded every picture there is,
// and the first level threw them away (DOOM-0842).
// Always ends with a valid g.hdSet: a pack that will not read is dropped and the load
// repeated from PNGs (DOOM-0632 § 4.4).
static void EnsureHdMaterials()
{
    if (rendermode != TIER_RT3D || g.hdBuilt || !g.levelMesh || !g.atlasReady) return;
    hdLoading = true;
    if (!LoadHdMaterials(true))
        LoadHdMaterials(false);
    hdLoading = false;
    g.hdBuilt = g.hdLoaded = true;
}

} // namespace

// The globals rb_vulkan.h declares for the C side. Outside the anonymous namespace, where
// that header's declaration checks each one.
// DOOM-0650: the light lab's LAB_* bits.
int rb_lightlab = 0;

// Path-tracer debug view (DOOM-0009), cycled by the `~` key:
// 0 = off (normal raster/overlay present), 1 = ray-traced intersection/normal
// visualization, 2 = white-furnace energy check, 3 = textured/sector-lit surface
// (build step 3a), 4 = NEE direct lighting with ray-traced shadows (build step
// 3c). Only acts when the GPU has RT and a TLAS exists (in-level); harmless
// otherwise.
// DOOM-0116: persisted via m_misc.c ("rt_view"); defaults to 6 (denoised SVGF) so
// Ultra shows the path-traced view on first run. Loaded value clamped in RB_Init.
int rb_rtdebug = 6;

// DOOM-0135: "Debug Views" menu toggle. When 0 (default) the `~` key is a plain
// ray-tracing on/off switch (rb_rtdebug 6<->0); when 1 it cycles the full set of
// path-tracer diagnostic views (1-4) as before. Persisted via m_misc.c
// ("rt_debug_views").
int rb_rtdebug_menu = 0;

// The traced view's render resolution as a percent of the display; see rb_upscaler.
int rb_renderscale = 50;   // DOOM-0090: TAAU @ 50% default

// Debug wireframe toggle: 0 = normal fill, non-zero = draw the world (and
// sprites) as wireframe over a filled sky backdrop. Flipped from i_video.c's
// gamepad poll (PS4 Share button). C linkage so the C input layer can extern it.
// No effect in Classic (no Vulkan path) or when the GPU lacks fillModeNonSolid.
// Rasterised view only: the ray-traced view skips the raster world pass this
// pipeline swaps into, so the toggle does nothing there.
int rb_wireframe = 0;

// Player flashlight / headlamp (DOOM-0044). Toggled by the player (keyboard F or
// D-pad up, edge-detected in i_video.c) and persisted by m_misc.c. A spotlight aimed
// along the view: the traced view casts its shadows with rays (pathtrace.comp, gated on
// misc2.w), the rasterised view with a shadow map (mesh.frag). 0 = off, 1 = on. No effect in
// Classic. C linkage for the C input/config layers.
int rb_flashlight = 0;

// Temporal upscaler settings (DOOM-0009 build step 6-d), set from the Options menu
// and persisted by m_misc.c. rb_upscaler: 0 = Off (present rtImage at full display
// resolution, as before), 1 = TAAU (custom temporal upscaler; FSR 2 / FSR 3.1 are
// later phases on the same contract). rb_renderscale: the path tracer's render
// resolution as a percent of the display (100/75/67/50); only takes effect with an
// upscaler active and on the mode-6 denoised path. C linkage for the C menu/config.
int rb_upscaler = 1;   // DOOM-0090: TAAU @ 50% default
// The Brightness and Sharpness sliders; rb_exposure.h and rb_sharpness.h hold their ranges.
int rb_exposure = 10; int rb_sharpness = 0;

// DOOM-0596: the Render Scale row's Dynamic choice (config key render_scale_dynamic).
// On, the scale follows the measured GPU time (DrsStep) and rb_renderscale is not read.
int rb_drs = 1;

// DOOM-0277: the Traced Frame Pacing row (config key rt_pace). On, the traced view
// shows every frame for the same number of refreshes (frame_pace.h).
int rt_pace = 1;

// DOOM-0170 L2b — SSAO (contact/ambient shadows) on/off, persisted as "ssao". Per §6 each
// screen-space effect gets its own gate so a misbehaving pass can be switched off in isolation.
// 1 = on (default). Gates both the half-res SSAO pass and the composite's AO×ambient multiply.
int rb_ssao = 1;

// DOOM-0090: per-pass GPU profiler toggle (the `\` key; persisted as rt_profile).
// When on, each pass's GPU cost and the CPU frame cost are timestamped and printed to
// the terminal once a second, in the rasterised and the traced view alike. Off by default.
int rb_profile = 0;

// DOOM-0181: de-tile quality dial (the `]` key; persisted as rt_detile). 0 = off, 1 = 2-tap,
// 2 = 4-tap. Drives pc.misc5.y in the traced view and mesh.frag's hd.y in the rasterised
// one. Only HD materials are de-tiled, so it does nothing until they are loaded.
int rb_detile = 2;

// DOOM-0273: derived surface detail (normal, height, roughness from each texture's own
// pixels) in Solid and Ultra, both views (persisted as surface_detail). 1 = on, 0 = off,
// and off renders every frame as before the feature. Rides pc.misc7.x and
// SceneUbo.flags.x, both 0 also when the maps were not made (SurfaceDetailLane).
int rb_surface_detail = 1;

// DOOM-0103: specular highlights in Solid and Ultra, both views (persisted as specular).
// 1 = on, 0 = off, and off renders every frame as before the feature. Rides pc.misc7.y
// and SceneUbo.flags.y, the lanes DOOM-0273 reserved for it.
int rb_specular = 1;

// DOOM-0187: filth (dirt-stain) master toggle (the `[` key; persisted as rt_filth). 1 = on
// (shipped look), 0 = off. Drives pc.misc5.w on the Ultra RT path; gates applyGrime on ALL
// non-sprite world surfaces (not HD-gated, unlike de-tile). Lets the stain cost be A/B'd live
// and stands as a perf/quality option. Default on; RT-only (no effect in Classic/Solid).
int rb_filth = 1;

// DOOM-0183: wet-liquid toggle (the `'` key; persisted as rt_wet). 1 = on (shipped look),
// 0 = off. Drives pc.misc6.y in the traced views and SceneUbo's misc.z in the rasterised ones
// (DOOM-0538); gates ONLY the shader-side, view/time layers — the wet highlight (§4.4), the
// nukage ripples (§4.5), and the goo-puddle wet (§4.6). It does NOT gate the glow/cast-light:
// that Le is CPU-built into g.matEmissive + the NEE emitter set + the GI bake, is permanent,
// and delivers DOOM-0083 (§5). Default on; no effect in Classic.
int rb_wet = 1;

// DOOM-0011: volumetric-fog strength dial (the `;` key; persisted as rt_fog). 0 = off,
// 1 = Low, 2 = Med, 3 = High. Drives pc.misc6.z on the RT path (modes 4/6, either tier);
// 0 skips the whole air-march (byte-identical to fog-off, INV-8). Default 2 ("Med"), the
// user's pick 2026-09-25 (spec Q10); m_misc.c's rt_fog row matches it.
int rb_fog = 2;

// DOOM-0331 L1: the bloom strength dials, one a view (menu row only, no debug key -- see
// the spec's §9). 0 = Off, 1 = Low, 2 = Medium, 3 = High. The rasterised view's is persisted
// as rt_bloom, the traced view's as rt_bloom_traced: at Medium the traced halo hides a
// bright lamp's own slats (DOOM-0861). Their m_misc.c rows hold the same defaults, tagged
// for -shotverify. Every read that indexes with one clamps it first (BloomPresetFor here).
int rb_bloom = 2;
int rb_bloom_rt = 1;

#ifdef DOOM_DEV
// DOOM-0294 developer screenshot request, counted in presents. The Developer menu's
// "Capture Screenshot" row and the F12 key set it; each present counts it down and
// the frame it reaches zero is the one captured. The delay is the point: it gives
// the menu time to close, so the shot is of the game rather than of the menu that
// asked for it.
int rb_devshot = 0;
#endif

extern "C" void RB_Vulkan_TierChanged(void)
{
    // Ultra builds its HD set with the level, or at the next Present (EnsureHdMaterials),
    // so entering it needs nothing here. Leaving it must not keep the set: pathtrace.comp
    // samples it in Solid's traced view too. InitHdDefault rebuilds the default
    // set, and BuildHdSet frees Ultra's first (after a device wait-idle).
    if (g.device == VK_NULL_HANDLE) return;
    // Asked of hdLoaded: a level built since the last Present has cleared hdBuilt.
    if (rendermode != TIER_RT3D && g.hdLoaded)
    {
        InitHdDefault();
        g.hdBuilt = g.hdLoaded = false;
    }
    // DOOM-0541: only Ultra's walls have real depth, so the level's mesh differs by tier.
    // DOOM-0842: with HD art so does the bounce light, which Ultra bakes from its lamp
    // models. Not cheap: with either, every tier change waits for the device to go idle
    // and rebuilds the whole level (mesh, acceleration structures, bakes).
    if (g.levelMesh && (RB_WallReliefLoaded() || RB_Vulkan_HdArtFound()))
        RB_Vulkan_BuildLevel();
}

// DOOM-0283: whether Ultra will find its HD art, so the menu and the level-start
// message can say when it will not. Downloads carry the art since DOOM-0498, so this
// is a moved or incomplete install. Checked once: the root cannot change mid-run.
extern "C" int RB_Vulkan_HdArtFound(void)
{
    static int found = -1;
    if (found < 0) {
        SetHdAssetExeDir();
        char csvPath[RB_ASSET_PATH_MAX];
        FILE* f = rb_asset_path(csvPath, sizeof(csvPath), "materials.csv")
                ? fopen(csvPath, "r") : nullptr;
        found = f != nullptr;
        if (f) fclose(f);
    }
    return found;
}

// Set when RB_Vulkan_Init found no device that can present and run 3D, so the menu
// stops offering a tier the probe judged without a window.
static bool vkInitFailed = false;

extern "C" int RB_Vulkan_Available(int want_rt)
{
    if (vkInitFailed)
        return 0;
    int tier = RB_VulkanProbe();
    if (want_rt)
        return tier == TIER_RT3D;
    return tier == TIER_RT3D || tier == TIER_RASTER3D;
}

// Returns 0, with Vulkan torn down, when no device can present and run the 3D
// renderer; the caller then starts Classic.
extern "C" int RB_Vulkan_Init(void)
{
    // Recreate the SDL window as a Vulkan window (tears down the 2D renderer).
    I_ShutdownGraphicsForVulkan();

    CreateInstance();

    if (!SDL_Vulkan_CreateSurface((SDL_Window*)I_GetWindow(), g.instance, &g.surface))
        I_Error("R_Vulkan: SDL_Vulkan_CreateSurface: %s", SDL_GetError());

    if (!PickPhysicalAndDevice())
    {
        RB_Vulkan_Shutdown();
        vkInitFailed = true;
        printf("RB_Vulkan_Init: no device can run the 3D renderer - falling back to Classic.\n");
        return 0;
    }
    StartHdPackReadAhead();
    LoadRtEntryPoints();   // resolve the AS entry points + scratch align (RT only)
    while (!SurfaceHasArea())   // DOOM-0841: minimised while starting; wait, as the resize path does
    {
        SDL_PumpEvents();
        if (SDL_HasEvent(SDL_QUIT))
            I_Quit();
        SDL_Delay(10);
    }
    CreateSwapchain();
    CreateImageViews();
    CreateRenderPass();
    CreateDepthResources();
    CreateCommandsAndSync();   // command pool up front: the one-time layout transitions in
                               // CreateSceneTarget (DOOM-0170 L2b SSAO image park) and
                               // CreateShadowResources (BeginOneTime) both need it
    CreateGpuTimerPool();
    CreateSceneTarget();       // DOOM-0170 L2a off-screen colour (before its framebuffer)
    CreateFramebuffers();
    CreateDescriptors();       // set layout + sampler (needed by the pipeline layout)
    CreateHdSetLayout();       // DOOM-0042: in the shadow, raster and RT pipeline layouts
    CreateShadowResources();   // DOOM-0170 L2c flashlight shadow map (pass/fb/UBO/set 1);
                               // before CreatePipeline, which builds the shadow pipeline
    CreatePipeline();
    CreateBloomPipeline();          // DOOM-0331 L2: raster bright pass (before the
                                    // RepointSceneTargetDescriptors below, which points its set)
    InitPaletteAndDescriptorSet();  // PLAYPAL LUT + descriptor set, so the HUD/menu
                                    // overlay composites from the first frame (DOOM-0045)
    RepointSceneTargetDescriptors();    // DOOM-0170 L2a: point the composite sampler at the scene view
    CreateTextResources();          // DOOM-0206 L1b: bake the menu glyph atlas + text pipeline
    if (g.rtEnabled)
    {
        // Path-tracer compute pass (DOOM-0009 build step 2c). Pipeline first (it
        // allocates the descriptor set), then the swapchain-sized storage image
        // (which points the set's image half at its view). The TLAS half is
        // written later, per level, by BuildAccelerationStructures.
        CreateSvgfDescriptorLayout();  // set-2 layout (the trace pipeline layout needs it)
        CreateRtComputePipeline();
        // DOOM-0011 L1d: stand a 1x1 "unreachable everywhere" seep field in bindings
        // 4/5 immediately. The real one arrives with the first level, but the set must
        // never be dispatched with an unwritten binding, and the title screen can
        // reach the RT path before any map is loaded.
        UploadSeepField(nullptr);
        // DOOM-0011 L3: same reasoning for binding 6 — an empty grid, so every slot's
        // reach is 0 and the march's torch loop breaks on its first iteration.
        UploadFogLightGrid(std::vector<float>(), 0);
        BuildFogNoiseVolume();   // DOOM-0011 L1c: binding 3, once; never rebuilt
        CreateBakePipeline();          // GI bake pass (step 4b-ii), dispatched per level
        CreateSvgfPipelines();         // denoiser passes (step 6); needs svgfDsLayout
        CreateLabelPipeline();         // on-screen mode label (debug); reuses svgfDsLayout
        CreateTaauPipeline();          // 6-d temporal upscaler; needs its own set + pipeline
        CreateRtTonemapPipeline();     // DOOM-0345 R1: the split's second half (before the images)
        CreateBloomExtractRtPipeline();// DOOM-0345 R2: the RT bright pass
        CreateRtTargets();             // rt + svgf + taau images; writes the descriptor sets
    }
    g.ready = true;

    printf("RB_Vulkan_Init: swapchain up (%ux%u, %u images).\n",
           g.extent.width, g.extent.height, (unsigned)g.images.size());
    return 1;
}

extern "C" void RB_Vulkan_SetResolution(int w, int h)
{
    (void)w; (void)h;
    // The swapchain follows the window/surface size; flag a rebuild so the next
    // present picks up a resize.
    g.needRecreate = true;
}

extern "C" void RB_Vulkan_RenderView(const rb_view_t* view)
{
    // The draw happens in Present (which owns the swapchain image); here we just
    // turn the player's camera into the view-projection matrix the vertex shader
    // uses. DOOM's horizontal FOV is 90 degrees (FIELDOFVIEW, r_main.c).
    if (!g.ready || g.extent.height == 0)
        return;

    float c = std::cos(view->angle), s = std::sin(view->angle);
    float eye[3] = { view->x, view->y, view->z };
    float fwd[3] = { c, s, 0.0f };          // yaw in the xy plane, z up
    float up[3]  = { 0.0f, 0.0f, 1.0f };

    float v[16], p[16];
    Mat4LookAt(eye, fwd, up, v);
    float aspect = (float)g.extent.width / (float)g.extent.height;
    Mat4PerspectiveH(kPi * 0.5f, aspect, 1.0f, 100000.0f, p);
    Mat4Mul(p, v, g.viewProj);              // MVP = proj * view
    g.haveCamera = true;
    g.lastView   = *view;                   // for the sprite build in Present
    if (!LightKindOn(LAB_MUZZLE))
        g.lastView.extralight = 0.0f;       // no muzzle flash in either view
    if (SkyOnly() && !LightLab())
        rb_flashlight = 0;                  // no torch; the lab leaves it to its key
}

extern "C" void RB_Vulkan_SetOverlay(const unsigned char* pixels, int w, int h)
{
    // Stash this frame's 2D overlay (screens[0]); the actual copy into the GPU
    // image happens in Present, after the fence wait, so the staging buffer is
    // never written while a prior frame might still read it. The palette LUT +
    // descriptor set are built at init (InitPaletteAndDescriptorSet), so the
    // compositor engages from the first frame — the title/demo screen before any
    // level — not only once an atlas has been built (DOOM-0045). g.ready implies
    // both exist, since RB_Vulkan_Init always creates them.
    if (!g.ready || !pixels || w <= 0 || h <= 0)
        return;
    if (!g.overlayReady)
    {
        CreateOverlayResources(w, h);
        g.overlayCapW = w;
        g.overlayCapH = h;
    }
    else if (w != g.overlayCapW || h != g.overlayCapH)
    {
        // DOOM-0073: the overlay staging buffer + image are allocated once, at the
        // first size (screens[0] is fixed for the session — V_Init allocates it
        // once). A later size change would overrun the fixed-capacity staging buffer
        // in Present (memcpy of overlayW*overlayH) and mismatch the image extent, so
        // refuse the resized overlay rather than corrupt memory. A future runtime-
        // resolution feature must recreate these resources here instead of latching.
        static bool warned = false;
        if (!warned)
        {
            std::fprintf(stderr, "RB_Vulkan_SetOverlay: overlay size changed "
                         "%dx%d -> %dx%d; ignoring (mid-session resize unsupported)\n",
                         g.overlayCapW, g.overlayCapH, w, h);
            warned = true;
        }
        return;
    }
    g.overlaySrc = pixels;
    g.overlayW   = w;
    g.overlayH   = h;
}

extern "C" void RB_Vulkan_SetTint(const float* scale, const float* bias)
{
    // DOOM-0379: this frame's palette flash; RecordPaletteTint draws it.
    g.tintOn = scale != nullptr;
    if (!g.tintOn)
        return;
    std::memcpy(g.tintScale, scale, sizeof g.tintScale);
    std::memcpy(g.tintBias,  bias,  sizeof g.tintBias);
}

extern "C" void RB_Vulkan_WipeStart(void)
{
    // DOOM-0379: the world on screen now is the melt's old picture. The next present
    // rebuilds it into wipeImage before it records the new one.
    g.wipeWanted = true;
    g.wipeHave   = false;
}

extern "C" void RB_Vulkan_SetWipe(const int* cols, int ncols, int rows)
{
    if (!cols || ncols <= 0 || rows <= 0)
    {
        g.wipeCols = 0;
        g.wipeHave = false;   // the melt is over; nothing draws until the next one
        return;
    }
    if (ncols > VulkanState::kWipeMaxCols)   // cannot happen: SCREENWIDTH <= MAXWIDTH
        ncols = VulkanState::kWipeMaxCols;
    std::memcpy(g.wipeY, cols, (size_t)ncols * sizeof(int32_t));
    g.wipeCols = ncols;
    g.wipeRows = rows;
}

static void WriteSpriteLists(const std::vector<float>* dynEmit, const std::vector<float>* dynWgt);

// Merge the cached static emitters (g.staticEmit/g.staticWgt) with this frame's
// dynamic emissive-sprite emitters, rebuild the power-importance CDF over the whole
// set, and write the 14-float records into the persistently-mapped emitter buffer.
// Sets g.emitCount. dynEmit/dynWgt may be null (static-only, e.g. the level-load
// fill the GI bake reads). Host-coherent + the frame fence makes the write safe.
void FinalizeEmitters(const std::vector<float>* dynEmit, const std::vector<float>* dynWgt,
                      const std::vector<uint32_t>* dynSec = nullptr, bool gpuCopy = true)
{
    if (!g.emitMapped || !g.emitCap) { g.emitCount = 0; return; }
    // Static emitters [0, staticN) then this frame's sprite emitters [staticN, n) —
    // the omniStart split (misc4.y) the shader keys on. The merge + cdf build is the
    // shared nee_merge_emitters() (nee_sampling.h), unit-tested in nee_sampling_test.
    const int dynN = (dynEmit && dynWgt) ? (int)dynWgt->size() : 0;
    if (dynN) g.frameDynEmit = *dynEmit; else g.frameDynEmit.clear();
    // Without gpuCopy only the RAM copy above and the count are kept: the rasterised view
    // reads those alone, and no raster pass reads g.emitBuf or g.emitSecBuf (DOOM-0769).
    // The count is the one nee_merge_emitters returns.
    if (!gpuCopy)
    {
        g.emitCount = (uint32_t)std::max(0, std::min((int)g.staticWgt.size() + dynN, (int)g.emitCap));
        return;
    }
    g.emitCount = (uint32_t)nee_merge_emitters(
        g.staticEmit.data(), g.staticWgt.data(), (int)g.staticWgt.size(),
        dynN ? dynEmit->data() : nullptr, dynN ? dynWgt->data() : nullptr, dynN,
        (int)g.emitCap, (float*)g.emitMapped);

    // DOOM-0119: fill the parallel per-emitter sector buffer in lock-step with the
    // merge above (same static-then-dynamic order + same cap clamp). A static record
    // carries the sector its face looks into (DOOM-0847); a middle texture is lit on both
    // sides, but whatever sees its back sees that sector through the opening. A dynamic
    // sprite record carries its Thing's sector from dynSec.
    if (g.emitSecMapped)
    {
        uint32_t* es = (uint32_t*)g.emitSecMapped;
        const int staticN = (int)g.staticWgt.size();
        const int n = (int)g.emitCount;
        for (int i = 0; i < n; i++)
        {
            if (i < staticN)
            {
                const int32_t ss = g.staticEmitSs[(size_t)i];
                es[i] = ss >= 0 && (size_t)ss < g.subSecSector.size() ? (uint32_t)g.subSecSector[(size_t)ss]
                                                                      : 0xFFFFFFFFu;
                continue;
            }
            const int di = i - staticN;
            es[i] = (dynSec && di < (int)dynSec->size()) ? (*dynSec)[di] : 0xFFFFFFFFu;
        }
        WriteSpriteLists(dynEmit, dynWgt);
    }
}

// DOOM-0652: the rasterised view's light grid (spec 4.1-4.3). One buffer per in-flight
// slot, read by mesh.frag as 32-bit words:
//   [0, RASTER_GRID_HEADER)  the header below
//   static lights, their polar wall maps, their step maps, two words per cell (first, count),
//     the static indices (written when they change)
//   dynamic lights (every frame), two words per cell, the dynamic indices, their polar maps
//     and step maps (written when they change)
// A light record is RASTER_LIGHT_FLOATS words: position[3] range colour[3] and one more. Light i's
// polar map is the RASTER_POLAR_BINS floats at its block's start + i * RASTER_POLAR_BINS
// (light_grid.h, spec 4.4), and its step map the RASTER_STEP_WORDS words at that block's start +
// i * RASTER_STEP_WORDS (DOOM-0869).
// The last word of a moving light is its reach: above zero a pickup's own roll-off
// (DOOM-0482), 0 for a lamp, torch or fireball. A wall or flat light's is the way it faces
// and its size (lgrid::PackLightFacing, DOOM-0868).
static const uint32_t RASTER_STEP_WORDS   = lgrid::RASTER_POLAR_BINS * lgrid::RASTER_STEP_SLOTS;
static const uint32_t RASTER_LIGHT_FLOATS = 8;
static const uint32_t RASTER_GRID_HEADER  = 17;
// The raster lights' cluster lattice (world units). Coarser than the fog's
// RB_FOG_LIGHT_CLUSTER because a fragment loops every light in its cell: at the fog's 64,
// E1M4's panel room put 124 lights in one cell and its scene pass went from 1.8 to 13.9 ms
// (Solid, rasterised, 100 % scale, 2026-11-21).
static const float    RASTER_LIGHT_CLUSTER = 128.0f;
enum : uint32_t {
    RG_ORIGIN_X, RG_ORIGIN_Y, RG_INV_CELL, RG_W, RG_H, RG_IDX,
    RG_STATIC_LIGHTS, RG_CELLS, RG_DYN_LIGHTS, RG_DYN_CELLS, RG_DYN_IDX,
    RG_STATIC_POLAR, RG_DYN_POLAR, RG_ON, RG_FLASH, RG_STATIC_STEPS, RG_DYN_STEPS
};
// DOOM-0642 B6: RG_FLASH is the muzzle flash's index among the moving lights plus one, 0
// when the player is not firing. It sits where pathtrace.comp's muzzleFlashDelta puts it,
// MUZZLE_FORWARD ahead of the eye and MUZZLE_DROP below (shader_mirror_test checks both),
// in its FLASH_COLOR.
static const float    MUZZLE_FORWARD = 24.0f;
static const float    MUZZLE_DROP    = 8.0f;
static const float    RASTER_FLASH_COLOR[3] = { 1.0f, 0.85f, 0.6f };
// DOOM-0868: its output in RasterLightColour's units: about a third of the traced flash's
// light on a wall 150 units away.
static const float    RASTER_FLASH_LEVEL = 60.0f;
// DOOM-0482: a pickup's raster light reaches this far (world units), so it lights the
// floor around it and not a wall a few steps away. E1M2's Soulsphere stands about 115
// units from a brown wall it used to turn purple.
static const float    RASTER_PICKUP_LIGHT_REACH       = 96.0f;
// DOOM-0722: room for the sprite lights' lists after the sector words: the tail's table, two
// words per cell, and the kept entries; a frame whose lists do not fit goes without them.
static const uint32_t kSprListWords = 1u << 20;

// DOOM-0722: list this frame's sprite lights by grid cell (nee_sampling.h) after the
// emitCount sector words FinalizeEmitters just wrote, with the tail's table over them.
// dynEmit/dynWgt are its sprite records, [omniStart, emitCount) in the merged set. Header 0
// cells, when there is nothing to list or no room, sends the shader back to weighing every
// sprite light.
static void WriteSpriteLists(const std::vector<float>* dynEmit, const std::vector<float>* dynWgt)
{
    uint32_t*      es        = (uint32_t*)g.emitSecMapped;
    const uint32_t n         = g.emitCount;
    const uint32_t omniStart = (uint32_t)nee_omni_start((int)g.staticWgt.size(), (int)n);
    const uint32_t nOmni     = n - omniStart;
    if (n + NEE_SPR_HDR_WORDS > g.emitSecWords)
        return;
    es[n + NEE_SPR_HDR_CELLS]  = 0u;
    es[n + NEE_SPR_HDR_LIGHTS] = nOmni;
    const lgrid::Grid& gr = g.rasterGrid;
    if (nOmni == 0u || !dynEmit || !dynWgt || dynWgt->size() < nOmni || gr.w <= 0 || gr.h <= 0)
        return;

    // Kept between frames, so a frame allocates nothing and clears only the cells it touched.
    static std::vector<lgrid::Light2D> L;
    static std::vector<uint32_t> cells, idx, touched, packed, table;
    static std::vector<float> cdf, pdf;
    static const std::vector<uint32_t> noStatic;
    lgrid::ClearDynLists(cells, touched);
    L.clear();
    for (uint32_t i = 0; i < nOmni; i++)
    {
        const float* r  = &(*dynEmit)[(size_t)i * NEE_EMIT_STRIDE];
        const float  cx = (r[0] + r[3] + r[6]) * (1.0f / 3.0f);
        const float  cy = (r[1] + r[4] + r[7]) * (1.0f / 3.0f);
        // Reached from its nearest point, not its centre: add the triangle's xy size.
        float rxy = 0.0f;
        for (int v = 0; v < 3; v++)
            rxy = std::max(rxy, std::hypot(r[v * 3] - cx, r[v * 3 + 1] - cy));
        const float  area = TriArea(r, r + 3, r + 6);
        const float* le   = r + NEE_EMIT_LE;
        const float R = nee_sprite_range(std::max(le[0], std::max(le[1], le[2])) * area);
        L.push_back(lgrid::Light2D{ cx, cy, R > 0.0f ? R + rxy : 0.0f });
    }
    lgrid::BuildDynLists(gr, L.data(), (int)nOmni, noStatic, NEE_SPR_CELL_LIGHTS, cells, idx,
                         touched);
    // Only the kept entries: an overflowing cell's cut ones stay behind in idx.
    packed.clear();
    for (uint32_t c : touched)
    {
        const uint32_t first = cells[2 * c], cnt = cells[2 * c + 1];
        cells[2 * c] = (uint32_t)packed.size();
        packed.insert(packed.end(), idx.begin() + first, idx.begin() + first + cnt);
    }
    const size_t tableAt = n + NEE_SPR_HDR_WORDS, cellAt = tableAt + 2u * (size_t)nOmni;
    const size_t end     = cellAt + cells.size() + packed.size();
    if (end > g.emitSecWords)
    {
        static bool told = false;
        if (!told)
            printf("RB_Vulkan: DOOM-0722 sprite-light lists need %zu words of %u; such a frame "
                   "weighs every sprite light.\n", end, g.emitSecWords);
        fflush(stdout);
        told = true;
        return;
    }
    table.resize(2u * (size_t)nOmni);
    nee_spr_table(dynWgt->data(), (int)nOmni, cdf, pdf, table.data());
    std::memcpy(&es[tableAt], table.data(), table.size() * sizeof(uint32_t));
    std::memcpy(&es[cellAt], cells.data(), cells.size() * sizeof(uint32_t));
    std::memcpy(&es[cellAt + cells.size()], packed.data(), packed.size() * sizeof(uint32_t));
    es[n + NEE_SPR_HDR_CELLS] = (uint32_t)(cells.size() / 2u);
}

// Append one emitter record, NEE_EMIT_STRIDE floats (nee_sampling.h): the triangle's three
// corners, its Le at NEE_EMIT_LE, then cdf and pdf, which nee_merge_emitters fills.
static void PushEmitter(std::vector<float>& emit, const rb_vertex_t* tri,
                        float lr, float lg, float lb)
{
    for (int k = 0; k < 3; k++)
    {
        emit.push_back(tri[k].x); emit.push_back(tri[k].y); emit.push_back(tri[k].z);
    }
    emit.push_back(lr); emit.push_back(lg); emit.push_back(lb);
    emit.push_back(0.0f); emit.push_back(0.0f);
}

// DOOM-0084: one sprite or model-light triangle as an omni emitter record (PushEmitter) and
// its power weight. False when it is no light: not flagged emissive, a billboard whose model
// casts instead, or a picture with no Le. The frame's sprite lights and the bake's light
// Things (DOOM-0642 B3) both come through here, so the bounce matches the direct light.
static bool AppendSpriteEmitter(const rb_vertex_t* tri, std::vector<float>& emit,
                                std::vector<float>& wgt)
{
    // DOOM-0084: cast-intensity boost for sprite lights. A lamp billboard is a small
    // quad, so as an NEE area light its radiant power (Le * area) is tiny next to the
    // big wall/flat emitters — it's selected rarely and contributes little, so lamps
    // self-glow but barely light the room. Boost the EMITTER Le (not the self-glow,
    // which reads matEmis directly) so sprite lights both weigh more in the CDF and
    // cast more. INV-7 tunable, pending a Workbench pass.
    const float kSpriteEmitBoost = 12.0f;
    // DOOM-0539: a model light's traced power, because a traced emitter's power scales with its
    // area and a model light is one tiny triangle. A raster light with a reach takes its colour alone.
    const float kModelLightTraceGain = 200.0f;

    if (!(tri->flags & RB_MESH_EMISSIVE))
        return false;                            // not a light object (pickup/monster/decoration)
    if (tri->flags & RB_MESH_HASMODEL)
        return false;                            // DOOM-0539: its model's light triangles cast instead
    const int   matCount   = (int)(g.matEmissive.size() / 3);
    const bool  modelLight = (tri->flags & RB_MESH_MODEL) != 0;
    const float modelLe[3] = { tri->nx, tri->ny, tri->nz };   // a model light's colour (r_mesh.h)
    const int   id         = g.matNumWall + g.matNumFlat + tri->texnum;
    if (!modelLight && (id < 0 || id >= matCount))
        return false;
    const float* le   = modelLight ? modelLe : &g.matEmissive[(size_t)id * 3];
    const float  gain = modelLight ? kModelLightTraceGain : kSpriteEmitBoost;
    if (le[0] + le[1] + le[2] <= 0.0f)
        return false;                            // emissive Thing whose sprite texture isn't a light
    const float lr = le[0] * gain, lg = le[1] * gain, lb = le[2] * gain;
    const float area = TriArea(&tri[0].x, &tri[1].x, &tri[2].x);
    const float w    = emis::luminance(lr, lg, lb) * area;
    if (!nee_weight_ok(w))
        return false;
    PushEmitter(emit, tri, lr, lg, lb);
    wgt.push_back(w);
    return true;
}

// How many sprite lights the emitter buffer holds after the static set. SPR_EMIT_MAX at
// level load, and fewer once a switch has grown the static set.
static int SpriteEmitRoom()
{
    return (int)g.emitCap - (int)g.staticWgt.size();
}

// DOOM-0084: each frame, scan this frame's world-sprite billboards (already
// built into g.sprWorldCpu, DOOM-0100 and DOOM-0569) for emissive ones — a sprite
// whose material has a non-zero Le (the same area-weighted bright-texel mean that
// flags emissive lamp/computer textures, so TLMP/TLP2 floor lamps, candelabra and
// burning barrels qualify automatically, no hand-kept name list). Append each
// emissive sprite's two quad triangles as NEE area emitters so it pools light +
// casts world-occluded shadows onto its surroundings, then re-finalise the list.
// gpuCopy false keeps the list in RAM only, for the rasterised view (FinalizeEmitters).
void BuildDynamicEmitters(bool gpuCopy = true)
{
    if (!g.emitMapped || g.matEmissive.empty() || !g.sprWorldMapped || !LightKindOn(LAB_LAMPS))
    {
        FinalizeEmitters(nullptr, nullptr, nullptr, gpuCopy);      // keep the static set live
        g.frameDynReach.clear();
        return;
    }
    const rb_vertex_t* v    = g.sprWorldCpu.data();
    const uint32_t tris     = g.sprWorldVertCount / 3u;

    // Kept between frames so their memory is reused (DOOM-0679); dynReach trades places
    // with g.frameDynReach below, so the two buffers alternate.
    static std::vector<float> emit, wgt;
    static std::vector<uint32_t> dynSec;     // DOOM-0119: per-emitter sector (REJECT cull)
    static std::vector<float>    dynReach;   // DOOM-0482: per-emitter raster reach
    emit.clear(); wgt.clear(); dynSec.clear(); dynReach.clear();
    uint32_t litSprites = 0;
    float maxLe = 0.0f;
    for (uint32_t t = 0; t < tris; t++)
    {
        const rb_vertex_t* tri = &v[t * 3];
        if (!AppendSpriteEmitter(tri, emit, wgt))
            continue;
        const float* le = &emit[emit.size() - NEE_EMIT_STRIDE + NEE_EMIT_LE];   // the record just appended
        const bool  modelLight = (tri->flags & RB_MESH_MODEL) != 0;

        // DOOM-0119: tag this sprite emitter with its room for the REJECT cull. The
        // quad is a billboard centred on the Thing, so the triangle centroid's sector
        // is the Thing's sector. Cull off (rejectSectors 0) or no sector -> sentinel
        // so the shader leaves this light uncalled.
        if (gpuCopy)
        {
            const float cxw = (tri[0].x + tri[1].x + tri[2].x) * (1.0f / 3.0f);
            const float cyw = (tri[0].y + tri[1].y + tri[2].y) * (1.0f / 3.0f);
            const int   sec = (g.rejectSectors > 0u) ? RB_SectorAtPoint(cxw, cyw) : -1;
            dynSec.push_back(sec >= 0 ? (uint32_t)sec : 0xFFFFFFFFu);
        }
        // Above zero is a pickup's reach: a pool and nothing past it. 0 is a room light.
        // A model light carries its reach in vtexoff (r_mesh.h).
        const float reach = modelLight ? tri->vtexoff
                          : (tri->flags & RB_MESH_PICKUP) ? RASTER_PICKUP_LIGHT_REACH : 0.0f;
        dynReach.push_back(std::max(reach, 0.0f));
        litSprites++;
        maxLe = std::max(maxLe, emis::value(le[0], le[1], le[2]));
    }
    // DOOM-0842: more lights than room, so keep the nearest. Only such a frame pays for the
    // choice. The merge would cut the list's end, whichever rooms that is.
    static std::vector<int> keep;
    const uint32_t dropped = (uint32_t)std::max(0, (int)litSprites - std::max(0, SpriteEmitRoom()));
    if (dropped)
    {
        nee_keep_nearest(emit.data(), (int)litSprites, SpriteEmitRoom(),
                         g.lastView.x, g.lastView.y, keep);
        nee_keep_records(emit, NEE_EMIT_STRIDE, keep);
        nee_keep_records(wgt, 1, keep);
        nee_keep_records(dynReach, 1, keep);
        if (gpuCopy)
            nee_keep_records(dynSec, 1, keep);
    }
    FinalizeEmitters(&emit, &wgt, &dynSec, gpuCopy);
    g.frameDynReach.swap(dynReach);

    // Diagnostic (DOOM-0084 bring-up): confirm sprite lights reach the NEE set.
    // Prints when the lit count changes, and at most once a second: every fireball that
    // spawns or dies changes the count, and this runs inside the per-frame build, so
    // change detection alone printed and flushed many times a second in a firefight.
    // A change inside the window is reported when the window ends (DOOM-0411).
    static uint32_t lastLit = 0xFFFFFFFFu;
    static uint32_t lastMs  = 0;
    const  uint32_t nowMs   = SDL_GetTicks();
    if (litSprites != lastLit && (lastLit == 0xFFFFFFFFu || nowMs - lastMs >= 1000u))
    {
        lastLit = litSprites;
        lastMs  = nowMs;
        double sumStatic = 0.0, sumSprite = 0.0;
        for (float w : g.staticWgt) sumStatic += w;
        for (float w : wgt)         sumSprite += w;
        const double frac = (sumStatic + sumSprite) > 0.0
                          ? sumSprite / (sumStatic + sumSprite) : 0.0;
        printf("RB_Vulkan NEE: %u static + %u sprite emitters (sprite maxLe %.2f, "
               "CDF sprite share %.4f%% -> now sampled directly).\n",
               (uint32_t)g.staticWgt.size(), litSprites, maxLe, frac * 100.0);
        if (dropped)
            printf("RB_Vulkan NEE: %u of those sprite emitters are past the limit; the nearest "
                   "are kept.\n", dropped);
        fflush(stdout);
    }
}

// One level-mesh triangle as a static NEE emitter: its Le, with *w its power weight
// (luminance(Le) * area), or null when it is no light. kinds has bit 1 for walls and bit 2
// for flats (the light lab's switches, DOOM-0650); a triangle of a kind switched off, a
// material outside the table, a material with no Le, or a weight nee_weight_ok refuses is no
// light. nee_build_cdf's uniform fallback fires only when EVERY weight is zero, so a zero
// one must go here. A zero-area triangle emits nothing, so dropping it is exact (as
// ClusterStaticFogLights already does).
// BuildStaticEmitterSet and RetexStaticEmitters both ask here, so a retexture keeps the
// set a full scan would build. *w is written only once the material gives light, so a
// caller that presets it can tell a lit triangle of zero area (*w == 0, DOOM-0713's
// g.staticZeroLit) from one that is no light.
static const float* StaticTriLe(const rb_vertex_t* tri, int kinds, float* w)
{
    const bool isFlat   = (tri->flags & RB_MESH_FLAT) != 0;
    const int  matCount = (int)(g.matEmissive.size() / 3);
    if (!(kinds & (isFlat ? 2 : 1)))
        return nullptr;   // the light lab has this kind switched off
    const int id = LevelMatId(tri);
    if (id < 0 || id >= matCount)
        return nullptr;
    const float* le = &g.matEmissive[(size_t)id * 3];
    if (le[0] + le[1] + le[2] <= 0.0f)
        return nullptr;   // material isn't a light source
    const float area = TriArea(&tri[0].x, &tri[1].x, &tri[2].x);
    *w = emis::luminance(le[0], le[1], le[2]) * area;
    return nee_weight_ok(*w) ? le : nullptr;
}

// Fill the cached static NEE emitter set (g.staticEmit/g.staticWgt) from a mesh
// vertex array: every triangle whose material Le > 0, with a 14-float record
// (v0[3] v1[3] v2[3] Le[3] cdf pdf) and a power weight (luminance(Le) * area).
// `v` is the level mesh, which RB_UpdateMeshHeights keeps live (DOOM-0813), so a refresh
// after a switch press/revert or an animated-texture swap changed a face's texnum
// (DOOM-0082) sees it: a now-lit switch enters the light set and a reverted one drops out. The Le table
// is WAD-global (g.matEmissive); the vertex count is the mesh's (both buffers share it).
// allKinds ignores the light lab's switches (DOOM-0650), so a level load can size the
// emitter buffer for the walls and flats the lab may switch on later.
static void BuildStaticEmitterSet(const rb_vertex_t* v, bool allKinds = false)
{
    g.prevStaticEmit.swap(g.staticEmit);
    g.staticEmit.clear();
    g.staticWgt.clear();
    g.staticEmitFogGain.clear();
    g.staticEmitSs.clear();
    g.staticEmitTri.clear();
    g.staticZeroLit.clear();
    rb_retexN = rb_retexLost = 0;                // this scan reads every triangle
    const bool walls = allKinds || LightKindOn(LAB_WALLS);
    const bool flats = allKinds || LightKindOn(LAB_FLATS);
    g.staticEmitKinds = (walls ? 1 : 0) | (flats ? 2 : 0);
    // Both kinds off still runs the loop, which then keeps nothing: an early return here
    // would skip the dirty flag below, and the raster view kept the lights switched off.
    // The one early return, for nothing to read, raises it too: the set was just emptied
    // (DOOM-0669).
    if (!g.levelMesh || g.matEmissive.empty() || !v)
    {
        g.staticLightsDirty = true;
        return;
    }

    const int numtris  = g.levelMesh->numverts / 3;
    g.staticEmit.reserve(64 * NEE_EMIT_STRIDE);
    g.staticWgt.reserve(64);
    for (int t = 0; t < numtris; t++)
    {
        const rb_vertex_t* tri = &v[t * 3];
        float              wgt = -1.0f;           // StaticTriLe sets it once the material is lit
        const float*       le = StaticTriLe(tri, g.staticEmitKinds, &wgt);
        if (!le)
        {
            if (wgt == 0.0f)
                g.staticZeroLit.push_back(t);     // lit, but flat for now (DOOM-0713)
            continue;
        }
        PushEmitter(g.staticEmit, tri, le[0], le[1], le[2]);
        g.staticWgt.push_back(wgt);
        g.staticEmitFogGain.push_back(g.matFogGain[(size_t)LevelMatId(tri)]);
        g.staticEmitSs.push_back(g.levelMesh->tri_ss[t]);
        g.staticEmitTri.push_back(t);
    }

    // DOOM-0170 perf: static set changed -> recache point lights. DOOM-0436: unless every
    // record kept its vertices (v0 v1 v2, floats 0..8 of 14), in which case only Le moved.
    // staticLightsDirty is sticky until a full rebuild, so comparing with the previous
    // build is enough even when several builds land between two raster frames.
    bool sameVerts = g.staticEmit.size() == g.prevStaticEmit.size();
    for (size_t r = 0; sameVerts && r < g.staticEmit.size(); r += NEE_EMIT_STRIDE)
        sameVerts = std::memcmp(&g.staticEmit[r], &g.prevStaticEmit[r], NEE_EMIT_LE * sizeof(float)) == 0;
    if (sameVerts)
        g.staticLightLeDirty = true;
    else
        g.staticLightsDirty = true;
}

// DOOM-0258: an animated texture or a switch changed some faces' live texture. Instead of
// rescanning the whole mesh (Solid's is about 200,000 triangles: 1.6 ms, every few tics on
// E1M1), look at the retextured triangles rb_retexFirst/rb_retexCount name and at the
// emitters already in the set. Returns false when only a full BuildStaticEmitterSet gives
// the right answer: a triangle joins or leaves the set, an emitter moved across the map, the
// range list overflowed, or the light lab changed which kinds count. Otherwise the set is
// what the full scan would build, Le, weights and heights included. A change of Le raises
// staticLightLeDirty and one of height staticLightZDirty (DOOM-0713: a lit face on a lift);
// a retexture of faces that give no light dirties nothing.
static bool RetexStaticEmitters(const rb_vertex_t* v)
{
    const int kinds = (LightKindOn(LAB_WALLS) ? 1 : 0) | (LightKindOn(LAB_FLATS) ? 2 : 0);
    if (rb_retexLost || !v || !g.levelMesh || g.matEmissive.empty() || kinds != g.staticEmitKinds ||
        g.staticEmitTri.size() != g.staticWgt.size() || g.staticEmit.size() != g.staticWgt.size() * NEE_EMIT_STRIDE)
        return false;
    const int numtris  = g.levelMesh->numverts / 3;
    // The rule BuildStaticEmitterSet applies: le is null for a triangle that is no light.
    auto light = [&](int t, float* w) -> const float* { return StaticTriLe(&v[t * 3], kinds, w); };
    // Every emitter still where the set has it across the map; one moved sideways changes
    // the clusters. DOOM-0713: one moved up or down only (a lit face on a lift) is updated
    // below, as long as it still gives light.
    static std::vector<int32_t> zMoved;
    zMoved.clear();
    for (size_t e = 0; e < g.staticEmitTri.size(); e++)
    {
        const rb_vertex_t* tri = &v[g.staticEmitTri[e] * 3];
        const float* rec = &g.staticEmit[e * NEE_EMIT_STRIDE];
        bool zDiff = false;
        for (int k = 0; k < 3; k++)
        {
            if (rec[k * 3] != tri[k].x || rec[k * 3 + 1] != tri[k].y)
                return false;
            zDiff |= rec[k * 3 + 2] != tri[k].z;
        }
        float w;
        if (zDiff && !light(g.staticEmitTri[e], &w))
            return false;                         // squashed flat: it leaves the set
        if (zDiff)
            zMoved.push_back((int32_t)e);
    }
    static std::vector<int32_t> tris;
    tris.clear();
    for (int r = 0; r < rb_retexN; r++)
        for (int t = rb_retexFirst[r] / 3; t <= (rb_retexFirst[r] + rb_retexCount[r] - 1) / 3; t++)
            if (t < numtris) tris.push_back(t);
    std::sort(tris.begin(), tris.end());
    tris.erase(std::unique(tris.begin(), tris.end()), tris.end());
    // Membership first, so a false return leaves the set untouched. A retextured triangle
    // must keep its place in the set and in the zero-area list; one of those that a plane
    // move opened up joins the set (DOOM-0713).
    for (int32_t t : tris)
    {
        float w = -1.0f;
        const bool lit    = light(t, &w) != nullptr;
        const bool inSet  = std::binary_search(g.staticEmitTri.begin(), g.staticEmitTri.end(), t);
        const bool inZero = std::binary_search(g.staticZeroLit.begin(), g.staticZeroLit.end(), t);
        if (inSet != lit || inZero != (!lit && w == 0.0f))
            return false;
    }
    for (int32_t t : g.staticZeroLit)
    {
        float w;
        if (t >= numtris || light(t, &w))
            return false;
    }
    for (int32_t e : zMoved)
    {
        const rb_vertex_t* tri = &v[g.staticEmitTri[e] * 3];
        float* rec = &g.staticEmit[(size_t)e * NEE_EMIT_STRIDE];
        for (int k = 0; k < 3; k++)
            rec[k * 3 + 2] = tri[k].z;
        light(g.staticEmitTri[e], &g.staticWgt[e]);   // a wall's area moves with its height
    }
    if (!zMoved.empty())
        g.staticLightZDirty = true;
    bool leMoved = false;
    for (int32_t t : tris)
    {
        float w;
        const float* le = light(t, &w);
        if (!le)
            continue;
        const size_t e = (size_t)(std::lower_bound(g.staticEmitTri.begin(), g.staticEmitTri.end(), t)
                                  - g.staticEmitTri.begin());
        const rb_vertex_t* tri = &v[t * 3];
        g.staticEmitFogGain[e] = g.matFogGain[(size_t)LevelMatId(tri)];
        float* rec = &g.staticEmit[e * NEE_EMIT_STRIDE];
        if (rec[NEE_EMIT_LE] == le[0] && rec[NEE_EMIT_LE + 1] == le[1] && rec[NEE_EMIT_LE + 2] == le[2]
            && g.staticWgt[e] == w)
            continue;
        rec[NEE_EMIT_LE] = le[0]; rec[NEE_EMIT_LE + 1] = le[1]; rec[NEE_EMIT_LE + 2] = le[2];
        g.staticWgt[e] = w;
        leMoved = true;
    }
    rb_retexN = 0;
    if (leMoved)
        g.staticLightLeDirty = true;
    return true;
}

// Build this level's NEE emitter list (DOOM-0009 build step 3b): the subset of
// static mesh triangles whose material is emissive (per-material Le from
// ComputeMaterialEmissive). Each record is 14 tight floats — v0[3] v1[3] v2[3]
// Le[3] cdf pdf — written into a host-visible buffer the megakernel samples for
// direct lighting (step 3c). The static set is cached (g.staticEmit) so each traced
// frame can append emissive world sprites (DOOM-0084) without re-scanning the mesh;
// FinalizeEmitters merges them and rebuilds the CDF. Rebuilt per level (the geometry
// changes); the Le table it reads is WAD-global. Positions are the baked (static)
// heights — emitters on a moving sector would lag, acceptable for now. A live
// texture swap (a pressed switch) refreshes the cached set through RefreshStaticEmitters.
void BuildEmitterList()
{
    DestroyHostSlots(g.emitSlot);
    DestroyHostSlots(g.emitSecSlot);
    g.emitSecWords  = 0;
    g.emitCount  = 0;
    g.emitCap    = 0;
    g.staticEmit.clear();
    g.staticWgt.clear();
    // DOOM-0093: a new level invalidates the static point-light cache outright. Clearing
    // g.staticEmit here means BuildStaticEmitterSet compares an emitter-less level
    // against an empty "previous" set, finds them equal, and asks only for an Le
    // refresh -- which then indexed the new level's (empty) array with the previous
    // level's emitter indices whenever the two maps had the same subsector count.
    g.staticLightsDirty = true;

    if (!g.rtEnabled || !g.levelMesh || g.matEmissive.empty())
        return;

    // Fill the cached static emitter set from the baked mesh. A later switch press
    // or animated-texture swap re-runs BuildStaticEmitterSet on the live vertices, so a
    // now-lit switch enters the light set (DOOM-0082).
    BuildStaticEmitterSet(g.levelMesh->verts, LightLab());

    // Host-visible, persistently-mapped emitter buffer sized for the static set plus
    // a per-frame budget of emissive-sprite triangles (DOOM-0084). The megakernel
    // reads it by device address; FinalizeEmitters refills it each traced frame.
    g.emitCap = (uint32_t)g.staticWgt.size() + SPR_EMIT_MAX;
    if (LightLab())
        BuildStaticEmitterSet(g.levelMesh->verts);   // now the set the lab has on
    CreateHostSlots(g.emitSlot, (VkDeviceSize)g.emitCap * NEE_EMIT_STRIDE * sizeof(float),
                    VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, "vkMapMemory(emit)");

    // DOOM-0119: parallel per-emitter sector buffer (host-visible, same record cap),
    // refilled by FinalizeEmitters each frame. One uint per emitter record. Created
    // before the static-only fill below so that fill has it to write.
    // DOOM-0722: plus room for the sprite lights' cell lists (WriteSpriteLists).
    g.emitSecWords = g.emitCap + kSprListWords;
    CreateHostSlots(g.emitSecSlot, (VkDeviceSize)g.emitSecWords * sizeof(uint32_t),
                    VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, "vkMapMemory(emitSec)");

    // Static-only initial fill — this is what the level-load GI bake reads (no
    // sprites at bake time); per-frame fills add the emissive sprites.
    FinalizeEmitters(nullptr, nullptr);

    printf("RB_Vulkan: %u static emitter triangles for NEE (power-sampled; +emissive sprites/frame).\n",
           (uint32_t)g.staticWgt.size());
    fflush(stdout);
}

// ---------------------------------------------------------------------------
// DOOM-0011 L3: the fog-light grid — which torches light which cell of air.
//
// The fog march needs local lights, and the expensive part of that is not the falloff
// curve, it is VISIBILITY: with no occlusion test a torch lights the air through a wall,
// and since DOOM-0292 gated the sky's share on sky exposure, a leak like that is the
// brightest thing in a dark room. A ray per light per sample is exactly what DOOM-0289
// deleted, so the answer is baked instead: at level load, and again from RecordSeepRefresh
// once moving planes settle (DOOM-0296).
//
// It is the same substitution DOOM-0276 and DOOM-0289 already made twice over: the static
// world plus the static emitter set means "can this air see that torch" is decidable
// before the first frame. The difference is that this one does not have to approximate —
// DOOM ships a line-of-sight test that every monster uses, so the bake asks the map's own
// BSP (P_CheckSightTrace) rather than re-deriving visibility from the cell grid. Half a
// cell of accuracy was acceptable for a roofline (DOOM-0276); it is not for a light leak,
// because DOOM walls are routinely thinner than the 64-unit cell and a cell-centre test
// would miss them.
//
// Runtime cost of all this: one buffer read per fog sample. No rays.
// ---------------------------------------------------------------------------

// MUST match kFogLightsPerCell (pt_common.glsl) — the buffer's stride is a function of it
// on both sides, and a mismatch reads torches from the wrong cell rather than failing.
static const uint32_t RB_FOG_LIGHTS_PER_CELL = 2;
// Floats per light: x, y, z, reach, then r, g, b scaled by visibility, softening radius
// squared (FogLightBake's rows write them).
static const uint32_t RB_FOG_LIGHT_FLOATS    = 8;
// Emitter triangles are clustered onto a 64-unit lattice before they become lights. Two
// reasons, and the first is quality rather than cost: a single light panel is at least two
// emitter TRIANGLES, so without this both of a cell's slots would go to the two halves of
// one lamp and the room's second light would never appear. 64 is the DOOM flat's own
// period and the seep grid's own starting cell — a number the map supplies, not one
// chosen to make a map look right. Snapping to a lattice rather than merging greedily
// also keeps the result independent of emitter order, and cannot chain a long light
// strip into one point light at its centre.
static const float    RB_FOG_LIGHT_CLUSTER = 64.0f;
// A light's reach is derived from its OWN radiant intensity: contribution falls as I/d^2,
// so the distance at which it stops mattering is sqrt(I / cutoff). That is what keeps one
// constant working across both IWADs — a dim wall panel and a lava pool get different
// reaches without either being tuned, and the measured medians agree closely across the
// two (7987 on doom.wad, 9900 on doom2.wad), which is the evidence that one constant can
// serve both.
//
// The cutoff is "the raw I/d^2 at which this light stops being worth carrying", and it is
// pinned to something real rather than picked: 2% of the sky's indoor in-scatter floor,
// which after kTorchShaftStrength works out at I/d^2 = 0.04. A median light therefore
// reaches ~450 units and the brightest in DOOM 1 wants 1484, which the cap turns into a
// smooth fade rather than a cut (the window is evaluated against the STORED reach, so
// capping shortens the glow instead of leaving a ring at 512).
static const float    RB_FOG_LIGHT_CUTOFF   = 0.04f;
static const float    RB_FOG_LIGHT_MAXREACH = 512.0f;
// Height above a cell's floor at which visibility is tested. Indoors the fog is a knee-high
// pool (kFogIndoorPool = 18, an e-fold above the floor), so this is where the air that the
// torch has to light actually is — testing at the light's own height would ask about air
// the march barely samples.
static const float    RB_FOG_LIGHT_TESTZ    = 24.0f;
// Sight tests per cell, on a 2x2 sub-lattice. Visibility is otherwise binary per cell, and
// a binary answer on a 64-unit grid puts a hard edge across the fog at every doorway; the
// fraction that pass grades it instead. It is also the bake's whole cost multiplier, which
// is why it is 4 and not 16.
static const int      RB_FOG_LIGHT_SUBS     = 2;   // per axis -> 4 samples
// How many candidates a cell will sight-test before giving up. Candidates are ranked by
// their unoccluded contribution first, so this is "test the four that could matter", and
// it is what bounds the bake on a map with hundreds of emitters rather than dozens.
static const int      RB_FOG_LIGHT_TRIES    = 4;

// The height one cell's air is sight-tested at: RB_FOG_LIGHT_TESTZ over its floor, or the
// middle of its air column where that would sit inside the ceiling (a crawlspace).
static float FogTestZ(float fz, float cz)
{
    const float tz = fz + RB_FOG_LIGHT_TESTZ;
    return tz > cz - 4.0f ? fz + 0.5f * (cz - fz) : tz;
}

// World units to 16.16 fixed for P_CheckSightTrace. Clamped first: a point past the map's
// edge can exceed 32767, and the unclamped cast overflows int -- undefined, and in practice
// INT_MIN, a garbage trace origin (DOOM-0411).
static int SightFixed(float v)
{
    return (int)(std::min(std::max(v, -32767.0f), 32767.0f) * 65536.0f);
}

// One clustered light: a point-light stand-in for a group of emitter triangles.
struct RbFogLight {
    float x, y, z;          // power-weighted centroid, world units
    float r, gr, b;         // radiant intensity = sum(Le * area) over the cluster
    float lum;              // max(r, gr, b) — what the reach and the ranking key on
    float reach;            // world units; contribution is exactly zero beyond it
    float softR2;           // FogLightSoftR2 of the cluster's area
};

// DOOM-0652: one cluster of static emitter triangles, as both its readers need it. The
// fog reads the intensity; the rasterised view's light grid reads the raster colour, the
// facing and the sector.
struct RbLightCluster {
    float   x, y, z;        // area-weighted centroid, world units
    float   fogI[3];        // sum(Le * area * the material's fog gain)
    float   col[3];         // sum of the triangles' raster colours (RasterLightColour)
    float   nx, ny, nz;     // area-weighted normal, each turned the way its mesh face looks
    float   area;
    int32_t sector;         // the triangles' sector, -1 when it is not known
};

// DOOM-0652: a raster light's colour from its emitter Le. A pickup (reach > 0) has its own
// roll-off (DOOM-0551), so it keeps its hue alone. DOOM-0868: any other light carries its true
// output, the traced estimate's Le * area / PI, scaled so that raster_lights.glsl's
// 1 / (1 + d^2 / radius^2) turns it into Le * area / (PI * (radius^2 + d^2)).
static void RasterLightColour(const float* Le, float area, float reach, float out[3])
{
    const float m = std::max(Le[0], std::max(Le[1], Le[2]));
    const float k = reach > 0.0f ? (m > 0.0f ? 1.0f / m : 0.0f)
                  : area / (kPi * lgrid::RASTER_LIGHT_RADIUS * lgrid::RASTER_LIGHT_RADIUS);
    for (int c = 0; c < 3; c++)
        out[c] = Le[c] * k;
}

// Cluster the static emitter records (g.staticEmit, the RAM array the merged emitter
// buffer's static slice is copied from) onto a lattice of `lattice` units. One
// builder serves the fog and the raster light grid (DOOM-0652 spec 4.1). It also keys on
// the triangle's sector, so a light's centre stays in its own room instead of averaging
// across the wall between two. byFacing keys on the way it faces too (FogLightFacing): the
// fog sight-tests the centre, which must not fall inside a pillar lit on every side.
// Reads only the static records, [0, staticN) (INV-2). Dynamic sprite emitters (flying fireballs, the muzzle flash,
// the flashlight) must never scatter, and they are also not knowable at bake time.
// emitCluster, when given, gets each static emitter's cluster index, -1 for a degenerate
// triangle (DOOM-0653's per-emitter cluster id).
static std::vector<RbLightCluster> ClusterStaticLights(int staticN, bool byFacing, float lattice,
                                                       std::vector<int32_t>* emitCluster = nullptr)
{
    std::vector<RbLightCluster> out;
    if (emitCluster)
        emitCluster->assign((size_t)std::max(staticN, 0), -1);
    if (staticN <= 0 || !g.emitMapped)
        return out;
    // DOOM-0390: g.staticEmit, the RAM array nee_merge_emitters copies static-first into
    // the mapped buffer -- not the mapped buffer itself. That buffer is sized at level
    // load (static count + SPR_EMIT_MAX) and BuildStaticEmitterSet can grow the static
    // set past it on a texture change, so walking staticN records of it read past its
    // end. g.staticEmit always holds exactly staticN records, and reading it also avoids
    // the write-combined memory the mapped copy lives in (the DOOM-0170 trap).
    if ((size_t)staticN * NEE_EMIT_STRIDE > g.staticEmit.size())
        staticN = (int)(g.staticEmit.size() / NEE_EMIT_STRIDE);
    const float* em = g.staticEmit.data();

    // key -> index into `out`. The key is the lattice cell, so the clustering is a pure
    // function of position: same map, same lights, in any emitter order.
    // Keyed by (cell, room) exactly, so two rooms never merge by a hash collision (DOOM-0669).
    std::map<std::pair<uint64_t, int32_t>, int> byCell;

    for (int e = 0; e < staticN; e++)
    {
        const float* rec = &em[(size_t)e * NEE_EMIT_STRIDE];
        // Record layout (pt_common.glsl, the "14 floats/record" emitter-list comment):
        // v0[3] v1[3] v2[3] Le[3] cdf pdf.
        float n[3];
        const float a  = TriArea(rec, rec + 3, rec + 6, n);
        float nx = n[0], ny = n[1], nz = n[2];
        if (a < 1e-4f)
            continue;                             // degenerate triangle emits nothing
        const float cx = (rec[0] + rec[3] + rec[6]) * (1.0f / 3.0f);
        const float cy = (rec[1] + rec[4] + rec[7]) * (1.0f / 3.0f);
        const float cz = (rec[2] + rec[5] + rec[8]) * (1.0f / 3.0f);

        // The triangle's room: the subsector its face looks into (a wall's tri_ss).
        const int32_t ss  = (size_t)e < g.staticEmitSs.size() ? g.staticEmitSs[(size_t)e] : -1;
        int32_t sec = -1;
        if (ss >= 0 && (size_t)ss < g.subSecSector.size())
            sec = g.subSecSector[(size_t)ss];
        // Turn the normal the way the mesh says the face looks, whatever the triangle's
        // winding. DOOM-0866: the subsector's middle cannot say it. A ceiling lowered past it
        // turned over, and one on a single line has its middle on that line.
        const rb_vertex_t& face = g.levelMesh->verts[(size_t)g.staticEmitTri[(size_t)e] * 3];
        if (nx * face.nx + ny * face.ny + nz * face.nz < 0.0f)
        { nx = -nx; ny = -ny; nz = -nz; }

        const int64_t kx = (int64_t)floorf(cx / lattice);
        const int64_t ky = (int64_t)floorf(cy / lattice);
        const int64_t kz = (int64_t)floorf(cz / lattice);
        uint64_t key = ((uint64_t)(kx & 0x1FFFFF) << 42)
                     | ((uint64_t)(ky & 0x1FFFFF) << 21)
                     |  (uint64_t)(kz & 0x1FFFFF);
        // A second room, a second light.
        const int32_t room = byFacing ? 6 * (sec + 1) + FogLightFacing(nx, ny, nz) : sec;
        const std::pair<uint64_t, int32_t> cellRoom(key, room);

        auto it = byCell.find(cellRoom);
        int  ci;
        if (it == byCell.end())
        {
            ci = (int)out.size();
            byCell.emplace(cellRoom, ci);
            RbLightCluster z = {};
            z.sector = sec;
            out.push_back(z);
        }
        else
            ci = it->second;
        if (emitCluster)
            (*emitCluster)[(size_t)e] = ci;

        // DOOM-0330: a liquid's fog-only gain goes on here, per TRIANGLE rather than per
        // cluster, so a cell that mixes slime with a wall panel scales only the slime's share.
        const float fogGain = (size_t)e < g.staticEmitFogGain.size() ? g.staticEmitFogGain[(size_t)e] : 1.0f;
        float col[3];
        RasterLightColour(&rec[NEE_EMIT_LE], a, 0.0f, col);

        RbLightCluster& L = out[(size_t)ci];
        // Le is RADIANCE (emissive_derive.h: palette mean x kEmissiveScale). A point
        // light wants INTENSITY, which is radiance x area — so a big light panel really
        // does glow more than a small one, without a size dial to set.
        L.x  += cx * a;  L.y += cy * a;  L.z += cz * a;   // area-weighted centroid
        for (int k = 0; k < 3; k++)
        {
            L.fogI[k] += rec[NEE_EMIT_LE + k] * a * fogGain;       // intensity = sum(Le * area)
            L.col[k]  += col[k];
        }
        L.nx += nx; L.ny += ny; L.nz += nz;               // |n| = 2 * area: area-weighted
        L.area += a;
    }
    for (RbLightCluster& L : out)
    {
        const float inv = 1.0f / L.area;
        L.x *= inv; L.y *= inv; L.z *= inv;
    }
    return out;
}

// The fog's lights: the shared clusters, each with a reach, and none that carries no
// light. A material can be in the emitter set with a black Le (INV-7's derive mechanism
// keys on Le > 0 per material, and a cluster can still average to nothing), and a zero-
// intensity entry would otherwise take one of a cell's RB_FOG_LIGHT_TRIES sight tests and
// push a real torch out of the ranking. Measured on E1M1 before this: the reported intensity
// range started at 0.
static std::vector<RbFogLight> ClusterStaticFogLights(int staticN)
{
    std::vector<RbFogLight> out;
    for (const RbLightCluster& c : ClusterStaticLights(staticN, true, RB_FOG_LIGHT_CLUSTER))
    {
        // DOOM-0478: off the panel, into its room's air, or the sight test below never
        // reaches it.
        const float at[3] = { c.x, c.y, c.z }, n[3] = { c.nx, c.ny, c.nz };
        float p[3];
        FogLightStand(at, n, [](const float* q) {
            float fz, cz;
            return RB_PointAir(q[0], q[1], &fz, &cz) && q[2] > fz && q[2] < cz;
        }, p);
        RbFogLight L = { p[0], p[1], p[2], c.fogI[0], c.fogI[1], c.fogI[2], 0.0f, 0.0f,
                         FogLightSoftR2(c.area) };
        L.lum = fmaxf(L.r, fmaxf(L.gr, L.b));
        if (L.lum <= 0.0f)
            continue;
        L.reach = sqrtf(L.lum / RB_FOG_LIGHT_CUTOFF);
        if (L.reach > RB_FOG_LIGHT_MAXREACH) L.reach = RB_FOG_LIGHT_MAXREACH;
        out.push_back(L);
    }
    return out;
}

// DOOM-0652: one light record (RASTER_LIGHT_FLOATS words) appended to `out`.
static void PackRasterLight(std::vector<uint32_t>& out, float x, float y, float z, float range,
                            const float col[3], float reach)
{
    const float f[RASTER_LIGHT_FLOATS] = { x, y, z, range, col[0], col[1], col[2], reach };
    for (float v : f)
    {
        uint32_t u;
        std::memcpy(&u, &v, sizeof u);
        out.push_back(u);
    }
}

// DOOM-0652 B2: read the map's linedefs as light blockers (RB_LightWalls) and list, for
// each grid cell, the lines whose box overlaps it, so a light gathers only the lines near
// it. Lines never move in DOOM; only the heights either side of one do.
static void BuildRasterWalls()
{
    static_assert(sizeof(rb_lwall_t) == sizeof(lgrid::Wall2D), "rb_lwall_t mirrors lgrid::Wall2D");
    static_assert((int)RB_LW_OPEN == (int)lgrid::LW_OPEN
                  && (int)RB_LW_ONESIDED == (int)lgrid::LW_ONESIDED
                  && (int)RB_LW_CLOSED == (int)lgrid::LW_CLOSED, "r_lightwall.h mirrors lgrid's wall kinds");
    const int n = std::max(RB_LightWalls(nullptr, 0), 0);
    g.rasterWalls.resize((size_t)n);
    if (n > 0) RB_LightWalls(reinterpret_cast<rb_lwall_t*>(g.rasterWalls.data()), n);
    static_assert(sizeof(rb_lwsides_t) == sizeof(lgrid::WallSides), "rb_lwsides_t mirrors lgrid::WallSides");
    g.rasterSides.resize((size_t)n);
    if (n > 0) RB_LightWallSides(reinterpret_cast<rb_lwsides_t*>(g.rasterSides.data()), n);
    g.rasterWallsDirty = false;
    g.rasterWallStamp.assign((size_t)n, 0u);
    g.rasterWallTick = 0;

    if (!lgrid::IndexWallsByCell(g.rasterGrid, g.rasterWalls, g.rasterWallAt, g.rasterWallIdx))
        printf("DOOM-0755: this map's %d lines cover too many light-grid cells; lights ignore walls.\n", n);
}

// DOOM-0652: put in cand, once each, the walls listed in the cells that the square of
// half-side R round (x, y) covers. stamp and tick dedupe across cells without clearing.
static void GatherWalls(const lgrid::Grid& gr, const std::vector<uint32_t>& at,
                        const std::vector<uint32_t>& idx, float x, float y, float R,
                        std::vector<uint32_t>& stamp, uint32_t& tick, std::vector<uint32_t>& cand)
{
    cand.clear();
    if (++tick == 0)
    {
        std::fill(stamp.begin(), stamp.end(), 0u);
        tick = 1;
    }
    if (gr.w > 0 && !at.empty())
    {
        const int x0 = lgrid::CellOf(gr, x - R, gr.ox, gr.w - 1), x1 = lgrid::CellOf(gr, x + R, gr.ox, gr.w - 1);
        const int y0 = lgrid::CellOf(gr, y - R, gr.oy, gr.h - 1), y1 = lgrid::CellOf(gr, y + R, gr.oy, gr.h - 1);
        for (int iy = y0; iy <= y1; iy++)
        for (int ix = x0; ix <= x1; ix++)
        {
            const size_t c = (size_t)iy * gr.w + ix;
            for (uint32_t k = at[c]; k < at[c + 1]; k++)
            {
                const uint32_t id = idx[k];
                if (stamp[id] == tick) continue;
                stamp[id] = tick;
                cand.push_back(id);
            }
        }
    }
}

// DOOM-0652 B2: draw the polar wall map of a light at (x, y) with range R into out, from
// the lines in the cells its range's square covers.
static void DrawRasterPolar(float x, float y, float R, float* out)
{
    GatherWalls(g.rasterGrid, g.rasterWallAt, g.rasterWallIdx, x, y, R,
                g.rasterWallStamp, g.rasterWallTick, g.rasterCand);
    lgrid::BuildPolarMap(x, y, R, g.rasterWalls.data(), g.rasterCand.data(),
                         (int)g.rasterCand.size(), out);
}

// DOOM-0869: draw into steps the step map of a light at (x, y, z), whose polar map is polar, and
// into signedPolar that polar map as the shader reads it: a direction that keeps an edge is negative.
static void DrawRasterSteps(float x, float y, float z, float R, const float* polar, uint32_t* steps,
                            uint32_t* signedPolar)
{
    GatherWalls(g.rasterGrid, g.rasterWallAt, g.rasterWallIdx, x, y, R,
                g.rasterWallStamp, g.rasterWallTick, g.rasterCand);
    lgrid::BuildStepMap(x, y, z, R, g.rasterWalls.data(), g.rasterSides.data(), g.rasterCand.data(),
                        (int)g.rasterCand.size(), polar, steps);
    for (uint32_t b = 0; b < lgrid::RASTER_POLAR_BINS; b++)
    {
        const float d = lgrid::StepBinSign(polar[b], &steps[b * lgrid::RASTER_STEP_SLOTS]);
        std::memcpy(&signedPolar[b], &d, sizeof d);
    }
}

// DOOM-0869: draw static light i's step map, and its signed polar map, again in g.rasterStatic,
// from its record there and g.rasterStaticPolar, and have every slot copy both.
static void RedrawStaticSteps(uint32_t i)
{
    const lgrid::Light2D& l = g.rasterStaticL2[i];
    float z;
    std::memcpy(&z, &g.rasterStatic[g.rasterLightsAt + (size_t)i * RASTER_LIGHT_FLOATS + 2], sizeof z);
    DrawRasterSteps(l.x, l.y, z, l.range, &g.rasterStaticPolar[(size_t)i * lgrid::RASTER_POLAR_BINS],
                    &g.rasterStatic[g.rasterStepsAt + (size_t)i * RASTER_STEP_WORDS],
                    &g.rasterStatic[g.rasterPolarAt + (size_t)i * lgrid::RASTER_POLAR_BINS]);
    for (std::vector<uint32_t>& stale : g.rasterStepStale) stale.push_back(i);
}

// DOOM-0652 B2: may light l, whose polar map is `map`, light any point of grid cell c? The
// cell lists ask this in place of B1's REJECT cull.
static bool RasterCellMaySee(size_t c, const float* map, const lgrid::Light2D& l)
{
    const lgrid::Grid& gr = g.rasterGrid;
    const int ix = (int)(c % (size_t)gr.w), iy = (int)(c / (size_t)gr.w);
    return lgrid::PolarBoxMaySee(map, l.x, l.y, gr.ox + (float)ix * gr.cell,
                                 gr.oy + (float)iy * gr.cell, 0.5f * gr.cell);
}

// DOOM-0652: list the static lights per cell, each left out of the cells its polar map
// shows it cannot reach, and lay the lists after the polar maps in g.rasterStatic.
// DOOM-0713: given the lights whose maps were just redrawn (a door), list only those again;
// a door in E1M1's or a busy map's hall otherwise re-walked every light, about 0.7 ms.
static lgrid::ListStats ListStaticLights(const std::vector<uint32_t>* redrawn = nullptr)
{
    const uint32_t B = lgrid::RASTER_POLAR_BINS;
    std::vector<uint32_t> cells, idx;
    const auto see = [](size_t c, uint32_t i) {
        return RasterCellMaySee(c, &g.rasterStaticPolar[(size_t)i * B], g.rasterStaticL2[i]);
    };
    const int n = (int)g.rasterStaticL2.size();
    const lgrid::ListStats st = redrawn
        ? lgrid::RelistCellLights(g.rasterGrid, g.rasterStaticL2.data(), n, lgrid::RASTER_CELL_LIGHTS,
                                  g.rasterFullLists, redrawn->data(), (int)redrawn->size(), cells, idx, see)
        : lgrid::BuildCellLists(g.rasterGrid, g.rasterStaticL2.data(), n, lgrid::RASTER_CELL_LIGHTS,
                                cells, idx, see, &g.rasterFullLists);
    g.rasterStatic.resize(g.rasterCellsAt);
    g.rasterStatic.insert(g.rasterStatic.end(), cells.begin(), cells.end());
    g.rasterIdxAt = (uint32_t)g.rasterStatic.size();
    g.rasterStatic.insert(g.rasterStatic.end(), idx.begin(), idx.end());
    g.rasterCells.swap(cells);
    return st;
}

// DOOM-0652 spec 4.1: where a cluster's raster light stands: its centre, pushed
// RASTER_LIGHT_LIFT off its own surface.
static void RasterLightAt(const RbLightCluster& c, float* x, float* y, float* z)
{
    const float nl = std::sqrt(c.nx * c.nx + c.ny * c.ny + c.nz * c.nz);
    const float k  = nl > 0.0f ? lgrid::RASTER_LIGHT_LIFT / nl : 0.0f;
    *x = c.x + c.nx * k; *y = c.y + c.ny * k; *z = c.z + c.nz * k;
}

// DOOM-0652 spec 4.1-4.4: rebuild the static part of the raster light grid: the clustered
// wall and flat lights, their polar wall maps, and each cell's list of every one that can
// reach it. Runs when the static emitter set or its Le changes (g.staticLightsDirty,
// g.staticLightLeDirty) and when the seep grid it shares appears or changes shape.
// DOOM-0653: it also keeps the clusters for the traced view's NEE cell lists and marks
// them for rebuilding (BuildNeeLists). An Le-only change keeps them: the pick reads its own
// stored pdfs, so a stale list costs noise, not bias.
static void RebuildStaticLightGrid(int staticN)
{
    g.neeDirty = true;
    g.staticLightZDirty = false;
    g.neeCx.clear();
    g.neeCy.clear();
    g.neeEmitCluster.clear();
    g.staticLightsDirty  = false;
    g.staticLightLeDirty = false;
    g.rasterGridGen++;
    g.rasterClusterLight.clear();
    g.rasterStatic.clear();
    g.rasterStaticL2.clear();
    g.rasterStaticPolar.clear();
    g.rasterStaticLights = 0;
    g.rasterGrid = lgrid::Grid();
    const rb_seep_t* f = g.seepField;
    if (!f || f->w <= 0 || f->h <= 0 || !(f->cell > 0.0f))
        return;                                   // no grid: mesh.frag reads no lights
    const double t0 = CpuNowMs();
    g.rasterGrid.ox = f->originX; g.rasterGrid.oy = f->originY;
    g.rasterGrid.cell = f->cell;  g.rasterGrid.w = f->w; g.rasterGrid.h = f->h;
    BuildRasterWalls();

    // The lights: one per cluster, at its centre pushed off its own surface
    // (RasterLightAt), coloured with the sum of its triangles' raster colours (spec 4.1).
    std::vector<int32_t> emitCluster;
    const auto clusters = ClusterStaticLights(staticN, false, RASTER_LIGHT_CLUSTER,
                                              &emitCluster);
    g.rasterLightsAt = 0;
    g.rasterClusterLight.assign(clusters.size(), -1);
    for (size_t ci = 0; ci < clusters.size(); ci++)
    {
        const RbLightCluster& c = clusters[ci];
        const float peak  = std::max(c.col[0], std::max(c.col[1], c.col[2]));
        const float range = lgrid::RasterLightRange(peak);
        if (!(range > 0.0f))
            continue;
        g.rasterClusterLight[ci] = (int32_t)g.rasterStaticL2.size();
        float x, y, z;
        RasterLightAt(c, &x, &y, &z);
        PackRasterLight(g.rasterStatic, x, y, z, range, c.col, 0.0f);
        g.rasterStatic.back() = lgrid::PackLightFacing(c.nx, c.ny, c.nz, c.area);
        g.rasterStaticL2.push_back(lgrid::Light2D{ x, y, range });
    }
    g.rasterStaticLights = (uint32_t)g.rasterStaticL2.size();

    // Their polar wall maps (spec 4.4), drawn on the CPU from the lines in range.
    const double tP0 = CpuNowMs();
    const size_t B = lgrid::RASTER_POLAR_BINS;
    g.rasterStaticPolar.resize((size_t)g.rasterStaticLights * B);
    for (uint32_t i = 0; i < g.rasterStaticLights; i++)
    {
        const lgrid::Light2D& l = g.rasterStaticL2[i];
        DrawRasterPolar(l.x, l.y, l.range, &g.rasterStaticPolar[(size_t)i * B]);
    }
    g.rasterPolarAt = (uint32_t)g.rasterStatic.size();
    g.rasterStatic.resize(g.rasterPolarAt + g.rasterStaticPolar.size());
    g.rasterStepsAt = (uint32_t)g.rasterStatic.size();
    g.rasterStatic.resize(g.rasterStepsAt + (size_t)g.rasterStaticLights * RASTER_STEP_WORDS);
    for (uint32_t i = 0; i < g.rasterStaticLights; i++) RedrawStaticSteps(i);
    const double tP1 = CpuNowMs();
    g.rasterCellsAt = (uint32_t)g.rasterStatic.size();
    const lgrid::ListStats st = ListStaticLights();
    // The worst list is the number RASTER_CELL_LIGHTS is sized from (spec 7 B1), and an
    // overflow is the one case where a light can step at a cell edge, so both are printed.
    printf("RB_Vulkan: DOOM-0652 raster light grid — %d emitter tris -> %u lights, "
           "%dx%d cells of %.0f, worst cell %u lights at (%.0f, %.0f) (cap %u, %u cells over), "
           "%zu walls, wall maps %.1f ms (%.1f ms in all).\n",
           staticN, g.rasterStaticLights, f->w, f->h, f->cell, st.worst,
           f->originX + (float)(st.worstCell % (size_t)f->w) * f->cell,
           f->originY + (float)(st.worstCell / (size_t)f->w) * f->cell,
           lgrid::RASTER_CELL_LIGHTS, st.overflow, g.rasterWalls.size(), tP1 - tP0, CpuNowMs() - t0);
    fflush(stdout);

    // DOOM-0653: the clusters the traced view's NEE lists rank (BuildNeeLists).
    for (const RbLightCluster& c : clusters) { g.neeCx.push_back(c.x); g.neeCy.push_back(c.y); }
    g.neeEmitCluster.swap(emitCluster);
}

static void UploadNeeLists();

// DOOM-0653 spec 4.1: build the traced view's NEE cell lists when the static grid changed,
// and upload them. The clusters are the raster grid's; each cell ranks them by their
// estimate there, and a cluster's raster polar map culls the cells it cannot reach.
static void BuildNeeLists()
{
    if (!g.neeDirty)
        return;
    g.neeDirty = false;
    g.neeLists.clear();
    const rb_seep_t* f = g.seepField;
    const int neN = std::min((int)g.neeEmitCluster.size(), (int)g.staticWgt.size());
    if (g.rasterGrid.w > 0 && f && !g.neeCx.empty())
    {
        const double t0 = CpuNowMs();
        const lgrid::ListStats ns = lgrid::BuildNeeCellLists(g.rasterGrid, g.neeCx.data(),
            g.neeCy.data(), (int)g.neeCx.size(), g.neeEmitCluster.data(), g.staticWgt.data(), neN,
            lgrid::NEE_CELL_LIGHTS, g.neeLists,
            [](size_t c, uint32_t ci) {
                const int32_t li = ci < g.rasterClusterLight.size() ? g.rasterClusterLight[ci] : -1;
                if (li < 0)
                    return true;                 // no raster light: listed on distance alone
                const lgrid::Light2D& l = g.rasterStaticL2[(size_t)li];
                const lgrid::Grid& gr = g.rasterGrid;
                if (!(lgrid::BoxDist(gr, (int)(c % (size_t)gr.w), (int)(c / (size_t)gr.w), l.x, l.y) < l.range))
                    return true;                 // past its map's range
                // In range: ask the polar map itself (spec 4.1), not the cell's raster
                // list, which an overflowed cell has cut to RASTER_CELL_LIGHTS.
                return RasterCellMaySee(c, &g.rasterStaticPolar[(size_t)li * lgrid::RASTER_POLAR_BINS], l);
            });
        printf("RB_Vulkan: DOOM-0653 NEE cell lists — %zu clusters over %d emitters, at most %u "
               "clusters in range of a cell, near (%.0f, %.0f) (cap %u, at most %u cells cut), "
               "%zu KiB, %.1f ms.\n",
               g.neeCx.size(), neN, ns.worst,
               f->originX + (float)(ns.worstCell % (size_t)f->w) * f->cell,
               f->originY + (float)(ns.worstCell / (size_t)f->w) * f->cell,
               lgrid::NEE_CELL_LIGHTS, ns.overflow, g.neeLists.size() * sizeof(uint32_t) / 1024,
               CpuNowMs() - t0);
        fflush(stdout);
    }
    UploadNeeLists();
}

// DOOM-0653: copy g.neeLists to the GPU buffer and point the seep UBO's neeAddr at it; no
// lists sets the address to 0. The megakernel may be reading both, and this runs only on a
// rebuild, so it waits for the device rather than double-buffering.
static void UploadNeeLists()
{
    if (!g.device || !g.seepUboMapped)
        return;
    Check(vkDeviceWaitIdle(g.device), "vkDeviceWaitIdle(nee lists)");
    uint64_t addr = 0;
    const VkDeviceSize bytes = (VkDeviceSize)g.neeLists.size() * sizeof(uint32_t);
    if (bytes > 0)
    {
        if (g.neeBytes < bytes)
        {
            if (g.neeBuf) vkDestroyBuffer(g.device, g.neeBuf, nullptr);
            if (g.neeMem) vkFreeMemory(g.device, g.neeMem, nullptr);
            g.neeBytes = std::max<VkDeviceSize>(bytes + bytes / 2, 64 * 1024);
            CreateRtBuffer(g.neeBytes,
                VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
                VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                &g.neeBuf, &g.neeMem, "nee lists",
                VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);   // read per sample; the CPU only writes it
            Check(vkMapMemory(g.device, g.neeMem, 0, VK_WHOLE_SIZE, 0, &g.neeMapped),
                  "vkMapMemory(nee lists)");
        }
        std::memcpy(g.neeMapped, g.neeLists.data(), (size_t)bytes);
        addr = BufferAddress(g.neeBuf);
    }
    std::memcpy((float*)g.seepUboMapped + 6, &addr, sizeof addr);   // SeepXform.neeAddr
}

// DOOM-0652 B2: a plane moved, so re-read which lines block, and their heights. Redraw the step
// map of every static light in range of a line that moved (DOOM-0869). Where a door shut or
// opened, redraw the polar maps in range of it too and list the cells again.
// The moving lights redraw theirs on the next frame (rasterWallsGen).
static void RefreshRasterWalls()
{
    g.rasterWallsDirty = false;
    const size_t n = g.rasterWalls.size();
    if (n == 0 || (size_t)RB_LightWalls(nullptr, 0) != n)
        return;
    static std::vector<lgrid::Wall2D> now;
    now.resize(n);
    RB_LightWalls(reinterpret_cast<rb_lwall_t*>(now.data()), (int)n);
    static std::vector<lgrid::WallSides> nowSides;
    nowSides.resize(n);
    RB_LightWallSides(reinterpret_cast<rb_lwsides_t*>(nowSides.data()), (int)n);
    std::vector<uint32_t> flipped, moved;
    for (size_t i = 0; i < n; i++)
    {
        // A flip is a move too, even where no height shows it: a line between two open skies
        // records none (RB_LW_SKY).
        const bool flip = now[i].kind != g.rasterWalls[i].kind;
        if (flip || std::memcmp(&nowSides[i], &g.rasterSides[i], sizeof nowSides[i]) != 0)
        {
            g.rasterSides[i] = nowSides[i];
            moved.push_back((uint32_t)i);
        }
        if (flip)
        {
            g.rasterWalls[i].kind = now[i].kind;
            flipped.push_back((uint32_t)i);
        }
    }
    if (moved.empty())
        return;
    g.rasterWallsGen++;                           // the moving lights' maps are stale too
    const double t0 = CpuNowMs();
    const auto inRange = [](const lgrid::Light2D& l, const std::vector<uint32_t>& ids) {
        for (uint32_t id : ids)
        {
            const lgrid::Wall2D& w = g.rasterWalls[id];
            if (RB_SeepPointSegDist(l.x, l.y, w.x1, w.y1, w.x2, w.y2) < l.range) return true;
        }
        return false;
    };
    const size_t B = lgrid::RASTER_POLAR_BINS;
    static std::vector<uint32_t> redrawn;
    redrawn.clear();
    for (uint32_t i = 0; i < g.rasterStaticLights; i++)
    {
        const lgrid::Light2D& l = g.rasterStaticL2[i];
        if (!inRange(l, moved))
            continue;
        if (!inRange(l, flipped))
        {
            RedrawStaticSteps(i);
            continue;
        }
        float* map = &g.rasterStaticPolar[(size_t)i * B];
        DrawRasterPolar(l.x, l.y, l.range, map);
        RedrawStaticSteps(i);
        redrawn.push_back(i);
    }
    if (flipped.empty())
        return;                                   // only step maps changed: the cells stand
    lgrid::ListStats st{};
    if (!redrawn.empty())
    {
        st = ListStaticLights(&redrawn);   // only the redrawn lights' cells change (DOOM-0713)
        g.rasterGridGen++;
    }
    // DOOM-0652 INV-3: a re-list can overflow cells the load did not, so it is counted too.
    printf("RB_Vulkan: DOOM-0652 %zu line(s) shut or opened, %u light wall maps redrawn, "
           "%u cells over the cap (%.2f ms).\n",
           flipped.size(), (uint32_t)redrawn.size(), st.overflow, CpuNowMs() - t0);
    fflush(stdout);
}

// DOOM-0436 / DOOM-0652: an animated flat or a switch changed only some emitters' Le, so
// the same triangles cluster into the same lights. Rewrite each listed light's colour and
// keep its range, wall map and the cell lists: E1M1's nukage does this several times a
// second, and a full rebuild there is a millisecond and a fresh copy of every cell row. A
// light keeps the range its first colour gave it, so its window still ends at zero (INV-2).
static void RefreshStaticLightColours(int staticN)
{
    g.staticLightLeDirty = false;
    // The rebuild kept each emitter's cluster (g.neeEmitCluster), so the colours are summed
    // through it rather than clustering again (DOOM-0679): same emitters, same order, so
    // the same sums ClusterStaticLights makes.
    const int n = std::min(staticN, (int)(g.staticEmit.size() / NEE_EMIT_STRIDE));
    if (g.neeEmitCluster.size() != (size_t)staticN || n != staticN || !g.emitMapped)
    {
        RebuildStaticLightGrid(staticN);          // not the same clusters after all
        return;
    }
    static std::vector<float> col;
    col.assign(g.rasterClusterLight.size() * 3, 0.0f);
    for (int e = 0; e < n; e++)
    {
        const int32_t ci = g.neeEmitCluster[(size_t)e];
        if (ci < 0 || (size_t)ci >= g.rasterClusterLight.size())
            continue;
        float c[3];
        const float* er = &g.staticEmit[(size_t)e * NEE_EMIT_STRIDE];
        RasterLightColour(er + NEE_EMIT_LE, TriArea(er, er + 3, er + 6), 0.0f, c);
        for (int k = 0; k < 3; k++) col[(size_t)ci * 3 + k] += c[k];
    }
    for (size_t ci = 0; ci < g.rasterClusterLight.size(); ci++)
    {
        const int32_t li = g.rasterClusterLight[ci];
        if (li < 0)
            continue;
        uint32_t* rec = &g.rasterStatic[g.rasterLightsAt + (size_t)li * RASTER_LIGHT_FLOATS];
        std::memcpy(&rec[4], &col[ci * 3], 3 * sizeof(float));
    }
    g.rasterColourGen++;
}

// DOOM-0713: some lit faces moved up or down only (a lift, a rising floor), so the lights'
// 2D picture stands: rewrite each light's height and colour and keep its range, wall map and
// the cell lists, as RefreshStaticLightColours does. A full rebuild cost about 5 ms of CPU
// (grid, then the traced view's NEE lists) every few tics while such a lift moved. The NEE
// lists keep their ranking, which a face's new area makes stale: noise, not bias (DOOM-0653
// spec 4.3). A face that changed cluster, or a cluster centre that slid across the map by
// RASTER_LIGHT_DRIFT or more (a cluster mixing faces that stretch unevenly), rebuilds.
static void RefreshStaticLightHeights(int staticN)
{
    static const float RASTER_LIGHT_DRIFT = 1.0f;     // map units; a grid cell is 64
    std::vector<int32_t> emitCluster;
    const auto clusters = ClusterStaticLights(staticN, false, RASTER_LIGHT_CLUSTER,
                                              &emitCluster);
    if (emitCluster != g.neeEmitCluster || clusters.size() != g.rasterClusterLight.size())
    {
        RebuildStaticLightGrid(staticN);
        return;
    }
    if (g.neeCx.size() != clusters.size())
    {
        RebuildStaticLightGrid(staticN);
        return;
    }
    for (size_t ci = 0; ci < clusters.size(); ci++)   // every centre, listed or not
        if (!(std::fabs(clusters[ci].x - g.neeCx[ci]) < RASTER_LIGHT_DRIFT &&
              std::fabs(clusters[ci].y - g.neeCy[ci]) < RASTER_LIGHT_DRIFT))
        {
            RebuildStaticLightGrid(staticN);
            return;
        }
    // DOOM-0868: a light's output follows its area, so a strip that grows with its lift can
    // outgrow the range it was listed at. A quarter's slack keeps a slow lift off a rebuild
    // every tic.
    for (size_t ci = 0; ci < clusters.size(); ci++)
    {
        const float* c = clusters[ci].col;
        const int32_t li = g.rasterClusterLight[ci];
        if (lgrid::RasterLightRange(std::max(c[0], std::max(c[1], c[2])))
            > (li < 0 ? 0.0f : 1.25f * g.rasterStaticL2[(size_t)li].range))
        {
            RebuildStaticLightGrid(staticN);
            return;
        }
    }
    for (size_t ci = 0; ci < clusters.size(); ci++)
    {
        const int32_t li = g.rasterClusterLight[ci];
        if (li < 0)
            continue;
        float x, y, z;
        RasterLightAt(clusters[ci], &x, &y, &z);
        uint32_t* rec = &g.rasterStatic[g.rasterLightsAt + (size_t)li * RASTER_LIGHT_FLOATS];
        const bool rose = std::memcmp(&rec[2], &z, sizeof(float)) != 0;
        std::memcpy(&rec[2], &z, sizeof(float));
        if (rose) RedrawStaticSteps((uint32_t)li);
        std::memcpy(&rec[4], clusters[ci].col, 3 * sizeof(float));
        rec[7] = lgrid::PackLightFacing(clusters[ci].nx, clusters[ci].ny, clusters[ci].nz, clusters[ci].area);
    }
    g.staticLightZDirty  = false;
    g.staticLightLeDirty = false;                 // the colours were rewritten too
    g.rasterColourGen++;                          // the slots copy the light table again
}

// DOOM-0652: make the current slot's light buffer hold `bytes`. The slot is the one the
// CPU build is filling, which the GPU is not reading (DOOM-0074), so it can be replaced.
static void EnsureLightSlot(VkDeviceSize bytes)
{
    const uint32_t s = g.frameSlot;
    if (g.lightSlotBytes[s] >= bytes && g.lightBufSlot[s])
        return;
    const VkDeviceSize want = std::max<VkDeviceSize>(bytes + bytes / 2, 64 * 1024);
    if (g.lightBufSlot[s]) vkDestroyBuffer(g.device, g.lightBufSlot[s], nullptr);
    if (g.lightMemSlot[s]) vkFreeMemory(g.device, g.lightMemSlot[s], nullptr);
    CreateRtBuffer(want,
        VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
        &g.lightBufSlot[s], &g.lightMemSlot[s], "light",
        VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);   // read per pixel; the CPU only writes it
    Check(vkMapMemory(g.device, g.lightMemSlot[s], 0, VK_WHOLE_SIZE, 0, &g.lightMappedSlot[s]),
          "vkMapMemory(light)");
    std::memset(g.lightMappedSlot[s], 0, RASTER_GRID_HEADER * sizeof(uint32_t));
    g.lightSlotBytes[s] = want;
    g.lightSlotGen[s]   = ~0u;                    // the static part must be written again
    g.lightSlotColGen[s] = ~0u;
    g.lightSlotDynGen[s] = ~0u;
    g.lightBuf    = g.lightBufSlot[s];
    g.lightMem    = g.lightMemSlot[s];
    g.lightMapped = g.lightMappedSlot[s];
}

// The static emitter count this frame's merged buffer holds (over-cap merges clamp it).
static int StaticLightCount()
{
    return std::min((int)g.staticWgt.size(), (int)g.emitCount);
}

// DOOM-0652/0653: keep the static light grid, and with it the traced view's NEE cell
// lists, current: rebuild it when the static set or the seep grid changed, rewrite its
// colours when only Le did, and redraw wall maps a shut or opened door changed. Both
// views call it each frame.
static void UpdateStaticLightGrid()
{
    if (!g.lightMapped || g.probeCount == 0)
        return;
    const int staticN = StaticLightCount();
    const rb_seep_t* f = g.seepField;
    const bool moved = f ? (g.rasterGrid.w != f->w || g.rasterGrid.h != f->h ||
                            g.rasterGrid.ox != f->originX || g.rasterGrid.oy != f->originY ||
                            g.rasterGrid.cell != f->cell)
                         : g.rasterGrid.w != 0;
    if (g.staticLightsDirty || moved ||
        ((g.staticLightLeDirty || g.staticLightZDirty) && g.rasterGrid.w <= 0))
        RebuildStaticLightGrid(staticN);
    else if (g.staticLightZDirty)
        RefreshStaticLightHeights(staticN);
    else if (g.staticLightLeDirty)
        RefreshStaticLightColours(staticN);
    if (g.rasterWallsDirty && g.rasterGrid.w > 0)
        RefreshRasterWalls();
}

// DOOM-0652 spec 4.3: fill this frame's raster light grid. The static part is copied
// only when it changed since this slot last held it; the moving lights (lamps, torches,
// pickups, fireballs: one light per emitter record, as before) are listed each frame in
// the cells their range reaches.
void BuildRasterPointLights(bool withFlash)
{
    if (!g.lightMapped || g.probeCount == 0)
        return;
    UpdateStaticLightGrid();
    const int emitN   = (int)g.emitCount;
    const int staticN = StaticLightCount();
    // This frame's moving sprite emitters. frameDynEmit holds every one FinalizeEmitters
    // merged, so the min never bites; it keeps a mismatch from reading past the copy.
    const int dynN = std::max(0, std::min(emitN - staticN, (int)(g.frameDynEmit.size() / NEE_EMIT_STRIDE)));

    uint32_t* out = (uint32_t*)g.lightMapped;
    if (g.rasterGrid.w <= 0)
    {
        out[RG_ON] = 0u;                           // no grid: no point lights this frame
        return;
    }

    // The moving lights. DOOM-0437: read from FinalizeEmitters' RAM copies, not the
    // write-combined mapped buffers.
    g.rasterDynRec.clear();
    g.rasterDynL2.clear();
    g.rasterDynZ.clear();
    const float*    em  = g.frameDynEmit.data();
    const float*    er  = g.frameDynReach.data();
    const int       erN = (int)g.frameDynReach.size();
    for (int d = 0; d < dynN; d++)
    {
        const float* r = &em[(size_t)d * NEE_EMIT_STRIDE];
        const float reach = d < erN ? er[d] : 0.0f;
        float col[3];
        RasterLightColour(&r[NEE_EMIT_LE], TriArea(r, r + 3, r + 6), reach, col);
        const float peak  = std::max(col[0], std::max(col[1], col[2]));
        const float range = reach > 0.0f ? reach : lgrid::RasterLightRange(peak);
        if (!(range > 0.0f))
            continue;
        const float x = (r[0] + r[3] + r[6]) * (1.0f / 3.0f);
        const float y = (r[1] + r[4] + r[7]) * (1.0f / 3.0f);
        const float z = (r[2] + r[5] + r[8]) * (1.0f / 3.0f);
        PackRasterLight(g.rasterDynRec, x, y, z, range, col, reach);
        g.rasterDynL2.push_back(lgrid::Light2D{ x, y, range });
        g.rasterDynZ.push_back(z);
    }
    // DOOM-0642 B6 (spec 4.2): while the player fires, the muzzle flash is one more moving
    // light, at full strength for A_Light1 and twice it for A_Light2 (extralight 1 or 2
    // light segments; r_backend.c scales them by 16/255). It lights the room, so no pool.
    // withFlash is false in the traced view, whose own flash lights the world and where
    // only the weapon, which skips the flash, reads the grid.
    uint32_t flashTag = 0u;
    const float flashLevel = withFlash ? g.lastView.extralight * (255.0f / 16.0f) : 0.0f;
    if (flashLevel > 0.0f)
    {
        float col[3];
        for (int k = 0; k < 3; k++)
            col[k] = RASTER_FLASH_COLOR[k] * flashLevel * RASTER_FLASH_LEVEL;
        const float range = lgrid::RasterLightRange(std::max(col[0], std::max(col[1], col[2])));
        const float x = g.lastView.x + std::cos(g.lastView.angle) * MUZZLE_FORWARD;
        const float y = g.lastView.y + std::sin(g.lastView.angle) * MUZZLE_FORWARD;
        PackRasterLight(g.rasterDynRec, x, y, g.lastView.z - MUZZLE_DROP, range, col, 0.0f);
        g.rasterDynL2.push_back(lgrid::Light2D{ x, y, range });
        g.rasterDynZ.push_back(g.lastView.z - MUZZLE_DROP);
        flashTag = (uint32_t)g.rasterDynL2.size();
    }
    // Their polar wall maps (spec 4.4) and cell lists. Both follow only the lights, the
    // walls and the static lists, and frames outnumber tics while the lights move once a
    // tic, so a frame whose lights match the last one's keeps its answer (DOOM-0679).
    const bool same = g.rasterPrevGridGen == g.rasterGridGen &&
                      g.rasterPrevWallsGen == g.rasterWallsGen &&
                      g.rasterPrevL2.size() == g.rasterDynL2.size() &&
                      (g.rasterPrevL2.empty() ||
                       std::memcmp(g.rasterPrevL2.data(), g.rasterDynL2.data(),
                                   g.rasterPrevL2.size() * sizeof(lgrid::Light2D)) == 0) &&
                      g.rasterPrevZ == g.rasterDynZ;
    if (!same)
    {
        lgrid::ClearDynLists(g.rasterDynCells, g.rasterDynTouched);
        const size_t B = lgrid::RASTER_POLAR_BINS;
        g.rasterDynPolar.resize(g.rasterDynL2.size() * B);
        g.rasterDynSteps.resize(g.rasterDynL2.size() * RASTER_STEP_WORDS);
        g.rasterDynSigned.resize(g.rasterDynPolar.size());
        for (size_t i = 0; i < g.rasterDynL2.size(); i++)
        {
            const lgrid::Light2D& l = g.rasterDynL2[i];
            DrawRasterPolar(l.x, l.y, l.range, &g.rasterDynPolar[i * B]);
            DrawRasterSteps(l.x, l.y, g.rasterDynZ[i], l.range, &g.rasterDynPolar[i * B],
                            &g.rasterDynSteps[i * RASTER_STEP_WORDS], &g.rasterDynSigned[i * B]);
        }
        g.rasterPrevStats = lgrid::BuildDynLists(g.rasterGrid, g.rasterDynL2.data(),
            (int)g.rasterDynL2.size(), g.rasterCells, lgrid::RASTER_CELL_LIGHTS,
            g.rasterDynCells, g.rasterDynIdx, g.rasterDynTouched,
            [](size_t c, uint32_t i) {
                return RasterCellMaySee(c, &g.rasterDynPolar[(size_t)i * lgrid::RASTER_POLAR_BINS],
                                        g.rasterDynL2[i]);
            });
        g.rasterPrevL2 = g.rasterDynL2;
        g.rasterPrevZ  = g.rasterDynZ;
        g.rasterDynGen++;
        g.rasterPrevGridGen = g.rasterGridGen;
        g.rasterPrevWallsGen = g.rasterWallsGen;
    }
    const lgrid::ListStats st = g.rasterPrevStats;
    // An overflow drops a light at a cell edge, so it is reported -- once a second at
    // most, since this runs every frame.
    static uint32_t lastOverMs = 0;
    if (st.overflow && SDL_GetTicks() - lastOverMs >= 1000u)
    {
        lastOverMs = SDL_GetTicks();
        printf("RB_Vulkan: DOOM-0652 raster light grid — %u cells over the cap of %u "
               "with this frame's moving lights (worst %u).\n",
               st.overflow, lgrid::RASTER_CELL_LIGHTS, st.worst);
        fflush(stdout);
    }

    // Lay the buffer out, grow this slot's copy if it is short, then write it: the static
    // block only when this slot holds an older one, the moving lights' records every frame,
    // their cells, lists and maps when they changed, and the header last.
    const uint32_t H       = RASTER_GRID_HEADER;
    const uint32_t dynAt   = H + (uint32_t)g.rasterStatic.size();
    const uint32_t dCells  = dynAt + (uint32_t)g.rasterDynRec.size();
    const uint32_t dIdx    = dCells + (uint32_t)g.rasterDynCells.size();
    const uint32_t dPolar  = dIdx + (uint32_t)g.rasterDynIdx.size();
    const uint32_t dSteps  = dPolar + (uint32_t)g.rasterDynPolar.size();
    const uint32_t end     = dSteps + (uint32_t)g.rasterDynSteps.size();
    EnsureLightSlot((VkDeviceSize)end * sizeof(uint32_t));
    out = (uint32_t*)g.lightMapped;
    const uint32_t s = g.frameSlot;
    if (g.lightSlotGen[s] != g.rasterGridGen || g.rasterStepStale[s].size() > g.rasterStaticLights)
    {
        std::memcpy(out + H, g.rasterStatic.data(), g.rasterStatic.size() * sizeof(uint32_t));
        g.lightSlotGen[s]    = g.rasterGridGen;
        g.lightSlotColGen[s] = g.rasterColourGen;
        g.rasterStepStale[s].clear();
    }
    else if (g.lightSlotColGen[s] != g.rasterColourGen)
    {
        // Only the colours moved: copy the static light table alone.
        std::memcpy(out + H + g.rasterLightsAt, &g.rasterStatic[g.rasterLightsAt],
                    (size_t)g.rasterStaticLights * RASTER_LIGHT_FLOATS * sizeof(uint32_t));
        g.lightSlotColGen[s] = g.rasterColourGen;
    }
    for (uint32_t i : g.rasterStepStale[s])
    {
        const size_t at = g.rasterStepsAt + (size_t)i * RASTER_STEP_WORDS;
        std::memcpy(out + H + at, &g.rasterStatic[at], RASTER_STEP_WORDS * sizeof(uint32_t));
        const size_t pat = g.rasterPolarAt + (size_t)i * lgrid::RASTER_POLAR_BINS;
        std::memcpy(out + H + pat, &g.rasterStatic[pat], lgrid::RASTER_POLAR_BINS * sizeof(uint32_t));
    }
    g.rasterStepStale[s].clear();
    if (!g.rasterDynRec.empty())
        std::memcpy(out + dynAt, g.rasterDynRec.data(), g.rasterDynRec.size() * sizeof(uint32_t));
    // The cell table spans the whole grid, so it and the lists after it are copied only when
    // this slot holds older ones or holds them elsewhere (DOOM-0679).
    if (g.lightSlotDynGen[s] != g.rasterDynGen || g.lightSlotDynAt[s] != dCells)
    {
        std::memcpy(out + dCells, g.rasterDynCells.data(), g.rasterDynCells.size() * sizeof(uint32_t));
        if (!g.rasterDynIdx.empty())
            std::memcpy(out + dIdx, g.rasterDynIdx.data(), g.rasterDynIdx.size() * sizeof(uint32_t));
        if (!g.rasterDynSigned.empty())
            std::memcpy(out + dPolar, g.rasterDynSigned.data(), g.rasterDynSigned.size() * sizeof(uint32_t));
        if (!g.rasterDynSteps.empty())
            std::memcpy(out + dSteps, g.rasterDynSteps.data(), g.rasterDynSteps.size() * sizeof(uint32_t));
        g.lightSlotDynGen[s] = g.rasterDynGen;
        g.lightSlotDynAt[s]  = dCells;
    }

    uint32_t hd[RASTER_GRID_HEADER] = {};
    const float hf[3] = { g.rasterGrid.ox, g.rasterGrid.oy, 1.0f / g.rasterGrid.cell };
    std::memcpy(hd, hf, sizeof hf);
    hd[RG_W]             = (uint32_t)g.rasterGrid.w;
    hd[RG_H]             = (uint32_t)g.rasterGrid.h;
    hd[RG_IDX]           = H + g.rasterIdxAt;
    hd[RG_STATIC_LIGHTS] = H + g.rasterLightsAt;
    hd[RG_CELLS]         = H + g.rasterCellsAt;
    hd[RG_DYN_LIGHTS]    = dynAt;
    hd[RG_DYN_CELLS]     = dCells;
    hd[RG_DYN_IDX]       = dIdx;
    hd[RG_STATIC_POLAR]  = H + g.rasterPolarAt;
    hd[RG_DYN_POLAR]     = dPolar;
    hd[RG_STATIC_STEPS]  = H + g.rasterStepsAt;
    hd[RG_DYN_STEPS]     = dSteps;
    hd[RG_ON]            = 1u;
    hd[RG_FLASH]         = flashTag;
    std::memcpy(out, hd, sizeof hd);
}

// The mesh push block's floats 24..25 and 28..30: the probe and light buffers by device
// address (8-byte aligned) and the probe count. Zero addresses and count when the bake is
// absent (non-RT GPU), so mesh.vert and mesh.frag fall back to the plain sector-lit look. The
// count is gated on both addresses, so the shaders' probeCount > 0 guard never dereferences
// an unbound buffer.
static void PushBakeAddrs(float pcData[32])
{
    uint64_t probeAddr = (g.probeBuf && g.probeCount) ? BufferAddress(g.probeBuf) : 0;
    uint64_t lightAddr = (g.lightBuf && g.probeCount) ? BufferAddress(g.lightBuf) : 0;
    uint32_t probeN    = (probeAddr && lightAddr) ? g.probeCount : 0u;
    std::memcpy(&pcData[24], &probeAddr, sizeof(uint64_t));
    std::memcpy(&pcData[28], &lightAddr, sizeof(uint64_t));
    std::memcpy(&pcData[30], &probeN,    sizeof(uint32_t));
}

// The mesh push block (formulas/mesh_push.glsl), every float of it, for the rasterised world
// and for the weapon over the trace. fixedMode is the powerup look, RB_FIXED_*.
// DOOM-0390: the command buffer is reset every frame, so a float left unwritten is undefined.
static void FillMeshPush(float pcData[32], uint32_t fixedMode)
{
    // The MVP, then the muzzle-flash brighten (mesh.vert adds it to every
    // shade) and the view yaw (mesh.frag pans the sky by it).
    std::memcpy(pcData, g.viewProj, 16 * sizeof(float));
    pcData[16] = g.lastView.extralight;
    pcData[17] = g.lastView.angle;
    pcData[18] = g.lastView.x;     // camera world pos: distance light falloff
    pcData[19] = g.lastView.y;
    pcData[20] = g.lastView.z;
    // Material-id offsets (ints, reinterpreted into the float buffer): the
    // fragment shader maps per-category texnum -> unified bindless-array id.
    std::memcpy(&pcData[21], &g.matNumWall, sizeof(int));
    std::memcpy(&pcData[22], &g.matNumFlat, sizeof(int));
    pcData[23] = rb_flashlight ? 1.0f : 0.0f;   // DOOM-0044 raster cone; the weapon skips it
    // DOOM-0170 L1a/L1b: baked-probe indirect bounce + the light grid's point lights.
    PushBakeAddrs(pcData);
    // DOOM-0509: the sky tint as packUnorm4x8 lays it out, for the mist below the horizon.
    const float*   tint  = LevelSkyTint();
    const uint32_t tint8 = (uint32_t)std::lround(tint[0] * 255.0f)
                         | (uint32_t)std::lround(tint[1] * 255.0f) << 8
                         | (uint32_t)std::lround(tint[2] * 255.0f) << 16;
    std::memcpy(&pcData[26], &tint8, sizeof(uint32_t));
    pcData[27] = 0.0f;                                   // pad0
    std::memcpy(&pcData[31], &fixedMode, sizeof(uint32_t));
}

// (Re)create the fog-light buffer and point set 0's binding 6 at it. `cells` is the seep
// grid's cell count; a level with no field at all still gets a one-cell buffer, because a
// dispatched set may not have an unwritten binding and the title screen reaches the RT
// path before any map is loaded (same reason UploadSeepField stands up a 1x1 image).
void UploadFogLightGrid(const std::vector<float>& grid, uint32_t cells)
{
    const VkDeviceSize want = (VkDeviceSize)(cells ? cells : 1u)
                            * RB_FOG_LIGHTS_PER_CELL * RB_FOG_LIGHT_FLOATS * sizeof(float);

    if (g.fogLightBytes < want)
    {
        if (g.fogLightMapped) { vkUnmapMemory(g.device, g.fogLightMem); g.fogLightMapped = nullptr; }
        if (g.fogLightBuf)    { vkDestroyBuffer(g.device, g.fogLightBuf, nullptr); g.fogLightBuf = VK_NULL_HANDLE; }
        if (g.fogLightMem)    { vkFreeMemory(g.device, g.fogLightMem, nullptr);    g.fogLightMem = VK_NULL_HANDLE; }
        CreateRtBuffer(want, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                       VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                       &g.fogLightBuf, &g.fogLightMem);
        Check(vkMapMemory(g.device, g.fogLightMem, 0, VK_WHOLE_SIZE, 0, &g.fogLightMapped),
              "vkMapMemory(fog lights)");
        g.fogLightBytes = want;
    }

    std::memset(g.fogLightMapped, 0, (size_t)g.fogLightBytes);
    if (!grid.empty())
        std::memcpy(g.fogLightMapped, grid.data(),
                    std::min((size_t)g.fogLightBytes, grid.size() * sizeof(float)));

    if (g.rtDs == VK_NULL_HANDLE)
        return;
    VkDescriptorBufferInfo bi = {};
    bi.buffer = g.fogLightBuf;
    bi.offset = 0;
    bi.range  = VK_WHOLE_SIZE;
    VkWriteDescriptorSet w = {};
    w.sType           = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    w.dstSet          = g.rtDs;
    w.dstBinding      = 6;
    w.descriptorCount = 1;
    w.descriptorType  = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    w.pBufferInfo     = &bi;
    vkUpdateDescriptorSets(g.device, 1, &w, 0, nullptr);
}

// DOOM-0651: bake g.seepVis, how much outdoor air each seep cell can see
// (RB_SkyVisCell). The fog's sky light is graded by the seep distance, which follows
// open space round corners; this is the line-of-sight half. Open-sky cells read 1.
// Roofed air the flood never reached reads 0 without testing: no outdoor air is
// connected to it at all. Marked stale wherever the fog lights are re-baked, and baked
// by RecordSeepRefresh -- the same sight-test window -- only while the room light is off.
struct SkyVisCtx { const rb_seep_t* f; float tz; };

static int SkyVisOutdoor(void* ctx, int ix, int iy)
{
    const rb_seep_t* f = static_cast<SkyVisCtx*>(ctx)->f;
    return f->sky[(size_t)iy * f->w + ix] > 0.5f && RB_SeepCellAir(f, ix, iy, nullptr, nullptr);
}

static int SkyVisSight(void* ctx, float x, float y, int ix, int iy)
{
    const SkyVisCtx* c = static_cast<SkyVisCtx*>(ctx);
    float fz, cz;
    if (!RB_SeepCellAir(c->f, ix, iy, &fz, &cz))
        return 0;
    return P_CheckSightTrace(SightFixed(x), SightFixed(y), SightFixed(c->tz),
                             SightFixed(c->f->originX + ix * c->f->cell),
                             SightFixed(c->f->originY + iy * c->f->cell),
                             SightFixed(fz), SightFixed(cz));
}

void BuildSkyVis()
{
    const rb_seep_t* f = g.seepField;
    if (!f || g.seepVis.size() != (size_t)f->w * f->h)
        return;
    const double t0 = CpuNowMs();
    int tested = 0, blind = 0;
    for (int iy = 0; iy < f->h; iy++)
    for (int ix = 0; ix < f->w; ix++)
    {
        const size_t c = (size_t)iy * f->w + ix;
        float fz, cz;
        if (f->sky[c] > 0.5f)                { g.seepVis[c] = 1.0f; continue; }
        if (f->d[c] >= RB_SEEP_DMAX ||
            !RB_SeepCellAir(f, ix, iy, &fz, &cz)) { g.seepVis[c] = 0.0f; continue; }
        SkyVisCtx ctx = { f, FogTestZ(fz, cz) };
        g.seepVis[c] = RB_SkyVisCell(ix, iy, f->w, f->h, f->cell, f->originX, f->originY,
                                     SkyVisOutdoor, SkyVisSight, &ctx);
        tested++;
        if (g.seepVis[c] == 0.0f) blind++;
    }
    g.skyVisNeedsCopy = true;
    // `blind` is the cheap proof: roofed air the flood reached that sees no outdoor air.
    // Zero on a map with corridors means the sight test is passing everything.
    printf("RB_Vulkan: DOOM-0651 fog sky view — %d seeped cells tested, %d see no outdoor air "
           "(%.1f ms).\n", tested, blind, CpuNowMs() - t0);
    fflush(stdout);
}

// DOOM-0316: bake g.liquidAir, the mist over the level's liquids (RB_BuildLiquidAir), and
// set the flag that lets the march skip it on a level with none. RecordSeepRefresh copies it.
static void BuildLiquidAir()
{
    const rb_seep_t* f  = g.seepField;
    const double     t0 = CpuNowMs();
    g.liquidAir.resize((size_t)f->w * f->h * kLiquidAirChannels);
    // An empty map keeps the last level's field, whose cells name sectors that are gone.
    const bool here = g.levelMesh && RB_BuildLiquidAir(f, g.liquidAir.data());
    ((float*)g.seepUboMapped)[kSeepXformMist] = here ? 1.0f : 0.0f;
    g.liquidMist         = here;
    g.liquidAirNeedsCopy = here;
    if (!here)
        return;
    int misty = 0;
    for (size_t c = 0; c < g.liquidAir.size(); c += kLiquidAirChannels)
        if (g.liquidAir[c] > 0.0f) misty++;
    printf("RB_Vulkan: DOOM-0316 liquid mist — %d misty cells (%.1f ms).\n", misty, CpuNowMs() - t0);
    fflush(stdout);
}

// One seep cell's air span, as RB_SeepCellAir answers it.
struct FogAir { float fz, cz; int air; };

// DOOM-0359: one fog-light bake, kept between calls so a re-bake can be spread over
// frames. Spec DOOM-0011 4.4 gates one bake at 6 ms and says to slice it when it is
// longer; E3M6 and MAP24 measured 9.5 and 7.7 ms. Only the level-load bake runs to the
// end in one call.
struct FogLightBake
{
    bool                               active = false;   // a sliced bake is under way
    int                                row    = 0;       // next seep-grid row to bake
    int                                frames = 0;       // frames it has run on
    double                             ms = 0.0;         // CPU time, all frames
    double                             frameMs = 0.0, longestMs = 0.0;   // this frame's, worst frame's
    std::vector<RbFogLight>            lights;
    std::vector<std::vector<int>>      bins;             // light indices per bin of cells
    int                                binW = 0;
    std::vector<float>                 grid;
    std::vector<std::pair<float, int>> cand;             // (unoccluded score, light index)
    int    lit = 0, sightTests = 0, air = 0, candCells = 0;
    double statMin = 0.0, statMed = 0.0, statMax = 0.0;
    // DOOM-0806: the map as it was when the bake began, for a bake that must finish
    // while planes keep moving. A sector's heights are what the sight tests read; `air`
    // is the seep field's per-cell geometry, which each moving frame rewrites.
    bool                               held = false;
    std::vector<int>                   floorZ, ceilZ;   // fixed_t, per sector
    std::vector<FogAir>                air0;
};
static FogLightBake s_fogBake;
static const int    kFogLightBin = 8;                    // seep cells per light-bin side

static void FogLightBakeTimed(double t0)
{
    const double ms = CpuNowMs() - t0;
    s_fogBake.ms      += ms;
    s_fogBake.frameMs += ms;
}

static void FogLightBakeEndFrame()
{
    s_fogBake.longestMs = std::max(s_fogBake.longestMs, s_fogBake.frameMs);
    s_fogBake.frameMs   = 0.0;
    s_fogBake.frames++;
}

// Starts a bake of the per-cell torch list for the current level: clusters the lights and
// bins them. It needs the seep field (which owns the grid and its per-cell geometry) and
// the static emitter set. Without them it uploads an empty grid and returns false; the
// shader's reach == 0 test then skips every slot, so the fog is exactly its pre-L3 self.
// Otherwise it marks the DOOM-0651 sky-visibility map stale (g.skyVisNeedsBake), so
// RecordSeepRefresh rebakes that on the same triggers, and builds the DOOM-0316 liquid
// mist, whose time counts against the frame's budget as the rest of this does.
static bool FogLightBakeBegin()
{
    s_fogBake = FogLightBake();
    FogLightBake&    b = s_fogBake;
    const rb_seep_t* f = g.seepField;
    const uint32_t   cells = (f ? (uint32_t)(f->w * f->h) : 0u);

    if (!g.rtEnabled || !f || cells == 0)
    {
        UploadFogLightGrid(b.grid, cells);
        return false;
    }

    g.skyVisNeedsBake = true;   // DOOM-0651: same triggers; RecordSeepRefresh bakes it

    const double t0 = CpuNowMs();
    BuildLiquidAir();
    b.lights = ClusterStaticFogLights((int)g.staticWgt.size());
    b.grid.assign((size_t)cells * RB_FOG_LIGHTS_PER_CELL * RB_FOG_LIGHT_FLOATS, 0.0f);
    // Intensity stats, and the MEDIAN is the load-bearing one: kTorchShaftStrength is set
    // against a typical light, not the brightest. Tuning it against the maximum was tried
    // first and left every ordinary wall panel about 17x too dim to see (measured on E1M1,
    // where one lava-lit cluster is 83741 against a median of a few thousand).
    if (!b.lights.empty())
    {
        std::vector<float> lums;
        lums.reserve(b.lights.size());
        for (size_t i = 0; i < b.lights.size(); i++)
            lums.push_back(b.lights[i].lum);
        std::sort(lums.begin(), lums.end());
        b.statMin = lums.front();
        b.statMed = lums[lums.size() / 2];
        b.statMax = lums.back();
    }

    // DOOM-0359: bin the lights by the cells their reach covers, so a cell scores only the
    // lights near it instead of every light on the map (E3M6: 499 lights over 7639 air
    // cells, about a third of a door's re-bake). Exact: a light whose reach misses a
    // cell's centre in XY misses it in 3D too, so score() was 0 for it. Each bin keeps
    // its lights in index order, so a cell's candidates come out as the same sequence.
    b.binW = (f->w + kFogLightBin - 1) / kFogLightBin;
    const int binH = (f->h + kFogLightBin - 1) / kFogLightBin;
    b.bins.resize((size_t)b.binW * binH);
    auto cellSpan = [&](float centre, float reach, float origin, int n, int* lo, int* hi) {
        *lo = std::max(0,     (int)std::floor((centre - reach - origin) / f->cell));
        *hi = std::min(n - 1, (int)std::ceil ((centre + reach - origin) / f->cell));
    };
    for (size_t li = 0; li < b.lights.size(); li++)
    {
        int x0, x1, y0, y1;
        cellSpan(b.lights[li].x, b.lights[li].reach, f->originX, f->w, &x0, &x1);
        cellSpan(b.lights[li].y, b.lights[li].reach, f->originY, f->h, &y0, &y1);
        if (x0 > x1 || y0 > y1)
            continue;                            // its reach misses the grid
        for (int by = y0 / kFogLightBin; by <= y1 / kFogLightBin; by++)
            for (int bx = x0 / kFogLightBin; bx <= x1 / kFogLightBin; bx++)
                b.bins[(size_t)by * b.binW + bx].push_back((int)li);
    }

    FogLightBakeTimed(t0);
    return true;
}

// DOOM-0806: trades the live sector heights for the held bake's, and back on the next
// call. Only ever called in pairs around the rows, on the game's own thread between tics.
static void FogLightBakeSwapHeights()
{
    RB_SwapSectorHeights(s_fogBake.floorZ.data(), s_fogBake.ceilZ.data());
}

// DOOM-0806: keeps the map's state in the bake just begun.
static void FogLightBakeHold()
{
    FogLightBake&    b  = s_fogBake;
    const rb_seep_t* f  = g.seepField;
    const double     t0 = CpuNowMs();
    b.held = true;
    b.floorZ.resize((size_t)numsectors);
    b.ceilZ.resize((size_t)numsectors);
    RB_CopySectorHeights(b.floorZ.data(), b.ceilZ.data());
    b.air0.resize((size_t)f->w * f->h);
    for (int iy = 0; iy < f->h; iy++)
        for (int ix = 0; ix < f->w; ix++)
        {
            FogAir& a = b.air0[(size_t)iy * f->w + ix];
            a.air = RB_SeepCellAir(f, ix, iy, &a.fz, &a.cz);
        }
    FogLightBakeTimed(t0);
}

// Bakes rows until the budget is spent; returns true once the last row is done.
static bool FogLightBakeRows(double budgetMs)
{
    FogLightBake&    b  = s_fogBake;
    const rb_seep_t* f  = g.seepField;
    const double     t0 = CpuNowMs();
    // Ranking key, and it is deliberately the SAME curve the shader evaluates
    // (torchInscatter), so a cell keeps the lights that give its air the most. Phase is left
    // out — it depends on the view ray, which the bake does not have, and it is a per-sample
    // factor common to every light anyway.
    auto score = [&](const RbFogLight& L, float d2) -> float {
        const float r2 = L.reach * L.reach;
        if (d2 >= r2) return 0.0f;
        const float win = 1.0f - (d2 / r2) * (d2 / r2);   // squared below, as torchInscatter does
        return L.lum * win * win / (d2 + L.softR2);
    };

    if (b.held)
        FogLightBakeSwapHeights();
    for (; b.row < f->h && CpuNowMs() - t0 < budgetMs; b.row++)
    {
        const int iy = b.row;
        for (int ix = 0; ix < f->w; ix++)
        {
            float fz, cz;
            if (b.held)
            {
                const FogAir& a = b.air0[(size_t)iy * f->w + ix];
                if (!a.air)
                    continue;
                fz = a.fz;
                cz = a.cz;
            }
            else if (!RB_SeepCellAir(f, ix, iy, &fz, &cz))
                continue;                            // wall, void or shut door: no air to light
            b.air++;
            const float cx = f->originX + ix * f->cell;
            const float cy = f->originY + iy * f->cell;
            // Test where the fog actually is, not where the light is: a knee-high indoor pool
            // (kFogIndoorPool).
            const float tz = FogTestZ(fz, cz);

            b.cand.clear();
            for (const int li : b.bins[(size_t)(iy / kFogLightBin) * b.binW + ix / kFogLightBin])
            {
                const RbFogLight& L = b.lights[(size_t)li];
                const float dx = L.x - cx, dy = L.y - cy, dz = L.z - tz;
                const float d2 = dx * dx + dy * dy + dz * dz;
                const float s  = score(L, d2);
                if (s > 0.0f)
                    b.cand.emplace_back(s, li);
            }
            if (!b.cand.empty()) b.candCells++;
            if (b.cand.empty())
                continue;
            std::sort(b.cand.begin(), b.cand.end(),
                      [](const std::pair<float,int>& p, const std::pair<float,int>& q) {
                          return p.first > q.first;
                      });

            // Sight-test the best few and keep the first RB_FOG_LIGHTS_PER_CELL that any part
            // of this cell can actually see. Ranking before testing is what bounds the bake:
            // a map with hundreds of emitters pays the same handful of BSP walks per cell as
            // one with a dozen.
            const int probes = (int)std::min((size_t)RB_FOG_LIGHT_TRIES, b.cand.size());
            uint32_t  kept   = 0;
            float*    slot   = &b.grid[((size_t)iy * f->w + ix)
                                       * RB_FOG_LIGHTS_PER_CELL * RB_FOG_LIGHT_FLOATS];
            for (int c = 0; c < probes && kept < RB_FOG_LIGHTS_PER_CELL; c++)
            {
                const RbFogLight& L = b.lights[(size_t)b.cand[(size_t)c].second];
                int seen = 0;
                for (int sy = 0; sy < RB_FOG_LIGHT_SUBS; sy++)
                for (int sx = 0; sx < RB_FOG_LIGHT_SUBS; sx++)
                {
                    // Sub-lattice inside the cell, at the quarter points. A sample that lands
                    // inside a wall simply fails the trace, which is what grades the edge.
                    const float ox = ((sx + 0.5f) / RB_FOG_LIGHT_SUBS - 0.5f) * f->cell;
                    const float oy = ((sy + 0.5f) / RB_FOG_LIGHT_SUBS - 0.5f) * f->cell;
                    b.sightTests++;
                    if (P_CheckSightTrace(SightFixed(cx + ox), SightFixed(cy + oy), SightFixed(tz),
                                          SightFixed(L.x), SightFixed(L.y),
                                          SightFixed(L.z - 8.0f), SightFixed(L.z + 8.0f)))
                        seen++;
                }
                if (!seen)
                    continue;
                const float vis = (float)seen / (float)(RB_FOG_LIGHT_SUBS * RB_FOG_LIGHT_SUBS);
                float* e = slot + kept * RB_FOG_LIGHT_FLOATS;
                e[0] = L.x;  e[1] = L.y;  e[2] = L.z;  e[3] = L.reach;
                e[4] = L.r * vis;  e[5] = L.gr * vis;  e[6] = L.b * vis;  e[7] = L.softR2;
                kept++;
            }
            if (kept)
                b.lit++;
        }
    }
    if (b.held)
        FogLightBakeSwapHeights();
    FogLightBakeTimed(t0);
    return b.row >= f->h;
}

// Uploads the finished grid and prints the bake's line.
static void FogLightBakeFinish()
{
    FogLightBake&  b     = s_fogBake;
    const uint32_t cells = (uint32_t)(g.seepField->w * g.seepField->h);
    const double   t0    = CpuNowMs();
    // DOOM-0296: the upload is inside the measurement, not after it. At level load the
    // distinction never mattered; once this runs per settled door it does -- the memset and
    // the ~225 KB memcpy into host-coherent (write-combined) memory are part of the hitch a
    // player feels, and quoting the bake alone would be a partial number presented as the
    // event cost. Spec DOOM-0011 4.4 gates the longest frame at <= 6 ms.
    UploadFogLightGrid(b.grid, cells);
    FogLightBakeTimed(t0);
    FogLightBakeEndFrame();
    // The counts are the cheap proof the bake did what it claims. "0 lit cells" with a
    // non-zero light count means the sight test is rejecting everything (a bad z, or a
    // grid/world transform mismatch) — which on screen looks exactly like L3 not being
    // wired in at all, and would otherwise be indistinguishable from it.
    printf("RB_Vulkan: DOOM-0011 L3 fog lights — %u emitter tris -> %u clustered lights "
           "(intensity %.0f / %.0f med / %.0f), %d air / %d with a candidate / %d lit of %u cells, %d sight tests (%.1f ms, bake+upload; %d frame%s, longest %.1f ms).\n",
           (uint32_t)g.staticWgt.size(), (uint32_t)b.lights.size(),
           b.statMin, b.statMed, b.statMax, b.air, b.candCells, b.lit, cells, b.sightTests,
           b.ms, b.frames, b.frames == 1 ? "" : "s", b.longestMs);
    fflush(stdout);
    s_fogBake = FogLightBake();                  // frees the bake's buffers
}

void CancelFogLightBake()
{
    s_fogBake = FogLightBake();
}

// A re-flood swaps the seep field. A held bake carries its own cells and the grid's
// size never changes within a level, so only a bake of the live field is stale.
void DropStaleFogLightBake()
{
    if (!s_fogBake.held)
        CancelFogLightBake();
}

// Whether a bake that holds the map state it began with is still being worked through.
bool FogLightBakeHeld()
{
    return s_fogBake.held;
}

// Runs a whole bake in one call, at level load.
void BuildFogLightGrid()
{
    if (!FogLightBakeBegin())
        return;
    FogLightBakeRows(HUGE_VAL);
    FogLightBakeFinish();
}

// DOOM-0359: a frame's row budget is a tenth of the last frame, between 2 and 5 ms. The
// last frame also uploads the grid (under 1 ms), so no frame passes the spec's 6 ms gate;
// a fast frame loses little, and a slow traced frame (~80 ms) finishes E3M6 in two.
static double FogLightSliceMs(float dt)
{
    return std::min(5.0, std::max(2.0, 100.0 * dt));
}

// A re-bake, spread over frames when it is long. holdState is for the cap path, where
// the planes are still moving: the bake finishes on the state it began with, so its
// grid is the one a single call would have made then.
void StartFogLightBake(float dt, bool holdState)
{
    if (!FogLightBakeBegin())
        return;
    if (holdState)
        FogLightBakeHold();
    s_fogBake.active = true;
    if (FogLightBakeRows(FogLightSliceMs(dt) - s_fogBake.ms))
        FogLightBakeFinish();
    else
        FogLightBakeEndFrame();
}

// Each frame: carry a sliced bake on. A plane that moved since a settle bake began has
// made its rows stale, so it is dropped; the settle path starts over once the planes
// stop. A held bake carries on whatever moves.
void ServiceFogLightBake(float dt)
{
    if (!s_fogBake.active)
        return;
    if (g.fogTimer.armed && !s_fogBake.held)
    {
        CancelFogLightBake();
        return;
    }
    if (FogLightBakeRows(FogLightSliceMs(dt)))
        FogLightBakeFinish();
    else
        FogLightBakeEndFrame();
}

// Make this command buffer's earlier device writes visible to the host, for a buffer
// the CPU maps and reads once the submit has been waited on. The wait is not enough on
// its own: a fence's (or vkQueueWaitIdle's) memory dependency covers device access
// only, so the spec ("Fences", and "Host Access Types") requires a barrier into
// HOST_READ before the host may read what the GPU wrote. Every GPU-to-host readback
// here -- the GI bake check, -rtverify, -shotverify and the dev screenshot -- ends
// its recording with one.
static void RecordHostReadBarrier(VkCommandBuffer cb, VkPipelineStageFlags srcStage,
                                  VkAccessFlags srcAccess)
{
    VkMemoryBarrier mb = {};
    mb.sType         = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
    mb.srcAccessMask = srcAccess;
    mb.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
    vkCmdPipelineBarrier(cb, srcStage, VK_PIPELINE_STAGE_HOST_BIT, 0,
                         1, &mb, 0, nullptr, 0, nullptr);
}

// Make every device write from an earlier submit visible to this command buffer. Waiting
// on the earlier submit is not enough: the wait orders the two, but a fence's memory
// dependency stops at availability. A barrier's first scope covers every command earlier
// in submission order, so recording this first closes the gap. For the one-off chains
// that wait between submits (the GI bake's bounces, -rtverify's passes).
static void RecordPriorSubmitBarrier(VkCommandBuffer cb)
{
    VkMemoryBarrier mb = {};
    mb.sType         = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
    mb.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
    mb.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                         VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 1, &mb, 0, nullptr, 0, nullptr);
}

// The bake's check on its own output (pf: the final probes, read back): per probe record,
// the SH payload (floats 4..15) counted for finiteness and non-zero energy, the mean DC
// (l=0) irradiance summed, and the INV-4 AMBIENT bound (below) taken.
struct ProbeScan {
    int      nonFinite = 0, nonZero = 0, invalid = 0;
    double   dcSum[3] = { 0, 0, 0 };
    float    giMax = 0.0f, giProbePos[3] = { 0, 0, 0 };
    uint32_t giMaxProbe = 0;
};

static ProbeScan ScanProbeReadback(const float* pf)
{
    ProbeScan out;
    const size_t rec0 = lgrid::ProbeRecBase(g.probeLattice);
    // DOOM-0331 §10 Q5 — the map's AMBIENT ceiling, which INV-4's ramp start has to clear.
    // mesh.frag writes AMBIENT = albedo * (sect + bounceShown(sect, GI_BOUNCE_STRENGTH *
    // giIrradianceAt(pos, n))), a convex blend of probes, so with albedo <= 1 (paletted art)
    // and sect <= BASE_SECTOR_DIM (kAmbientSectorMax here), map-wide
    //     AMBIENT <= AmbientBound(max over probes and normals of giEvalSH())
    // and that maximum is a closed form of the SH-L1 payload already mapped here, so
    // the bound costs one pass over data the finiteness scan is walking anyway. It is a
    // BOUND, not a sample: taken per channel independently and over every normal DOOM can
    // present -- horizontal for walls, +-Z for flats -- so it cannot read low. §4.2 called
    // this ceiling "not arithmetic"; this is the arithmetic, and a map whose number rises
    // above a preset's ramp start is the retune signal §10 Q5 wrote the branch for.
    const double kY00 = 0.282095;   // the sums are double; the bound below is float
    const float  kY00f = (float)kY00, kL1 = (2.0f / 3.0f) * 0.488603f;
    for (uint32_t i = 0; i < g.probeCount; i++)
    {
        const float* r  = &pf[rec0 + (size_t)i * lgrid::PROBE_REC];
        if (r[3] == 0.0f) { out.invalid++; continue; }             // inside solid map
        const float* sh = r + 4;                               // 12 SH floats
        for (int k = 0; k < 12; k++)
        {
            if (!std::isfinite(sh[k]))      out.nonFinite++;
            else if (sh[k] != 0.0f)         out.nonZero++;
        }
        // DC term per channel (sh[0], sh[4], sh[8]) * Y00 = average radiance.
        out.dcSum[0] += sh[0] * kY00; out.dcSum[1] += sh[4] * kY00; out.dcSum[2] += sh[8] * kY00;

        // Per channel: basis order is 1<-n.y, 2<-n.z, 3<-n.x (giEvalSH()). A horizontal
        // normal maximises sqrt(c1^2 + c3^2); a flat's normal maximises |c2|. giEvalSH
        // clamps its result to >= 0, so a negative lobe cannot lower the ceiling either.
        for (int c = 0; c < 3; c++)
        {
            const float* q = &sh[c * 4];
            if (!std::isfinite(q[0]) || !std::isfinite(q[1])
                || !std::isfinite(q[2]) || !std::isfinite(q[3]))
                continue;
            float dc    = q[0] * kY00f;
            float horiz = dc + kL1 * sqrtf(q[1] * q[1] + q[3] * q[3]);
            float vert  = dc + kL1 * fabsf(q[2]);
            float m     = fmaxf(horiz, vert);
            if (m > out.giMax)
            {
                out.giMax = m; out.giMaxProbe = i;
                const float* pos = r;
                out.giProbePos[0] = pos[0]; out.giProbePos[1] = pos[1]; out.giProbePos[2] = pos[2];
            }
        }
    }
    return out;
}

// DOOM-0477: the light every probe should hold, from bake.comp's -DBAKE_REFERENCE build:
// `passes` rounds of paths that meet up to `bounces` surfaces, averaged. 12 SH floats a
// probe, the bake's order. bp is the bake's own push, so both see the same lights; `round`
// picks the random numbers, so two calls give independent answers.
static std::vector<float> GiReference(BakePush bp, uint32_t bounces, uint32_t passes, uint32_t round)
{
    const size_t   n = (size_t)g.probeCount * 12u;
    const uint32_t SLICE = 32u;   // workgroups; far more work a probe than the bake's own
    const uint32_t groups = (g.probeCount + 63) / 64;
    VkPipeline     pipe = VK_NULL_HANDLE;
    CreateComputePipe(bake_ref_comp_spv, bake_ref_comp_spv_len, g.bakePipeLayout, "bake reference",
                      &pipe, VK_PIPELINE_CREATE_DISPATCH_BASE_BIT);
    VkBuffer       sum = VK_NULL_HANDLE, back = VK_NULL_HANDLE;
    VkDeviceMemory sumMem = VK_NULL_HANDLE, backMem = VK_NULL_HANDLE;
    const VkDeviceSize bytes = (VkDeviceSize)n * sizeof(float);
    std::vector<float> out(n, 0.0f);
    UploadAddressBuffer(out.data(), bytes, &sum, &sumMem);
    CreateRtBuffer(bytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                   VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                   &back, &backMem, "probeReference", VK_MEMORY_PROPERTY_HOST_CACHED_BIT);
    bp.probeAddr  = BufferAddress(g.probeBuf);   // for the positions and valid flags alone
    bp.directAddr = BufferAddress(sum);
    VkDescriptorSet sets[2] = { g.bakeDs, g.ds };
    for (uint32_t p = 0; p < passes; p++)
        for (uint32_t at = 0; at < groups; at += SLICE)
        {
            bp.misc[3] = (bounces << 16) | (round * passes + p);
            VkCommandBuffer cb = BeginOneTime();
            RecordPriorSubmitBarrier(cb);
            vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, pipe);
            vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, g.bakePipeLayout, 0, 2, sets, 0, nullptr);
            vkCmdPushConstants(cb, g.bakePipeLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(bp), &bp);
            vkCmdDispatchBase(cb, at, 0, 0, std::min(SLICE, groups - at), 1, 1);
            EndOneTime(cb);
        }
    VkCommandBuffer cb = BeginOneTime();
    RecordPriorSubmitBarrier(cb);
    VkBufferCopy cpy = { 0, 0, bytes };
    vkCmdCopyBuffer(cb, sum, back, 1, &cpy);
    RecordHostReadBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
    EndOneTime(cb);
    void* mapped = nullptr;
    Check(vkMapMemory(g.device, backMem, 0, VK_WHOLE_SIZE, 0, &mapped), "vkMapMemory(probeReference)");
    for (size_t i = 0; i < n; i++)
        out[i] = ((const float*)mapped)[i] / (float)passes;
    vkUnmapMemory(g.device, backMem);
    vkDestroyBuffer(g.device, sum, nullptr);
    vkFreeMemory(g.device, sumMem, nullptr);
    vkDestroyBuffer(g.device, back, nullptr);
    vkFreeMemory(g.device, backMem, nullptr);
    vkDestroyPipeline(g.device, pipe, nullptr);
    return out;
}

// `-giverify` (DOOM-0477): is the bounced light the right brightness? Compares the baked
// probes, pf, with GiReference's and prints how far off they are. bp and bounces are the
// bake's. Returns whether they agree, which is the run's exit status. On seven maps the level's
// light came out 1 to 5% low, and the probes 9 to 28% off: about what the bake's 128 rays a
// probe leave as noise (2026-12-30). The marks sit above both, so they catch a wrong bake,
// not a noisy one.
static bool GiVerify(const float* pf, const BakePush& bp, uint32_t bounces)
{
    const uint32_t PASSES = 32u;   // of 128 paths a probe, in each half
    const std::vector<float> a = GiReference(bp, bounces, PASSES, 0u),
                             b = GiReference(bp, bounces, PASSES, 1u),
                             one = GiReference(bp, 1u, PASSES, 0u);
    const size_t rec0 = lgrid::ProbeRecBase(g.probeLattice);
    double bake = 0, ref = 0, first = 0, off2 = 0, noise2 = 0, ref2 = 0;
    std::vector<double> ratio;
    std::vector<uint32_t> who;
    for (uint32_t i = 0; i < g.probeCount; i++)
    {
        const float* r = &pf[rec0 + (size_t)i * lgrid::PROBE_REC];
        if (r[3] == 0.0f) continue;                    // inside solid map
        double dcBake = 0, dcRef = 0;
        for (int k = 0; k < 12; k++)
        {
            const double x = a[(size_t)i * 12 + k], y = b[(size_t)i * 12 + k], m = 0.5 * (x + y);
            off2 += (r[4 + k] - m) * (r[4 + k] - m); noise2 += 0.25 * (x - y) * (x - y); ref2 += m * m;
            if (k % 4 == 0) { dcBake += r[4 + k]; dcRef += m; first += one[(size_t)i * 12 + k]; }
        }
        bake += dcBake; ref += dcRef;
        if (dcRef > 0) { ratio.push_back(dcBake / dcRef); who.push_back(i); }
    }
    if (ratio.empty() || !(ref > 0) || !(ref2 > 0))
    {
        printf("[giverify] VERDICT: FAIL, no probe holds any light\n");
        return false;
    }
    std::vector<size_t> order(ratio.size());
    std::iota(order.begin(), order.end(), (size_t)0);
    std::sort(order.begin(), order.end(), [&](size_t x, size_t y) { return ratio[x] < ratio[y]; });
    auto at = [&](double q) { return order[(size_t)(q * (double)(order.size() - 1))]; };
    printf("[giverify] %zu lit probes, %u bounces, %u reference paths a probe\n", ratio.size(), bounces,
           2u * PASSES * 128u);
    printf("[giverify] baked light / reference = %.4f over the level; by probe, median %.4f, 5th %.4f, 95th %.4f\n",
           bake / ref, ratio[at(0.5)], ratio[at(0.05)], ratio[at(0.95)]);
    printf("[giverify] rms difference = %.2f%% of the light (the reference's own noise: %.2f%%)\n",
           100.0 * std::sqrt(off2 / ref2), 100.0 * std::sqrt(noise2 / ref2));
    printf("[giverify] bounces after the first add %.1f%%\n", 100.0 * (ref / first - 1.0));
    for (double q : { 0.001, 0.999 })
    {
        const float* r = &pf[rec0 + (size_t)who[at(q)] * lgrid::PROBE_REC];
        printf("[giverify] %s probe: %.3f at (%.0f %.0f %.0f)\n", q < 0.5 ? "a darkest" : "a brightest",
               ratio[at(q)], r[0], r[1], r[2]);
    }
    const bool pass = std::fabs(bake / ref - 1.0) <= 0.08 && off2 / ref2 <= 0.40 * 0.40;
    printf("[giverify] VERDICT: %s\n", pass ? "PASS" : "FAIL");
    fflush(stdout);
    return pass;
}

// Run the GI bake (DOOM-0009 build step 4b-ii): dispatch bake.comp once over the
// just-placed probe buffer, filling each probe's SH-L1 radiance, then read it back
// to verify the bake produced finite, non-zero values. Called at the tail of
// BuildProbes (positions uploaded, SH zeroed) and again by ApplyLightLab. Needs the per-level TLAS + the
// materials/emitter/Le buffers, so it runs after BuildAccelerationStructures and
// BuildEmitterList. The probe buffer lives in the card's memory; the last pass copies it
// into a host-cached read buffer, whose host-read barrier makes the copy visible to the
// map once that dispatch is waited on.
void RunGiBake()
{
    if (!g.rtEnabled || g.probeBuf == VK_NULL_HANDLE || g.probeCount == 0 ||
        g.tlas == VK_NULL_HANDLE || g.bakePipeline == VK_NULL_HANDLE ||
        g.matEmisBuf == VK_NULL_HANDLE)
    {
        if (M_CheckParm("-giverify"))
        {
            fprintf(stderr, "[giverify] no ray-traced scene to check\n");
            exit(2);
        }
        return;
    }

    const double bakeT0 = CpuNowMs();
    // Point the bake set's TLAS half at this level's freshly built TLAS.
    VkWriteDescriptorSetAccelerationStructureKHR asInfo = {};
    asInfo.sType                      = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET_ACCELERATION_STRUCTURE_KHR;
    asInfo.accelerationStructureCount = 1;
    asInfo.pAccelerationStructures    = &g.tlas;
    VkWriteDescriptorSet w = {};
    w.sType           = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    w.pNext           = &asInfo;
    w.dstSet          = g.bakeDs;
    w.dstBinding      = 0;
    w.descriptorCount = 1;
    w.descriptorType  = VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR;
    vkUpdateDescriptorSets(g.device, 1, &w, 0, nullptr);

    BakePush bp = {};

    // DOOM-0642 B3: the light Things that never move or go join the bake as omni lights
    // after the static set, as a frame's sprite lights do. Restored to the static set below.
    std::vector<float> thingEmit, thingWgt;
    if (LightKindOn(LAB_LAMPS))
    {
        std::vector<rb_vertex_t> tv((size_t)SPR_EMIT_MAX * 3u);
        int nv = RB_BuildBakeLights(tv.data(), (int)tv.size());
        if (nv > (int)tv.size())
        {
            tv.resize((size_t)nv);
            nv = RB_BuildBakeLights(tv.data(), (int)tv.size());
        }
        for (int t = 0; t + 2 < nv; t += 3)
            AppendSpriteEmitter(&tv[(size_t)t], thingEmit, thingWgt);
        // DOOM-0842: a rule with no camera in it, so the same map bakes the same light.
        const int all = (int)thingWgt.size(), room = SpriteEmitRoom();
        if (all > room)
        {
            std::vector<int> keep;
            nee_keep_strongest(thingEmit.data(), thingWgt.data(), all, room, keep);
            nee_keep_records(thingEmit, NEE_EMIT_STRIDE, keep);
            nee_keep_records(thingWgt, 1, keep);
            printf("RB_Vulkan: GI bake lights — %d of %d from light Things are past the limit; "
                   "the strongest are kept.\n", all - (int)keep.size(), all);
        }
    }
    FinalizeEmitters(&thingEmit, &thingWgt);
    const uint32_t omniStart = std::min((uint32_t)g.staticWgt.size(), g.emitCount);
    printf("RB_Vulkan: GI bake lights — %u wall and floor, %u from light Things.\n",
           omniStart, g.emitCount - omniStart);

    bp.misc[0]     = g.probeCount;
    bp.misc[1]     = (uint32_t)g.matNumWall;
    bp.misc[2]     = LightKindOn(LAB_BOUNCE) ? g.emitCount : 0u;   // 0: sky fill alone
    bp.misc2[0]    = LightKindOn(LAB_BOUNCE) ? omniStart : 0u;
    std::memcpy(&bp.misc2[1], LevelSkyTint(), 3 * sizeof(float));
    bp.vertsAddr   = BufferAddress(g.vbuf);
    bp.emitAddr    = g.emitBuf ? BufferAddress(g.emitBuf) : 0;
    bp.matEmisAddr = BufferAddress(g.matEmisBuf);
    bp.spotLo[3]   = 1.0f;
    if (const rb_sky_spot_t* spot = RB_SkySpotFor(gamemode == kGameModeCommercial, gameepisode,
                                                  gamemap, numsectors, numlines))
    {
        for (int k = 0; k < 3; k++) { bp.spotLo[k] = spot->lo[k]; bp.spotHi[k] = spot->hi[k]; }
        bp.spotLo[3] = spot->gain;
    }
    // DOOM-0652 B4: pass 1 writes its direct light here and passes 2+ add it back, so
    // only pass 1 traces shadow rays. Lives for this bake only.
    VkBuffer       directBuf = VK_NULL_HANDLE;
    VkDeviceMemory directMem = VK_NULL_HANDLE;
    {
        const std::vector<float> zeros((size_t)g.probeCount * 12u, 0.0f);
        UploadAddressBuffer(zeros.data(), (VkDeviceSize)zeros.size() * sizeof(float),
                            &directBuf, &directMem);
    }
    bp.directAddr  = BufferAddress(directBuf);

    // Multi-bounce GI (user request): pass 1 bakes 1-bounce indirect; each further
    // pass feeds the previous pass's probes back in (giEnabled) for one more bounce.
    // Ping-pong probeBuf <-> probeBuf2 (read prev, write current); start so the FINAL
    // bounce lands in probeBuf (the buffer the megakernel reads): for an odd bounce
    // count that means starting the write on probeBuf. Per-frame cost does not depend on
    // the bounce count (one 8-corner blend); only this one-time bake does the extra passes.
    // DOOM-0658: the light lab's bounce switch off keeps pass 1 alone, with no emitters, so
    // the probes hold only the sky each one sees directly. Zeroing the emitters alone (as
    // outside the lab under -skyonly) still bounces the sky off every surface it lights.
    const int      MAX_BOUNCES = 3;
    static_assert(MAX_BOUNCES == 3, "the bake-done line prints three pass times");
    const bool     noBounce = LightLab() && !LightKindOn(LAB_BOUNCE);
    const int      BOUNCES  = noBounce ? 1 : MAX_BOUNCES;
    VkBuffer       wbuf = (BOUNCES & 1) ? g.probeBuf : g.probeBuf2;
    VkBuffer       rbuf = (BOUNCES & 1) ? g.probeBuf2 : g.probeBuf;
    VkDescriptorSet sets[2] = { g.bakeDs, g.ds };
    double passMs[MAX_BOUNCES] = {};
    // DOOM-0652 B4: the probes live in the card's memory, and a CPU read from there runs
    // at bus speed uncached (2.4 s for MAP24's check). The last pass copies them into
    // cached system memory, and the check below reads that copy.
    const VkDeviceSize probeBytes =
        (VkDeviceSize)(lgrid::ProbeRecBase(g.probeLattice)
                       + (size_t)g.probeCount * lgrid::PROBE_REC) * sizeof(float);
    VkBuffer       readBuf = VK_NULL_HANDLE;
    VkDeviceMemory readMem = VK_NULL_HANDLE;
    CreateRtBuffer(probeBytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                   VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                   &readBuf, &readMem, "probeRead", VK_MEMORY_PROPERTY_HOST_CACHED_BIT);
    // DOOM-0842: one submission a slice, so that no huge map's pass can outlast a driver's
    // watchdog (Windows allows 2 s). 8192 probes take about 18 ms on an RX 6600.
    const uint32_t BAKE_SLICE = 128u;   // workgroups of 64 probes
    const uint32_t groups     = (g.probeCount + 63) / 64;
    for (int b = 0; b < BOUNCES; b++)
    {
        const double passT0 = CpuNowMs();
        bp.misc[3]        = (b > 0) ? 1u : 0u;          // giEnabled on bounces 2+
        bp.probeAddr      = BufferAddress(wbuf);
        bp.prevProbeAddr  = BufferAddress(rbuf);

        for (uint32_t at = 0; at < groups; at += BAKE_SLICE)
        {
            VkCommandBuffer cb = BeginOneTime();
            if (b > 0 || at > 0)
                RecordPriorSubmitBarrier(cb);   // the last bounce's probes and direct light
            vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, g.bakePipeline);
            vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE,
                                    g.bakePipeLayout, 0, 2, sets, 0, nullptr);
            vkCmdPushConstants(cb, g.bakePipeLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(bp), &bp);
            vkCmdDispatchBase(cb, at, 0, 0, std::min(BAKE_SLICE, groups - at), 1, 1);
            if (b == BOUNCES - 1 && at + BAKE_SLICE >= groups)
            {   // the CPU reads the final bounce back below, from a copy
                VkMemoryBarrier mb = {};
                mb.sType         = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
                mb.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
                mb.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
                vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                                     VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1, &mb, 0, nullptr, 0, nullptr);
                VkBufferCopy cpy = { 0, 0, probeBytes };
                vkCmdCopyBuffer(cb, wbuf, readBuf, 1, &cpy);
                RecordHostReadBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
            }
            EndOneTime(cb);   // waits idle: this slice is done before the next reads it
        }
        passMs[b] = CpuNowMs() - passT0;
        std::swap(wbuf, rbuf);
    }
    vkDestroyBuffer(g.device, directBuf, nullptr);
    vkFreeMemory(g.device, directMem, nullptr);
    const bool verify = M_CheckParm("-giverify") != 0;
    if (!verify)
        FinalizeEmitters(nullptr, nullptr);   // the static set again, as the callers left it

    // Verify: scan the final probes (ScanProbeReadback) and report what they hold.
    void* mapped = nullptr;
    Check(vkMapMemory(g.device, readMem, 0, VK_WHOLE_SIZE, 0, &mapped), "vkMapMemory(probeReadback)");
    const float* pf = (const float*)mapped;
    const ProbeScan scan = ScanProbeReadback(pf);
    if (verify)
        exit(GiVerify(pf, bp, (uint32_t)BOUNCES) ? 0 : 1);
    vkUnmapMemory(g.device, readMem);
    vkDestroyBuffer(g.device, readBuf, nullptr);
    vkFreeMemory(g.device, readMem, nullptr);
    const int      invalid = scan.invalid, nonFinite = scan.nonFinite, nonZero = scan.nonZero;
    const double*  dcSum = scan.dcSum;
    const float    giMax = scan.giMax;
    const float*   giProbePos = scan.giProbePos;
    const uint32_t giMaxProbe = scan.giMaxProbe;
    const double nValid = std::max((int)g.probeCount - invalid, 1);
    printf("RB_Vulkan: GI bake done (%d bounces, %.1f ms; passes %.0f/%.0f/%.0f ms) — %u probes, "
           "%d inside solid map, %d non-finite SH coeffs, %d non-zero; mean DC irradiance "
           "rgb(%.3f, %.3f, %.3f)\n",
           BOUNCES, CpuNowMs() - bakeT0, passMs[0], passMs[1], passMs[2], g.probeCount, invalid,
           nonFinite, nonZero,
           dcSum[0] / nValid, dcSum[1] / nValid, dcSum[2] / nValid);
    // The probe's own position rides in floats 0..2 of its record, and printing it is what
    // makes the number actionable: it is the `-warpto` coordinate of the worst case, so the
    // photographic half of INV-4's test can be pointed at the surface this bound describes
    // instead of at a room somebody guessed was bright.
    printf("RB_Vulkan: GI bounce ceiling — max giIrradiance %.3f at probe %u (%.0f %.0f %.0f); "
           "AMBIENT bound %.3f from %.2f sector + bounce (DOOM-0331 INV-4 floor is 1.00)\n",
           giMax, giMaxProbe, giProbePos[0], giProbePos[1], giProbePos[2],
           AmbientBound(giMax), kAmbientSectorMax);
    fflush(stdout);
}

// INV-6 headless self-test (DOOM-0009 build step 4d). Converge the megakernel's
// DIRECT-only lighting two ways at the current camera — power-importance NEE (the
// shipping estimator) and a brute-force pass over every light — and assert their images
// agree within the spec's 0.5% rel-MSE bar. The two share no light SELECTION, so
// agreement proves the picking and its weights are unbiased. Both light a point through
// sampleEmitter, so a fault in that shows in neither. A white-furnace pass
// independently checks the pdf/throughput math integrates to exactly 1. Drives the
// mode-5 verify path over the rgba32f accumulator (binding 2), reads it back, and
// computes the metrics on the CPU. Called once from the first ready present when
// `-rtverify` is set; the caller exits afterward.
// DOOM-0376: returns whether every verdict passed, so the caller can set an exit
// status. Previously void, and the caller exited 0 whatever it printed.
bool RB_RtVerify()
{
    const uint32_t W = kVerifyW, H = kVerifyH;
    const uint32_t pxCount = W * H;

    // DOOM-0653 spec 4.4: verify the shipped static pick, which needs the NEE cell lists.
    // This runs on the first ready present, before any traced frame has built them.
    // A rasterised frame leaves g.emitBuf unwritten, so the emitter list is built here too.
    BuildDynamicEmitters();
    UpdateStaticLightGrid();
    BuildNeeLists();

    // Same camera basis RecordRtTrace builds, so the verify view is what the player
    // sees at the trigger frame. mode 5 (verify accumulate) + the scene addresses.
    const float cc = std::cos(g.lastView.angle), ss = std::sin(g.lastView.angle);
    // Only the first kRtVerifyPushBytes are pushed; the rest stay zero.
    RtPushConstants pc = {};
    pc.camPos[0] = g.lastView.x; pc.camPos[1] = g.lastView.y; pc.camPos[2] = g.lastView.z;
    pc.camDir[0] = cc;           pc.camDir[1] = ss;
    pc.camRight[0] = ss;         pc.camRight[1] = -cc;        pc.camRight[3] = 1.0f;
    pc.camUp[2]  = 1.0f;         pc.camUp[3] = (float)H / (float)W;
    pc.misc[0] = 5u; pc.misc[1] = W; pc.misc[2] = H; pc.misc[3] = (uint32_t)g.matNumWall;
    pc.misc2[0] = g.emitCount; pc.misc2[1] = g.probeCount;
    pc.misc4[0] = (uint32_t)(g.matNumWall + g.matNumFlat);   // sprite id base (mode 5 sprite decode)
    // DOOM-0122: real omniStart (static|omni split) so the verify path exercises the omni
    // NEE loop, matching the display path -- clamped the same way (DOOM-0093).
    pc.misc4[1] = (uint32_t)nee_omni_start((int)g.staticWgt.size(), (int)g.emitCount);
    pc.vertsAddr   = BufferAddress(g.vbuf);
    pc.emitAddr    = g.emitBuf    ? BufferAddress(g.emitBuf)    : 0;
    pc.matEmisAddr = g.matEmisBuf ? BufferAddress(g.matEmisBuf) : 0;
    pc.probeAddr   = g.probeBuf   ? BufferAddress(g.probeBuf)   : 0;   // unused by mode 5
    pc.triSsAddr   = g.triSsBuf   ? BufferAddress(g.triSsBuf)   : 0;

    // Set 3 = the DOOM-0042 HD materials, seeded all-paletted by InitHdDefault (this
    // path runs before any level's Ultra Present, so g.hdSet is the default here).
    VkDescriptorSet sets[4] = { g.rtDs, g.ds, g.svgfDs, g.hdSet };

    // The display image (binding 1) is statically referenced by the shader even in
    // mode 5, and its descriptor advertises GENERAL — but no frame has been rendered
    // this run, so it is still UNDEFINED. Park it in GENERAL so the verify dispatches
    // validate clean (the accumulator at binding 2 was parked at creation).
    {
        VkCommandBuffer cb = BeginOneTime();
        ParkInGeneral(cb, g.rtImage, VK_ACCESS_SHADER_WRITE_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);
        EndOneTime(cb);
    }

    // Converge one estimator into the accumulator, then read it back into `out`
    // (pxCount * 4 floats: rgb radiance sum + sample count). Each step is its OWN
    // one-time submit: EndOneTime waits the queue idle, so the clear -> dispatches ->
    // copy stay ordered, and each later step opens with RecordPriorSubmitBarrier, which
    // makes the accumulator's last write visible. No one submission runs long enough to
    // trip the GPU's timeout watchdog (a single all-dispatches submit device-loses on the
    // heavier all-lights estimator). All accumulator ops run in GENERAL (clear/storage/copy).
    // Runs dispatches first..last-1. A `first` above 0 adds to what is already there.
    auto runEstimator = [&](uint32_t estimator, uint32_t first, uint32_t last, uint32_t sppPer,
                            std::vector<float>& out)
    {
        pc.misc3[1] = sppPer;
        pc.misc3[2] = estimator;

        VkImageSubresourceRange range = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
        if (first == 0u)
        {
            VkCommandBuffer cb = BeginOneTime();
            VkClearColorValue zero = {};
            vkCmdClearColorImage(cb, g.rtAccum, VK_IMAGE_LAYOUT_GENERAL, &zero, 1, &range);
            EndOneTime(cb);
        }

        for (uint32_t d = first; d < last; d++)
        {
            pc.misc3[0] = d * sppPer;       // advance the per-sample seed base
            VkCommandBuffer cb = BeginOneTime();
            RecordPriorSubmitBarrier(cb);   // the clear, or the last dispatch's sum
            vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, RtPipelineForMode(5u));
            vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE,
                                    g.rtPipeLayout, 0, 4, sets, 0, nullptr);
            vkCmdPushConstants(cb, g.rtPipeLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, kRtVerifyPushBytes, &pc);
            vkCmdDispatch(cb, (W + 7) / 8, (H + 7) / 8, 1);
            EndOneTime(cb);
        }

        {
            VkCommandBuffer cb = BeginOneTime();
            VkBufferImageCopy region = {};
            region.imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
            region.imageExtent      = { W, H, 1 };
            RecordPriorSubmitBarrier(cb);   // the last dispatch's sum
            vkCmdCopyImageToBuffer(cb, g.rtAccum, VK_IMAGE_LAYOUT_GENERAL, g.rtReadback, 1, &region);
            RecordHostReadBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
            EndOneTime(cb);
        }

        void* mapped = nullptr;
        Check(vkMapMemory(g.device, g.rtReadbackMem, 0, VK_WHOLE_SIZE, 0, &mapped), "vkMapMemory(rtVerify)");
        out.assign((const float*)mapped, (const float*)mapped + (size_t)pxCount * 4);
        vkUnmapMemory(g.device, g.rtReadbackMem);
    };

    // DOOM-0297: the sample count is per-gamemode; the BAR below is not, and that
    // asymmetry is the whole point. The shipped gate ran one configuration and failed
    // deterministically on DOOM 2 (3.4993% rel-MSE) while passing on DOOM 1 (0.1091%) on
    // the same build -- an under-sampled gate, not a renderer defect. Holding the
    // reference fixed and quadrupling NEE takes DOOM 2 from 0.7330% to 0.3665%, i.e. it
    // is still falling, so more samples fixes it and a looser bar was never needed.
    // Raising spp can only TIGHTEN a variance-limited gate, which is why plutonia, tnt
    // and any PWAD over DOOM 2 can safely inherit the higher count -- an inherited BAR
    // would have hidden a real defect instead. Spec DOOM-0009 INV-6.
    const bool doom2   = (gamemode == kGameModeCommercial);
    const uint32_t neeD   = doom2 ? 4096u : 256u;   // x64 spp: 262144 vs 16384
    // DOOM-0419: at a quarter of this, MAP01's check failed on ten pixels beside a wall
    // light, where the reference had not settled.
    const uint32_t bruteD = doom2 ? 1024u :  64u;   // x64 spp:  65536 vs  4096, then doubled
    std::vector<float> neeHalf, nee, brute, brute2, furnace;
    // DOOM-0656: MAP24 measures for minutes, and with nothing printed it looked like a crash.
    printf("[rtverify] measuring; a big level can take many minutes\n");
    fflush(stdout);
    runEstimator(0u, 0u, neeD / 2u, 64u, neeHalf);   // power-NEE, stopped half way
    runEstimator(0u, neeD / 2u, neeD, 64u, nee);     // and carried on to all its samples
    runEstimator(1u, 0u, bruteD, 64u, brute);   // brute force (all lights), low variance
    runEstimator(1u, bruteD, 2u * bruteD, 64u, brute2);   // the same, carried on to twice the samples
    runEstimator(2u, 0u, 4u, 64u, furnace);     // white furnace:        256 spp (exact)

    // rel-MSE between the two converged direct-light images over pixels both hit:
    // sum (nee-brute)^2 / sum brute^2, summed over RGB.
    // DOOM-0407: the accumulator has no finite guard ON PURPOSE -- dropping a bad
    // sample there would hide the very defect this check exists to catch. Instead a
    // non-finite texel is counted here and fails the run. Left in the sums, a NaN in
    // `brute` made den NaN, which read as "nothing measured"; in the furnace loop a
    // NaN deviation never compared greater, so it passed silently.
    auto finite4 = [](const float* v) {
        return std::isfinite(v[0]) && std::isfinite(v[1]) && std::isfinite(v[2]) &&
               std::isfinite(v[3]);
    };
    int    nonFinitePx = 0;
    // Returns -1 when nothing was measured. litPx counts the pixels `ref` puts light on.
    // The squared difference is taken as a share of the light in `scale`.
    auto relMse = [&](const std::vector<float>& img, const std::vector<float>& ref,
                      const std::vector<float>& scale, int& litPx)
    {
        double num = 0.0, den = 0.0;
        litPx = 0;
        for (uint32_t i = 0; i < pxCount; i++)
        {
            const float* a = &img[(size_t)i * 4];
            const float* b = &ref[(size_t)i * 4];
            const float* s = &scale[(size_t)i * 4];
            if (!finite4(a) || !finite4(b) || !finite4(s)) { nonFinitePx++; continue; }
            if (a[3] <= 0.0f || b[3] <= 0.0f || s[3] <= 0.0f) continue;     // background (a primary miss)
            if (b[0] > 0.0f || b[1] > 0.0f || b[2] > 0.0f) litPx++;
            for (int ch = 0; ch < 3; ch++)
            {
                double ma = a[ch] / a[3], mb = b[ch] / b[3], ms = s[ch] / s[3];
                num += (ma - mb) * (ma - mb);
                den += ms * ms;
            }
        }
        return den > 0.0 ? num / den : -1.0;
    };
    int litPx = 0, refPx = 0, neePx = 0;
    const double relMSE = relMse(nee, brute2, brute2, litPx);
    // DOOM-0306: the reference counts as converged only when doubling its samples moves
    // it by less than the bar. A shift over the bar says raise bruteD, not suspect the NEE.
    const double refShift = relMse(brute, brute2, brute2, refPx);
    // DOOM-0566: the same for the light picking, so its noise is not read as a wrong picture.
    const double neeShift = relMse(neeHalf, nee, brute2, neePx);

    // White furnace: every hit pixel's converged mean must be 1.0 (brdf*cos/pdf==1).
    double furnMaxDev = 0.0;
    int    furnPx = 0;
    for (uint32_t i = 0; i < pxCount; i++)
    {
        const float* f = &furnace[(size_t)i * 4];
        if (!finite4(f)) { nonFinitePx++; continue; }
        if (f[3] <= 0.0f) continue;
        furnPx++;
        double dev = std::fabs((double)f[0] / f[3] - 1.0);
        if (dev > furnMaxDev) furnMaxDev = dev;
    }

    // DOOM-0122: report how much of the omni sprite-light NEE loop the verify view
    // exercised. omniStart == emitCount means the view had no dynamic sprite emitters
    // (static-only, as before DOOM-0084); a non-zero omni count means the omni branch
    // was checked against the brute-force reference too.
    const uint32_t vStaticN = (uint32_t)g.staticWgt.size();
    const uint32_t vOmniN   = (g.emitCount > vStaticN) ? (g.emitCount - vStaticN) : 0u;
    printf("[rtverify] emitters: %u total, omniStart=%u -> %u omni sprite emitter(s) "
           "covered by the verify path (DOOM-0122)\n", g.emitCount, vStaticN, vOmniN);

    const double bar = 0.005;       // INV-6 acceptance: <= 0.5% rel-MSE
    // The configuration is printed beside the result on purpose: the score is a property
    // of a map AND a camera as well as the integrator, so a bare percentage is not
    // comparable across runs. DOOM-0208 spent months treating one such number as a
    // transient blip when it was simply the other IWAD.
    // DOOM-0376: coverage is a precondition, not a footnote: a view that measured nothing
    // must not pass.
    const rtdirect_t direct = RtDirectVerdict(relMSE, neeShift + refShift, litPx, (int)pxCount, bar);
    const bool haveFurnace = (furnPx > 0);
    const bool directPass  = direct == RTDIRECT_PASS;
    const bool refPass     = refShift >= 0.0 && refShift < bar;
    const bool furnacePass = haveFurnace && (furnMaxDev < 1e-3);

    // DOOM-0748: the settings and art the run used, so a failure can be re-run as it was.
    {
        char pp[RB_ASSET_PATH_MAX];
        FILE* pf = rb_asset_path(pp, sizeof(pp), RB_HDPACK_NAME) ? fopen(pp, "rb") : nullptr;
        if (pf) fclose(pf);
        printf("[rtverify] settings: renderer %d, rt_mode %d, rt_fog %d, render scale %d%%, "
               "camera (%.1f, %.1f, %.1f) angle %.4f; assets %s (%s %s)\n",
               rendermode, rt_mode, rb_fog, rb_renderscale,
               g.lastView.x, g.lastView.y, g.lastView.z, g.lastView.angle,
               rb_asset_root(), RB_HDPACK_NAME, pf ? "present" : "absent");
    }
    printf("[rtverify] INV-6 direct-light rel-MSE = %.4f%%, %d of %u px lit, %d needed "
           "(%s: power-NEE %u spp vs brute-force/all-lights %u spp): %s (bar %.2f%%)\n",
           relMSE >= 0.0 ? relMSE * 100.0 : 0.0, litPx, pxCount, RtMinLitPixels((int)pxCount),
           doom2 ? "commercial" : "doom1", neeD * 64u, 2u * bruteD * 64u,
           directPass ? "PASS"
           : direct == RTDIRECT_UNLIT ? "INCONCLUSIVE - too little direct light in view"
           : direct == RTDIRECT_NOISY ? "INCONCLUSIVE - noise alone could explain it; more samples would tell"
           : "FAIL",
           bar * 100.0);
    printf("[rtverify] power-NEE shift over the last half of its samples = %.4f%%\n",
           neeShift >= 0.0 ? neeShift * 100.0 : 0.0);
    printf("[rtverify] reference shift when its samples are doubled = %.4f%%, %d of %u px lit: %s\n",
           refShift >= 0.0 ? refShift * 100.0 : 0.0, refPx, pxCount,
           refShift < 0.0 ? "INCONCLUSIVE - nothing measured" : (refPass ? "PASS" : "FAIL"));
    printf("[rtverify] white-furnace max deviation from 1.0 = %.6f over %d of %u px: %s\n",
           furnMaxDev, furnPx, pxCount,
           !haveFurnace ? "INCONCLUSIVE - nothing measured"
                        : (furnacePass ? "PASS" : "FAIL"));
    const bool finitePass = (nonFinitePx == 0);
    printf("[rtverify] non-finite accumulated texels = %d: %s\n",
           nonFinitePx, finitePass ? "PASS" : "FAIL");
    const bool pass = directPass && refPass && furnacePass && finitePass;
    printf("[rtverify] VERDICT: %s\n", pass ? "PASS" : "FAIL");
    fflush(stdout);

    return pass;
}

// Free the level's GI probe, per-triangle subsector, REJECT-cull and point-light buffers
// and reset what describes them. BuildProbes starts with it; Shutdown frees the same set.
static void DestroyProbeBuffers()
{
    if (g.probeBuf)  { vkDestroyBuffer(g.device, g.probeBuf, nullptr);  g.probeBuf  = VK_NULL_HANDLE; }
    if (g.probeMem)  { vkFreeMemory(g.device, g.probeMem, nullptr);     g.probeMem  = VK_NULL_HANDLE; }
    if (g.probeBuf2) { vkDestroyBuffer(g.device, g.probeBuf2, nullptr); g.probeBuf2 = VK_NULL_HANDLE; }
    if (g.probeMem2) { vkFreeMemory(g.device, g.probeMem2, nullptr);    g.probeMem2 = VK_NULL_HANDLE; }
    if (g.triSsBuf)  { vkDestroyBuffer(g.device, g.triSsBuf, nullptr);  g.triSsBuf  = VK_NULL_HANDLE; }
    if (g.triSsMem)  { vkFreeMemory(g.device, g.triSsMem, nullptr);     g.triSsMem  = VK_NULL_HANDLE; }
    if (g.subSecBuf) { vkDestroyBuffer(g.device, g.subSecBuf, nullptr); g.subSecBuf = VK_NULL_HANDLE; }
    if (g.subSecMem) { vkFreeMemory(g.device, g.subSecMem, nullptr);    g.subSecMem = VK_NULL_HANDLE; }
    if (g.rejectBuf) { vkDestroyBuffer(g.device, g.rejectBuf, nullptr); g.rejectBuf = VK_NULL_HANDLE; }
    if (g.rejectMem) { vkFreeMemory(g.device, g.rejectMem, nullptr);    g.rejectMem = VK_NULL_HANDLE; }
    for (uint32_t s = 0; s < VulkanState::kFramesInFlight; s++)   // DOOM-0074: per-slot
    {
        if (g.lightBufSlot[s]) { vkDestroyBuffer(g.device, g.lightBufSlot[s], nullptr); g.lightBufSlot[s] = VK_NULL_HANDLE; }
        if (g.lightMemSlot[s]) { vkFreeMemory(g.device, g.lightMemSlot[s], nullptr);    g.lightMemSlot[s] = VK_NULL_HANDLE; }
        g.lightMappedSlot[s] = nullptr;
        g.lightSlotBytes[s]  = 0;
    }
    g.lightBuf = VK_NULL_HANDLE; g.lightMem = VK_NULL_HANDLE; g.lightMapped = nullptr;
    g.probeCount   = 0;
    g.probeLattice = {};
    g.rejectSectors = 0;
}

// DOOM-0652 B5: a probe column whose centre is in or on a wall moves to an air sample of a 4 x 4
// grid in its cell, so a corridor narrower than a cell gets probes of its own. The sample
// nearest the centre wins among those RB_PROBE_MARGIN clear of every blocking line in
// `lines`, then among the rest: a probe hugging a wall sees the backs of its faces and the
// bake marks it inside solid map. Writes the column's place and air span and returns true,
// or returns false when no sample is in air.
static bool MoveColumnToAir(const std::vector<lgrid::Wall2D>& walls, const std::vector<uint32_t>& lines,
                            float cell, float* x, float* y, float* floorZ, float* ceilZ)
{
    const float kHugsWall = 1e6f;   // past any distance inside a cell: such a sample comes last
    const float x0 = *x, y0 = *y;
    float best = 1e30f;
    for (int sy = 0; sy < 4; sy++)
        for (int sx = 0; sx < 4; sx++)
        {
            const float ox = ((float)sx - 1.5f) * 0.25f * cell;
            const float oy = ((float)sy - 1.5f) * 0.25f * cell;
            const float qx = x0 + ox, qy = y0 + oy;
            float key = ox * ox + oy * oy, sf = 0.0f, sc = 0.0f;
            if (key >= best || !RB_PointAir(qx, qy, &sf, &sc) || !(sc > sf))
                continue;
            if (lgrid::NearBlockingWall(walls.data(), lines.data(), lines.size(), qx, qy, lgrid::RB_PROBE_MARGIN))
                key += kHugsWall;
            if (key >= best)
                continue;
            best = key;
            *x = qx; *y = qy;
            *floorZ = sf; *ceilZ = sc;
        }
    return best < 1e30f;
}

// DOOM-0652 B3/B5: this level's probe records into `rec` — the lattice header, the index,
// one record per probe that lands in air, then the probes' polar wall maps — and sets
// g.probeCount and g.probeLattice. Leaves `rec` empty (and the count 0) with no seep field
// or no air. Layout: light_grid.h.
static void BuildProbeRecords(std::vector<float>& rec)
{
    const rb_seep_t* f = g.seepField;
    if (!f || f->w <= 0 || f->h <= 0 || !(f->cell > 0.0f))
        return;
    const double t0 = CpuNowMs();
    // B5: the map's lines, their openings, and which cells each crosses.
    const int nl = std::max(RB_LightWalls(nullptr, 0), 0);
    std::vector<lgrid::Wall2D> walls((size_t)nl);
    std::vector<float> gapLo((size_t)nl), gapHi((size_t)nl);
    if (nl > 0)
    {
        RB_LightWalls(reinterpret_cast<rb_lwall_t*>(walls.data()), nl);
        RB_LightWallGaps(gapLo.data(), gapHi.data(), nl);
    }
    lgrid::Grid gr;
    gr.ox = f->originX; gr.oy = f->originY; gr.cell = f->cell; gr.w = f->w; gr.h = f->h;
    std::vector<uint32_t> wallAt, wallIdx;
    if (!lgrid::IndexWallsByCell(gr, walls, wallAt, wallIdx))
        printf("DOOM-0755: this map's %d lines cover too many probe-grid cells; probes ignore walls.\n", nl);
    std::vector<uint32_t> cand, stamp((size_t)nl, 0u);
    uint32_t tick = 0;

    const size_t cols = (size_t)f->w * f->h;
    std::vector<float> colF(cols, 0.0f), colC(cols, 0.0f), colX(cols), colY(cols);
    float zmin = 1e30f, zmax = -1e30f;
    int moved = 0;
    for (int iy = 0; iy < f->h; iy++)
        for (int ix = 0; ix < f->w; ix++)
        {
            const size_t c = (size_t)iy * f->w + ix;
            colX[c] = f->originX + ix * f->cell;
            colY[c] = f->originY + iy * f->cell;
            float fz = 0.0f, cz = 0.0f;
            // DOOM-0652 B4: the seep field's void test drops a column inside a wall or
            // out past the map before any probe is baked there. The bake's back-hit
            // flag stays for what this misses.
            bool air = RB_SeepCellAir(f, ix, iy, &fz, &cz) && cz > fz;
            if (air && lgrid::NearBlockingWall(walls.data(), wallIdx.data() + wallAt[c], wallAt[c + 1] - wallAt[c],
                                               colX[c], colY[c], lgrid::RB_PROBE_ON_WALL))
                air = false;
            // B5: a cell no line crosses is all void when its centre is.
            if (!air && wallAt[c + 1] > wallAt[c])
            {
                GatherWalls(gr, wallAt, wallIdx, colX[c], colY[c], f->cell, stamp, tick, cand);
                air = MoveColumnToAir(walls, cand, f->cell, &colX[c], &colY[c], &fz, &cz);
                moved += air ? 1 : 0;
            }
            if (!air)
                continue;
            colF[c] = fz; colC[c] = cz;
            zmin = std::min(zmin, fz); zmax = std::max(zmax, cz);
        }
    if (!(zmax > zmin))
        return;
    const lgrid::ProbeLattice L =
        lgrid::MakeProbeLattice(f->originX, f->originY, f->cell, f->w, f->h, zmin, zmax);
    rec.assign(lgrid::ProbeRecBase(L), -1.0f);
    const float hdr[lgrid::PROBE_HDR] = { L.ox, L.oy, L.oz, L.cell, L.dz,
                                          (float)L.nx, (float)L.ny, (float)L.nz };
    std::copy(hdr, hdr + lgrid::PROBE_HDR, rec.begin());
    uint32_t count = 0;
    for (int iz = 0; iz < L.nz; iz++)
        for (int iy = 0; iy < L.ny; iy++)
            for (int ix = 0; ix < L.nx; ix++)
            {
                const size_t c = (size_t)iy * L.nx + ix;
                const float  z = lgrid::ProbeLayerZ(L.oz + iz * L.dz, L.dz, colF[c], colC[c]);
                if (std::isnan(z))
                    continue;
                rec[lgrid::PROBE_HDR + (size_t)iz * L.nx * L.ny + c] = (float)count++;
                const size_t r = rec.size();
                rec.resize(r + lgrid::PROBE_REC, 0.0f);   // SH and reach zeroed
                rec[r + 0] = colX[c];
                rec[r + 1] = colY[c];
                rec[r + 2] = z;
                rec[r + 3] = 1.0f;                         // valid until the bake says not
                rec[r + lgrid::PROBE_MAP] = -1.0f;         // open across until B5's map
            }
    g.probeCount   = count;
    g.probeLattice = L;

    // B5: each probe's polar wall map, drawn from its own position and height, after the
    // records. A probe with no wall in range stores none.
    const float R = lgrid::RB_PROBE_POLAR_REACH * L.cell;
    const size_t rec0 = lgrid::ProbeRecBase(L);
    std::vector<float>    maps, m(lgrid::RB_PROBE_POLAR_BINS);
    for (uint32_t i = 0; i < count; i++)
    {
        float* r = &rec[rec0 + (size_t)i * lgrid::PROBE_REC];
        GatherWalls(gr, wallAt, wallIdx, r[0], r[1], R, stamp, tick, cand);
        if (!lgrid::BuildProbePolarMap(r[0], r[1], r[2], R, walls.data(), gapLo.data(),
                                       gapHi.data(), cand.data(), (int)cand.size(), m.data()))
            continue;
        r[lgrid::PROBE_MAP] = (float)(rec.size() + maps.size());
        maps.insert(maps.end(), m.begin(), m.end());
    }
    // A map start is a float index; past 2^24 floats it would round, so leave the maps
    // out and every probe reads as open across (spec 5).
    if (rec.size() + maps.size() >= lgrid::PROBE_FLOAT_LIMIT)
    {
        for (uint32_t i = 0; i < count; i++)
            rec[rec0 + (size_t)i * lgrid::PROBE_REC + lgrid::PROBE_MAP] = -1.0f;
        printf("RB_Vulkan: GI probes: %zu floats is past the map index limit; probe wall maps left out\n",
               rec.size() + maps.size());
        maps.clear();
    }
    const size_t nMaps = maps.size() / lgrid::RB_PROBE_POLAR_BINS;
    rec.insert(rec.end(), maps.begin(), maps.end());
    printf("RB_Vulkan: GI probes: %u on the lattice, %d columns moved out of a wall, %zu wall maps (%.1f ms)\n",
           count, moved, nMaps, CpuNowMs() - t0);
}

// This level's subsector table: each one's sector (which room a light is in). The light
// clusters read it, and the fog's are made before BuildProbes runs, so the level load calls
// this first: until DOOM-0478 that bake read the last level's table.
static void CacheSubsectors()
{
    const int n = g.rtEnabled && g.levelMesh ? std::max(RB_NumSubsectors(), 0) : 0;
    g.subSecSector.assign((size_t)n, 0);
    if (n == 0)
        return;
    RB_BuildSubsectorSectors(g.subSecSector.data(), n);
}

// Place this level's GI-bake probes (DOOM-0009 build step 4b-i, DOOM-0652 B3): a 3D
// lattice over the seep field, uploaded with the SH payload zeroed —
// the bake compute pass (4b-ii) fills it, the megakernel reads it (4c). Rebuilt
// per level; no-op without RT. Both probe buffers live in the card's memory (DOOM-0652
// B4); RunGiBake reads the result back through a separate host-cached copy.
void BuildProbes()
{
    DestroyProbeBuffers();

    if (!g.rtEnabled || !g.levelMesh)
        return;

    const int n = RB_NumSubsectors();
    if (n <= 0)
        return;

    // DOOM-0170 L1b: allocate the raster light buffer. Host-visible + mapped: BuildRasterPointLights
    // fills it each raster frame and grows it to fit, so probeCount>0 guarantees
    // mesh.frag's light buffer is bound (the same guard gates the bounce). Zeroed now so
    // a frame drawn before the first fill reads no grid (RG_ON 0).
    {
        const VkDeviceSize lsz = 64 * 1024;
        // DOOM-0074: one copy per in-flight slot (build-ahead writes the next frame's
        // point-light list while the GPU shades the current frame from the other).
        for (uint32_t s = 0; s < VulkanState::kFramesInFlight; s++)
        {
            CreateRtBuffer(lsz,
                VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
                VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                &g.lightBufSlot[s], &g.lightMemSlot[s], "light",
                VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);   // see EnsureLightSlot
            Check(vkMapMemory(g.device, g.lightMemSlot[s], 0, VK_WHOLE_SIZE, 0, &g.lightMappedSlot[s]), "vkMapMemory(light)");
            std::memset(g.lightMappedSlot[s], 0, (size_t)lsz);
            g.lightSlotBytes[s] = lsz;
            g.lightSlotGen[s]   = ~0u;
            g.lightSlotDynGen[s] = ~0u;
        }
        g.lightBuf    = g.lightBufSlot[g.frameSlot];
        g.lightMem    = g.lightMemSlot[g.frameSlot];
        g.lightMapped = g.lightMappedSlot[g.frameSlot];
    }

    // DOOM-0652 B3: the probes stand on a 3D lattice over the seep field's cells, not one
    // per subsector (spec 4.5). Each column takes the layers in or within one layer of its
    // sector's air (lgrid::ProbeLayerZ); the bake marks a point that turns out to be inside
    // solid map invalid. Header, index, records and B5's polar maps: light_grid.h.
    std::vector<float> rec;
    BuildProbeRecords(rec);

    // Both probe buffers get the positions (SH zeroed): the bake ping-pongs between
    // them across bounce passes, and each pass reads its WRITE buffer's positions.
    if (g.probeCount > 0)
    {
        // DOOM-0652 B4: in the card's own memory, as DOOM-0611 did for the vertices.
        // Every raster pixel reads 8 probes; from system RAM that is a fetch across
        // the bus each frame.
        UploadAddressBuffer(rec.data(), (VkDeviceSize)rec.size() * sizeof(float),
                            &g.probeBuf, &g.probeMem, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        UploadAddressBuffer(rec.data(), (VkDeviceSize)rec.size() * sizeof(float),
                            &g.probeBuf2, &g.probeMem2, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    }

    // Per-triangle subsector id (step 4c): the megakernel indexes it by primitive id to
    // find a hit's subsector, and from that its sector for the REJECT cull. uint32 per
    // triangle.
    UploadAddressBuffer(g.levelMesh->tri_ss,
                        (VkDeviceSize)g.levelMesh->numtris * sizeof(int),
                        &g.triSsBuf, &g.triSsMem);

    // DOOM-0119: REJECT-lump light-cull data. g.subSecSector maps subsector -> owning sector
    // (same order as the probes/tri_ss above), and reject is the WAD REJECT bitmatrix
    // uploaded as uint words (the shader extracts the byte then the bit). The
    // megakernel skips a light whose sector this hit's sector provably can't see. A level
    // with no REJECT lump gets an all-zero matrix (DOOM-0370), so the cull runs and culls
    // nothing.
    int rejectBytes = 0;
    const unsigned char* reject = RB_RejectMatrix(&rejectBytes);
    const int numSec = RB_NumSectors();
    // The matrix must be big enough for the sector count it is indexed with: both readers
    // below address it as bit (secA * numSec + secE) -- the CPU cull at
    // BuildRasterPointLights and the megakernel over the uploaded copy -- so a short
    // matrix would be read past its end. Since DOOM-0370, P_SetupLevel allocates the full
    // matrix (a short or missing lump is zero-filled) and RB_RejectMatrix reports that
    // size, so this check cannot fail today; it stays as the readers' own guard in case
    // either changes. Checked in 64-bit so the product cannot overflow the comparison.
    // Too small = leave the cull off (rejectSectors stays 0), costing only its speed-up.
    const long long rejectNeed = ((long long)numSec * (long long)numSec + 7) / 8;
    if (reject && numSec > 0 && (long long)rejectBytes >= rejectNeed)
    {
        UploadAddressBuffer(g.subSecSector.data(), (VkDeviceSize)g.subSecSector.size() * sizeof(int32_t),
                            &g.subSecBuf, &g.subSecMem);

        // Pad the byte matrix up to a uint-word multiple so the shader's last word
        // read is fully backed; the high padding bytes are never addressed.
        std::vector<uint32_t> rej((size_t)((rejectBytes + 3) / 4), 0u);
        std::memcpy(rej.data(), reject, (size_t)rejectBytes);
        UploadAddressBuffer(rej.data(), (VkDeviceSize)rej.size() * sizeof(uint32_t),
                            &g.rejectBuf, &g.rejectMem);
        g.rejectSectors = (uint32_t)numSec;
        printf("RB_Vulkan: DOOM-0119 REJECT cull active (%d sectors, %d-byte matrix).\n",
               numSec, rejectBytes);
        fflush(stdout);
    }
    else if (reject && rejectBytes > 0 && numSec > 0)
    {
        // Unreachable today (see above). Should it ever fire, say so rather than
        // dropping the cull silently: the only visible symptom otherwise would be lost
        // frame rate no one can explain.
        printf("RB_Vulkan: DOOM-0119 REJECT cull OFF -- lump is %d bytes, "
               "%lld needed for %d sectors.\n", rejectBytes, rejectNeed, numSec);
        fflush(stdout);
    }

    // 4b-i verification: the lattice and its probe count.
    {
        const lgrid::ProbeLattice& L = g.probeLattice;
        printf("RB_Vulkan: %u GI probes on a %dx%dx%d lattice (%.0f x %.0f units, from z %.0f).\n",
               g.probeCount, L.nx, L.ny, L.nz, L.cell, L.dz, L.oz);
        fflush(stdout);
    }

    // Build step 4b-ii: bake the indirect irradiance into the probes now that the
    // positions are uploaded (and the TLAS / emitter / Le buffers are ready).
    RunGiBake();
}

// Floods this level's outdoor-proximity seep field, prints its cell counts and uploads it.
static void BuildSeepFieldForLevel()
{
    double     t0 = CpuNowMs();
    rb_seep_t* sf = RB_BuildSeepField(nullptr);
    double     ms = CpuNowMs() - t0;
    // The cell split is the cheap proof the fill did what it claims: some cells
    // outdoors, some graded, some unreachable. All-outdoor or all-unreachable
    // means the portal graph is wrong, and neither shows up as a crash.
    // Counted BEFORE the upload, which takes ownership of `sf` (DOOM-0289).
    int nOut = 0, nSeep = 0, nOff = 0, nNoSun = 0, nSkyNoSun = 0;
    for (int c = 0; c < sf->w * sf->h; c++)
    {
        (sf->d[c] <= 0.0f) ? nOut++ : (sf->d[c] >= RB_SEEP_DMAX ? nOff++ : nSeep++);
        // DOOM-0289: the clearance's own falsifiable counts. An empty interval means
        // the sun never reaches this cell. The plain total is a WEAK detector -- it
        // only flips when an interval empties, so an open cell whose lit band merely
        // shrinks still reads the same, and the total sits unmoved across sun
        // elevations from 12 to 85 degrees. The OPEN-SKY subset is the sharp one:
        // raise the sun toward vertical and it must fall to zero, because no wall can
        // shadow a ray that leaves almost straight up.
        if (sf->zLo[c] > sf->zHi[c])
        {
            nNoSun++;
            if (sf->sky[c] > 0.5f) nSkyNoSun++;
        }
    }
    printf("RB_Vulkan: DOOM-0011 seep field %dx%d cells at %.0f units, "
           "%d outdoor / %d seeped / %d sealed, %d no-sun (%d of them open-sky) "
           "(fill %.1f ms).\n",
           sf->w, sf->h, sf->cell, nOut, nSeep, nOff, nNoSun, nSkyNoSun, ms);
    fflush(stdout);
    // DOOM-0289: UploadSeepField now OWNS the field -- it retains the geometry cache
    // the clearance-only rebuild marches over. There is deliberately no
    // RB_FreeSeepField here; doing so would be a use-after-free on the next lift.
    UploadSeepField(sf);
}

extern "C" void RB_Vulkan_BuildLevel(void)
{
    // Convert the freshly-loaded map to a 3D triangle mesh (r_mesh.c), upload it to
    // the per-slot vertex buffers, and build everything per-level that hangs off it:
    // the acceleration structures, emitter sets, GI probes and light grids.

    // DOOM-0093/indie-review: this rebuild frees and recreates live GPU buffers
    // (vertex slots, sky mesh, and via the rebuild the emitter/probe/light buffers)
    // that the last submitted frame may still be reading. The mode-switch, recreate
    // and shutdown paths all drain first; the level-load path must too, or the
    // in-flight frame can use-after-free g.vbuf. Level load is not perf-critical.
    if (g.device)
        Check(vkDeviceWaitIdle(g.device), "vkDeviceWaitIdle(build level)");

    if (g.levelMesh)
    {
        RB_FreeMesh(g.levelMesh);
        g.levelMesh = nullptr;
    }

    // DOOM-0042: a new map uses a different texnum set, so invalidate the HD material
    // build. EnsureHdMaterials rebuilds it (in Ultra) before the light bake below, freeing
    // the prior set then — so the old set stays valid until replaced (no unbound window).
    g.hdBuilt = false;

    // The texture atlas is WAD-global; build + upload it on the first level only.
    if (!g.atlasReady)
        UploadAtlas();

    // DOOM-0541: the walls with real depth; RB_BuildLevelMesh reads this table.
    // The asset root must be set first: on the first level nothing else has set it
    // yet, and the path would resolve against the launch directory.
    {
        SetHdAssetExeDir();
        char reliefCsv[1024];
        RB_LoadWallRelief(rb_asset_path(reliefCsv, sizeof(reliefCsv), "relief.csv") ? reliefCsv : nullptr);
    }
    SetFlowWalls();

    g.levelMesh = RB_BuildLevelMesh();
    g.labBaked  = -1;
    g.stillWrong = g.asRebuild = false;

    printf("RB_Vulkan_BuildLevel: %d triangles (%d vertices) from the map.\n",
           g.levelMesh->numtris, g.levelMesh->numverts);
    fflush(stdout);

    // DOOM-0011 L1d: the outdoor-proximity seep field, rebuilt for this map (and re-flooded
    // mid-play by RecordSeepRefresh, DOOM-0281); the device is already drained above, so
    // replacing the image the last frame sampled is safe here.
    if (g.rtEnabled)
        BuildSeepFieldForLevel();

    // (Re)create the vertex buffer sized to this level's mesh. DOOM-0074: one copy per
    // in-flight slot (the build-ahead re-height writes the next frame's slot).
    for (uint32_t s = 0; s < VulkanState::kFramesInFlight; s++)
    {
        if (g.vbufMappedSlot[s]) { vkUnmapMemory(g.device, g.vbufMemSlot[s]); g.vbufMappedSlot[s] = nullptr; }
        if (g.vbufSlot[s])       { vkDestroyBuffer(g.device, g.vbufSlot[s], nullptr); g.vbufSlot[s] = VK_NULL_HANDLE; }
        if (g.vbufMemSlot[s])    { vkFreeMemory(g.device, g.vbufMemSlot[s], nullptr); g.vbufMemSlot[s] = VK_NULL_HANDLE; }
        g.vbufLiveSlot[s] = {};   // not clear(): give the last level's memory back
        g.reheightTic[s] = -1;
    }
    g.vbuf = VK_NULL_HANDLE; g.vbufMemory = VK_NULL_HANDLE; g.vbufMapped = nullptr;
    g.vbufLive = nullptr;
    g.vertexCount = 0;
    g.levelCutouts.clear();

    // DOOM-0141: (re)create the sky backdrop vertex buffer for this level (the sky BLAS
    // built from it, on an RT device, is torn down in DestroyAccelerationStructures).
    if (g.skyMeshBuf) { vkDestroyBuffer(g.device, g.skyMeshBuf, nullptr); g.skyMeshBuf = VK_NULL_HANDLE; }
    if (g.skyMeshMem) { vkFreeMemory(g.device, g.skyMeshMem, nullptr); g.skyMeshMem = VK_NULL_HANDLE; }
    g.skyMeshVerts = 0;
    g.skyMeshTexnum    = 0;

    VkDeviceSize size = (VkDeviceSize)g.levelMesh->numverts * sizeof(rb_vertex_t);
    if (size == 0)
    {
        // Empty map (no drawable geometry): nothing to upload. DOOM-0390: but the
        // previous level's per-level state must still go. This return used to sit
        // above every rebuild call below, so the previous level's state outlived it,
        // including a pointer into PU_LEVEL memory the loader had already freed. With
        // no mesh each of these calls tears its state down and builds nothing.
        RB_FreeMesh(g.levelMesh);
        g.levelMesh = nullptr;
        if (g.rtEnabled)
            DestroyAccelerationStructures();
        BuildEmitterList();
        CacheSubsectors();
        BuildFogLightGrid();
        BuildProbes();
        return;
    }

    // DOOM-0074: allocate + fill both in-flight slots with identical geometry. The
    // build-ahead re-height writes the next frame's slot while the GPU reads the other.
    for (uint32_t s = 0; s < VulkanState::kFramesInFlight; s++)
    {
        // With RT on, the same buffer is read as BLAS build input (by GPU address), so
        // it also needs the AS-input + device-address usage, and with it the
        // device-address allocation CreateRtBuffer gives such a buffer.
        VkBufferUsageFlags usage = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT;
        if (g.rtEnabled)
            usage |= VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR
                   | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;
        // DOOM-0611: ask for the card's own memory. The first host-visible type on a
        // discrete card is system RAM, and the card then fetches every vertex across
        // the bus each frame: 2.5 ms for 97,875 triangles on the RX 6600, against 0.1.
        // CPU reads already go to vbufLive or the mesh (DOOM-0443), so only writes touch it.
        CreateRtBuffer(size, usage,
                       VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                       &g.vbufSlot[s], &g.vbufMemSlot[s], "vbuf",
                       VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);

        // Kept mapped for the whole level: RB_UpdateMeshHeights patches moving-sector
        // z's into it each frame (host-coherent, so no flush). Unmapped on rebuild
        // (above) and shutdown.
        Check(vkMapMemory(g.device, g.vbufMemSlot[s], 0, size, 0, &g.vbufMappedSlot[s]), "vkMapMemory(vbuf)");
        std::memcpy(g.vbufMappedSlot[s], g.levelMesh->verts, (size_t)size);
        std::vector<rb_vlive_t>& live = g.vbufLiveSlot[s];
        live.reserve((size_t)g.levelMesh->numverts);
        for (int i = 0; i < g.levelMesh->numverts; i++)
        {
            const rb_vertex_t& v = g.levelMesh->verts[i];
            live.push_back({ v.z, v.v, v.texnum, v.light });
        }
    }
    // DOOM-0718. Whole triangles: one's three vertices share their flags, and nothing changes
    // a vertex's flags after this.
    for (uint32_t i = 0; i < (uint32_t)g.levelMesh->numverts; i += 3)
    {
        if (!(g.levelMesh->verts[i].flags & RB_MESH_MASKED))
            continue;
        if (!g.levelCutouts.empty() && g.levelCutouts.back().first + g.levelCutouts.back().count == i)
            g.levelCutouts.back().count += 3;
        else
            g.levelCutouts.push_back({ i, 3 });
    }
    // Both slots hold identical geometry now, so the BLAS built below (from g.vbuf)
    // matches whichever slot is active on the first traced frame.
    g.vbuf       = g.vbufSlot[g.frameSlot];
    g.vbufMemory = g.vbufMemSlot[g.frameSlot];
    g.vbufMapped = g.vbufMappedSlot[g.frameSlot];
    g.vbufLive   = g.vbufLiveSlot[g.frameSlot].data();

    g.vertexCount = (uint32_t)g.levelMesh->numverts;

    // DOOM-0141: upload this level's sky backdrop tris (if any) into a host-visible
    // buffer the static sky BLAS builds from (in BuildAccelerationStructures, below).
    // skyTexnum is read off the verts (all carry texnum == skytexture) so the trace
    // can sample the sky panorama without reaching across the C/C++ seam.
    // DOOM-0162: the raster pass draws the same mesh as a depth-tested occluder, so
    // distant geometry stops floating in front of the sky. That needs only the
    // vertex-buffer bit and is built on every device; the BLAS bits need RT.
    if (g.levelMesh->numsky >= 3 && g.levelMesh->sky)
    {
        VkDeviceSize ssz = (VkDeviceSize)g.levelMesh->numsky * sizeof(rb_vertex_t);
        const VkBufferUsageFlags rtUsage =
            VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR
            | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;
        CreateRtBuffer(ssz,
                       VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | (g.rtEnabled ? rtUsage : 0),
                       VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                       &g.skyMeshBuf, &g.skyMeshMem);
        void* skyMapped = nullptr;
        Check(vkMapMemory(g.device, g.skyMeshMem, 0, ssz, 0, &skyMapped), "vkMapMemory(sky)");
        std::memcpy(skyMapped, g.levelMesh->sky, (size_t)ssz);
        vkUnmapMemory(g.device, g.skyMeshMem);
        g.skyMeshVerts = (uint32_t)g.levelMesh->numsky;
        g.skyMeshTexnum    = g.levelMesh->sky[0].texnum;
    }

    // DOOM-0009 build step 2b: (re)build the static BLAS + TLAS over this mesh so
    // the path tracer has something to trace against. No-op without RT.
    if (g.rtEnabled)
        BuildAccelerationStructures();

    // Build step 3b: extract this level's NEE emitter triangles from the mesh +
    // the WAD-global Le table. No-op without RT (or before the atlas is uploaded).
    BuildEmitterList();

    // DOOM-0011 L3: which of those emitters lights which cell of air. Must come after
    // BOTH the emitter list (it clusters the static slice) and the seep field above (it
    // rides that grid and sight-tests from its per-cell floors), which is why it sits
    // here rather than beside either one. It reads the subsector tables too (DOOM-0478).
    CacheSubsectors();
    BuildFogLightGrid();

    // DOOM-0842: the bake below lights the level with its lamps, and in Ultra those are the
    // models this loads. Left to the first Present, the bake would see the last level's models,
    // or none on the first level, and the light would depend on what was played before.
    EnsureHdMaterials();

    // Build step 4b-i: place this level's GI probes on their lattice. (The bake that
    // fills them — 4b-ii — runs after this; 4c reads them in the megakernel.)
    BuildProbes();
}

// Halton radical-inverse low-discrepancy value, for the build step 6-d sub-pixel
// camera jitter. Bases 2 and 3 over a 16-frame cycle give a well-distributed sample
// pattern the temporal upscaler integrates into reconstructed sub-pixel detail.
static float RadicalInverse(uint32_t i, uint32_t base)
{
    float inv = 1.0f / (float)base, r = 0.0f, f = inv;
    while (i > 0u) { r += (float)(i % base) * f; i /= base; f *= inv; }
    return r;
}

// DOOM-0331 / DOOM-0345 — the closed layout cycle every bloom target takes around a
// compute write, in both chains and the blur. Outside a write each target sits in
// SHADER_READ_ONLY_OPTIMAL (parked so at creation), because its readers SAMPLE it; the
// write needs GENERAL. Both halves, every frame: the return half is the one that gets
// forgotten, and without it every store, the first frame's included, meets the wrong
// layout.
static void BloomTargetToGeneral(VkImage image)
{
    TransitionImage(g.cmd, image, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_GENERAL,
                    VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT,
                    VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT);
}

// `reader` is the stage of the next pass that samples the target.
static void BloomTargetToSampled(VkImage image, VkPipelineStageFlags reader)
{
    TransitionImage(g.cmd, image, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                    VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT,
                    reader, VK_ACCESS_SHADER_READ_BIT);
}

// DOOM-0331 L3 (4.3) / DOOM-0440 — the separable bloom blur, recorded once for both chains.
// One pipeline dispatched twice: pass 0 reads the half-res bloomImage[0] and writes the
// quarter-res [1] (the half -> quarter downsample rides the bilinear fetch, so it is free);
// pass 1 reads [1] and writes [2]. The two chains differ only in who reads pass 1's
// output: the raster composite.frag (FRAGMENT) or rt_tonemap (COMPUTE), so that stage is
// the parameter. Returns false if the blur is not ready.
static bool RecordBloomBlur(VkPipelineStageFlags pass1Reader)
{
    if (!(g.bloomBlurPipeline && g.bloomBlurDs[0] && g.bloomBlurDs[1]))
        return false;
    vkCmdBindPipeline(g.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, g.bloomBlurPipeline);
    for (uint32_t p = 0; p < 2; p++)
    {
        BloomTargetToGeneral(g.bloomImage[1 + p]);

        // dir carries the axis AND the per-pass step factor (4.3): pass 0 reads
        // half-res and writes quarter, so its offsets are doubled; pass 1 reads and
        // writes quarter, so they are not. srcTexelSize is exactly 1/size of the image
        // being READ, with no factor folded in -- putting the factor here instead
        // builds pass 0 at half its reach and the halo comes out silently oval.
        const VkExtent2D& src = g.bloomExtent[p];
        const VkExtent2D& dst = g.bloomExtent[1 + p];
        float blpush[4] = { p == 0 ? 2.0f : 0.0f,
                            p == 0 ? 0.0f : 1.0f,
                            1.0f / (float)src.width,
                            1.0f / (float)src.height };
        vkCmdBindDescriptorSets(g.cmd, VK_PIPELINE_BIND_POINT_COMPUTE,
                                g.bloomBlurPipeLayout, 0, 1, &g.bloomBlurDs[p], 0, nullptr);
        vkCmdPushConstants(g.cmd, g.bloomBlurPipeLayout, VK_SHADER_STAGE_COMPUTE_BIT,
                           0, sizeof(blpush), blpush);
        vkCmdDispatch(g.cmd, (dst.width + 7) / 8, (dst.height + 7) / 8, 1);

        // Pass 0's output feeds the next dispatch (compute); pass 1's feeds the chain's
        // own reader.
        BloomTargetToSampled(g.bloomImage[1 + p],
                             p == 0 ? VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT : pass1Reader);
    }
    return true;
}

// DOOM-0712: -svgfdump <dir> <n>, the capture ExperiRays' SVGF parity test reads
// (EXRAY-0032 INV-4; the format is in its tests/device/test_svgf_parity.cpp). After
// kSvgfDumpWarmup denoised frames it clears the denoiser's history, then for n frames
// copies the render-size region of gpos, gnorm, gillum and gspec (the passes' inputs)
// and of the last a-trous step's atrous and satrous out of the GPU, with the temporal
// and four a-trous push blocks. It writes <dir>/frame-NN/<image>.f32 (RGBA float32,
// little-endian, rows from the top) and <dir>/capture.json, then exits. Refused with
// render_scale_dynamic on: the size must not move between frames. The camera has to
// move between frames for INV-4 to mean anything; scripts/make_demo_fixture.py turn
// makes a demo that does.
#ifndef DOOM_GLSLC_VERSION
#define DOOM_GLSLC_VERSION "unknown"
#endif
static const int kSvgfDumpWarmup = 35;
struct SvgfDumpPC {   // SvgfPC less matEmis
    float    prevPos[4], prevDir[4], prevRight[4], prevUp[4];
    uint32_t misc[4], misc2[4], misc3[4];
};
static_assert(sizeof(SvgfDumpPC) == 112, "SvgfDumpPC must be SvgfPC's first 112 bytes");
struct SvgfDumpImage { const char* name; int sv; bool pos; };   // pos: gpos, packed
static size_t SvgfDumpPixelBytes(const SvgfDumpImage&) { return 8u; }   // rg32ui or rgba16f
static struct {
    std::string dir;
    int         want = 0, done = 0, warm = 0;
    bool        on = false, live = false, pending = false;
    uint32_t    w = 0, h = 0;
    SvgfDumpPC  temporal = {}, atrous[kAtrousIters] = {};
    float       cam[4][4] = {};      // the frame's curPos, curDir, curRight, curUp
    std::string frames;              // capture.json's frame entries so far
    VkBuffer       buf = VK_NULL_HANDLE;
    VkDeviceMemory mem = VK_NULL_HANDLE;
    void*          map = nullptr;
    VkDeviceSize   cap = 0;
} svgfDump;
// The six images in file order. gpos and gnorm take the frame's parity half, atrous and
// satrous the last step's output half (SvgfDumpRecordCopies).
static const SvgfDumpImage kSvgfDumpImages[6] = {
    { "gpos",   SV_GPOS0,   true  }, { "gnorm",  SV_GNORM0, false }, { "gillum", SV_ILLUM, false },
    { "gspec",  SV_SPEC,    false }, { "atrous", SV_ATROUS0, false }, { "satrous", SV_SATROUS0, false },
};

static float SvgfDumpHalf(uint16_t h)
{
    const uint32_t sign = (uint32_t)(h & 0x8000u) << 16, e = (h >> 10) & 0x1fu, m = h & 0x3ffu;
    uint32_t bits;
    if (e == 31u)     bits = sign | 0x7f800000u | (m << 13);             // inf, NaN
    else if (e != 0u) bits = sign | ((e + 112u) << 23) | (m << 13);       // normal
    else if (m == 0u) bits = sign;                                        // zero
    else {                                                                // subnormal
        int shift = 0;
        uint32_t mm = m;
        while (!(mm & 0x400u)) { mm <<= 1; shift++; }
        bits = sign | ((uint32_t)(113 - shift) << 23) | ((mm & 0x3ffu) << 13);
    }
    float f;
    std::memcpy(&f, &bits, 4);
    return f;
}

static void SvgfDumpPCJson(std::string& out, const SvgfDumpPC& p)
{
    char b[128];
    auto f4 = [&](const char* k, const float* v, const char* sep) {
        std::snprintf(b, sizeof b, "\"%s\": [%.9g, %.9g, %.9g, %.9g]%s", k, v[0], v[1], v[2], v[3], sep);
        out += b;
    };
    auto u4 = [&](const char* k, const uint32_t* v, const char* sep) {
        std::snprintf(b, sizeof b, "\"%s\": [%u, %u, %u, %u]%s", k, v[0], v[1], v[2], v[3], sep);
        out += b;
    };
    out += '{';
    f4("prevPos", p.prevPos, ", ");  f4("prevDir", p.prevDir, ", ");
    f4("prevRight", p.prevRight, ", "); f4("prevUp", p.prevUp, ", ");
    u4("misc", p.misc, ", "); u4("misc2", p.misc2, ", "); u4("misc3", p.misc3, "");
    out += '}';
}

static std::string SvgfDumpJsonString(const char* s)
{
    std::string o = "\"";
    for (; *s; s++) {
        const unsigned char c = (unsigned char)*s;
        if (c == '"' || c == '\\') { o += '\\'; o += (char)c; }
        else if (c < 0x20) { char e[8]; std::snprintf(e, sizeof e, "\\u%04x", c); o += e; }
        else o += (char)c;
    }
    return o + "\"";
}

// Reads -svgfdump once; true while frames are still to be captured.
static bool SvgfDumpWanted()
{
    static bool parsed = false;
    if (!parsed) {
        parsed = true;
        const int p = M_CheckParm("-svgfdump");
        if (p) {
            char* end = nullptr;
            const long n = (p + 2 < myargc) ? std::strtol(myargv[p + 2], &end, 10) : 0;
            if (p + 2 >= myargc || *end != '\0' || n < 1 || n > 100)
                I_Error("-svgfdump <dir> <n>: n must be a whole number from 1 to 100");
            svgfDump.dir  = myargv[p + 1];
            svgfDump.want = (int)n;
            svgfDump.on   = true;
        }
    }
    return svgfDump.on && svgfDump.done < svgfDump.want;
}

// Makes -svgfdump's output folder, or stops with I_Error: the throwing overload
// would end the run through std::terminate, with no message.
static void SvgfDumpMakeDir(const std::string& dir)
{
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    if (ec)
        I_Error("-svgfdump: cannot make %s: %s", dir.c_str(), ec.message().c_str());
}

// Frees the capture's readback buffer, so a renderer re-init starts with none.
static void SvgfDumpFree()
{
    if (svgfDump.buf) vkDestroyBuffer(g.device, svgfDump.buf, nullptr);
    if (svgfDump.mem) vkFreeMemory(g.device, svgfDump.mem, nullptr);   // unmaps it too
    svgfDump.buf = VK_NULL_HANDLE;
    svgfDump.mem = VK_NULL_HANDLE;
    svgfDump.map = nullptr;
    svgfDump.cap = 0;
    svgfDump.pending = false;   // a copy not collected yet went with the buffer
}

// Called at the top of a denoised frame. After the warm-up it clears the history, so
// the first captured frame starts a fresh one, as the lab's passes do.
static void SvgfDumpBeginFrame(uint32_t w, uint32_t h)
{
    if (!SvgfDumpWanted()) return;
    if (!svgfDump.live) {
        if (++svgfDump.warm <= kSvgfDumpWarmup) return;
        if (rb_drs)
            I_Error("-svgfdump: set render_scale_dynamic 0, so the size holds still");
        VkCommandBuffer cb = BeginOneTime();
        ClearSvgfHistory(cb);
        EndOneTime(cb);
        ResetSvgfCamera();
        g.svgfPrevW = g.svgfPrevH = 0;
        svgfDump.live = true;
        svgfDump.w = w; svgfDump.h = h;
        SvgfDumpMakeDir(svgfDump.dir);
        fprintf(stderr, "-svgfdump: capturing %d frames at %ux%u into %s\n",
                svgfDump.want, w, h, svgfDump.dir.c_str());
    }
    if (w != svgfDump.w || h != svgfDump.h)
        I_Error("-svgfdump: the render size moved from %ux%u to %ux%u", svgfDump.w, svgfDump.h, w, h);
}

// True on a frame whose denoiser pushes and images are being captured.
static bool SvgfDumpCapturing()
{
    return svgfDump.live && svgfDump.done < svgfDump.want;
}

// Records the copies after the last a-trous step: parity picks gpos and gnorm, fin the
// a-trous output half.
static void SvgfDumpRecordCopies(VkCommandBuffer cmd, uint32_t parity, uint32_t fin)
{
    const VkDeviceSize px = (VkDeviceSize)svgfDump.w * svgfDump.h;
    VkDeviceSize need = 0;
    for (const SvgfDumpImage& im : kSvgfDumpImages) need += px * SvgfDumpPixelBytes(im);
    if (svgfDump.cap < need) {
        SvgfDumpFree();
        CreateRtBuffer(need, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                       VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                       &svgfDump.buf, &svgfDump.mem, "svgfdump");
        Check(vkMapMemory(g.device, svgfDump.mem, 0, VK_WHOLE_SIZE, 0, &svgfDump.map), "vkMapMemory(svgfdump)");
        svgfDump.cap = need;
    }
    VkMemoryBarrier toCopy = { VK_STRUCTURE_TYPE_MEMORY_BARRIER };
    toCopy.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
    toCopy.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                         0, 1, &toCopy, 0, nullptr, 0, nullptr);
    VkDeviceSize off = 0;
    for (const SvgfDumpImage& im : kSvgfDumpImages) {
        const int half = (im.sv == SV_GPOS0 || im.sv == SV_GNORM0) ? (int)parity
                       : (im.sv == SV_ATROUS0 || im.sv == SV_SATROUS0) ? (int)fin : 0;
        VkBufferImageCopy r = {};
        r.bufferOffset     = off;
        r.imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
        r.imageExtent      = { svgfDump.w, svgfDump.h, 1 };
        vkCmdCopyImageToBuffer(cmd, g.svImg[im.sv + half], VK_IMAGE_LAYOUT_GENERAL, svgfDump.buf, 1, &r);
        off += px * SvgfDumpPixelBytes(im);
    }
    // The host reads the buffer after this frame's fence; the next frame's shader writes
    // to these images wait on the copies.
    VkMemoryBarrier after = { VK_STRUCTURE_TYPE_MEMORY_BARRIER };
    after.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    after.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT,
                         VK_PIPELINE_STAGE_HOST_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                         0, 1, &after, 0, nullptr, 0, nullptr);
    svgfDump.pending = true;
}

// After the fence: write the frame the last submit captured; after the last frame,
// write capture.json and exit.
static void SvgfDumpCollect()
{
    if (!svgfDump.pending) return;
    svgfDump.pending = false;
    char sub[32];
    std::snprintf(sub, sizeof sub, "/frame-%02d", svgfDump.done);
    const std::string fdir = svgfDump.dir + sub;
    SvgfDumpMakeDir(fdir);
    const size_t px = (size_t)svgfDump.w * svgfDump.h;
    const unsigned char* src = (const unsigned char*)svgfDump.map;
    std::vector<float> out(px * 4);
    for (const SvgfDumpImage& im : kSvgfDumpImages) {
        if (im.pos) {
            // The capture's format holds world positions: gposUnpack's arithmetic
            // (gpos.glsl). A sky pixel keeps the zeros it always had.
            const auto& cam = svgfDump.cam;
            const float W = (float)svgfDump.w, H = (float)svgfDump.h;
            for (size_t k = 0; k < px; k++) {
                uint32_t rec[2];
                std::memcpy(rec, src + k * 8, 8);
                const bool  sky = (rec[1] & 0xFFFFu) == 0xFFFFu;
                float       depth;
                std::memcpy(&depth, &rec[0], 4);
                const float ax = (float)(k % svgfDump.w) + (float)(int8_t)(rec[1] >> 16) * (W / 512.0f);
                const float ay = (float)(k / svgfDump.w) + (float)(int8_t)(rec[1] >> 24) * (W / 512.0f);
                const float nx = 2.0f * (ax + 0.5f + cam[0][3]) / W - 1.0f;
                const float ny = 2.0f * (ay + 0.5f + cam[1][3]) / H - 1.0f;
                for (int c = 0; c < 3; c++)
                    out[k * 4 + c] = sky ? 0.0f
                        : cam[0][c] + depth * (cam[1][c] + cam[2][c] * nx * cam[2][3] - cam[3][c] * ny * cam[3][3]);
                out[k * 4 + 3] = sky ? -1.0f : (float)(rec[1] & 0xFFFFu);
            }
        } else {
            for (size_t k = 0; k < px * 4; k++) {
                uint16_t hv;
                std::memcpy(&hv, src + k * 2, 2);
                out[k] = SvgfDumpHalf(hv);
            }
        }
        src += px * SvgfDumpPixelBytes(im);
        const std::string path = fdir + "/" + im.name + ".f32";
        FILE* f = std::fopen(path.c_str(), "wb");
        const bool ok = f && std::fwrite(out.data(), 16u, px, f) == px;
        if (!f || std::fclose(f) != 0 || !ok)
            I_Error("-svgfdump: cannot write %s", path.c_str());
    }
    if (!svgfDump.frames.empty()) svgfDump.frames += ",\n    ";
    svgfDump.frames += "{\"temporal\": ";
    SvgfDumpPCJson(svgfDump.frames, svgfDump.temporal);
    svgfDump.frames += ", \"atrous\": [";
    for (int s = 0; s < kAtrousIters; s++) {
        if (s) svgfDump.frames += ", ";
        SvgfDumpPCJson(svgfDump.frames, svgfDump.atrous[s]);
    }
    svgfDump.frames += "]}";
    if (++svgfDump.done < svgfDump.want) return;

    VkPhysicalDeviceDriverProperties dp = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES };
    VkPhysicalDeviceProperties2 p2 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2 };
    p2.pNext = &dp;
    vkGetPhysicalDeviceProperties2(g.phys, &p2);
    char driver[VK_MAX_DRIVER_NAME_SIZE + VK_MAX_DRIVER_INFO_SIZE + 2];
    std::snprintf(driver, sizeof driver, "%s %s", dp.driverName, dp.driverInfo);
    char line[160];
    std::snprintf(line, sizeof line, "{\n  \"width\": %u, \"height\": %u,\n", svgfDump.w, svgfDump.h);
    std::string js = line;
    js += "  \"device\": " + SvgfDumpJsonString(p2.properties.deviceName) + ",\n";
    js += "  \"driver\": " + SvgfDumpJsonString(driver) + ",\n";
    js += "  \"glslc\": " + SvgfDumpJsonString(DOOM_GLSLC_VERSION) + ",\n";
    std::snprintf(line, sizeof line, "  \"render_scale\": %d, \"render_scale_dynamic\": %d,\n",
                  rb_renderscale, rb_drs);
    js += line;
    js += "  \"frames\": [\n    " + svgfDump.frames + "\n  ]\n}\n";
    const std::string path = svgfDump.dir + "/capture.json";
    FILE* f = std::fopen(path.c_str(), "wb");
    const bool ok = f && std::fwrite(js.data(), 1, js.size(), f) == js.size();
    if (!f || std::fclose(f) != 0 || !ok)
        I_Error("-svgfdump: cannot write %s", path.c_str());
    fprintf(stderr, "-svgfdump: wrote %d frames to %s\n", svgfDump.done, svgfDump.dir.c_str());
    exit(0);
}

// One traced frame's sizes and switches, worked out at the top of RecordRtTrace.
struct TraceFrame {
    uint32_t w, h;              // render size: the trace, SVGF and TAAU's input
    uint32_t dispW, dispH;      // display size: TAAU's output, the label, the blit
    float    jitterX, jitterY;  // TAAU's sub-pixel jitter in render pixels (0 when off)
    bool     taauActive, prof;  // prof: the GPU pass timers are on this frame
};

// RecordRtTrace's push block, filled from this frame's view and settings. No Vulkan call.
// c and s are the cos and sin of the view yaw. RecordRtTrace fills misc3 after the call.
static void FillRtPushConstants(RtPushConstants& pc, float c, float s, const TraceFrame& tf)
{
    const uint32_t w = tf.w, h = tf.h, dispW = tf.dispW, dispH = tf.dispH;
    const float    jitterX = tf.jitterX, jitterY = tf.jitterY;

    pc.camPos[0] = g.lastView.x; pc.camPos[1] = g.lastView.y; pc.camPos[2] = g.lastView.z;
    pc.camDir[0] = c;            pc.camDir[1] = s;            pc.camDir[2] = 0.0f;
    pc.camRight[0] = s;          pc.camRight[1] = -c;         pc.camRight[2] = 0.0f;
    pc.camRight[3] = 1.0f;                                   // tan(45 deg)
    // Vertical FOV from the DISPLAY aspect (the frustum is display-shaped); the render
    // sub-rect is a uniform scale of it, so the same tangents drive both.
    pc.camUp[2] = 1.0f;          pc.camUp[3] = (float)dispH / (float)dispW;
    pc.camPos[3] = jitterX;      pc.camDir[3] = jitterY;     // 6-d sub-pixel jitter (0 when off)
    pc.misc[0] = (uint32_t)rb_rtdebug;
    pc.misc[1] = w; pc.misc[2] = h;
    pc.misc[3] = (uint32_t)g.matNumWall;   // flat-id offset for mode-3 textured decode
    pc.misc2[0] = g.emitCount;             // NEE emitter triangle count (step 3b)
    pc.misc2[1] = g.probeCount;            // GI probe count (step 4c; 0 -> no GI)
    // Muzzle-flash gate (step 5): player->extralight [0,1] forwarded as the flash
    // intensity (0 = not firing -> the dynamic light is skipped). Bit-cast into the
    // uint slot; the shader reads it back with uintBitsToFloat.
    std::memcpy(&pc.misc2[2], &g.lastView.extralight, sizeof(float));
    // DOOM-0044 flashlight gate: the player headlamp on/off (rb_flashlight). Its
    // position + aim are the eye + view dir already in camPos/camDir, so only the
    // enable bit is forwarded, into the spare misc2.w slot (read as misc2.w != 0u).
    pc.misc2[3] = rb_flashlight ? 1u : 0u;
    pc.misc4[0]    = (uint32_t)(g.matNumWall + g.matNumFlat);   // sprite material base (DOOM-0100)
    // DOOM-0084: emitters [staticCount, emitCount) are the per-frame sprite lights —
    // the shader treats them as omnidirectional (a lamp emits all ways, not as a
    // camera-facing card). Static wall/flat emitters before this index stay oriented.
    // DOOM-0093: never past the records FinalizeEmitters wrote. The static set can
    // grow beyond the buffer's cap on a texture change, and the shader binary-searches
    // [0, omniStart) with no bound of its own.
    pc.misc4[1]    = (uint32_t)nee_omni_start((int)g.staticWgt.size(), (int)g.emitCount);
    // DOOM-0119: REJECT cull dimension (sector count). 0 when no matrix was uploaded
    // (rejectBuf absent), which disables the shader cull entirely. DOOM-0526:
    // also 0 past 65535 sectors, where the shader's 32-bit bit index would wrap.
    pc.misc4[2]    = (g.rejectBuf && g.rejectSectors <= 65535u) ? g.rejectSectors : 0u;
    // DOOM-0141: sky wall-texture bindless id for the panorama sample (sky hit /
    // miss). 0xFFFFFFFF when the level has no sky geometry -> the shader falls back
    // to the flat skyFill (a miss in an enclosed level is degenerate anyway).
    pc.misc4[3]    = (g.skyMeshVerts > 0) ? (uint32_t)g.skyMeshTexnum : 0xFFFFFFFFu;
    // DOOM-0179: world-grime overlay slot in hdTex[] (loaded per level by EnsureHdMaterials;
    // -1 on the default all-paletted set -> 0xFFFFFFFF disables the shader's grime branch).
    pc.misc5[0]    = (g.hdGrungeIdx >= 0) ? (uint32_t)g.hdGrungeIdx : 0xFFFFFFFFu;
    // DOOM-0181: de-tile quality dial (misc5.y) from rb_detile (0=off,1=2-tap,2=4-tap; `]` key).
    // Forced 0 when no HD materials are loaded (nothing to de-tile), so the dial is a no-op there.
    pc.misc5[1]    = (g.hdBuilt && g.matNumWall + g.matNumFlat > 0) ? (uint32_t)rb_detile : 0u;
    // DOOM-0181: dirt-colour texture slot in hdTex[] (misc5.z) for the filth-stain colour;
    // 0xFFFFFFFF when absent -> shader falls back to its procedural earthy ramp.
    pc.misc5[2]    = (g.hdDirtIdx >= 0) ? (uint32_t)g.hdDirtIdx : 0xFFFFFFFFu;
    // DOOM-0187: filth master toggle (misc5.w) from rb_filth (1=on,0=off; `[` key). Not HD-gated —
    // applyGrime paints paletted surfaces too — so this is a plain runtime on/off of the stain layer.
    pc.misc5[3]    = rb_filth ? 1u : 0u;
    // DOOM-0183: ripple time + wet toggle (misc6). y gates the shader's ripple/highlight/puddle
    // layers only (rb_wet) -- never the glow (that Le is CPU-built).
    const float effectsSec = EffectsSeconds();
    std::memcpy(&pc.misc6[0], &effectsSec, sizeof(float));
    pc.misc6[1]    = (rb_wet ? kRtWetBit : 0u) | (RoomLightOff() ? kRtRoomLightOffBit : 0u)
                   | (GlowOff() ? kRtGlowOffBit : 0u);
    pc.misc7[0]    = SurfaceDetailLane();
    pc.misc7[1]    = SpecularLane();
    pc.misc7[2]    = (uint32_t)RB_MaterialCount();
    // DOOM-0598: HD albedo + normal mip bias for the display TAAU rebuilds to; 0 when not upscaled.
    const float lodBias = std::log2((float)dispH / (float)h);
    std::memcpy(&pc.misc7[3], &lodBias, sizeof(float));
    pc.misc6[2]    = FogStrength();     // DOOM-0011: fog strength 0..3 (`;` key); 0 skips the march (INV-8)
    {   // DOOM-0011: the outdoor fog layer's altitude, per level (0 if no open-sky sector)
        float fz = g.levelMesh ? g.levelMesh->fogFloorZ : 0.0f;
        std::memcpy(&pc.fogFloorZ, &fz, sizeof(float));
        // DOOM-0300: the wisp drift heading for this level (seeded from the map, so a
        // -shotcompare golden capture stays bit-exact). 0 with no mesh is a valid heading.
        float wa = g.levelMesh ? g.levelMesh->wispAngle : 0.0f;
        std::memcpy(&pc.wispAngle, &wa, sizeof(float));
    }
    {   // DOOM-0011 L4: the hell profile's fog density, bit-cast float. 0 on every
        // non-hell level, which is what makes the whole profile term vanish there.
        // g.lastView, NOT a bare `view` -- this function takes no rb_view_t; every
        // other per-frame field it reads comes off the cached copy (g.lastView.angle,
        // .x, .extralight, above).
        float haze = g.lastView.hazeDensity;
        std::memcpy(&pc.misc6[3], &haze, sizeof(float));
    }
    pc.vertsAddr   = BufferAddress(g.vbuf);
    pc.emitAddr    = g.emitBuf    ? BufferAddress(g.emitBuf)    : 0;
    pc.matEmisAddr = g.matEmisBuf ? BufferAddress(g.matEmisBuf) : 0;
    pc.probeAddr   = g.probeBuf   ? BufferAddress(g.probeBuf)   : 0;
    pc.triSsAddr   = g.triSsBuf   ? BufferAddress(g.triSsBuf)   : 0;
    pc.spriteVertsAddr = g.sprWorldBuf ? BufferAddress(g.sprWorldBuf) : 0;
    pc.subSecAddr  = g.subSecBuf  ? BufferAddress(g.subSecBuf)  : 0;   // DOOM-0119
    pc.emitSecAddr = g.emitSecBuf ? BufferAddress(g.emitSecBuf) : 0;
    pc.rejectAddr  = g.rejectBuf  ? BufferAddress(g.rejectBuf)  : 0;
}

// Compute->compute RAW barrier (storage image write -> read) between the denoiser passes
// and the passes after them.
static void SvgfBarrier()
{
    VkMemoryBarrier mb = {};
    mb.sType         = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
    mb.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
    mb.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
    vkCmdPipelineBarrier(g.cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                         VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0,
                         1, &mb, 0, nullptr, 0, nullptr);
}

// The SVGF passes' shared push block: last denoised frame's camera and this frame's, this
// frame's parity and render size, and the exposure EV.
static void FillSvgfPushConstants(SvgfPC& spc, const RtPushConstants& pc, uint32_t svgfParity,
                                  uint32_t w, uint32_t h)
{
    std::memcpy(spc.prevPos,   g.prevCamPos,   sizeof(spc.prevPos));
    std::memcpy(spc.prevDir,   g.prevCamDir,   sizeof(spc.prevDir));
    std::memcpy(spc.prevRight, g.prevCamRight, sizeof(spc.prevRight));
    std::memcpy(spc.prevUp,    g.prevCamUp,    sizeof(spc.prevUp));
    std::memcpy(spc.curPos,    pc.camPos,      sizeof(spc.curPos));     // w = jitter x
    std::memcpy(spc.curDir,    pc.camDir,      sizeof(spc.curDir));     // w = jitter y
    std::memcpy(spc.curRight,  pc.camRight,    sizeof(spc.curRight));   // w = tan(hFov/2)
    std::memcpy(spc.curUp,     pc.camUp,       sizeof(spc.curUp));      // w = tan(vFov/2)
    spc.misc[0] = svgfParity;
    spc.misc[1] = w; spc.misc[2] = h;
    // DOOM-0096 brightness: map the rb_exposure slider to a photographic EV and hand it
    // to the composite tonemap via misc3.x (bit-cast float). Only svgf_composite reads
    // misc3.x.
    {
        float ev = RB_ExposureEV(rb_exposure);
        std::memcpy(&spc.misc3[0], &ev, sizeof(float));
    }
}

// Step 6a/6b's first two passes: temporal accumulation, then the a-trous iterations.
// Returns the a-trous buffer the last iteration wrote, which the composite reads.
static uint32_t RecordSvgfFilter(SvgfPC& spc, uint32_t svgfParity, const TraceFrame& tf)
{
    const uint32_t w = tf.w, h = tf.h;
    const bool     prof = tf.prof;
    const uint32_t gx = (w + 7) / 8, gy = (h + 7) / 8;

    // 1) temporal accumulation (feed -> atrous[0]).
    // DOOM-0768: misc3.y carries the specular setting to the temporal and a-trous passes.
    // With it off they leave the highlight's images alone, so when it comes back on, its
    // history is cleared first: a highlight from before would otherwise blend back in.
    spc.misc3[1] = SpecularLane();
    if (spc.misc3[1] && !g.svgfSpecLast) ClearSvgfSpecHistory();
    g.svgfSpecLast = spc.misc3[1];
    SvgfBarrier();
    vkCmdBindPipeline(g.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, g.svgfTemporal);
    spc.misc[3] = 0; spc.misc2[0] = 0; spc.misc2[1] = 0;
    // DOOM-0596: the size the history was drawn at. The scale can now move between
    // frames, and svgf_temporal.comp looks its history up in that frame's pixels.
    // The composite below overwrites these two lanes with its own values.
    spc.misc2[2] = g.svgfPrevW ? g.svgfPrevW : w;
    spc.misc2[3] = g.svgfPrevH ? g.svgfPrevH : h;
    vkCmdPushConstants(g.cmd, g.svgfPipeLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(spc), &spc);
    if (SvgfDumpCapturing()) {
        std::memcpy(&svgfDump.temporal, &spc, sizeof(SvgfDumpPC));
        std::memcpy(svgfDump.cam, spc.curPos, sizeof(svgfDump.cam));
    }
    vkCmdDispatch(g.cmd, (w + 15) / 16, (h + 15) / 16, 1);   // svgf_temporal.comp's 16x16 groups
    // DOOM-0144: split the denoise+TAAU bucket into its sub-passes (slots 5/6/7).
    if (prof) vkCmdWriteTimestamp(g.cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, g.gpuTimerPool, TS_TEMPORAL_END);

    // 2) edge-aware a-trous: kAtrousIters iterations, hole step doubling, ping-ponging
    //    atrous[0]<->atrous[1]. Iteration 0 also writes the colour history.
    // DOOM-0090: no more than the four steps 1, 2, 4 and 8. A coarser step would
    // smooth only very-low-frequency residual noise, the least visible level, for
    // the cost of a whole extra pass.
    // DOOM-0678: steps up to kAtrousTileMaxStep run svgf_atrous.comp's shared-memory tile
    // build in 16x16 groups. misc3.y, set above, tells the pass
    // whether the specular channel is on; the composite overwrites it with its own lane.
    const uint32_t kAtrousTileMaxStep = 4;   // DOOM-0768: the tile build ran step 8 slower
    uint32_t ping = 0;
    for (int i = 0; i < kAtrousIters; i++) {
        SvgfBarrier();
        const uint32_t step  = 1u << i;
        const bool     tiled = g.svgfAtrousTile && step <= kAtrousTileMaxStep;
        vkCmdBindPipeline(g.cmd, VK_PIPELINE_BIND_POINT_COMPUTE,
                          tiled ? g.svgfAtrousTile : g.svgfAtrous);
        spc.misc[3]  = step;                 // hole step 1,2,4,8
        spc.misc2[0] = ping;                 // source index
        spc.misc2[1] = (uint32_t)i;          // iter (0 -> writes history)
        vkCmdPushConstants(g.cmd, g.svgfPipeLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(spc), &spc);
        if (SvgfDumpCapturing()) std::memcpy(&svgfDump.atrous[i], &spc, sizeof(SvgfDumpPC));
        // DOOM-0768: a tile group's pixels sit one step apart, so each block of 16 steps
        // square takes step x step groups (svgf_atrous.comp).
        const uint32_t span = 16u * step;
        if (tiled) vkCmdDispatch(g.cmd, (w + span - 1) / span * step, (h + span - 1) / span * step, 1);
        else       vkCmdDispatch(g.cmd, gx, gy, 1);
        ping ^= 1u;                           // last written buffer = final result
    }
    if (prof) vkCmdWriteTimestamp(g.cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, g.gpuTimerPool, TS_ATROUS_END);
    if (SvgfDumpCapturing()) SvgfDumpRecordCopies(g.cmd, svgfParity, ping);   // DOOM-0712
    return ping;
}

// Step 6's composite: the filtered lighting back onto the surfaces, into rtImage (or, with
// the bloom split, rtHdrImage).
static void RecordSvgfComposite(SvgfPC& spc, const RtPushConstants& pc, uint32_t ping,
                                bool bloomActive, const TraceFrame& tf)
{
    const bool     prof = tf.prof;
    const uint32_t gx = (tf.w + 7) / 8, gy = (tf.h + 7) / 8;

    // 3) composite: re-modulate albedo + re-add emission + tonemap -> rtImage.
    // DOOM-0345 R1: with the bloom dial on, the -DBLOOM_SPLIT variant runs instead and
    // stores UNEXPOSED linear radiance into rtHdrImage (svgfSplitDs retargets binding
    // 7 at it); rt_tonemap.comp below then adds the bloom, exposes and encodes. With
    // the dial off this is byte-for-byte the pre-DOOM-0345 path (INV-1).
    SvgfBarrier();
    if (bloomActive)
        vkCmdBindDescriptorSets(g.cmd, VK_PIPELINE_BIND_POINT_COMPUTE,
                                g.svgfPipeLayout, 0, 1, &g.svgfSplitDs, 0, nullptr);
    vkCmdBindPipeline(g.cmd, VK_PIPELINE_BIND_POINT_COMPUTE,
                      bloomActive ? g.svgfCompositeSplit : g.svgfComposite);
    spc.misc[3]  = ping;                      // final a-trous source index
    spc.matEmis  = g.matEmisBuf ? BufferAddress(g.matEmisBuf) : 0;
    // DOOM-0011: mirror the megakernel's rb_fog gate (pc.misc6.z) into this smaller
    // SvgfPC block (which has no misc6 of its own) via the free misc3.y lane — the
    // composite's svgf_composite.comp reads it back as pc.misc3.y (INV-8).
    spc.misc3[1] = pc.misc6[2];
    // DOOM-0768: the specular setting, in the a-trous iteration's lane, which only those
    // passes read; with it off the composite does not read satrous.
    spc.misc2[1] = SpecularLane();
    // DOOM-0455: the powerup mode (misc3.z) and THIS frame's camera for the visor
    // (misc2.zw, misc3.w as bit-cast floats). prevPos is the previous denoised
    // frame's camera, so it will not do. Only the composite reads these lanes:
    // the temporal and a-trous passes read misc2.xy alone, and of misc3 only the
    // y lane, the specular setting, set above (DOOM-0678, DOOM-0768).
    spc.misc3[2] = (uint32_t)g.lastView.fixedMode;
    std::memcpy(&spc.misc2[2], &g.lastView.x, sizeof(float));
    std::memcpy(&spc.misc2[3], &g.lastView.y, sizeof(float));
    std::memcpy(&spc.misc3[3], &g.lastView.z, sizeof(float));
    vkCmdPushConstants(g.cmd, g.svgfPipeLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(spc), &spc);
    vkCmdDispatch(g.cmd, gx, gy, 1);
    if (prof) vkCmdWriteTimestamp(g.cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, g.gpuTimerPool, TS_SVGF_COMPOSITE_END);
}

// DOOM-0345 R1/R2 — the traced bloom: the bright pass and blur, then rt_tonemap. The split
// path only (bloomActive).
static void RecordRtBloom(const SvgfPC& spc, const TraceFrame& tf)
{
    const uint32_t w = tf.w, h = tf.h;
    const bool     prof = tf.prof;
    const uint32_t gx = (w + 7) / 8, gy = (h + 7) / 8;

    SvgfBarrier();                        // composite's rtHdrImage stores -> loads here

    // 3a) DOOM-0345 R2 (§4.3) — the bright pass, then DOOM-0331's blur dispatched
    //     twice. rtHdrImage stays in GENERAL throughout (STORAGE only, both readers
    //     imageLoad it, so a SHADER_READ_ONLY transition would be invalid); the
    //     bloom targets take the closed cycle of BloomTargetToGeneral and
    //     BloomTargetToSampled, because their readers SAMPLE them. bloomRt is
    //     "did the chain actually run", which is not the same as the dial being on.
    bool bloomRt = false;
    if (g.bloomExtractRtPipeline && g.bloomExtractRtDs && g.bloomView[0])
    {
        BloomTargetToGeneral(g.bloomImage[0]);

        // threshold + knee from the ONE preset table (INV-8), and no EV: this chain
        // thresholds UNEXPOSED radiance, which is the whole point of decision 5.
        const BloomPreset& bp = BloomPresetFor(rb_bloom_rt);
        struct { uint32_t renderExtent[2]; float threshold, knee; } epush =
            { { w, h }, bp.threshold, bp.knee };
        vkCmdBindPipeline(g.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, g.bloomExtractRtPipeline);
        vkCmdBindDescriptorSets(g.cmd, VK_PIPELINE_BIND_POINT_COMPUTE,
                                g.bloomExtractRtPipeLayout, 0, 1,
                                &g.bloomExtractRtDs, 0, nullptr);
        vkCmdPushConstants(g.cmd, g.bloomExtractRtPipeLayout, VK_SHADER_STAGE_COMPUTE_BIT,
                           0, sizeof(epush), &epush);
        vkCmdDispatch(g.cmd, (g.bloomExtent[0].width + 7) / 8,
                             (g.bloomExtent[0].height + 7) / 8, 1);

        BloomTargetToSampled(g.bloomImage[0], VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);   // the blur's first pass reads it

        // The shared blur (DOOM-0440); pass 1's output feeds rt_tonemap, a compute pass.
        if (RecordBloomBlur(VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT))
            bloomRt = true;
    }
    static bool bloomRtWarned = false;
    if (!bloomRt && !bloomRtWarned)
    {
        bloomRtWarned = true;
        fprintf(stderr, "RT bloom: extract or blur not recorded "
                "(extract pipeline %d, set %d, view %d)\n",
                g.bloomExtractRtPipeline != VK_NULL_HANDLE,
                g.bloomExtractRtDs != VK_NULL_HANDLE, g.bloomView[0] != VK_NULL_HANDLE);
    }
    // DOOM-0345 R3 — slot 8 closes the bloom bucket, and it is UNCONDITIONAL within
    // this branch rather than paired with the inner guard: a frame where the dial is
    // on but the chain was skipped (a pipeline or view missing) would otherwise
    // leave the slot reset-and-unwritten and lose the whole print. Skipped work then
    // reads ~0 ms, which is the truth.
    if (prof) vkCmdWriteTimestamp(g.cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, g.gpuTimerPool, TS_RT_BLOOM_END);

    RtTonemapPC tmpc = {};
    tmpc.renderExtent[0] = w;
    tmpc.renderExtent[1] = h;
    // DOOM-0345 R2 — the combine, gated on whether the chain actually RAN this
    // frame rather than on the dial: a frame that skipped the extract would
    // otherwise blend whatever the raster chain last left in bloomImage[2]. Zero
    // is the shader's own branch, not a multiply by zero (a NaN would survive one).
    tmpc.bloomIntensity = bloomRt ? BloomPresetFor(rb_bloom_rt).intensity : 0.0f;
    // The same EV svgf_composite receives (bit-cast in misc3.x), forwarded rather
    // than recomputed so the two can never disagree — INV-6 is "applied exactly
    // once", and on this path that once is here.
    std::memcpy(&tmpc.ev, &spc.misc3[0], sizeof(float));
    tmpc.fixedMode = spc.misc3[2];   // DOOM-0455: the same mode the composite got
    vkCmdBindPipeline(g.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, g.rtTonemapPipeline);
    vkCmdBindDescriptorSets(g.cmd, VK_PIPELINE_BIND_POINT_COMPUTE,
                            g.rtTonemapPipeLayout, 0, 1, &g.rtTonemapDs, 0, nullptr);
    vkCmdPushConstants(g.cmd, g.rtTonemapPipeLayout, VK_SHADER_STAGE_COMPUTE_BIT,
                       0, sizeof(tmpc), &tmpc);
    vkCmdDispatch(g.cmd, gx, gy, 1);
    // DOOM-0345 R3 — slot 9 closes rt_tonemap's bucket and opens TAAU's.
    if (prof) vkCmdWriteTimestamp(g.cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, g.gpuTimerPool, TS_TONEMAP_END);
}

// Build step 6-d: TAAU, then RCAS when the Sharpness slider is on.
static void RecordTaau(uint32_t svgfParity, const TraceFrame& tf)
{
    const uint32_t dispW = tf.dispW, dispH = tf.dispH, renderW = tf.w, renderH = tf.h;
    const float    jitterX = tf.jitterX, jitterY = tf.jitterY;

    SvgfBarrier();                        // composite writes rtImage + MV -> TAAU reads
    // TAAU output -> GENERAL for the compute write (it sat in TRANSFER_SRC after the last
    // frame that blitted it). A direct frame writes nothing there, but the set still names it.
    ParkInGeneral(g.cmd, g.taImg[TA_OUT], VK_ACCESS_SHADER_WRITE_BIT,
                  VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);

    TaauPC tpc = {};
    tpc.misc[0] = svgfParity; tpc.misc[1] = dispW;   tpc.misc[2] = dispH;
    tpc.misc2[0] = renderW;   tpc.misc2[1] = renderH;
    tpc.jitter[0] = jitterX;  tpc.jitter[1] = jitterY;
    // DOOM-0599: the Sharpness slider; Off skips the RCAS pass entirely.
    const float rcasScale = RB_SharpnessScale(rb_sharpness);
    const bool  rcas = rcasScale > 0.0f && g.rcasPipeline != VK_NULL_HANDLE;
    tpc.misc[3]   = (rcas || g.rtDirect) ? 1u : 0u;   // TAAU leaves the output to RCAS or sharpen.frag
    tpc.jitter[2] = rcasScale;                   // read by rcas.comp only
    vkCmdBindPipeline(g.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, g.taauPipeline);
    vkCmdBindDescriptorSets(g.cmd, VK_PIPELINE_BIND_POINT_COMPUTE,
                            g.taauPipeLayout, 0, 1, &g.taauDs, 0, nullptr);
    vkCmdPushConstants(g.cmd, g.taauPipeLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(tpc), &tpc);
    vkCmdDispatch(g.cmd, (dispW + 7) / 8, (dispH + 7) / 8, 1);
    if (g.rtDirect)
    {
        g.sharpenPush = { svgfParity, rcas ? rcasScale : 0.0f };
        VkMemoryBarrier mb = {};          // TAAU writes hist[cur] -> sharpen.frag reads it
        mb.sType         = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
        mb.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
        mb.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        vkCmdPipelineBarrier(g.cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                             VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 1, &mb, 0, nullptr, 0, nullptr);
    }
    else if (rcas) {
        SvgfBarrier();                    // TAAU writes hist[cur] -> RCAS reads its cross
        // Same pipeline layout, so the set and tpc pushed above stay bound for RCAS.
        vkCmdBindPipeline(g.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, g.rcasPipeline);
        vkCmdDispatch(g.cmd, (dispW + 7) / 8, (dispH + 7) / 8, 1);
    }
}

// Step 6's denoiser chain, mode 6 only: feed (the trace dispatch, already recorded) ->
// temporal accumulation -> N edge-aware a-trous iterations -> composite, then the traced
// bloom and TAAU. Every pass reads and writes SVGF storage images in GENERAL, with a
// compute->compute barrier between passes. The composite writes rtImage, which TAAU reads,
// or without TAAU the blit.
static void RecordDenoiseChain(const TraceFrame& tf, const RtPushConstants& pc,
                               uint32_t svgfParity, bool bloomActive)
{
    SvgfPC spc = {};
    FillSvgfPushConstants(spc, pc, svgfParity, tf.w, tf.h);

    vkCmdBindDescriptorSets(g.cmd, VK_PIPELINE_BIND_POINT_COMPUTE,
                            g.svgfPipeLayout, 0, 1, &g.svgfDs, 0, nullptr);

    const uint32_t ping = RecordSvgfFilter(spc, svgfParity, tf);

    RecordSvgfComposite(spc, pc, ping, bloomActive, tf);

    // DOOM-0345 R3 (§5, site 8) — the mode-6, dial-OFF dummy. Slots 8 and 9 are only
    // WRITTEN on the split path, but they are always RESET, and a reset-but-unwritten
    // slot returns VK_NOT_READY and drops the WHOLE print — which would kill the
    // profiler on precisely the `bloom 0` arm the §6 measurement compares against.
    // Collapsing them onto slot 7 here makes both buckets read ~0 and leaves
    // profMs[7] = ts[3] - ts[9] still measuring TAAU. This is a SECOND site, not a
    // duplicate of RecordRtTrace's !denoise one: the real slot-5/6/7 writes sit in this
    // chain, which runs only when denoise, so a single block beside them never runs on a !denoise
    // frame, and a single block sited outside it charges the whole TAAU interval to
    // profMs[8] on an ordinary mode-6 bloom-0 frame.
    if (tf.prof && !bloomActive)
    {
        vkCmdWriteTimestamp(g.cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, g.gpuTimerPool, TS_RT_BLOOM_END);
        vkCmdWriteTimestamp(g.cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, g.gpuTimerPool, TS_TONEMAP_END);
    }

    // 3b) DOOM-0345 R1 (§4.4) — rt_tonemap: rtHdrImage (+ the blurred bloom, from R2)
    //     -> expose -> tone-map -> encode -> rtImage. Only on the split path; with the
    //     dial off this whole block is skipped and nothing here costs anything.
    //     It sits BEFORE TAAU, so the halo is reprojected with everything else (§10 Q1
    //     is the look call on that), and long before RecordRtOverlay, which is what
    //     keeps the weapon and HUD out of the bloom in both directions (INV-2).
    if (bloomActive)
        RecordRtBloom(spc, tf);

    // 4) temporal upscale (build step 6-d): reconstruct the full display image
    //    from the render-res denoised colour (rtImage) + motion vectors + this
    //    frame's jitter, accumulating into the parity history. TAAU only;
    //    the upscaled picture, not rtImage, then goes to the swapchain.
    if (tf.taauActive)
        RecordTaau(svgfParity, tf);
}

// The on-screen mode label (Debug Views only) and, under the profiler, "PROFILER" below it.
static void RecordModeLabel(const TraceFrame& tf)
{
    const uint32_t dispW = tf.dispW, dispH = tf.dispH;
    const bool     taauActive = tf.taauActive;

    VkMemoryBarrier mb = {};
    mb.sType         = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
    mb.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
    mb.dstAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
    vkCmdPipelineBarrier(g.cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                         VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0,
                         1, &mb, 0, nullptr, 0, nullptr);

    LabelPC lpc = {};
    lpc.w     = dispW;
    lpc.h     = dispH;
    lpc.scale = (dispH >= 1080u) ? 4u : (dispH >= 600u ? 3u : 2u);
    lpc.count = ModeLabel(rb_rtdebug, lpc.chars);
    // labelTaauDs retargets binding 7 (output) at the TAAU image; svgfDs writes
    // rtImage. Both layout-compatible with the label pipeline layout.
    VkDescriptorSet labelSet = taauActive ? g.labelTaauDs : g.svgfDs;
    vkCmdBindPipeline(g.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, g.labelPipeline);
    vkCmdBindDescriptorSets(g.cmd, VK_PIPELINE_BIND_POINT_COMPUTE,
                            g.labelPipeLayout, 0, 1, &labelSet, 0, nullptr);
    vkCmdPushConstants(g.cmd, g.labelPipeLayout, VK_SHADER_STAGE_COMPUTE_BIT,
                       0, sizeof(lpc), &lpc);
    // label.comp places its box itself, so the grid covers only the box: min(count, 12)
    // glyphs of 6*sc px (5-px glyph + 1-px gap) by 7*sc rows, plus a 2*sc pad each side.
    // Keep these sizes in step with label.comp.
    const auto dispatchLabelBox = [&lpc]() {
        const uint32_t sc = (lpc.scale & 0xFFu) ? (lpc.scale & 0xFFu) : 1u;   // high byte = line
        const uint32_t n  = lpc.count < 12u ? lpc.count : 12u;
        vkCmdDispatch(g.cmd, (n * 6u * sc + 4u * sc + 7u) / 8u, (11u * sc + 7u) / 8u, 1);
    };
    dispatchLabelBox();

    // DOOM-0090: when the GPU profiler (`\`) is on, stamp "PROFILER" as a second
    // line below the mode title, so it's clear on-screen the profiler is active
    // (the per-pass timings still print to the terminal). Same pipeline + set;
    // the high byte of scale selects line 1. A shader-write->write barrier orders
    // it after the mode-label write (disjoint rows, but keeps validation happy).
    if (rb_profile)
    {
        vkCmdPipelineBarrier(g.cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                             VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0,
                             1, &mb, 0, nullptr, 0, nullptr);
        lpc.count = LabelGlyphs("PROFILER", lpc.chars);
        lpc.scale |= (1u << 8);   // line 1 (below the mode title)
        vkCmdPushConstants(g.cmd, g.labelPipeLayout, VK_SHADER_STAGE_COMPUTE_BIT,
                           0, sizeof(lpc), &lpc);
        dispatchLabelBox();
    }
}

// DOOM-0202: -shotverify capture. finalImage is still TRANSFER_SRC here (the blit
// above just read it — a read/read alias, so no barrier), and it's R8G8B8A8_UNORM at
// display res: copy it into a host-visible buffer so the present path can write a PNG
// once this frame completes. The buffer is lazily sized to the (stable) display extent.
static void RecordShotCopy(VkImage finalImage, uint32_t dispW, uint32_t dispH)
{
    const VkDeviceSize need = (VkDeviceSize)dispW * dispH * 4;
    if (g.shotBuf == VK_NULL_HANDLE || g.shotBufSize < need)
    {
        if (g.shotBuf)    vkDestroyBuffer(g.device, g.shotBuf, nullptr);
        if (g.shotBufMem) vkFreeMemory(g.device, g.shotBufMem, nullptr);
        CreateRtBuffer(need, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                       VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                       &g.shotBuf, &g.shotBufMem);
        g.shotBufSize = need;
    }
    VkBufferImageCopy region = {};
    region.imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
    region.imageExtent      = { dispW, dispH, 1 };
    vkCmdCopyImageToBuffer(g.cmd, finalImage, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                           g.shotBuf, 1, &region);
    RecordHostReadBarrier(g.cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
    g.shotW = dispW; g.shotH = dispH;
}

// The final image (rtImage, or TAAU's output) to the swapchain: a 1:1 blit, the
// -shotverify copy when armed, and the swapchain left in PRESENT_SRC.
static void RecordFinalBlit(uint32_t idx, VkImage finalImage, const TraceFrame& tf)
{
    const uint32_t dispW = tf.dispW, dispH = tf.dispH;

    // final image GENERAL -> TRANSFER_SRC; swapchain UNDEFINED -> TRANSFER_DST.
    TransitionImage(g.cmd, finalImage, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                    VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT,
                    VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT);

    VkImageMemoryBarrier toDst = {};
    toDst.sType            = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    toDst.oldLayout        = VK_IMAGE_LAYOUT_UNDEFINED;
    toDst.newLayout        = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    toDst.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    toDst.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    toDst.image            = g.images[idx];
    toDst.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
    toDst.srcAccessMask    = 0;
    toDst.dstAccessMask    = VK_ACCESS_TRANSFER_WRITE_BIT;
    // DOOM-0552: the first scope starts at TRANSFER, the stage the submit waits the
    // acquire semaphore at, so the layout change is ordered after the acquire. From
    // TOP_OF_PIPE it was not: a WRITE_AFTER_READ hazard against vkAcquireNextImageKHR.
    vkCmdPipelineBarrier(g.cmd, VK_PIPELINE_STAGE_TRANSFER_BIT,
                         VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &toDst);

    // 1:1 blit (matched display extents); component-by-name copy, so R8G8B8A8 -> the
    // B8G8R8A8 swapchain carries no red/blue swap. The final image is display-sized
    // on every path (rtImage at display res, or the TAAU output), so this stays a
    // nearest 1:1 copy — the resolution reconstruction already happened in TAAU.
    VkImageBlit blit = {};
    blit.srcSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
    blit.srcOffsets[1]  = { (int32_t)dispW, (int32_t)dispH, 1 };
    blit.dstSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
    blit.dstOffsets[1]  = { (int32_t)dispW, (int32_t)dispH, 1 };
    vkCmdBlitImage(g.cmd, finalImage, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                   g.images[idx], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                   1, &blit, VK_FILTER_NEAREST);

    if (g.shotCapture)
        RecordShotCopy(finalImage, dispW, dispH);   // DOOM-0202

    // Swapchain TRANSFER_DST -> PRESENT_SRC for vkQueuePresentKHR.
    VkImageMemoryBarrier toPresent = toDst;
    toPresent.oldLayout     = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    toPresent.newLayout     = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    toPresent.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    toPresent.dstAccessMask = 0;
    vkCmdPipelineBarrier(g.cmd, VK_PIPELINE_STAGE_TRANSFER_BIT,
                         VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0, 0, nullptr, 0, nullptr, 1, &toPresent);
}

// The traced view runs through the temporal upscaler: denoised mode 6 with the
// Upscaler set to TAAU, and its pipeline built.
static bool TaauActive()
{
    return rb_rtdebug == 6 && rb_upscaler == 1 && g.taauPipeline != VK_NULL_HANDLE;
}

// The ray-traced frame, recorded in the profiler's phases: sprite BLAS/TLAS, the
// megakernel trace, the denoiser chain with the traced bloom and TAAU (mode 6), then the
// label and the blit, unless the frame is rtDirect. It leaves the swapchain image in
// PRESENT_SRC; RecordRtOverlay draws the world there if it is rtDirect, then the weapon and
// the 2D overlay over it.
void RecordRtTrace(uint32_t idx)
{
    const uint32_t dispW = g.extent.width, dispH = g.extent.height;

    // build step 6-d: the temporal upscaler runs only on the mode-6 denoised path
    // with the Upscaler set to TAAU. When active, the path tracer + SVGF render into a
    // render-scale sub-rectangle of the (display-sized) storage images and TAAU
    // reconstructs the full display image; otherwise everything runs at display
    // resolution and the present path blits rtImage as before (no behaviour change).
    const bool taauActive = TaauActive();
    // DOOM-0279: the label and -shotverify need the finished picture in an image; every
    // other upscaled frame is drawn straight to the swapchain.
    g.rtDirect = taauActive && !rb_rtdebug_menu && !g.shotCapture;
    uint32_t renderW = dispW, renderH = dispH;
    float jitterX = 0.0f, jitterY = 0.0f;
    if (taauActive) {
        int rw, rh;
        RsTaauRenderSize((int)dispW, (int)dispH, RenderScalePct(), &rw, &rh);
        renderW = (uint32_t)rw;
        renderH = (uint32_t)rh;
        // Halton(2,3) sub-pixel offset in render pixels, centred ([-0.5, 0.5)).
        uint32_t j = (g.svgfFrame % 16u) + 1u;
        jitterX = RadicalInverse(j, 2u) - 0.5f;
        jitterY = RadicalInverse(j, 3u) - 0.5f;
    }
    // From here `w`,`h` are the RENDER dimensions driving the trace + SVGF + the TAAU
    // input; `dispW`,`dispH` are the display dimensions for the label + final blit.
    const uint32_t w = renderW, h = renderH;
    if (rb_rtdebug == 6) SvgfDumpBeginFrame(w, h);   // DOOM-0712: -svgfdump

    // DOOM-0090: per-pass GPU timer. Reset the pool + stamp the frame's GPU start,
    // then stamp each pass boundary below. Read back by the next present after its fence
    // wait: one frame is on the GPU at a time (the slots are CPU build copies), so it is
    // complete. The readback in RB_Vulkan_Present names what each of the 10 slots times.
    const bool prof = GpuTimersWanted();
    const TraceFrame tf = { w, h, dispW, dispH, jitterX, jitterY, taauActive, prof };
    if (prof) {
        vkCmdResetQueryPool(g.cmd, g.gpuTimerPool, 0, VulkanState::kGpuTimerSlots);
        vkCmdWriteTimestamp(g.cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, g.gpuTimerPool, TS_TRACE_START);
    }

    // DOOM-0281: a door or lift that opened since the last flood has left the seep
    // field describing a map that no longer exists. Re-flood and ease it here, so the
    // copy lands ahead of the megakernel that samples it in this same buffer.
    RecordSeepRefresh(g.cmd);

    // DOOM-0131: refit the moving-sector world BLAS in-line (build step 5) when a
    // door/lift shifted geometry this frame. Recorded into g.cmd ahead of the TLAS
    // rebuild below (which reads the BLAS extents); an AS write->read barrier orders
    // them. Folding this into the frame buffer removes the old standalone one-time
    // submit that bubbled the GPU. blasDirty is latched in the present path even
    // under raster, so a move finished off-screen is caught the first traced frame.
    if (g.blasDirty)
    {
        RecordRefitAS(g.cmd);
        VkMemoryBarrier rmb = {};
        rmb.sType         = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
        rmb.srcAccessMask = VK_ACCESS_ACCELERATION_STRUCTURE_WRITE_BIT_KHR;
        rmb.dstAccessMask = VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR
                          | VK_ACCESS_ACCELERATION_STRUCTURE_WRITE_BIT_KHR;
        vkCmdPipelineBarrier(g.cmd, VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR,
                             VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR, 0,
                             1, &rmb, 0, nullptr, 0, nullptr);
        g.blasDirty = false;
    }

    // DOOM-0100: rebuild the per-frame sprite BLAS + TLAS (world + sprites) into
    // g.cmd before the trace dispatch, so primary rays this frame hit the world
    // sprites with real depth + lighting. No-op-ish when there are no sprites.
    RecordSpriteBlasAndTlas();
    if (prof) vkCmdWriteTimestamp(g.cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, g.gpuTimerPool, TS_SPRITES_END);

    // rtImage -> GENERAL for the compute write (prior contents are discarded).
    ParkInGeneral(g.cmd, g.rtImage, VK_ACCESS_SHADER_WRITE_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);

    // Camera basis: DOOM yaw in the xy plane, z up; 90 deg horizontal FOV
    // (FIELDOFVIEW), vertical derived from the aspect — matching the raster
    // Mat4PerspectiveH so the intersection view lines up with the raster one.
    const float c = std::cos(g.lastView.angle), s = std::sin(g.lastView.angle);
    RtPushConstants pc = {};
    FillRtPushConstants(pc, c, s, tf);

    // SVGF denoised view (step 6): mode 6. The feed writes this frame's G-buffer
    // half into gpos[parity]/gnorm[parity]; the temporal pass reprojects last
    // frame's [parity^1]. Parity advances once per denoised frame (end of this fn).
    const bool     denoise    = (rb_rtdebug == 6);
    // DOOM-0345 R1 (§4.4) — the one condition the whole feature is gated on, written once
    // and reused, so the split, the dispatches and (at R3) the profiler's dummy block can
    // never drift apart. `denoise` is the rb_rtdebug == 6 half: rtActive is true for the
    // debug views 1-4 as well, and those either tone-map inside pathtrace.comp (mode 4) or
    // never tone-map at all, so neither wants this chain. The pipeline/set tests are the
    // usual "created?" guards — a missing one falls back to the un-split path rather than
    // dropping the frame.
    const bool bloomActive = denoise && rb_bloom_rt > 0
                          && g.svgfCompositeSplit && g.svgfSplitDs && g.rtHdrView
                          && g.rtTonemapPipeline  && g.rtTonemapDs;
    // The fallback is silent on screen, so say once which piece is missing.
    static bool bloomGateWarned = false;
    if (denoise && rb_bloom_rt > 0 && !bloomActive && !bloomGateWarned)
    {
        bloomGateWarned = true;
        fprintf(stderr, "RT bloom: off, missing:%s%s%s%s%s\n",
                g.svgfCompositeSplit ? "" : " svgfCompositeSplit",
                g.svgfSplitDs ? "" : " svgfSplitDs", g.rtHdrView ? "" : " rtHdrView",
                g.rtTonemapPipeline ? "" : " rtTonemapPipeline",
                g.rtTonemapDs ? "" : " rtTonemapDs");
    }
    const uint32_t svgfParity = g.svgfFrame & 1u;
    pc.misc3[3] = svgfParity;
    // Per-frame seed base for the mode-6 feed: SVGF needs each frame to be an
    // INDEPENDENT noise sample, or temporal accumulation averages identical values
    // (no convergence) and the temporal variance is 0 (the a-trous luminance
    // edge-stop then collapses to identity — the denoiser does nothing). The frozen
    // px-only seed mode 4 uses is fine for a one-shot noisy view but fatal here.
    pc.misc3[0] = g.svgfFrame;
    const new_view::Camera camera = {
        { pc.camDir[0], pc.camDir[1], pc.camDir[2] },
        { pc.camRight[0], pc.camRight[1], pc.camRight[2] }, pc.camRight[3]
    };
    if (denoise)
    {
        constexpr uint32_t kColumnBits = 16;
        constexpr uint32_t kMaxPackedColumns = (1u << kColumnBits) - 1u;
        const auto columns = g.newViewCameras.columns(camera, w);
        const uint32_t left = std::min(columns.left, kMaxPackedColumns);
        const uint32_t right = std::min(columns.right, kMaxPackedColumns);
        pc.misc3[1] = left | (right << kColumnBits);
        pc.misc3[2] = new_view::sampleCount(left + right, w);
    }

    // Set 0 = RT (TLAS + output image); set 1 = the raster materials set (palette
    // LUT + bindless material array), so the textured trace samples the same
    // materials as the raster pass (step 3a); set 2 = the SVGF G-buffer (step 6);
    // set 3 = the DOOM-0042 HD PBR materials (control SSBO + RGBA8 map array).
    // rtActive gates on g.atlasReady, so the material array (binding 2) is written
    // before this binds it; InitHdDefault seeds set 3 at the same atlas point. All
    // four sets are bound (the megakernel statically references set 2 via mode 6 and
    // set 3 via hdAlbedo, so both must be valid for every dispatch).
    VkDescriptorSet sets[4] = { g.rtDs, g.ds, g.svgfDs, g.hdSet };
    vkCmdBindPipeline(g.cmd, VK_PIPELINE_BIND_POINT_COMPUTE,
                      RtPipelineForMode((uint32_t)rb_rtdebug));
    vkCmdBindDescriptorSets(g.cmd, VK_PIPELINE_BIND_POINT_COMPUTE,
                            g.rtPipeLayout, 0, 4, sets, 0, nullptr);
    vkCmdPushConstants(g.cmd, g.rtPipeLayout, VK_SHADER_STAGE_COMPUTE_BIT,
                       0, sizeof(pc), &pc);
    vkCmdDispatch(g.cmd, (w + 7) / 8, (h + 7) / 8, 1);
    if (denoise && pc.misc6[2] != 0u)
    {
        SvgfBarrier();
        vkCmdBindPipeline(g.cmd, VK_PIPELINE_BIND_POINT_COMPUTE,
                          g.rtPipeline[g.liquidMist ? kRtFogMistMode : kRtFogMode]);
        vkCmdDispatch(g.cmd, (w + 15) / 16, (h + 15) / 16, 1);
    }
    if (prof) vkCmdWriteTimestamp(g.cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, g.gpuTimerPool, TS_TRACE_END);

    // Denoiser chain (step 6a/6b): feed (the dispatch above, mode 6) -> temporal
    // accumulation -> N edge-aware a-trous iterations -> composite, all reading/
    // writing SVGF storage images in GENERAL with a compute->compute barrier
    // between passes. The composite writes rtImage, which TAAU reads, or without TAAU the
    // blit below. Only mode 6 runs this.
    if (denoise)
        RecordDenoiseChain(tf, pc, svgfParity, bloomActive);

    // DOOM-0144: when the denoiser didn't run (non-mode-6 views), slots 5-7 were
    // never written this frame. The readback reads every slot in one batch, so define them
    // here (collapsed to the denoise-end point -> sub-segments read as ~0) to keep the
    // query batch fully available rather than VK_NOT_READY.
    if (prof && !denoise)
    {
        vkCmdWriteTimestamp(g.cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, g.gpuTimerPool, TS_TEMPORAL_END);
        vkCmdWriteTimestamp(g.cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, g.gpuTimerPool, TS_ATROUS_END);
        vkCmdWriteTimestamp(g.cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, g.gpuTimerPool, TS_SVGF_COMPOSITE_END);
        // DOOM-0345 R3: 8 and 9 join them. Modes 1-5 run neither bloom nor rt_tonemap and
        // no TAAU either, so collapsing all five onto the same point is correct — and this
        // block is LATE (just before slot 3), which is why the mode-6 dial-off case above
        // needs a site of its own rather than sharing this one.
        vkCmdWriteTimestamp(g.cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, g.gpuTimerPool, TS_RT_BLOOM_END);
        vkCmdWriteTimestamp(g.cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, g.gpuTimerPool, TS_TONEMAP_END);
    }
    if (prof) vkCmdWriteTimestamp(g.cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, g.gpuTimerPool, TS_POST_END);

    // The image the present path blits, unless the frame is rtDirect: the upscaled TAAU
    // output (display-res) when TAAU ran, else rtImage (the megakernel / composite output, display-res on every
    // non-TAAU path). The label + blit below operate at display resolution on it.
    const VkImage finalImage = taauActive ? g.taImg[TA_OUT] : g.rtImage;
    g.lastRtFinal = finalImage;   // DOOM-0379: a melt starting next frame copies it, unless rtDirect
    g.lastWorld   = 2;

    // On-screen mode label (debug ONLY): stamp the active `~` mode's title top-centre into
    // the final image before the blit. Gated on rb_rtdebug_menu ("Debug Views" on) so it is
    // the diagnostic cycle's on-screen proof and never shows during normal play — selecting
    // Ultra from the menu drives mode 6 (DENOISED) without Debug Views, and the player already
    // knows the tier they picked, so the "DENOISED"/"PROFILER" text would just be clutter
    // (user request 2026-07-14). The compute->compute barrier orders it after the megakernel
    // (modes 1-4) / composite (mode 6) / TAAU (mode 6 upscaled) write; it only touches the label box.
    if (rb_rtdebug_menu && !g.shotCapture)   // DOOM-0202: never bake the debug label into a -shotverify golden
        RecordModeLabel(tf);

    if (g.rtDirect)
        // Discarded: sharpen.frag draws every pixel. PRESENT_SRC is what rtOverlayPass loads
        // from. The source stage is the one the submit waits the acquire semaphore at.
        TransitionImage(g.cmd, g.images[idx], VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
                        VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, 0,
                        VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                        VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
    else
        RecordFinalBlit(idx, finalImage, tf);

    if (prof) {
        g.gpuTimersInUse = true;   // TS_BLIT_END follows RecordGamma in RB_Vulkan_Present
        g.profRasterFrame = false; // this timed frame was the RT path -> RT readback interpretation
        g.drsScaled = taauActive;  // DOOM-0596: without the upscaler the scale changes nothing
        g.gpuTimedFrame = RL_CurrentFrame();
    }

    // Snapshot this frame's camera basis as "previous" for next frame's temporal
    // reprojection, and advance the history parity — but only on denoised frames,
    // so [parity^1] always names the last frame that actually wrote the G-buffer
    // (a stretch of non-denoised modes can't leave a stale prev that wrongly
    // validates). The basis is copied from this frame's push block (pc).
    if (denoise)
    {
        // The position's and direction's w carry this frame's jitter, which gposUnpack needs.
        std::memcpy(g.prevCamPos,   pc.camPos,   sizeof(g.prevCamPos));
        std::memcpy(g.prevCamDir,   pc.camDir,   sizeof(g.prevCamDir));
        std::memcpy(g.prevCamRight, pc.camRight, sizeof(g.prevCamRight));   // w = tan(hFov/2)
        std::memcpy(g.prevCamUp,    pc.camUp,    sizeof(g.prevCamUp));      // w = tan(vFov/2)
        g.newViewCameras.push(camera);
        g.svgfPrevW = w; g.svgfPrevH = h;
        g.svgfFrame++;
    }
}

// DOOM-0094: upload the per-frame 2D overlay staging buffer (screens[0]) into its
// sampled image. A transfer, so it must run OUTSIDE any render pass. Shared by the
// raster present path and the path-traced overlay pass below.
void UploadOverlayImage()
{
    TransitionImage(g.cmd, g.overlayImage, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                    VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, 0,
                    VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);

    VkBufferImageCopy region = {};
    region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    region.imageSubresource.layerCount = 1;
    region.imageExtent = { (uint32_t)g.overlayW, (uint32_t)g.overlayH, 1 };
    vkCmdCopyBufferToImage(g.cmd, g.overlayStaging, g.overlayImage,
                           VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);

    TransitionImage(g.cmd, g.overlayImage, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                    VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                    VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT,
                    VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);
}

// DOOM-0379: Classic's palette flash over everything drawn so far in the swapchain
// pass -- world, weapon and 2D overlay, which Classic's palette swap also tints. The
// crisp menu text is drawn after it, as Classic draws that over the paletted frame.
// Draws nothing without a flash, so normal play pays nothing. The caller has set the
// full-frame viewport and scissor.
static void RecordPaletteTint()
{
    if (!g.tintOn || !g.tintPipeline)
        return;
    const float consts[4] = { g.tintScale[0], g.tintScale[1], g.tintScale[2], 1.0f };
    const float bias[4]   = { g.tintBias[0], g.tintBias[1], g.tintBias[2], 0.0f };
    vkCmdBindPipeline(g.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, g.tintPipeline);
    vkCmdSetBlendConstants(g.cmd, consts);
    vkCmdPushConstants(g.cmd, g.tintPipeLayout, VK_SHADER_STAGE_FRAGMENT_BIT,
                       0, sizeof bias, bias);
    vkCmdDraw(g.cmd, 3, 1, 0, 0);
}

// Point binding 0 of a one-image set (the melt's, the gamma pass's) at `view` through the
// composite sampler. Safe from inside Present: the fence wait at its top means no frame
// that read the set is still running.
static void WriteSampledImage(VkDescriptorSet ds, VkImageView view)
{
    VkDescriptorImageInfo ii = { g.compositeSampler, view,
                                 VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
    VkWriteDescriptorSet w = {};
    w.sType           = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    w.dstSet          = ds;
    w.dstBinding      = 0;
    w.descriptorCount = 1;
    w.descriptorType  = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    w.pImageInfo      = &ii;
    vkUpdateDescriptorSets(g.device, 1, &w, 0, nullptr);
}

// The traced world from TAAU's history, sharpened (sharpen.frag), over the whole target of the
// pass the caller has open. Binds its own set 0.
static void RecordSharpen()
{
    vkCmdBindPipeline(g.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, g.sharpenPipeline);
    vkCmdBindDescriptorSets(g.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                            g.sharpenPipeLayout, 0, 1, &g.sharpenDs, 0, nullptr);
    vkCmdPushConstants(g.cmd, g.sharpenPipeLayout, VK_SHADER_STAGE_FRAGMENT_BIT,
                       0, sizeof g.sharpenPush, &g.sharpenPush);
    vkCmdDraw(g.cmd, 3, 1, 0, 0);
}

// DOOM-0379: the first present of a melt, before the new world records -- draw the
// PREVIOUS frame's world again into g.wipeImage. Nothing has written its sources since:
// the raster world is the composite of the scene, AO and bloom targets, re-run with that
// frame's push constants; the traced world is TAAU's history of that frame, which this
// frame only reads, or its final image (left in TRANSFER_SRC by its blit), plus the weapon
// RecordRtOverlay drew over it. Returns false, and the melt then cuts straight to the new
// screen, where that frame cannot be redrawn.
static bool RecordWipeCapture()
{
    if (!g.wipePipeline || !g.depthView || g.lastWorld == 0
        || (g.lastWorld == 2 && !g.rtDirect && !g.lastRtFinal))
        return false;

    if (!g.wipeImage)
    {
        CreateImage({ g.extent.width, g.extent.height, 1 }, g.format,
                    VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT
                    | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                    VK_IMAGE_ASPECT_COLOR_BIT, "wipe", &g.wipeImage, &g.wipeMemory, &g.wipeView);
        VkImageView attach[2] = { g.wipeView, g.depthView };
        VkFramebufferCreateInfo fci = {};
        fci.sType           = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
        fci.renderPass      = g.wipePass;
        fci.attachmentCount = 2;
        fci.pAttachments    = attach;
        fci.width           = g.extent.width;
        fci.height          = g.extent.height;
        fci.layers          = 1;
        Check(vkCreateFramebuffer(g.device, &fci, nullptr, &g.wipeFb), "vkCreateFramebuffer(wipe)");

        WriteSampledImage(g.wipeDs, g.wipeView);
    }

    const bool traced = g.lastWorld == 2;
    // From UNDEFINED in both branches: every texel is rewritten below.
    if (traced && !g.rtDirect)
    {
        TransitionImage(g.cmd, g.wipeImage, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                        VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, 0,
                        VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
        // The same 1:1 copy RecordRtTrace blits to the swapchain.
        VkImageBlit blit = {};
        blit.srcSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
        blit.srcOffsets[1]  = { (int32_t)g.extent.width, (int32_t)g.extent.height, 1 };
        blit.dstSubresource = blit.srcSubresource;
        blit.dstOffsets[1]  = blit.srcOffsets[1];
        vkCmdBlitImage(g.cmd, g.lastRtFinal, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                       g.wipeImage, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit, VK_FILTER_NEAREST);
        // Hand the final image on in GENERAL once the blit has read it. This frame's trace
        // moves it from UNDEFINED behind a TOP_OF_PIPE barrier, which does not wait for the
        // read; layout transitions do run in submission order, so this one, which does,
        // keeps the blit ahead of it.
        const VkImageMemoryBarrier both[2] = {
            ImageBarrier(g.lastRtFinal, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_GENERAL,
                         VK_ACCESS_TRANSFER_READ_BIT, VK_ACCESS_SHADER_WRITE_BIT),
            ImageBarrier(g.wipeImage, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                         VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_ACCESS_TRANSFER_WRITE_BIT,
                         VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT) };
        vkCmdPipelineBarrier(g.cmd, VK_PIPELINE_STAGE_TRANSFER_BIT,
                             VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT
                             | VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                             0, 0, nullptr, 0, nullptr, 2, both);
    }
    else
    {
        TransitionImage(g.cmd, g.wipeImage, VK_IMAGE_LAYOUT_UNDEFINED,
                        VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                        VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, 0,
                        VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                        VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
    }

    VkClearValue clears[2] = {};
    clears[1].depthStencil = { 1.0f, 0 };
    VkRenderPassBeginInfo rp = {};
    rp.sType             = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    rp.renderPass        = g.wipePass;
    rp.framebuffer       = g.wipeFb;
    rp.renderArea.extent = g.extent;
    rp.clearValueCount   = 2;
    rp.pClearValues      = clears;
    vkCmdBeginRenderPass(g.cmd, &rp, VK_SUBPASS_CONTENTS_INLINE);
    SetFullViewport(g.cmd, g.extent);
    if (traced && g.rtDirect)
        RecordSharpen();
    if (!traced)
    {
        vkCmdBindDescriptorSets(g.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                                g.compositePipeLayout, 0, 1, &g.compositeDs, 0, nullptr);
        vkCmdPushConstants(g.cmd, g.compositePipeLayout, VK_SHADER_STAGE_FRAGMENT_BIT,
                           0, sizeof g.lastCoPush, g.lastCoPush);
        vkCmdBindPipeline(g.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, g.compositePipeline);
        vkCmdDraw(g.cmd, 3, 1, 0, 0);
    }
    else if (g.lastWeaponBuf && g.lastWeaponVerts)
    {
        // That frame's sprite buffer is the other in-flight slot, which this frame's
        // build does not write.
        VkDescriptorSet worldDs[2] = { g.ds, g.shadowDs };
        vkCmdBindDescriptorSets(g.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                                g.pipelineLayout, 0, 2, worldDs, 0, nullptr);
        // DOOM-0642 B6: without the bake's buffers (floats 24..30). That frame's light
        // buffer is rewritten, and may be regrown, by the next frame's build while this
        // replay can still be reading it, and a level load frees all three. Zero addresses
        // and count are the "no bake" state: the gun takes its sector light alone here.
        float pc[32];
        std::memcpy(pc, g.lastWeaponPc, sizeof pc);
        std::memset(&pc[24], 0, 7 * sizeof(float));
        vkCmdPushConstants(g.cmd, g.pipelineLayout,
                           VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                           0, sizeof pc, pc);
        VkDeviceSize off = 0;
        vkCmdBindPipeline(g.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, g.rtWeaponPipeline);
        vkCmdBindVertexBuffers(g.cmd, 0, 1, &g.lastWeaponBuf, &off);
        vkCmdDraw(g.cmd, g.lastWeaponVerts, 1, 0, 0);
    }
    vkCmdEndRenderPass(g.cmd);

    // wipe.frag samples the image later this frame; and this frame's scene pass clears
    // the targets the composite just read and the depth just written, which the scene
    // pass's own external dependency does not wait for (it has no FRAGMENT_SHADER source).
    const VkImageMemoryBarrier ib = ImageBarrier(g.wipeImage, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                                                 VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                                                 VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT);
    VkMemoryBarrier mb = {};
    mb.sType         = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
    mb.srcAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    mb.dstAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT
                     | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    vkCmdPipelineBarrier(g.cmd,
                         VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT
                         | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT
                         | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                         VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT
                         | VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT
                         | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT
                         | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                         0, 1, &mb, 0, nullptr, 1, &ib);
    return true;
}

// DOOM-0379: this melt frame's column offsets into g.wipeColBuf. Outside any render pass,
// before both present paths open theirs.
static void RecordWipeColumns()
{
    vkCmdUpdateBuffer(g.cmd, g.wipeColBuf, 0, (VkDeviceSize)g.wipeCols * sizeof(int32_t), g.wipeY);
    VkBufferMemoryBarrier bb = {};
    bb.sType               = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER;
    bb.srcAccessMask       = VK_ACCESS_TRANSFER_WRITE_BIT;
    bb.dstAccessMask       = VK_ACCESS_SHADER_READ_BIT;
    bb.srcQueueFamilyIndex = bb.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    bb.buffer              = g.wipeColBuf;
    bb.size                = VK_WHOLE_SIZE;
    vkCmdPipelineBarrier(g.cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                         0, 0, nullptr, 1, &bb, 0, nullptr);
}

static bool WipeDrawing() { return g.wipeHave && g.wipeCols > 0; }

// DOOM-0379: the melt's old world over the new one, in the swapchain pass after the world
// (and the traced view's weapon) and before the 2D overlay, which covers every pixel that
// is not its transparent key. Binds its own set 0, so a later draw that needs g.ds binds
// it again. The caller has set the full-frame viewport and scissor.
static void RecordWipeDraw()
{
    if (!WipeDrawing())
        return;
    const int32_t pc[2] = { g.wipeCols, g.wipeRows };
    vkCmdBindPipeline(g.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, g.wipePipeline);
    vkCmdBindDescriptorSets(g.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                            g.wipePipeLayout, 0, 1, &g.wipeDs, 0, nullptr);
    vkCmdPushConstants(g.cmd, g.wipePipeLayout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof pc, pc);
    vkCmdDraw(g.cmd, 3, 1, 0, 0);
}

// DOOM-0094: the end of both swapchain passes, raster and traced. The 2D HUD/menu/
// messages/FPS compositor goes last and over everything: a vertexless full-screen triangle
// that samples screens[0] and keys out the transparent index, so the world (and the traced
// view's weapon) shows through. Set 0 is bound again because the melt (RecordWipeDraw)
// binds its own. Then the palette tint, the crisp menu glyphs (DOOM-0206 L1b), and the
// pass ends.
static void RecordOverlayTail(bool drawOverlay)
{
    if (drawOverlay)
    {
        vkCmdBindDescriptorSets(g.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                                g.pipelineLayout, 0, 1, &g.ds, 0, nullptr);
        vkCmdBindPipeline(g.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, g.overlayPipeline);
        vkCmdDraw(g.cmd, 3, 1, 0, 0);
    }
    RecordPaletteTint();
    FlushMenuText();
    vkCmdEndRenderPass(g.cmd);
}

// DOOM-0094: draw the 2D presentation layer over the path-traced view. RecordRtTrace
// blits the traced WORLD to the swapchain (and leaves it in PRESENT_SRC), or leaves it to
// be drawn here first (rtDirect, DOOM-0279). Either way it skips the
// HUD/menu/messages/FPS overlay (all composited from screens[0]) and the player weapon
// the raster path draws. This runs the LOAD-variant render pass (g.rtOverlayPass: colour
// loadOp=LOAD keeps a blitted trace, depth cleared) over g.framebuffers[idx] and draws (1) the
// weapon viewmodel psprite via the world pipeline (depth-cleared so it sits on top, as
// the player weapon always does) and (2) the overlay compositor. World sprites
// (monsters/items) are out of scope -- they need TLAS depth occlusion (DOOM-0084).
void RecordRtOverlay(uint32_t idx, bool drawOverlay)
{
    const bool drawWeapon = g.spriteVbuf && g.spriteVertCount;
    // DOOM-0379: what a melt starting after this frame draws again over the trace.
    g.lastWeaponBuf   = drawWeapon ? g.spriteVbuf : VK_NULL_HANDLE;
    g.lastWeaponVerts = drawWeapon ? g.spriteVertCount : 0;
    if (!g.rtDirect && !drawOverlay && !drawWeapon && !g.tintOn && !WipeDrawing())
        return;   // nothing to composite; the trace already presents.

    // The overlay image upload is a transfer; it must precede the render pass.
    if (drawOverlay)
        UploadOverlayImage();

    VkClearValue clears[2] = {};
    clears[1].depthStencil = { 1.0f, 0 };   // colour is LOAD (a blitted trace); depth cleared

    VkRenderPassBeginInfo rp = {};
    rp.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    rp.renderPass = g.rtOverlayPass;
    rp.framebuffer = g.framebuffers[idx];
    rp.renderArea.extent = g.extent;
    rp.clearValueCount = 2;
    rp.pClearValues = clears;
    vkCmdBeginRenderPass(g.cmd, &rp, VK_SUBPASS_CONTENTS_INLINE);

    SetFullViewport(g.cmd, g.extent);

    if (g.rtDirect)
        RecordSharpen();

    // DOOM-0170 L2c: set 0 = g.ds (materials); set 1 = g.shadowDs (flashlight shadow map +
    // lightVP). mesh.frag statically samples set 1, so bind it even where it goes unused
    // (the weapon psprite / 2D overlay never take the flashlight branch).
    VkDescriptorSet worldDs[2] = { g.ds, g.shadowDs };
    vkCmdBindDescriptorSets(g.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                            g.pipelineLayout, 0, 2, worldDs, 0, nullptr);

    // Player weapon: a screen-space psprite (NDC, MVP skipped by mesh.vert) drawn with
    // the world pipeline, so it needs the same push constants: the muzzle-flash brighten,
    // the material-id offsets, and (DOOM-0642 B6) the bake's buffers, which light the gun
    // at the eye as in the rasterised view.
    if (drawWeapon)
    {
        float pcData[32] = {};
        static_assert(sizeof pcData == sizeof g.lastWeaponPc, "the mesh push block (INV-9)");
        // DOOM-0455: the weapon is drawn after the world, so nothing run on the traced
        // image reaches it; it takes the powerup here. The debug views (rb_rtdebug 1..4)
        // get neither powerup, but still draw the weapon, so they push none.
        const uint32_t fixedMode = (rb_rtdebug == 6) ? (uint32_t)g.lastView.fixedMode
                                                     : (uint32_t)RB_FIXED_NONE;
        FillMeshPush(pcData, fixedMode);
        vkCmdPushConstants(g.cmd, g.pipelineLayout,
                           VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                           0, sizeof pcData, pcData);
        std::memcpy(g.lastWeaponPc, pcData, sizeof g.lastWeaponPc);

        VkDeviceSize off = 0;
        // DOOM-0170 L2a step 3: the 8-bit twin (g.pipeline itself now targets the float
        // scene pass and is not compatible with this 8-bit swapchain overlay pass).
        vkCmdBindPipeline(g.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, g.rtWeaponPipeline);
        vkCmdBindVertexBuffers(g.cmd, 0, 1, &g.spriteVbuf, &off);
        vkCmdDraw(g.cmd, g.spriteVertCount, 1, 0, 0);
    }

    RecordWipeDraw();   // DOOM-0379: over the new weapon, as Classic's melt is

    RecordOverlayTail(drawOverlay);
}


// Re-height moving sectors (doors/lifts) in the static level buffer from the live
// sector heights. host-coherent, no flush. A non-zero return means geometry actually
// shifted this frame -> latch the BLAS dirty so the trace refits it (build step 5).
// Latching (rather than refitting here) means a move that finished under the raster
// path is still caught the first time the trace is shown. The change-flags diff against
// this slot's buffer (its state from two frames ago under build-ahead); the writes are
// always from the authoritative sector heights, so geometry is correct regardless --
// only a stale-by-a-frame extra refit/emitter-rebuild can result, which is harmless
// (DOOM-0074).
//
// DOOM-0197: split out of BuildFrameInputs so the TRACED path can run this half ahead
// of the fence, before the sprite and emitter half (BuildFrameInputs). It is the half that
// matters: measured on the RX 6600 at E1M1 the traced build is 3.57 ms and this is 3.10
// of it. It writes g.vbufMapped, which DOOM-0074 already double-buffers per in-flight
// slot -- so the frame still on the GPU is reading a different copy, and the megakernel's
// own pc.vertsAddr points at that other copy too.
static void BuildFrameReheight(bool cprof, bool ownTotal)
{
    if (!g.levelMesh || !g.vbufMapped)
        return;
    // DOOM-0569: everything the scan reads -- sector heights, sidedef textures, the two
    // translation tables -- changes only inside a game tic, and frames outnumber tics
    // several to one. A slot already scanned for this tic has nothing left to find, so
    // skip it. Per slot, because each slot is its own copy of the vertices and both
    // must catch up after a tic (user ruling 2026-11-09 on DOOM-0569).
    if (g.reheightTic[g.frameSlot] == gametic)
        return;
    g.reheightTic[g.frameSlot] = gametic;
    const double tH0 = cprof ? CpuNowMs() : 0.0;
    int upd = RB_UpdateMeshHeights(g.levelMesh, (rb_vertex_t*)g.vbufMapped, g.vbufLive);
    if (upd & RB_UPD_MOVED) g.blasDirty = true;      // geometry shifted -> BLAS refit
    if ((upd & RB_UPD_STILL_MOVED) && g.rtEnabled && !g.stillWrong)
        g.stillWrong = g.asRebuild = true;           // DOOM-0808: a refit cannot show this one
    if (upd & RB_UPD_RETEX) g.worldEmitDirty = true; // a face's texture swapped -> emitter rebuild
    // DOOM-0281: a plane moved, so an opening MAY have appeared or vanished -- check
    // whether one actually did. Gated on RB_UPD_MOVED because connectivity cannot change
    // without a plane moving, so a still map never pays for the scan; latched (like
    // blasDirty) because only the traced path samples the field, and a door opened under
    // raster must still be caught on the way back. Measured at 0.0039 ms per scan on
    // E1M1, and only on the frames where a plane actually moved.
    // DOOM-0289 widened this. RB_SeepOpeningsChanged is an openrange FLIP detector, and
    // by its own comment "sector movement that does NOT cross zero (a lift running
    // between two open heights, a crusher not yet at the floor) flips nothing". That is
    // right for the seep, whose distances are pure connectivity, and WRONG for the
    // clearance, which is baked from floorheight and ceilingheight and so moves whenever
    // a plane moves at all. A lift rising in a courtyard changes what it shadows without
    // flipping anything, and the beam beside it would otherwise freeze.
    if ((upd & RB_UPD_MOVED) && g.rtEnabled)
    {
        g.clearanceDirty = true;                 // height-keyed: always suspect
        if (RB_SeepOpeningsChanged())            // connectivity-keyed: only a flip counts
            g.seepDirty = true;
        g.rasterWallsDirty = true;               // DOOM-0652 B2: a door may have shut or opened
        // DOOM-0296: the fog-light grid is height-keyed too, for the same reason and one
        // more. Its bake asks P_CheckSightTrace, whose P_CrossSubsector narrows the slope
        // range from opentop/openbottom -- so the answer moves CONTINUOUSLY with plane
        // height, not only when openrange crosses zero. Keyed to the flip detector instead,
        // a lift rising in front of a torch would leave the grid lighting air THROUGH it,
        // which is the one error direction this defect otherwise never takes.
        FogBakeMoved(g.fogTimer);
    }
    // `ownTotal` when this is called on its own from the present path (traced, pre-fence):
    // that time is outside BuildFrameInputs' own span, and leaving it out of the total made
    // the [cpu_build] line report a sum smaller than one of its own parts, with ~3 ms of
    // present-total in no bucket at all. Called from inside BuildFrameInputs it must NOT
    // add to the total, which already covers it.
    if (cprof)
    {
        const double dt = CpuNowMs() - tH0;
        g.cpuBuildMs[2] += dt;                  // moving-sector re-height
        if (ownTotal) g.cpuMs[1] += dt;         // ...and the build total the line prints
    }
}

// DOOM-0277: wait for the last paced frame to reach the screen, and keep the time
// (frame_pace.h's shownAt). Called right after the fence, before this frame's CPU work,
// so the wait ends on the screen's refresh rather than after it. A wait that times out
// (a hidden window can stop the display answering) leaves the time unknown; three in a
// row turn present wait off until the swapchain is next rebuilt.
static void PaceWaitShown()
{
    g.paceShownAt = -1.0;
    if (!g.presentWait || !g.presentId)
        return;
    VkResult r = g.pfnWaitForPresent(g.device, g.swapchain, g.presentId, 100000000ull);
    if (r == VK_SUCCESS || r == VK_SUBOPTIMAL_KHR)
    {
        g.paceShownAt = CpuNowMs();
        g.presentWaitMisses = 0;
        // FLED-0132: an interval needs the id before this one timed too, and inside the
        // run: the first frame the run shows has none (FLED-0001 § 4.4).
        if (g.presentId != g.shownId)
        {
            if (g.shownId && g.presentId == g.shownId + 1 && g.shownFrame >= 0)
                RL_Shown(g.presentIdFrame, g.paceShownAt - g.shownAt);
            g.shownId = g.presentId;
            g.shownFrame = g.presentIdFrame;
            g.shownAt = g.paceShownAt;
        }
    }
    else if (r == VK_TIMEOUT && ++g.presentWaitMisses >= 3)
    {
        printf("RB_Vulkan: present wait stopped answering; frame pacing runs on a timer.\n");
        g.presentWait = false;
    }
}

// DOOM-0277: hold a paced traced frame until frame_pace.h's moment, and say how long
// that took. A moment already past (a late frame, or the first after a rebuild, whose
// last hand-over is long gone) means now.
static double PaceBeforePresent()
{
    const double t0 = CpuNowMs();
    const double at = FpPresentAt(g.paceShownAt, g.paceLastPresent, g.refreshHz);
    double now = t0;
    while (now < at)
    {
        // Sleep to within 1.5 ms (a sleep can overrun by about 1 ms), then yield.
        if (at - now > 1.5)
            std::this_thread::sleep_for(std::chrono::microseconds((long long)((at - now - 1.5) * 1000.0)));
        else
            std::this_thread::yield();
        now = CpuNowMs();
    }
    g.paceLastPresent = now;
    return now - t0;
}

// DOOM-0082: since the last refresh, RB_UpdateMeshHeights saw a switch press/revert (or an
// animated flat) change a face's live texture; rebuild the static emitter set from the live
// vertices so a now-lit switch pools light — and stops when it reverts. Cheap and rare
// (only on an actual texture change). Both views run it before BuildDynamicEmitters.
static void RefreshStaticEmitters()
{
    if (g.worldEmitDirty && g.levelMesh)
    {
        if (!RetexStaticEmitters(g.levelMesh->verts))   // DOOM-0258
            BuildStaticEmitterSet(g.levelMesh->verts);
        g.worldEmitDirty = false;
    }
}

// DOOM-0074: the per-frame CPU "build" — sky/sprite/weapon billboards, the NEE emitter
// refill + per-subsector point-light cull, and moving-sector re-height. RB_Vulkan_Present
// runs it BEFORE the top-of-frame fence wait (build-ahead: the CPU prepares the next
// frame's data while the GPU still renders the current one), or after it (serialized) on a
// mode-changing frame. It writes the active
// frame-slot copies of g.spriteVbuf / g.lightBuf / g.vbuf (traced: and of g.sprWorldBuf /
// g.emitBuf / g.emitSecBuf) and reads live game state
// (sectors[], sprites). `cprof` gates the CPU profiler sub-timers; the build total lands
// in g.cpuMs[1].
//
// `doReheight` is false only on the traced path, where BuildFrameReheight has already
// run (DOOM-0197). There the re-height runs before the emitter refresh
// rather than after it, so a texture swap reaches the emitter set this frame, not the next.
static void BuildFrameInputs(bool rtActive, bool cprof, bool doReheight)
{
    const double tBuild0 = cprof ? CpuNowMs() : 0.0;
    g.spriteVertCount = 0;
    g.skyVertCount    = 0;
    g.blobVertCount   = 0;   // DOOM-0170 L2d
    g.sprWorldVertCount = 0;
    if (!rtActive && g.spriteMapped && g.haveCamera && g.atlasReady)
    {
        const double tSpr0 = cprof ? CpuNowMs() : 0.0;   // sub-timer: billboard builds
        rb_vertex_t* buf = (rb_vertex_t*)g.spriteMapped;
        // Sky backdrop first (verts [0,sky)); it draws behind the world with the
        // depth-off pipeline. Sprites + weapon follow and share the main draw.
        int sky = RB_BuildSky(&g.lastView, buf, (int)g.spriteVertCap);
        // DOOM-0573: the things leave the weapon its room, so a crowd cannot drop the gun.
        const int thingRoom = std::max(0, (int)g.spriteVertCap - sky - RB_PSPRITE_MAX_VERTS);
        // The point lights below need the world sprite set as well. It is built first, and
        // the draw takes a copy of it when it fits (DOOM-0680): a build whose walk never ran
        // out of room gives the same vertices into any buffer with room for them, and this
        // buffer's room never exceeds the set's. A crowd that does not fit is built again
        // here, so the draw keeps its own nearest-first choice.
        const bool worldSet = g.rtEnabled && g.sprWorldMapped;
        if (worldSet)
            g.sprWorldVertCount = (uint32_t)RB_BuildSprites(&g.lastView,
                g.sprWorldCpu.data(), (int)g.sprWorldVertCap, 1, &g.sprWorldCapWarned);
        int n;
        if (worldSet && !rb_spritesFull && (int)g.sprWorldVertCount <= thingRoom
            && thingRoom <= (int)g.sprWorldVertCap)
        {
            n = (int)g.sprWorldVertCount;
            std::memcpy(buf + sky, g.sprWorldCpu.data(), (size_t)n * sizeof(rb_vertex_t));
            g.spriteCapWarned = 0;
        }
        else
            n = RB_BuildSprites(&g.lastView, buf + sky, thingRoom, 1, &g.spriteCapWarned);
        g.thingVertCount = (uint32_t)n;
        g.thingSpectre   = rb_spritesSpectre != 0;   // from whichever build filled buf
        // Weapon overlay shares the buffer/draw; appended last so it sits on top.
        // Pass the swapchain aspect so the gun keeps DOOM's 4:3 proportions.
        float aspect = g.extent.height ? (float)g.extent.width / (float)g.extent.height
                                       : 1.0f;
        n += RB_BuildPSprites(buf + sky + n, (int)g.spriteVertCap - sky - n, aspect);
        g.skyVertCount    = (uint32_t)sky;
        g.spriteVertCount = (uint32_t)n;

        // DOOM-0170 L2d: blob shadows appended after the sprites+weapon; the blob pass
        // (alpha-blend pipeline) reads them from this offset, drawn before the billboards.
        g.blobVertOffset = (uint32_t)(sky + n);
        g.blobVertCount  = (uint32_t)RB_BuildBlobs(&g.lastView, buf + sky + n,
                                                   (int)g.spriteVertCap - sky - n);
        if (cprof) g.cpuBuildMs[0] += CpuNowMs() - tSpr0;   // sky/sprite/psprite/blob builds

        // DOOM-0170 L1b: the raster point-light stack needs this frame's emissive
        // sprites (torches/lamps/barrels) in the NEE emitter list: the world-sprite set
        // built above. Refresh the emitter list from it, then rebuild the light grid's
        // per-cell lists the fragment shader reads. RT-GPU only (no
        // emitters/probes without a bake); costs the <=1 ms cull.
        // The set stays in RAM: no raster pass reads g.sprWorldBuf (DOOM-0569).
        if (worldSet)
        {
            const double tL0 = cprof ? CpuNowMs() : 0.0;
            RefreshStaticEmitters();
            BuildDynamicEmitters(false);   // static + emissive sprites, RAM copy only
            BuildRasterPointLights(true);   // -> g.lightBuf (the light grid's cell lists)
            if (cprof) g.cpuBuildMs[1] += CpuNowMs() - tL0;   // emitter refill + point-light cull
        }
    }
    // DOOM-0094/0100: in the path-traced view the world comes from the trace. The
    // player weapon is still a screen-space psprite drawn on top (g.spriteMapped),
    // but world sprites (monsters/items/barrels) are now traced as a per-frame TLAS
    // instance (DOOM-0100): build their billboards into g.sprWorldBuf so RecordSpriteBlasAndTlas
    // can rebuild the sprite BLAS over them. No sky (the trace's miss shader is the sky).
    else if (rtActive && g.spriteMapped && g.haveCamera && g.atlasReady)
    {
        rb_vertex_t* buf = (rb_vertex_t*)g.spriteMapped;
        float aspect = g.extent.height ? (float)g.extent.width / (float)g.extent.height
                                       : 1.0f;
        g.spriteVertCount = (uint32_t)RB_BuildPSprites(buf, (int)g.spriteVertCap, aspect);

        g.sprWorldVertCount = 0;
        if (g.sprWorldMapped)
        {
            g.sprWorldVertCount = (uint32_t)RB_BuildSprites(&g.lastView,
                g.sprWorldCpu.data(), (int)g.sprWorldVertCap, 1, &g.sprWorldCapWarned);
            std::memcpy(g.sprWorldMapped, g.sprWorldCpu.data(),
                        (size_t)g.sprWorldVertCount * sizeof(rb_vertex_t));
        }

        RefreshStaticEmitters();

        // DOOM-0084: append this frame's emissive sprites (lamps/torches/barrels)
        // to the NEE light list so they pool light onto their surroundings.
        BuildDynamicEmitters();
        UpdateStaticLightGrid();    // DOOM-0653: the NEE cell lists follow the static set
        BuildNeeLists();
        // DOOM-0642 B6: the weapon is drawn rasterised over the trace and takes the light
        // grid's point lights, so the grid follows this frame's moving lights here too.
        BuildRasterPointLights(false);
    }

    if (doReheight)
        BuildFrameReheight(cprof, false);
    if (cprof) g.cpuMs[1] += CpuNowMs() - tBuild0;
}

// DOOM-0716: the gamma curve applied to swapchain image idx in place, by one compute dispatch,
// where the swapchain is a storage image; false leaves it to RecordGamma's copy and draw. At
// the user's 4270x2000 the copy was 0.30 ms of that path's 0.50 (rasterised view, gamma 1).
static bool RecordGammaInPlace(uint32_t idx, float exponent)
{
    if (!g.swapStorage || !g.gammaInPlacePipe || idx >= VulkanState::kGammaSets
        || idx >= g.imageViews.size())
        return false;
    if (g.gammaInPlaceView[idx] != g.imageViews[idx])
    {
        // Written only when the swapchain was made again, and that waits for the device.
        VkDescriptorImageInfo ii = {};
        ii.imageView   = g.imageViews[idx];
        ii.imageLayout = VK_IMAGE_LAYOUT_GENERAL;
        VkWriteDescriptorSet w = {};
        w.sType           = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        w.dstSet          = g.gammaInPlaceDs[idx];
        w.descriptorCount = 1;
        w.descriptorType  = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
        w.pImageInfo      = &ii;
        vkUpdateDescriptorSets(g.device, 1, &w, 0, nullptr);
        g.gammaInPlaceView[idx] = g.imageViews[idx];
    }

    TransitionImage(g.cmd, g.images[idx],
                    VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,   // both branches leave it here
                    VK_IMAGE_LAYOUT_GENERAL,
                    VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT,
                    VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT,
                    VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                    VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);
    vkCmdBindPipeline(g.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, g.gammaInPlacePipe);
    vkCmdBindDescriptorSets(g.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, g.gammaInPlaceLayout, 0, 1,
                            &g.gammaInPlaceDs[idx], 0, nullptr);
    vkCmdPushConstants(g.cmd, g.gammaInPlaceLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0,
                       sizeof exponent, &exponent);
    vkCmdDispatch(g.cmd, (g.extent.width + 7) / 8, (g.extent.height + 7) / 8, 1);
    TransitionImage(g.cmd, g.images[idx], VK_IMAGE_LAYOUT_GENERAL,
                    VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,   // what RecordDevShot and present expect
                    VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT,
                    VK_PIPELINE_STAGE_TRANSFER_BIT | VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
                    VK_ACCESS_TRANSFER_READ_BIT);
    return true;
}

// DOOM-0491: the gamma setting, over the finished frame with its HUD and menu. Both recording
// branches leave the swapchain image in PRESENT_SRC by the time this runs. Level 0 records
// nothing. A surface that will not let the frame be read back keeps the plain picture.
static void RecordGamma(uint32_t idx)
{
    const float exponent = RB_GammaExponent(usegamma);
    if (exponent == 0.0f)
        return;
    if (RecordGammaInPlace(idx, exponent))
        return;
    if (!g.gammaPipeline || !g.swapTransferSrc)
        return;

    if (!g.gammaImage)
    {
        CreateImage({ g.extent.width, g.extent.height, 1 }, g.format,
                    VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                    VK_IMAGE_ASPECT_COLOR_BIT, "gamma", &g.gammaImage, &g.gammaMemory, &g.gammaView);
        WriteSampledImage(g.gammaDs, g.gammaView);
    }

    const VkImageMemoryBarrier before[2] = {
        ImageBarrier(g.images[idx], VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                     0, VK_ACCESS_TRANSFER_READ_BIT),
        ImageBarrier(g.gammaImage, VK_IMAGE_LAYOUT_UNDEFINED,     // every texel is rewritten below
                     VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0, VK_ACCESS_TRANSFER_WRITE_BIT) };
    vkCmdPipelineBarrier(g.cmd,
                         VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT,
                         VK_PIPELINE_STAGE_TRANSFER_BIT,
                         0, 0, nullptr, 0, nullptr, 2, before);

    VkImageCopy region = {};
    region.srcSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
    region.dstSubresource = region.srcSubresource;
    region.extent         = { g.extent.width, g.extent.height, 1 };
    vkCmdCopyImage(g.cmd, g.images[idx], VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                   g.gammaImage, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);

    const VkImageMemoryBarrier after[2] = {
        ImageBarrier(g.images[idx], VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                     VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,   // what g.rtOverlayPass starts from
                     VK_ACCESS_TRANSFER_READ_BIT,
                     VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT),
        ImageBarrier(g.gammaImage, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                     VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                     VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT) };
    vkCmdPipelineBarrier(g.cmd, VK_PIPELINE_STAGE_TRANSFER_BIT,
                         VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT
                         | VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                         0, 0, nullptr, 0, nullptr, 2, after);

    VkClearValue clears[2] = {};
    clears[1].depthStencil = { 1.0f, 0 };
    VkRenderPassBeginInfo rp = {};
    rp.sType             = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    rp.renderPass        = g.rtOverlayPass;
    rp.framebuffer       = g.framebuffers[idx];
    rp.renderArea.extent = g.extent;
    rp.clearValueCount   = 2;
    rp.pClearValues      = clears;
    vkCmdBeginRenderPass(g.cmd, &rp, VK_SUBPASS_CONTENTS_INLINE);
    SetFullViewport(g.cmd, g.extent);
    vkCmdBindDescriptorSets(g.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                            g.gammaPipeLayout, 0, 1, &g.gammaDs, 0, nullptr);
    vkCmdPushConstants(g.cmd, g.gammaPipeLayout, VK_SHADER_STAGE_FRAGMENT_BIT,
                       0, sizeof exponent, &exponent);
    vkCmdBindPipeline(g.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, g.gammaPipeline);
    vkCmdDraw(g.cmd, 3, 1, 0, 0);
    vkCmdEndRenderPass(g.cmd);
}

// DOOM-0650: the light lab's wall, flat, lamp and bounce switches change what the level-load
// bake saw, so a press rebuilds the static emitters and bakes again. The fog-light grid
// (DOOM-0011 L3) keeps its level-load lights. The wait makes the press a short hitch,
// which the lab accepts: the previous frame may still be reading the emitter buffer.
static void ApplyLightLab()
{
    const int bakedBits = LAB_WALLS | LAB_FLATS | LAB_LAMPS | LAB_BOUNCE;   // LAMPS: DOOM-0642 B3
    if (!LightLab() || !g.levelMesh || !g.emitMapped)
        return;
    const int want = rb_lightlab & bakedBits;
    if (g.labBaked < 0)
        g.labBaked = want;     // a level load built and baked for the current switches
    if (want == g.labBaked)
        return;
    g.labBaked = want;
    Check(vkDeviceWaitIdle(g.device), "vkDeviceWaitIdle(light lab)");
    BuildStaticEmitterSet(g.levelMesh->verts);
    FinalizeEmitters(nullptr, nullptr);   // static only: what the bake reads
    RunGiBake();
}

// DOOM-0505: the GPU pass sums start afresh when `\` turns the profiler on and when the
// timed view changes between raster and RT, so no print mixes old or foreign frames.
static void ResetProfSums(int now)
{
    for (double& m : g.profMs) m = 0.0;
    g.profFrames     = 0;
    g.profLastReport = now;
}

// The GPU passes each view times, in the order a benchmark run lists them: the pass's name
// there, its depth (1 = part of the depth-0 pass above it), its bucket in g.profMs, and the
// stamps it runs between. A skipped optional pass reads about 0 ms. The two printf calls in
// ReadGpuTimers name the buckets by number: give a new pass its place there too.
struct ProfPass { const char* name; int depth, bucket, from, to; };
static const ProfPass kRasterPasses[] = {
    { "shadow",    0, 0, TS_RASTER_START,  TS_SHADOW_END },      // overlay upload + flashlight shadow map
    { "scene",     0, 1, TS_SHADOW_END,    TS_SCENE_END },       // scene MRT (world + lighting)
    { "ssao",      0, 2, TS_SCENE_END,     TS_SSAO_END },
    { "bloom",     0, 3, TS_SSAO_END,      TS_BLOOM_END },       // extract + blur
    { "composite", 0, 4, TS_BLOOM_END,     TS_COMPOSITE_END },   // composite / tone-map
    { "hud",       0, 5, TS_COMPOSITE_END, TS_HUD_END },         // HUD overlay + gamma
};
static const ProfPass kRtPasses[] = {
    { "sprites",      0, 0, TS_TRACE_START,         TS_SPRITES_END },   // sprite BLAS/TLAS rebuild
    { "trace",        0, 1, TS_SPRITES_END,         TS_TRACE_END },     // DOOM-0316: trace and fog
    { "denoise_post", 0, 2, TS_TRACE_END,           TS_POST_END },      // the six below, summed
    { "temporal",     1, 4, TS_TRACE_END,           TS_TEMPORAL_END },
    { "atrous",       1, 5, TS_TEMPORAL_END,        TS_ATROUS_END },    // every a-trous pass
    { "composite",    1, 6, TS_ATROUS_END,          TS_SVGF_COMPOSITE_END },
    { "bloom",        1, 8, TS_SVGF_COMPOSITE_END,  TS_RT_BLOOM_END },
    { "tonemap",      1, 9, TS_RT_BLOOM_END,        TS_TONEMAP_END },   // rt_tonemap (expose + combine)
    { "taau",         1, 7, TS_TONEMAP_END,         TS_POST_END },      // upscale (display res)
    { "blit",         0, 3, TS_POST_END,            TS_BLIT_END },      // label + blit, or sharpen.frag; overlay + gamma
};

// DOOM-0090: read back the previous frame's per-pass GPU timestamps (the fence
// wait above guarantees that frame is complete, so this never stalls), convert
// ticks -> ms, and print the running averages once a second. Raster or RT (routed by
// profRasterFrame) / opt-in.
static void ReadGpuTimers()
{
    if (rb_profile && !g.profWasOn)
        ResetProfSums(I_GetTimeMS());
    g.profWasOn = rb_profile != 0;
    if (g.gpuTimersInUse && g.gpuTimerPool)
    {
        uint64_t ts[VulkanState::kGpuTimerSlots] = {};
        // Read only the slots the timed path actually wrote: raster wrote 7 (0..6, DOOM-0331 L4
        // added the bloom bucket), RT wrote 10 (0..9, DOOM-0345 R3 appending bloom and
        // rt_tonemap). Querying an unwritten-but-reset slot returns
        // VK_NOT_READY and drops the whole print, so the count must match the path
        // (profRasterFrame, set when the frame recorded). This array is a fixed stack
        // buffer vkGetQueryPoolResults writes nq*8 bytes into — widening `nq` without
        // widening it is a silent overflow, which is why DOOM-0011's fix ledger row 9.4
        // names it.
        uint32_t nq = g.profRasterFrame ? (uint32_t)TS_RASTER_SLOTS : VulkanState::kGpuTimerSlots;
        if (vkGetQueryPoolResults(g.device, g.gpuTimerPool, 0, nq, nq * sizeof(uint64_t), ts,
                sizeof(uint64_t), VK_QUERY_RESULT_64_BIT) == VK_SUCCESS)
        {
            // DOOM-0844: count from the frame's first stamp, in the bits the queue keeps,
            // so a counter that wrapped inside the frame still gives small differences.
            for (uint32_t i = nq; i-- > 0; )
                ts[i] = (ts[i] - ts[0]) & g.timestampMask;
            const double k = (double)g.timestampPeriod / 1.0e6;   // ticks -> ms
            // DOOM-0596: steer the Dynamic render scale by this frame's whole GPU span,
            // against its view's floor (docs/standards/performance.md).
            if (DrsOn() && g.drsScaled)
            {
                const int was = g.drs.pct;
                DrsStep(&g.drs, (float)((double)(ts[g.profRasterFrame ? (uint32_t)TS_HUD_END : (uint32_t)TS_BLIT_END] - ts[0]) * k),
                        g.profRasterFrame ? 1000.0f / 60.0f
                                          : FpTracedBudgetMs(g.swapPaced, g.refreshHz));
                if (g.drs.pct != was && rb_profile)
                    printf("[drs] %d%% -> %d%%\n", was, g.drs.pct);
            }
            if (g.profSumKind != (g.profRasterFrame ? 1 : 0))
            {
                ResetProfSums(I_GetTimeMS());
                g.profSumKind = g.profRasterFrame ? 1 : 0;
            }
            // DOOM-0502: a benchmark run gets the same intervals one frame at a time. They
            // count against the frame that submitted them, not the one reading now.
            const auto ms = [&](int to, int from) { return (double)(ts[to] - ts[from]) * k; };
            const bool ledger = RL_Active();
            const ProfPass* passes = g.profRasterFrame ? kRasterPasses : kRtPasses;
            const size_t    npass  = g.profRasterFrame ? std::size(kRasterPasses) : std::size(kRtPasses);
            for (size_t i = 0; i < npass; i++)
            {
                const ProfPass& p = passes[i];
                const double passMs = ms(p.to, p.from);
                g.profMs[p.bucket] += passMs;
                if (ledger)
                    RL_GpuPass(g.gpuTimedFrame, p.name, p.depth, passMs);
            }
            if (ledger)
                RL_GpuSpan(g.gpuTimedFrame, g.profRasterFrame ? ms(TS_HUD_END, TS_RASTER_START)
                                                              : ms(TS_BLIT_END, TS_TRACE_START));
            g.profFrames++;
            int now = I_GetTimeMS();
            if (g.profLastReport == 0) g.profLastReport = now;
            if (rb_profile && now - g.profLastReport >= 1000 && g.profFrames > 0)
            {
                const double f = 1.0 / (double)g.profFrames;
                if (g.profRasterFrame)
                {
                    // DOOM-0331 L4: six buckets, not five. The format string and the argument
                    // list widen TOGETHER -- widening one alone prints a plausible wrong table
                    // (bloom's cost under `composite`, composite's under `hud`, HUD not at all).
                    printf("[raster_profile] %3d fps | shadow %.2f | scene %.2f | ssao %.2f | "
                           "bloom %.2f | composite %.2f | hud %.2f ms (avg/frame, Solid GPU only)\n",
                           g.profFrames, g.profMs[0] * f, g.profMs[1] * f, g.profMs[2] * f,
                           g.profMs[3] * f, g.profMs[4] * f, g.profMs[5] * f);
                }
                else
                {
                    int omni = (int)g.emitCount - (int)g.staticWgt.size();
                    // DOOM-0345 R3: ten buckets, not eight. Format string and argument list
                    // widen TOGETHER — widening one alone prints a plausible, WRONG table
                    // that a performance gate would then read as fact. The umbrella is
                    // renamed "denoise+post+taau" because its interval now also spans bloom
                    // and rt_tonemap; "post" rather than "bloom" so the word `bloom` still
                    // appears exactly once in this print, which is what INV-7's last grep
                    // counts, and because the umbrella covers rt_tonemap too.
                    printf("[rt_profile] %3d fps | sprites %.2f | megakernel %.2f | "
                           "denoise+post+taau %.2f (temporal %.2f, atrous %.2f, composite %.2f, "
                           "bloom %.2f, tonemap %.2f, taau %.2f) | blit %.2f ms | "
                           "omni %d/%d lights (avg/frame, RT GPU only)\n",
                           g.profFrames, g.profMs[0] * f, g.profMs[1] * f, g.profMs[2] * f,
                           g.profMs[4] * f, g.profMs[5] * f, g.profMs[6] * f,
                           g.profMs[8] * f, g.profMs[9] * f, g.profMs[7] * f,
                           g.profMs[3] * f, omni < 0 ? 0 : omni, (int)g.emitCount);
                }
                fflush(stdout);
                ResetProfSums(now);
            }
            // DOOM-0596: Dynamic keeps the timers on with the profiler off. Without this
            // the first line after `\` would average every frame since boot.
            if (!rb_profile)
                ResetProfSums(now);
        }
        g.gpuTimersInUse = false;
    }
}

// DOOM-0202: -shotverify arm + warmup counter, called every present. Decide — before this
// frame records — whether it captures: armed AND the RT view is active AND the denoiser has had
// kShotWarmup rendered frames to settle on the static spawn view. The copy is recorded
// inside RecordRtTrace; the PNG write + exit happen after present (FinishShotVerify).
// Two side effects beyond the flag. The first call reads the command line and, for a shot run,
// overwrites the user's settings (M_PinShotSettings). And a watchdog exits the process
// if the RT view never becomes ready (launched in Solid, or no level warped in),
// so a misconfigured run ends instead of spinning forever.
static void ArmShotVerify(bool rtActive)
{
    if (rb_shotverify < 0)
    {
        rb_shotverify = (M_CheckParm("-shotverify") || M_CheckParm("-shotcompare")) ? 1 : 0;
        if (rb_shotverify == 1)
            M_PinShotSettings();
    }
    g.shotCapture = false;
    if (rb_shotverify == 1)
    {
        // Presents since the last RT frame, not since arming (DOOM-0412): the old test
        // (`shotFrame == 0`) fired only if the RT view was NEVER ready, so a view that
        // became ready and then stopped -- level exit, RT-target rebuild, mode toggle --
        // left the capture unarmed and the process spinning with no message (the
        // DOOM-0347 shape).
        static int stalledPresents = 0;
        if (rtActive)
        {
            stalledPresents = 0;
            if (g.shotFrame >= kShotWarmup) g.shotCapture = true;
            g.shotFrame++;
        }
        else if (++stalledPresents > kShotGiveUp)
        {
            fprintf(stderr, "[shotverify] no Ultra RT frame for %d presents (%s; need renderer 1 "
                            "+ a level warped in); giving up.\n", kShotGiveUp,
                    g.shotFrame ? "it was ready, then stopped" : "it never became ready");
            exit(2);
        }
    }
}

// DOOM-0273: the surface-detail flags ride SceneUbo (the mesh push block is full), and
// are written every frame, whatever the torch does.
static void WriteSceneUboFrame()
{
    if (g.sceneUboMapped)
    {
        uint32_t* flags = static_cast<SceneUboData*>(g.sceneUboMapped)->flags;
        flags[0] = SurfaceDetailLane();
        flags[1] = SpecularLane();   // DOOM-0103; mesh.frag reads it from B5
        flags[2] = (uint32_t)RB_MaterialCount();
        // DOOM-0508: 35 Hz, the fuzz's flicker. By the tic where a picture must repeat (DOOM-0519).
        flags[3] = (uint32_t)(RB_TicClockSeconds() >= 0.0 ? gametic : I_GetTimeMS() / 28);
        uint32_t* hd = static_cast<SceneUboData*>(g.sceneUboMapped)->hd;
        hd[0] = (g.hdGrungeIdx >= 0) ? (uint32_t)g.hdGrungeIdx : 0xFFFFFFFFu;
        // Not gated on g.hdBuilt, as the trace's misc5[1] is: mesh.frag reads hd only in the
        // kHdPipeline builds, and RecordRasterWorld picks those only when g.hdBuilt.
        hd[1] = (uint32_t)rb_detile;
        hd[2] = (g.hdDirtIdx >= 0) ? (uint32_t)g.hdDirtIdx : 0xFFFFFFFFu;
        hd[3] = rb_filth ? 1u : 0u;
        float* misc = static_cast<SceneUboData*>(g.sceneUboMapped)->misc;
        misc[0] = EffectsSeconds();                    // DOOM-0619
        misc[1] = (RoomLightOff() ? kMeshRoomLightOffBit : 0.0f)
                + (GlowOff() ? kMeshGlowOffBit : 0.0f);   // DOOM-0642
        misc[2] = rb_wet ? 1.0f : 0.0f;                // DOOM-0538
        // DOOM-0867. No table, no RB_FLAG_LAMP, so a 0 here is never followed.
        static_cast<SceneUboData*>(g.sceneUboMapped)->emis[0] =
            g.matEmisBuf ? BufferAddress(g.matEmisBuf) : 0;
    }
}

// DOOM-0718: the level mesh's cut-out faces, which its solid-only draws leave out. g.vbuf and
// a pipeline able to discard are bound.
static void DrawLevelCutouts()
{
    for (const VulkanState::VertexRun& c : g.levelCutouts)
        vkCmdDraw(g.cmd, c.count, 1, c.first, 0);
}

// DOOM-0170 L2c: flashlight cast-shadow map (Pass A). When the torch is on, render the
// world (walls/flats + monster/item billboards; the psprite/sky are clipped away in
// shadow.vert) depth-only from the flashlight's viewpoint, so mesh.frag can PCF-test the
// cone against it below. Recorded before (outside) the scene pass. Skipped — zero cost —
// when the torch is off; g.shadowDs then still points at the last-parked depth image.
static void RecordFlashlightShadow()
{
    if (rb_flashlight && g.haveCamera && g.atlasReady && g.vbuf && g.vertexCount
        && g.sceneUboMapped && g.shadowPipeline)
    {
        // Light view-projection: the torch sits in a right chest pocket, NOT at the eye. A light
        // co-located with the camera casts no VISIBLE shadow — every shadow falls directly behind
        // its caster, hidden by that caster from the same viewpoint — so a small offset gives some
        // parallax. It stays inside the player's 16-unit radius (DOOM-0499): further out, a wall
        // the player stands beside sits between torch and scene, and casts a shadow the eye sees
        // no cause for. The offset is in view space (right vector + world up) and MUST match
        // mesh.frag's flashlight cone (FLASH_OFF_RIGHT / FLASH_OFF_UP) so the shadow lines up with
        // the lit beam. Aimed along the view yaw; a square 90-degree frustum covers the beam.
        static const float kFlashOffRight = 8.0f;    // view-right offset, world units
        static const float kFlashOffUp    = -10.0f;  // world-up offset: chest height, below the eye
        float lcos = std::cos(g.lastView.angle), lsin = std::sin(g.lastView.angle);
        float lright[3] = { lsin, -lcos, 0.0f };     // view-right = fwd × worldUp
        float leye[3] = { g.lastView.x + lright[0] * kFlashOffRight,
                          g.lastView.y + lright[1] * kFlashOffRight,
                          g.lastView.z + kFlashOffUp };
        float lfwd[3] = { lcos, lsin, 0.0f };
        float lup[3]  = { 0.0f, 0.0f, 1.0f };
        float lview[16], lproj[16], lightVP[16];
        Mat4LookAt(leye, lfwd, lup, lview);
        Mat4PerspectiveH(kPi * 0.5f, 1.0f, 10.0f, 2000.0f, lproj);
        Mat4Mul(lproj, lview, lightVP);
        std::memcpy(static_cast<SceneUboData*>(g.sceneUboMapped)->lightVP, lightVP, sizeof(lightVP));

        VkClearValue sclear = {};
        sclear.depthStencil = { 1.0f, 0 };
        VkRenderPassBeginInfo srp = {};
        srp.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
        srp.renderPass = g.shadowPass;
        srp.framebuffer = g.shadowFb;
        srp.renderArea.extent = { VulkanState::kShadowDim, VulkanState::kShadowDim };
        srp.clearValueCount = 1;
        srp.pClearValues = &sclear;
        vkCmdBeginRenderPass(g.cmd, &srp, VK_SUBPASS_CONTENTS_INLINE);

        SetFullViewport(g.cmd, { VulkanState::kShadowDim, VulkanState::kShadowDim });

        const VkDescriptorSet shadowSets[2] = { g.ds, g.hdSet };
        vkCmdBindDescriptorSets(g.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                                g.shadowPipeLayout, 0, 2, shadowSets, 0, nullptr);
        struct { float m[16]; int nw; int nf; } spc;   // matches shadow.vert/frag push block
        std::memcpy(spc.m, lightVP, sizeof(spc.m));
        spc.nw = g.matNumWall;
        spc.nf = g.matNumFlat;
        vkCmdPushConstants(g.cmd, g.shadowPipeLayout,
                           VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                           0, sizeof(spc), &spc);

        VkDeviceSize soff = 0;
        vkCmdBindVertexBuffers(g.cmd, 0, 1, &g.vbuf, &soff);
        vkCmdBindPipeline(g.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, g.shadowSolidPipeline);
        vkCmdDraw(g.cmd, g.vertexCount, 1, 0, 0);
        vkCmdBindPipeline(g.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, g.shadowPipeline);
        DrawLevelCutouts();
        if (g.spriteVbuf && g.spriteVertCount)   // monsters/items cast (weapon clipped away)
        {
            vkCmdBindVertexBuffers(g.cmd, 0, 1, &g.spriteVbuf, &soff);
            vkCmdDraw(g.cmd, g.spriteVertCount, 1, g.skyVertCount, 0);
        }
        vkCmdEndRenderPass(g.cmd);
    }
}

// Draw once we have the texture atlas and a camera (e.g. not in a pre-level
// menu); otherwise the clear alone presents. The level's solid faces have
// their own pipelines (DOOM-0718). Its cut-outs and the per-frame billboard sprites share
// worldPipe; everything shares the descriptor sets and the view matrix. Sprites bind a
// second vertex buffer and draw after the walls.
static void RecordRasterWorld(uint32_t sceneW, uint32_t sceneH)
{
    if (g.haveCamera && g.atlasReady)
    {
        VkViewport vpRect = {};
        vpRect.width = (float)sceneW;         // render-scaled corner (L2a step 2)
        vpRect.height = (float)sceneH;
        vpRect.maxDepth = 1.0f;
        vkCmdSetViewport(g.cmd, 0, 1, &vpRect);
        VkRect2D scissor = { { 0, 0 }, { sceneW, sceneH } };
        vkCmdSetScissor(g.cmd, 0, 1, &scissor);

        // DOOM-0170 L2c: set 0 = g.ds (materials); set 1 = g.shadowDs (flashlight shadow
        // map + lightVP), which mesh.frag samples. DOOM-0182: set 2 = the HD set. All bound
        // once for the sky+world draws.
        VkDescriptorSet worldDs[3] = { g.ds, g.shadowDs, g.hdSet };
        vkCmdBindDescriptorSets(g.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                                g.pipelineLayout, 0, 3, worldDs, 0, nullptr);
        // Push constants and descriptor sets are layout-scoped, so they outlive the pipeline
        // binds below — set them once for both the sky and world pipelines.
        float pcData[32] = {};
        static_assert(sizeof pcData == sizeof g.lastWeaponPc, "the mesh push block (INV-9)");
        // DOOM-0455: the powerup is pushed for the visor, which mesh.frag draws.
        FillMeshPush(pcData, (uint32_t)g.lastView.fixedMode);
        vkCmdPushConstants(g.cmd, g.pipelineLayout,
                           VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                           0, sizeof pcData, pcData);

        VkDeviceSize off = 0;
        // Sky first, behind everything: depth-off pipeline, the 6 verts at the
        // front of the sprite buffer. The world then overdraws it wherever there
        // is solid geometry, leaving sky only in the sky-flat openings.
        if (g.spriteVbuf && g.skyVertCount)
        {
            vkCmdBindPipeline(g.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, g.skyPipeline);
            vkCmdBindVertexBuffers(g.cmd, 0, 1, &g.spriteVbuf, &off);
            vkCmdDraw(g.cmd, g.skyVertCount, 1, 0, 0);
        }

        // Wireframe debug view (rb_wireframe, gamepad Share): draw the world and
        // sprites as lines over the filled sky so what the mesh actually emits is
        // visible. Falls back to the fill pipeline if the wire one was not built.
        // DOOM-0680: with Specular off, the twin that has it compiled out.
        const bool noSpec = !rb_specular && g.noSpecPipeline && g.hdNoSpecPipeline;
        VkPipeline worldPipe = (rb_wireframe && g.wirePipeline) ? g.wirePipeline
                             : g.hdBuilt ? (noSpec ? g.hdNoSpecPipeline : g.hdPipeline)
                             : (noSpec ? g.noSpecPipeline : g.pipeline);
        if (g.vbuf && g.vertexCount)
            vkCmdBindVertexBuffers(g.cmd, 0, 1, &g.vbuf, &off);
        // DOOM-0811: the level's depth first. Not under the wireframe view, whose lines would
        // then hide behind the walls they outline.
        if (g.vbuf && g.vertexCount && worldPipe != g.wirePipeline)
        {
            vkCmdBindPipeline(g.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, g.preDepthPipeline);
            vkCmdDraw(g.cmd, g.vertexCount, 1, 0, 0);
            // DOOM-0718: then its solid faces, and below the cut-outs, the only ones that
            // need a shader able to discard.
            vkCmdBindPipeline(g.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                              g.solidPipeline[g.hdBuilt ? 1 : 0][noSpec ? 1 : 0]);
            vkCmdDraw(g.cmd, g.vertexCount, 1, 0, 0);
        }
        vkCmdBindPipeline(g.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, worldPipe);
        if (g.vbuf && g.vertexCount)
        {
            if (worldPipe == g.wirePipeline)
                vkCmdDraw(g.cmd, g.vertexCount, 1, 0, 0);
            else
                DrawLevelCutouts();
        }
        // DOOM-0162: draw the DOOM-0141 sky occluder mesh (the RT sky backdrop --
        // emit_sky_wall/emit_sky_cap) here too, with the same world pipeline
        // (cull-none, depth-ON). Its verts carry RB_MESH_SKYDOME so the vertex
        // shader MVP-projects them (world-space, unlike the NDC backdrop quad) and
        // mesh.frag paints them as the panorama; the depth test makes it occlude
        // distant geometry and be occluded by nearer walls -- exactly what the tracer gets
        // from the sky BLAS. Without this the raster sky is only the depth-OFF
        // full-screen quad above, which cannot occlude, so far buildings hang in
        // front of it (the "floating buildings" seen only in the raster view).
        if (g.skyMeshBuf && g.skyMeshVerts)
        {
            vkCmdBindVertexBuffers(g.cmd, 0, 1, &g.skyMeshBuf, &off);
            vkCmdDraw(g.cmd, g.skyMeshVerts, 1, 0, 0);
        }
        // DOOM-0170 L2d: blob shadows. Drawn after the world (so they alpha-blend onto the
        // floor) but before the billboards (so a Thing's sprite sits on top of its own
        // shadow). The blob pipeline binds here, then worldPipe is restored for the sprites.
        if (g.blobPipeline && g.spriteVbuf && g.blobVertCount)
        {
            vkCmdBindPipeline(g.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, g.blobPipeline);
            vkCmdBindVertexBuffers(g.cmd, 0, 1, &g.spriteVbuf, &off);
            vkCmdDraw(g.cmd, g.blobVertCount, 1, g.blobVertOffset, 0);
            vkCmdBindPipeline(g.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, worldPipe);
        }
        // Sprites + weapon: same buffer as the sky, but skip its leading verts.
        if (g.spriteVbuf && g.spriteVertCount)
        {
            vkCmdBindVertexBuffers(g.cmd, 0, 1, &g.spriteVbuf, &off);
            vkCmdDraw(g.cmd, g.thingVertCount, 1, g.skyVertCount, 0);
            // DOOM-0508: the world pipeline dropped the Spectres; this marks their shape.
            // Before the weapon, whose own alpha then clears the mark so it never bends.
            // With no Spectre drawn the pass discards every fragment, so it is skipped.
            if (!rb_wireframe && g.thingSpectre)
            {
                vkCmdBindPipeline(g.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, g.spectrePipeline);
                vkCmdDraw(g.cmd, g.thingVertCount, 1, g.skyVertCount, 0);
                vkCmdBindPipeline(g.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, worldPipe);
            }
            vkCmdDraw(g.cmd, g.spriteVertCount - g.thingVertCount, 1,
                      g.skyVertCount + g.thingVertCount, 0);
        }
    }
}

// DOOM-0170 L2b — SSAO pass (Pass C, §4.3). Half-res: reads the DIRECT target's packed
// forward-distance depth (SHADER_READ after RecordRasterFrame's scene barrier) and writes the occlusion
// image the composite multiplies into AMBIENT. Gated by rb_ssao; when off it is skipped and
// the composite reads the parked AO image with aoEnable=0 (ignored). No clear (fully drawn).
static void RecordSsao(const float uvScale[2])
{
    if (rb_ssao && g.aoPipeline && g.ssaoDs && g.haveCamera && g.atlasReady)
    {
        VkRenderPassBeginInfo arp = {};
        arp.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
        arp.renderPass  = g.aoPass;
        arp.framebuffer = g.aoFb;
        arp.renderArea.extent = g.aoExtent;
        arp.clearValueCount = 0;
        vkCmdBeginRenderPass(g.cmd, &arp, VK_SUBPASS_CONTENTS_INLINE);

        SetFullViewport(g.cmd, g.aoExtent);

        vkCmdBindDescriptorSets(g.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                                g.aoPipeLayout, 0, 1, &g.ssaoDs, 0, nullptr);
        float aoAspect = g.extent.height ? (float)g.extent.width / (float)g.extent.height : 1.0f;
        // Matches ssao.frag's Push: uvScale, tanH (hfov 90 -> tan(45)=1), aspect, then the dials.
        float sp[8] = { uvScale[0], uvScale[1], 1.0f, aoAspect,
                        kSsaoRadius, kSsaoBias, kSsaoIntensity, kSsaoPower };
        vkCmdPushConstants(g.cmd, g.aoPipeLayout, VK_SHADER_STAGE_FRAGMENT_BIT,
                           0, sizeof(sp), sp);
        vkCmdBindPipeline(g.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, g.aoPipeline);
        vkCmdDraw(g.cmd, 3, 1, 0, 0);
        vkCmdEndRenderPass(g.cmd);
    }
}

// DOOM-0331 L2 (§4.1) — the raster bloom: the bright pass, then the shared blur (L3).
// Compute dispatches, so they sit between two render passes: the SSAO pass has ended and
// the swapchain pass has not begun. Skipped entirely when the dial is Off, so `bloom 0`
// records nothing and stays byte-identical (INV-2). Returns whether the chain actually RAN
// this frame, which is not the same as the dial being on (DOOM-0331 L3): the composite
// draw is outside the camera gate (it composites the menu and the intermission too), so on
// a frame with no world the halo in bloomImage[2] is last frame's. The combine reads the
// return value, not rb_bloom.
static bool RecordRasterBloom(const float uvScale[2])
{
    // The dial alone. RecordRtTrace's bloomActive also needs denoise and the split pipelines.
    const bool rasterBloomWanted = (rb_bloom > 0);
    if (!(rasterBloomWanted && g.bloomExtractRasterPipeline && g.bloomExtractDs
          && g.haveCamera && g.atlasReady))
        return false;

    // The extract's three inputs are already in SHADER_READ_ONLY_OPTIMAL -- but they are
    // not SYNCHRONISED for a compute reader. The explicit barrier after the scene pass
    // stops at FRAGMENT_SHADER and the AO render pass's implicit external dependency
    // ends at BOTTOM_OF_PIPE with no access mask, so neither reaches a dispatch. One
    // execution + memory dependency out to COMPUTE_SHADER, and no layout transition.
    VkMemoryBarrier mb = {};
    mb.sType         = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
    mb.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    mb.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    vkCmdPipelineBarrier(g.cmd, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                         VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0,
                         1, &mb, 0, nullptr, 0, nullptr);

    BloomTargetToGeneral(g.bloomImage[0]);

    // threshold + knee come from the ONE preset table (INV-8); aoEnable and uvScale are
    // the same two values the composite is handed, so the extract thresholds the value
    // the composite will tone-map.
    const BloomPreset& bp = BloomPresetFor(rb_bloom);
    float bpush[6] = { uvScale[0], uvScale[1], rb_ssao ? 1.0f : 0.0f, bp.threshold, bp.knee,
                       kBloomRasterScale };
    vkCmdBindDescriptorSets(g.cmd, VK_PIPELINE_BIND_POINT_COMPUTE,
                            g.bloomExtractPipeLayout, 0, 1, &g.bloomExtractDs, 0, nullptr);
    vkCmdPushConstants(g.cmd, g.bloomExtractPipeLayout, VK_SHADER_STAGE_COMPUTE_BIT,
                       0, sizeof(bpush), bpush);
    vkCmdBindPipeline(g.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, g.bloomExtractRasterPipeline);
    vkCmdDispatch(g.cmd, (g.bloomExtent[0].width + 7) / 8, (g.bloomExtent[0].height + 7) / 8, 1);

    BloomTargetToSampled(g.bloomImage[0], VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);   // the blur's first pass reads it

    // DOOM-0331 L3 (§4.3) — the separable blur (DOOM-0440); pass 1's output feeds
    // composite.frag, a fragment shader.
    return RecordBloomBlur(VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
}

// The rasterised frame (Solid, and Ultra's raster view), recorded in the profiler's six
// phases: flashlight shadow, scene, SSAO, bloom, composite, HUD. It leaves the swapchain
// image in PRESENT_SRC, as RecordRtTrace + RecordRtOverlay do. The timestamp writes stay
// here between the phases, so each GPU bucket keeps its bounds.
static void RecordRasterFrame(uint32_t idx, bool drawOverlay)
{
    // DOOM-0170 L2a step 2: render-scale the world. Draw it into the [0,sceneW]x[0,sceneH]
    // corner of the full-size scene target (a fraction of the screen's pixels), then let the
    // composite upscale that corner to the swapchain -- the same dynamic-resolution trick the
    // path tracer uses (RecordRtTrace), so the render-scale menu takes effect per-frame with
    // no swapchain rebuild. render_scale clamps to [25,100]; 100 renders full-res (uvScale 1,1
    // -> byte-identical to before). The saving is the SHADING (fewer viewport pixels); the pass
    // still clears the whole target to slate so the composite's linear edge tap never reads an
    // un-rendered texel (which would seam the screen's right/bottom edge).
    int rsw, rsh;
    RsRenderSize((int)g.extent.width, (int)g.extent.height, RenderScalePct(), &rsw, &rsh);
    uint32_t sceneW = (uint32_t)rsw, sceneH = (uint32_t)rsh;
    float uvScale[2] = { (float)sceneW / (float)g.extent.width,
                         (float)sceneH / (float)g.extent.height };

    // DOOM-0170 perf: per-pass raster GPU timer (opt-in, the `\` key / rb_profile). Reset the
    // pool + stamp the raster frame start here (outside any render pass), then a timestamp at
    // each pass boundary below (shadow / scene / SSAO / composite / HUD). Read back at the top
    // of the next present; profRasterFrame routes that readback to the raster interpretation.
    // RT frames drive the same 10-slot pool from RecordRtTrace, and the two are mutually
    // exclusive per frame, so they never collide.
    const bool rprof = GpuTimersWanted();
    if (rprof) {
        vkCmdResetQueryPool(g.cmd, g.gpuTimerPool, 0, VulkanState::kGpuTimerSlots);
        vkCmdWriteTimestamp(g.cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, g.gpuTimerPool, TS_RASTER_START);
    }

    // Upload the overlay staging buffer into its sampled image before the render
    // pass (transfers are illegal inside one). oldLayout UNDEFINED is fine: every
    // texel is overwritten, so the previous frame's contents need not survive.
    // It comes after the first stamp, so the "shadow" bucket counts it (DOOM-0504).
    if (drawOverlay)
        UploadOverlayImage();

    WriteSceneUboFrame();

    RecordFlashlightShadow();

    if (rprof) vkCmdWriteTimestamp(g.cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, g.gpuTimerPool, TS_SHADOW_END);  // after shadow pass

    // DOOM-0170 L2a: draw the world into the OFF-SCREEN scene target (scenePass leaves it
    // in SHADER_READ_ONLY); the composite pass below samples it to the swapchain. Clear to
    // a dark slate (world background) + far depth.
    // DOOM-0170 L2b — three clears matching the scene pass's attachments: AMBIENT to the dark
    // slate background, DIRECT to black (nothing directly lit until a light writes it), depth
    // to far. The composite sums AMBIENT+DIRECT, so the visible background stays the slate.
    VkClearValue clears[3] = {};
    clears[0].color = { { 0.05f, 0.06f, 0.09f, 1.0f } };   // AMBIENT background
    // DOOM-0378: DIRECT's alpha is the packed view depth (mesh.frag), so the clear
    // writes the far/sky tag. 1.0 read as a surface one unit from the eye and ringed
    // real geometry with occlusion wherever nothing had drawn.
    clears[1].color = { { 0.0f, 0.0f, 0.0f, 60000.0f } }; // DIRECT (additive) starts at black
    clears[2].depthStencil = { 1.0f, 0 };

    VkRenderPassBeginInfo rp = {};
    rp.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    rp.renderPass = g.scenePass;
    rp.framebuffer = g.sceneFb;
    rp.renderArea.extent = g.extent;   // clear the whole target (see note); viewport scales shading
    rp.clearValueCount = 3;
    rp.pClearValues = clears;
    vkCmdBeginRenderPass(g.cmd, &rp, VK_SUBPASS_CONTENTS_INLINE);

    RecordRasterWorld(sceneW, sceneH);

    // DOOM-0170 L2a: the world is now in the off-screen scene target. Close that pass and
    // open the swapchain pass; a full-screen composite samples the scene to the screen
    // (this is the tone-map seam for step 2), then the HUD draws on top in the same pass.
    vkCmdEndRenderPass(g.cmd);   // end scenePass
    if (rprof) vkCmdWriteTimestamp(g.cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, g.gpuTimerPool, TS_SCENE_END);  // after scene pass

    // Transition BOTH scene targets (AMBIENT + DIRECT) COLOR_ATTACHMENT -> SHADER_READ and
    // make the world writes visible to the composite's sample (see the scenePass note above).
    {
        const VkImage targets[2] = { g.sceneImage, g.sceneDirImage };
        VkImageMemoryBarrier b[2];
        for (int i = 0; i < 2; i++)
            b[i] = ImageBarrier(targets[i], VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                                VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                                VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT);
        vkCmdPipelineBarrier(g.cmd, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                             VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0,
                             0, nullptr, 0, nullptr, 2, b);
    }

    RecordSsao(uvScale);

    if (rprof) vkCmdWriteTimestamp(g.cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, g.gpuTimerPool, TS_SSAO_END);  // after SSAO pass

    const bool bloomRecorded = RecordRasterBloom(uvScale);

    // DOOM-0331 L4 (§5) — the bloom bucket's closing timestamp, slot 4, inserted in FRAME
    // ORDER so the raster slots stay chronological (3 = SSAO, 4 = bloom, 5 = composite,
    // 6 = HUD). UNCONDITIONAL on rprof rather than paired with a separate `!rasterBloomWanted`
    // dummy: every slot the readback asks for must be written or vkGetQueryPoolResults
    // returns VK_NOT_READY and drops the WHOLE [raster_profile] print -- including on the
    // `bloom 0` arm §6 measures against. One write covers both arms (with the chain
    // skipped it collapses onto slot 3 and the segment reads ~0 ms) and, unlike a
    // `!rasterBloomWanted` dummy, it also covers the frames where the dial is on but the chain
    // was skipped anyway (no camera, no atlas, no blur pipeline).
    if (rprof) vkCmdWriteTimestamp(g.cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, g.gpuTimerPool, TS_BLOOM_END);  // after bloom extract+blur

    // The swapchain pass has two attachments, colour and depth, so it takes its own
    // clears: the scene pass's second clear is DIRECT's colour, which read as depth is 0.
    VkClearValue swapClears[2] = {};
    swapClears[0].color = clears[0].color;
    swapClears[1].depthStencil = { 1.0f, 0 };
    rp.renderPass = g.renderPass;
    rp.framebuffer = g.framebuffers[idx];
    rp.clearValueCount = 2;
    rp.pClearValues = swapClears;
    vkCmdBeginRenderPass(g.cmd, &rp, VK_SUBPASS_CONTENTS_INLINE);
    {
        SetFullViewport(g.cmd, g.extent);
        vkCmdBindDescriptorSets(g.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                                g.compositePipeLayout, 0, 1, &g.compositeDs, 0, nullptr);
        // Tell the composite which [0,uvScale] corner of the scene target the render-scaled
        // world filled (so it upscales exactly that region), plus whether SSAO is on (aoEnable;
        // 0 makes the composite ignore the AO texture and leave AMBIENT un-occluded).
        // DOOM-0331 L3: the fourth slot was a reserved `pad` and is now bloomIntensity, so the
        // combine needs no push-layout change. 0 unless the chain actually ran this frame,
        // which is what keeps `bloom 0` byte-identical (INV-2) and stops a stale halo showing
        // over the menu or the intermission screen.
        float coPush[5] = { uvScale[0], uvScale[1], rb_ssao ? 1.0f : 0.0f,
                            bloomRecorded ? BloomPresetFor(rb_bloom).intensity * kBloomRasterGain : 0.0f };
        static_assert(sizeof coPush == sizeof g.lastCoPush, "the composite push block (INV-9)");
        // DOOM-0455: invulnerability inverts the composited world and weapon (slot 4).
        const uint32_t fixedMode = (uint32_t)g.lastView.fixedMode;
        std::memcpy(&coPush[4], &fixedMode, sizeof(uint32_t));
        vkCmdPushConstants(g.cmd, g.compositePipeLayout, VK_SHADER_STAGE_FRAGMENT_BIT,
                           0, sizeof(coPush), coPush);
        vkCmdBindPipeline(g.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, g.compositePipeline);
        vkCmdDraw(g.cmd, 3, 1, 0, 0);
        // DOOM-0379: what a melt starting after this frame draws again.
        std::memcpy(g.lastCoPush, coPush, sizeof g.lastCoPush);
        g.lastWorld = 1;
        RecordWipeDraw();
        if (rprof) vkCmdWriteTimestamp(g.cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, g.gpuTimerPool, TS_COMPOSITE_END);  // after composite
    }

    // The 2D overlay is drawn outside the camera gate, so the full-screen 2D states
    // (intermission/finale, the menu) composite even when no world was rendered; it sets
    // its own viewport/scissor for that case.
    if (drawOverlay)
        SetFullViewport(g.cmd, g.extent);
    RecordOverlayTail(drawOverlay);
    if (rprof) {
        g.gpuTimersInUse  = true;   // TS_HUD_END follows RecordGamma in RB_Vulkan_Present
        g.profRasterFrame = true;   // this timed frame was the raster path -> raster readback
        g.drsScaled = true;
        g.gpuTimedFrame = RL_CurrentFrame();
    }
}

#ifdef DOOM_DEV
// DOOM-0294 developer screenshot: copy the finished swapchain image -- exactly
// what is about to be shown, HUD and all -- into a host-visible buffer. Both
// recording branches leave g.images[idx] in PRESENT_SRC by the time they get
// here, so this single block covers the raster and ray-traced views alike and
// needs no knowledge of either. Transition it, copy, put it straight back, so
// the present that follows is unaffected.
// DOOM-0303: `-devshot N` arms that same capture after N presents, so a shot can be
// taken headlessly under -noinput (F12 cannot be pressed there, and xdotool cannot
// inject into a Wayland client). Unlike -shotverify this pins NOTHING: -shotverify
// forces the canonical golden config (rb_fog/rb_wet/rb_flashlight/... above), which is
// right for a reproducible gate and exactly wrong for a look investigation -- an A/B
// over an effect toggle taken through -shotverify silently photographs the same pinned
// frame twice. Costs nothing unless the flag is passed.
// DOOM-0565: `-devshots K` takes K shots on consecutive presents from there, so frame-to-
// frame flicker can be measured within one run; separate runs differ by more than noise.
// Returns whether this frame was shot.
static bool RecordDevShot(uint32_t idx)
{
    static int devShotsLeft = 1;
    {
        static bool devShotArmed = false;
        if (!devShotArmed)
        {
            devShotArmed = true;
            int p = M_CheckParm("-devshot");
            if (p && p + 1 < myargc) rb_devshot = atoi(myargv[p + 1]);
            p = M_CheckParm("-devshots");
            if (p && p + 1 < myargc) devShotsLeft = std::max(1, atoi(myargv[p + 1]));
        }
    }
    bool devShotThisFrame = false;
    if (rb_devshot > 0 && --rb_devshot == 0)
    {
        if (--devShotsLeft > 0)
            rb_devshot = 1;                      // the next present is shot too
        if (!g.swapTransferSrc)
        {
            printf("dev: screenshot unavailable -- this surface will not allow the "
                   "finished frame to be read back\n");
            fflush(stdout);
        }
        else
        {
            const VkDeviceSize need = (VkDeviceSize)g.extent.width * g.extent.height * 4;
            if (g.devShotBuf == VK_NULL_HANDLE || g.devShotBufSize < need)
            {
                if (g.devShotBuf)    vkDestroyBuffer(g.device, g.devShotBuf, nullptr);
                if (g.devShotBufMem) vkFreeMemory(g.device, g.devShotBufMem, nullptr);
                CreateRtBuffer(need, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                               VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                               &g.devShotBuf, &g.devShotBufMem);
                g.devShotBufSize = need;
            }

            // srcAccess is 0, not the writes that got the image here: PRESENT_SRC
            // has no pending access of its own to flush, and naming one is what the
            // validation layer flags. The SRC STAGE still names both, because that is
            // the execution dependency that matters -- the raster path's last write to
            // this image is a colour attachment, the RT path's is that or the blit.
            TransitionImage(g.cmd, g.images[idx], VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
                            VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                            VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT, 0,
                            VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT);

            VkBufferImageCopy region = {};
            region.imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
            region.imageExtent      = { g.extent.width, g.extent.height, 1 };
            vkCmdCopyImageToBuffer(g.cmd, g.images[idx], VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                                   g.devShotBuf, 1, &region);
            RecordHostReadBarrier(g.cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);

            TransitionImage(g.cmd, g.images[idx], VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                            VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
                            VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT,
                            VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0);

            g.devShotW = g.extent.width;
            g.devShotH = g.extent.height;
            devShotThisFrame = true;
        }
    }
    return devShotThisFrame;
}

// DOOM-0294: write the developer screenshot. Same shape as the -shotverify write
// below EXCEPT that the game keeps running afterwards -- this is a tool used
// mid-play, not a headless one-shot gate.
static void WriteDevShot()
{
    Check(vkDeviceWaitIdle(g.device), "vkDeviceWaitIdle(present)");
    void* mapped = nullptr;
    Check(vkMapMemory(g.device, g.devShotBufMem, 0, VK_WHOLE_SIZE, 0, &mapped),
          "vkMapMemory(devshot)");

    const size_t   n  = (size_t)g.devShotW * g.devShotH;
    unsigned char* px = (unsigned char*)malloc(n * 4);
    if (!px)
    {
        fprintf(stderr, "dev: out of memory copying a %zu-byte screenshot\n", n * 4);
    }
    else
    {
        char path[64];
        memcpy(px, mapped, n * 4);

        // Swapchain colour order is the surface's choice, and on this hardware it
        // is BGRA; stbi_write_png reads RGBA. Alpha is forced opaque because a
        // presented image's alpha channel carries nothing meaningful -- left as it
        // came, the PNG can open as a transparent mess in some viewers.
        if (g.format == VK_FORMAT_B8G8R8A8_UNORM || g.format == VK_FORMAT_B8G8R8A8_SRGB)
            for (size_t p = 0; p < n; p++)
            {
                unsigned char t = px[p * 4];
                px[p * 4]     = px[p * 4 + 2];
                px[p * 4 + 2] = t;
            }
        for (size_t p = 0; p < n; p++) px[p * 4 + 3] = 255;

        // Only the 8-bit RGBA/BGRA layouts are encoded above. Anything else (a 10-bit
        // A2B10G10R10 surface, say) is still 4 bytes a pixel, so nothing overflows, but
        // the PNG would be wrong under a "wrote" line (DOOM-0412). Refuse it instead.
        const bool eightBit = g.format == VK_FORMAT_B8G8R8A8_UNORM
                           || g.format == VK_FORMAT_B8G8R8A8_SRGB
                           || g.format == VK_FORMAT_R8G8B8A8_UNORM
                           || g.format == VK_FORMAT_R8G8B8A8_SRGB
                           || g.format == VK_FORMAT_A8B8G8R8_UNORM_PACK32
                           || g.format == VK_FORMAT_A8B8G8R8_SRGB_PACK32;

        // First free name, so a shot never silently replaces an earlier one.
        // Shared with the Classic tier's capture (rb_image.c) so all three
        // tiers write one naming scheme into one directory.
        if (!eightBit)
            fprintf(stderr, "dev: surface format %d is not 8-bit RGBA/BGRA; "
                            "screenshot not written\n", (int)g.format);
        else if (!rb_devshot_path(path, (int)sizeof path))
            fprintf(stderr, "dev: dev-shots/ already holds 9999 screenshots\n");
        else if (stbi_write_png(path, (int)g.devShotW, (int)g.devShotH, 4, px,
                                (int)g.devShotW * 4))
        {
            printf("dev: wrote %s (%ux%u)\n", path, g.devShotW, g.devShotH);
            G_DevShotInfo(path, (int)g.devShotW, (int)g.devShotH);
        }
        else
        {
            fprintf(stderr, "dev: failed to write %s\n", path);
            remove(path);                       // the empty file rb_devshot_path claimed
        }
        free(px);
        fflush(stdout);
    }
    vkUnmapMemory(g.device, g.devShotBufMem);
}
#endif

// DOOM-0202: -shotverify write / -shotcompare gate + exit. The capture copy was
// recorded into the frame just submitted; wait for the GPU to finish, then read the
// host-visible buffer. One-shot: the process exits after writing / comparing.
static void FinishShotVerify()
{
    Check(vkDeviceWaitIdle(g.device), "vkDeviceWaitIdle(present)");
    void* mapped = nullptr;
    Check(vkMapMemory(g.device, g.shotBufMem, 0, VK_WHOLE_SIZE, 0, &mapped), "vkMapMemory(shot)");

    int cmp = M_CheckParm("-shotcompare");
    if (cmp)
    {
        // Automated regression gate. Downscale the capture to a small, git-friendly
        // canonical size (reusing rb_image.c's box filter), then either bootstrap the
        // golden (ref missing — first run) or compare against it. Metric: mean-abs-error
        // over RGB (alpha is a constant 255). Exit: 0 = pass/bootstrap, 3 = fail, 1 = i/o.
        const char* ref = (cmp + 1 < myargc && myargv[cmp + 1][0] != '-')
                          ? myargv[cmp + 1] : "shotgolden.png";
        // Copy the mapped GPU buffer into a malloc'd rb_image_t (downscale frees it).
        rb_image_t cap;
        cap.w = (int)g.shotW; cap.h = (int)g.shotH;
        size_t nbytes = (size_t)cap.w * cap.h * 4;
        cap.pixels = (unsigned char*)malloc(nbytes);
        if (cap.pixels) memcpy(cap.pixels, mapped, nbytes);
        vkUnmapMemory(g.device, g.shotBufMem);
        if (!cap.pixels) { fprintf(stderr, "[shotverify] OOM copying %zu-byte capture\n", nbytes); exit(1); }
        // DOOM-0410: an unshrunk capture must not reach the compare, or worse the
        // bootstrap branch, which would write a full-size golden.
        if (rb_image_downscale_max(&cap, kGoldenEdge) == RB_DS_OOM)
        {
            fprintf(stderr, "[shotverify] OOM downscaling the %dx%d capture\n", cap.w, cap.h);
            exit(1);
        }

        rb_image_t golden;
        if (!rb_image_load(ref, &golden))
        {
            // rb_image_load returns 0 for "no such file" AND for "file is
            // there but won't decode". Bootstrapping over the second case
            // would silently replace a corrupt golden with whatever this
            // run produced — i.e. the gate would pass by rewriting itself.
            FILE* probe = fopen(ref, "rb");
            if (probe)
            {
                fclose(probe);
                fprintf(stderr, "[shotverify] FAIL golden %s exists but could not be "
                                "decoded; refusing to overwrite it (delete it to "
                                "re-bootstrap)\n", ref);
                free(cap.pixels);
                fflush(stderr);
                exit(3);
            }
            int ok = stbi_write_png(ref, cap.w, cap.h, 4, cap.pixels, cap.w * 4);
            if (ok) printf("[shotverify] wrote golden %s (%dx%d) — commit it, re-run to gate\n",
                           ref, cap.w, cap.h);
            else    fprintf(stderr, "[shotverify] failed to write golden %s\n", ref);
            free(cap.pixels);
            fflush(stdout);
            exit(ok ? 0 : 1);
        }
        if (golden.w != cap.w || golden.h != cap.h)
        {
            fprintf(stderr, "[shotverify] FAIL size mismatch: golden %dx%d vs capture %dx%d "
                            "(delete %s to re-bootstrap)\n", golden.w, golden.h, cap.w, cap.h, ref);
            rb_image_free(&golden); free(cap.pixels); fflush(stderr); exit(3);
        }
        double sum = 0.0; size_t n = (size_t)cap.w * cap.h;
        for (size_t i = 0; i < n; i++)
            for (int c = 0; c < 3; c++)
                sum += fabs((double)cap.pixels[i * 4 + c] - (double)golden.pixels[i * 4 + c]);
        double mae = sum / (double)(n * 3);
        rb_image_free(&golden); free(cap.pixels);
        int pass = (mae <= kGoldenMAE);
        printf("[shotverify] %s mae=%.3f (threshold %.3f, %dx%d) vs %s\n",
               pass ? "PASS" : "FAIL", mae, kGoldenMAE, cap.w, cap.h, ref);
        fflush(stdout);
        exit(pass ? 0 : 3);
    }

    // Plain -shotverify: full-res PNG for eyeballing. Path = the arg after -shotverify
    // (when present and not another flag), else "shotverify.png" in the cwd.
    const char* path = "shotverify.png";
    int p = M_CheckParm("-shotverify");
    if (p && p + 1 < myargc && myargv[p + 1][0] != '-')
        path = myargv[p + 1];
    int ok = stbi_write_png(path, (int)g.shotW, (int)g.shotH, 4, mapped, (int)g.shotW * 4);
    vkUnmapMemory(g.device, g.shotBufMem);
    if (ok) printf("[shotverify] wrote %s (%ux%u, Ultra RT)\n", path, g.shotW, g.shotH);
    else    fprintf(stderr, "[shotverify] stbi_write_png failed for %s\n", path);
    fflush(stdout);
    exit(ok ? 0 : 1);
}

// Whether everything a traced frame reads exists: the RT device and pipeline, the level's
// geometry and acceleration structures, the materials, and a camera.
static bool RtSceneReady()
{
    return g.rtEnabled && g.tlas != VK_NULL_HANDLE
        && g.rtModule != VK_NULL_HANDLE && g.haveCamera
        && g.vbuf != VK_NULL_HANDLE && g.atlasReady;
}

// INV-6 self-test (DOOM-0009 build step 4d). The first in-level present with the
// full RT scene ready runs the rel-MSE + white-furnace proof against the current
// camera, prints PASS/FAIL, and exits — a headless gate, never the display path.
// Runs after Present's fence wait, which guarantees no frame is in flight before its
// one-time dispatches. Cached so the parm is read once.
static void RunRtVerifyGate()
{
    if (rb_rtverify < 0)
        rb_rtverify = M_CheckParm("-rtverify") ? 1 : 0;
    if (rb_rtverify == 1)
    {
        if (RtSceneReady())
        {
            rb_rtverify = 0;
            // DOOM-0376: the verdict is the exit status, so -rtverify works as a
            // gate under set -e, in a Makefile target and in CI -- not only for a
            // human reading stdout. Same shape as -bootsmoke.
            exit(RB_RtVerify() ? 0 : 1);
        }
        // DOOM-0747: a scene that never becomes ready would spin forever. Give up
        // as -shotverify does, naming what is missing; 2 keeps it apart from FAIL.
        // Never reset, unlike ArmShotVerify's count: the first ready present exits above.
        static int stalledPresents = 0;
        if (++stalledPresents > kShotGiveUp)
        {
            fprintf(stderr, "[rtverify] the ray-traced scene was not ready after %d presents "
                            "(%s); giving up.\n", kShotGiveUp,
                    !g.rtEnabled ? "this GPU has no ray tracing"
                    : !g.haveCamera ? "no level is loaded: pass -warp"
                    : "the level's RT data never finished building");
            exit(2);
        }
    }
}

static void ResetCpuSums(int now)
{
    for (int ci = 0; ci < 5; ci++) g.cpuMs[ci] = 0.0;
    for (int ci = 0; ci < 3; ci++) g.cpuBuildMs[ci] = 0.0;
    g.cpuFrames = 0;
    g.cpuLastReport = now;
}

// Print the CPU-side segment averages (g.cpuMs, g.cpuBuildMs) once a second while the
// profiler is on, then start the sums afresh.
static void ReportCpuProfile()
{
    int nowc = I_GetTimeMS();
    if (rb_profile && nowc - g.cpuLastReport >= 1000 && g.cpuFrames > 0)
    {
        const double f = 1.0 / (double)g.cpuFrames;
        printf("[cpu_profile] %3d fps | fenceWait %.2f | build %.2f | record %.2f | "
               "submit %.2f | present-total %.2f ms (avg/frame, CPU wall clock)\n",
               g.cpuFrames, g.cpuMs[0] * f, g.cpuMs[1] * f, g.cpuMs[2] * f,
               g.cpuMs[3] * f, g.cpuMs[4] * f);
        printf("[cpu_build]   build %.2f = sprites %.2f + lights %.2f + reheight %.2f ms "
               "(avg/frame; lights = NEE emitter refill + per-subsector point-light cull)\n",
               g.cpuMs[1] * f, g.cpuBuildMs[0] * f, g.cpuBuildMs[1] * f, g.cpuBuildMs[2] * f);
        // DOOM-0504: what no segment above times, so a cost there cannot hide.
        const double frameMs = (nowc - g.cpuLastReport) * f;
        printf("[cpu_rest]    frame %.2f = present-total %.2f + rest %.2f ms "
               "(rest = game tics, sound, 2D drawing, frame limiter)\n",
               frameMs, g.cpuMs[4] * f, frameMs - g.cpuMs[4] * f);
        fflush(stdout);
        ResetCpuSums(nowc);
    }
    // Off, keep the interval starting now, or the first line would span the time it was off.
    if (!rb_profile)
        ResetCpuSums(nowc);
}

extern "C" void RB_Vulkan_Present(void)
{
    if (!g.ready)
        return;

    // DOOM-0042: in Ultra, ensure this level's HD material sets are loaded before the
    // frame records. Idempotent (early-returns unless Ultra + not yet built); does its
    // own one-time GPU submits, so it must run outside the frame's command buffer.
    EnsureHdMaterials();
    ApplyLightLab();   // DOOM-0650; also one-time submits, outside the frame
    if (g.asRebuild)
    {
        // DOOM-0808: a sector the mesh took as still has moved. Give the level one world
        // BLAS that can follow anything. g.vbuf is still the slot the last frame
        // re-heighted, so it holds the move; later ones mark blasDirty as always.
        printf("DOOM-0808: a surface taken as still has moved - the whole level now refits.\n");
        Check(vkDeviceWaitIdle(g.device), "vkDeviceWaitIdle(still world moved)");
        BuildAccelerationStructures();
        g.asRebuild = false;
    }

    // DOOM-0170 perf: CPU-side timing, same `\` toggle as the GPU pass timers. Captured
    // once here so all segments share the flag even if rb_profile flips mid-frame.
    // DOOM-0502: a benchmark run reads the same timers; only the prints stay on the toggle.
    const bool cprof = rb_profile || RL_Active();
    // Start afresh when they come on, or the first line spans the time they were off.
    if (cprof && !g.cprofWasOn)
        ResetCpuSums(I_GetTimeMS());
    g.cprofWasOn = cprof;
    const double tPresent0 = cprof ? CpuNowMs() : 0.0;
    const double buildMs0 = g.cpuMs[1];

    if (g.needRecreate)
    {
        // DOOM-0390: nothing to draw into while the window has no area (minimised).
        // Skip the frame and leave needRecreate set, so the swapchain is rebuilt on
        // the first frame after the window comes back. The short sleep keeps the
        // skipped frames from spinning a core.
        if (!RecreateSwapchain())
        {
            SDL_Delay(10);
            return;
        }
        g.needRecreate = false;
    }

    // DOOM-0074: pick this frame's in-flight slot and re-point the double-buffered
    // aliases (vbuf / spriteVbuf / lightBuf) at it. The build below writes slot
    // [frameSlot]; the GPU is still reading the PREVIOUS frame's slot. The fence wait
    // that follows guarantees slot[frameSlot]'s last user (two frames ago) is done, so
    // it is free to overwrite. Only the CPU build runs ahead — one frame of GPU work is
    // in flight as before, so the command buffer, sync objects and render targets stay
    // single-copy.
    g.frameSlot = (g.frameSlot + 1u) % VulkanState::kFramesInFlight;
    g.vbuf       = g.vbufSlot[g.frameSlot];
    g.vbufMemory = g.vbufMemSlot[g.frameSlot];
    g.vbufMapped = g.vbufMappedSlot[g.frameSlot];
    g.vbufLive   = g.vbufLiveSlot[g.frameSlot].data();
    g.spriteVbuf       = g.spriteVbufSlot[g.frameSlot];
    g.spriteVbufMemory = g.spriteVbufMemSlot[g.frameSlot];
    g.spriteMapped     = g.spriteMappedSlot[g.frameSlot];
    g.lightBuf    = g.lightBufSlot[g.frameSlot];
    g.lightMem    = g.lightMemSlot[g.frameSlot];
    g.lightMapped = g.lightMappedSlot[g.frameSlot];
    PointHostSlots();

    // Whether this frame draws the path-traced view (vs the raster/Solid path). Computed
    // before the fence so the CPU build can run ahead in steady-state raster. Same gate
    // as the record path below (INV-10: the raster path stays byte-for-byte unaffected).
    const bool rtActive = rb_rtdebug && RtSceneReady();

    // A render-mode toggle (~ key) means the previous frame's GPU used resources this
    // frame's mode treats as single-copy (the RT structures, or the raster targets).
    // Drain once so nothing aliases across the transition; build-ahead resumes on the
    // next same-mode frame.
    const bool modeChanged = (rtActive != g.lastRtActive);
    if (modeChanged)
        Check(vkDeviceWaitIdle(g.device), "vkDeviceWaitIdle(present)");
    g.lastRtActive = rtActive;

    // DOOM-0277: the traced view is paced unless the row is off or a -timedemo is
    // timing the renderer. Pacing needs a FIFO swapchain, so a change of wish (the `~`
    // key, the row, a level ending) rebuilds it on the next frame.
    static const bool timedemo = M_CheckParm("-timedemo") != 0;
    g.paceWanted = rtActive && rt_pace && !timedemo;
    if (g.paceWanted != g.swapPaced)
        g.needRecreate = true;

    // Build-ahead: run the CPU build now, overlapping the previous frame's GPU. Everything
    // it writes has a copy per slot (DOOM-0197 the vertices, DOOM-0812 the traced view's
    // sprites and emitters); a rebuild of anything that has one copy waits for the device.
    // The raster branch leaves g.sprWorldBuf, g.emitBuf and g.emitSecBuf unwritten
    // (DOOM-0569, DOOM-0769), and no raster pass reads them.
    // A just-toggled frame builds after the fence, as before.
    const bool buildAhead = !modeChanged;
    if (buildAhead)
    {
        if (rtActive)
            BuildFrameReheight(cprof, true);
        BuildFrameInputs(rtActive, cprof, !rtActive);
    }

    const double tFence0 = cprof ? CpuNowMs() : 0.0;
    Check(vkWaitForFences(g.device, 1, &g.inFlight, VK_TRUE, UINT64_MAX), "vkWaitForFences(inFlight)");
    // DOOM-0277: a paced frame learns when the last one reached the screen before its
    // own CPU work, so the time read is the screen's. Counted in the fence wait below.
    if (g.swapPaced && g.paceWanted)
        PaceWaitShown();
    SvgfDumpCollect();   // DOOM-0712: -svgfdump writes the frame that just finished
    // The CPU blocks here until the PREVIOUS frame's GPU work signals the fence. With
    // DOOM-0074 build-ahead the steady-state build already ran above (overlapping
    // that GPU work), so this residual wait shrinks toward max(0, GPU - build): a large
    // value still means the GPU is the long pole, ~0 means the CPU build outran it.
    if (cprof)
    {
        const double fenceMs = CpuNowMs() - tFence0;
        g.cpuMs[0] += fenceMs;
        RL_FenceWait(fenceMs);
    }

    // DOOM-0090: the previous frame's per-pass GPU times. The fence wait above means
    // that frame is complete, so this never stalls.
    ReadGpuTimers();
    RunRtVerifyGate();

    ArmShotVerify(rtActive);   // DOOM-0202: is this frame the -shotverify capture?

    uint32_t idx = 0;
    const double tAcquire0 = cprof ? CpuNowMs() : 0.0;
    VkResult acq = vkAcquireNextImageKHR(g.device, g.swapchain, UINT64_MAX,
                                         g.imageAvailable, VK_NULL_HANDLE, &idx);
    if (cprof) RL_PresentWait(CpuNowMs() - tAcquire0);
    if (acq == VK_ERROR_OUT_OF_DATE_KHR)
    {
        g.needRecreate = true;
        return;
    }
    if (acq != VK_SUCCESS && acq != VK_SUBOPTIMAL_KHR)
        Fail("vkAcquireNextImageKHR", acq);

    Check(vkResetFences(g.device, 1, &g.inFlight), "vkResetFences(inFlight)");
    Check(vkResetCommandBuffer(g.cmd, 0), "vkResetCommandBuffer");

    // DOOM-0074: on a just-toggled frame the build was NOT run ahead; run it now — after
    // the fence, so the previous frame's GPU has finished reading everything.
    if (!buildAhead)
        BuildFrameInputs(rtActive, cprof, true);

    // DOOM-0131: the moving-sector world-BLAS refit (build step 5) is recorded into the
    // frame command buffer inside RecordRtTrace (ahead of the TLAS rebuild). blasDirty
    // stays latched until the first traced frame, so an off-screen move under raster is
    // still caught.

    // Copy this frame's 2D overlay (screens[0]) into the mapped staging buffer. Kept
    // after the fence (not in the build-ahead block) so the previous frame's copy has
    // finished — the single-copy staging buffer needs no double-buffering.
    // DOOM-0094: the 2D overlay (HUD/menu/messages/FPS, all composited from screens[0])
    // now draws in BOTH the raster and the path-traced present paths.
    bool drawOverlay = g.overlayReady && g.overlaySrc;
    if (drawOverlay)
        std::memcpy(g.overlayMapped, g.overlaySrc,
                    (size_t)g.overlayW * g.overlayH);

    // DOOM-0170 CPU profiler: start of command recording. The build total (g.cpuMs[1])
    // is set inside BuildFrameInputs, whether it ran before or after the fence.
    const double tRecord0 = cprof ? CpuNowMs() : 0.0;

    VkCommandBufferBeginInfo bi = {};
    bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    Check(vkBeginCommandBuffer(g.cmd, &bi), "vkBeginCommandBuffer");

    // DOOM-0379: a melt's first frame keeps the old world before the new one records.
    if (g.wipeWanted)
    {
        g.wipeWanted = false;
        g.wipeHave   = RecordWipeCapture();
    }
    if (WipeDrawing())
        RecordWipeColumns();

    // RT debug frame: trace + blit, then skip the raster render pass entirely
    // (RecordRtTrace owns the swapchain layout transition to PRESENT_SRC).
    if (rtActive)
    {
        RecordRtTrace(idx);
        // DOOM-0094: draw the weapon + the 2D overlay over the traced world.
        RecordRtOverlay(idx, drawOverlay);
    }
    else
        RecordRasterFrame(idx, drawOverlay);

    RecordGamma(idx);
    // The frame's last stamp follows the overlay and gamma, so the last profiler bucket
    // and the Dynamic render scale's GPU span (DrsStep) count them (DOOM-0504).
    if (g.gpuTimersInUse)
        vkCmdWriteTimestamp(g.cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, g.gpuTimerPool,
                            g.profRasterFrame ? (uint32_t)TS_HUD_END : (uint32_t)TS_BLIT_END);

#ifdef DOOM_DEV
    const bool devShotThisFrame = RecordDevShot(idx);   // DOOM-0294
#endif

    Check(vkEndCommandBuffer(g.cmd), "vkEndCommandBuffer");

    // DOOM-0170 CPU profiler: end of command recording, start of submit + present.
    const double tSubmit0 = cprof ? CpuNowMs() : 0.0;
    if (cprof) g.cpuMs[2] += tSubmit0 - tRecord0;

    // The RT path's first swapchain write is the blit (TRANSFER), unless it draws straight to
    // the swapchain (rtDirect); that and the raster path start at the colour attachment. Wait
    // the acquire semaphore at the matching stage so the image isn't written before it's
    // acquired.
    VkPipelineStageFlags waitStage = rtActive && !g.rtDirect
        ? VK_PIPELINE_STAGE_TRANSFER_BIT
        : VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    VkSubmitInfo si = {};
    si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    si.waitSemaphoreCount = 1;
    si.pWaitSemaphores = &g.imageAvailable;
    si.pWaitDstStageMask = &waitStage;
    si.commandBufferCount = 1;
    si.pCommandBuffers = &g.cmd;
    si.signalSemaphoreCount = 1;
    si.pSignalSemaphores = &g.renderFinished[idx];   // per-image (see struct note)
    Check(vkQueueSubmit(g.queue, 1, &si, g.inFlight), "vkQueueSubmit");

    // DOOM-0277: a paced frame waits here, after its GPU work is on its way, for the
    // moment frame_pace.h names. Counted as present wait, not as submit work.
    const bool paced = g.swapPaced && g.paceWanted;
    const double paceMs = paced ? PaceBeforePresent() : 0.0;

    VkPresentInfoKHR pi = {};
    pi.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
    pi.waitSemaphoreCount = 1;
    pi.pWaitSemaphores = &g.renderFinished[idx];
    pi.swapchainCount = 1;
    pi.pSwapchains = &g.swapchain;
    pi.pImageIndices = &idx;
    const uint64_t nextId = g.presentId + 1;
    VkPresentIdKHR pid = {};
    if (paced && g.presentWait)
    {
        pid.sType = VK_STRUCTURE_TYPE_PRESENT_ID_KHR;
        pid.swapchainCount = 1;
        pid.pPresentIds = &nextId;
        pi.pNext = &pid;
    }
    const double tQueue0 = cprof ? CpuNowMs() : 0.0;
    VkResult pr = vkQueuePresentKHR(g.queue, &pi);
    const double queueMs = cprof ? CpuNowMs() - tQueue0 + paceMs : 0.0;
    if (pi.pNext && (pr == VK_SUCCESS || pr == VK_SUBOPTIMAL_KHR))
    {
        g.presentId = nextId;
        g.presentIdFrame = RL_CurrentFrame();
    }
    if (cprof) RL_PresentWait(queueMs);
    if (pr == VK_ERROR_OUT_OF_DATE_KHR || pr == VK_SUBOPTIMAL_KHR)
        g.needRecreate = true;
    else if (pr != VK_SUCCESS)
        Fail("vkQueuePresentKHR", pr);

#ifdef DOOM_DEV
    if (devShotThisFrame && g.devShotBuf)
        WriteDevShot();   // DOOM-0294; the game keeps running
#endif

    // DOOM-0202: -shotverify write / -shotcompare gate; exits.
    if (g.shotCapture && g.shotBuf)
        FinishShotVerify();

    // DOOM-0170 perf: close the CPU-side segments and print once a second. cpuMs =
    // fenceWait / build / record / submit / present-total. The gap between the FPS
    // counter's frame time and present-total is the rest of the engine (game tick +
    // the software 2D overlay drawn into screens[0] each frame). fenceWait is the key
    // read: high => GPU-bound (2-frames-in-flight helps), ~0 => CPU-bound.
    if (cprof)
    {
        const double tEnd = CpuNowMs();
        g.cpuMs[3] += tEnd - tSubmit0;        // submit + present call
        g.cpuMs[4] += tEnd - tPresent0;       // whole present (incl. fence wait idle)
        g.cpuFrames++;
        // DOOM-0502: the present call's own wait is frame/present_wait, not submit work.
        RL_CpuPass("build", g.cpuMs[1] - buildMs0);
        RL_CpuPass("record", tSubmit0 - tRecord0);
        RL_CpuPass("submit", tEnd - tSubmit0 - queueMs);
    }
    ReportCpuProfile();
}

// DOOM-0622: what the Render Scale row shows -- the output's size, and the size the
// world is drawn at this frame, which moves under Dynamic.
extern "C" void RB_Vulkan_RenderSize(int* outW, int* outH, int* drawW, int* drawH)
{
    *outW = (int)g.extent.width;
    *outH = (int)g.extent.height;
    if (TaauActive())
        RsTaauRenderSize(*outW, *outH, RenderScalePct(), drawW, drawH);
    else if (g.lastRtActive)    // DOOM-0844: no upscaler, so traced at the full size
    {
        *drawW = *outW;
        *drawH = *outH;
    }
    else
        RsRenderSize(*outW, *outH, RenderScalePct(), drawW, drawH);
}

extern "C" void RB_Vulkan_LedgerFacts(rl_facts_t* f)
{
    static char device[VK_MAX_PHYSICAL_DEVICE_NAME_SIZE];
    static char driver[VK_MAX_DRIVER_NAME_SIZE + VK_MAX_DRIVER_INFO_SIZE + 2];
    VkPhysicalDeviceDriverProperties dp = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES };
    VkPhysicalDeviceProperties2 p2 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2 };
    p2.pNext = &dp;
    vkGetPhysicalDeviceProperties2(g.phys, &p2);
    snprintf(device, sizeof device, "%s", p2.properties.deviceName);
    snprintf(driver, sizeof driver, "%s %s", dp.driverName, dp.driverInfo);

    f->device = device;
    f->renderer = device;
    f->driver = driver;
    f->api = "vulkan-1.2";
    f->width = (int)g.extent.width;
    f->height = (int)g.extent.height;
    // A ledger run is never Dynamic (DrsOn), so the row's fixed size is the run's.
    f->render_scale_pct = RsClampPct(rb_renderscale);
    f->vsync = g.presentVsync;
    f->pipelined = 1;       // the CPU build overlaps the previous frame's GPU work (DOOM-0074)
    f->frames_in_flight = (int)VulkanState::kFramesInFlight;
    f->ray_tracing = g.lastRtActive;
    f->gpu_tick_ns = g.timestampPeriod;
    // FLED-0132: only the paced traced view waits on each frame reaching the screen.
    // It runs FIFO, where present wait misses no frame; anything else has no source.
    f->shown_clock = (g.swapPaced && g.paceWanted && g.presentWait) ? "present_wait" : "none";
    f->present_mode = g.presentVsync ? "fifo" : "mailbox";
    f->refresh_hz = g.refreshHz;
}

// RB_Vulkan_Shutdown's groups. Shutdown has already drained the device, if one was
// made. Most handles are left stale: Shutdown resets the whole state at its end.

// Path-tracer compute resources (DOOM-0009 build step 2c). RT-only.
static void DestroyRtResources()
{
    DestroyRtTargets();
    // DOOM-0129: free every per-mode megakernel variant + the shared module.
    for (uint32_t m = 0; m < std::size(g.rtPipeline); m++)
        if (g.rtPipeline[m]) vkDestroyPipeline(g.device, g.rtPipeline[m], nullptr);
    if (g.rtModule)     vkDestroyShaderModule(g.device, g.rtModule, nullptr);
    if (g.rtPipeLayout) vkDestroyPipelineLayout(g.device, g.rtPipeLayout, nullptr);
    if (g.rtDsPool)     vkDestroyDescriptorPool(g.device, g.rtDsPool, nullptr);
    if (g.rtDsLayout)   vkDestroyDescriptorSetLayout(g.device, g.rtDsLayout, nullptr);
    // DOOM-0011 L1d seep field + its transform UBO.
    if (g.fogNoiseView)   vkDestroyImageView(g.device, g.fogNoiseView, nullptr);
    if (g.fogNoiseImage)  vkDestroyImage(g.device, g.fogNoiseImage, nullptr);
    if (g.fogNoiseMemory) vkFreeMemory(g.device, g.fogNoiseMemory, nullptr);
    if (g.seepView)     vkDestroyImageView(g.device, g.seepView, nullptr);
    if (g.seepImage)    vkDestroyImage(g.device, g.seepImage, nullptr);
    if (g.seepMemory)   vkFreeMemory(g.device, g.seepMemory, nullptr);
    if (g.skyVisView)   vkDestroyImageView(g.device, g.skyVisView, nullptr);   // DOOM-0651
    if (g.skyVisImage)  vkDestroyImage(g.device, g.skyVisImage, nullptr);
    if (g.skyVisMemory) vkFreeMemory(g.device, g.skyVisMemory, nullptr);
    if (g.liquidAirView)   vkDestroyImageView(g.device, g.liquidAirView, nullptr);   // DOOM-0316
    if (g.liquidAirImage)  vkDestroyImage(g.device, g.liquidAirImage, nullptr);
    if (g.liquidAirMemory) vkFreeMemory(g.device, g.liquidAirMemory, nullptr);
    if (g.seepUbo)      vkDestroyBuffer(g.device, g.seepUbo, nullptr);
    if (g.seepUboMem)   vkFreeMemory(g.device, g.seepUboMem, nullptr);
    if (g.neeBuf)       vkDestroyBuffer(g.device, g.neeBuf, nullptr);   // DOOM-0653
    if (g.neeMem)       vkFreeMemory(g.device, g.neeMem, nullptr);
    if (g.seepStaging)    vkDestroyBuffer(g.device, g.seepStaging, nullptr);   // DOOM-0281
    if (g.seepStagingMem) vkFreeMemory(g.device, g.seepStagingMem, nullptr);
    // DOOM-0011 L3: the per-cell torch list. Persistently mapped, so it unmaps here
    // beside the buffer rather than at the end of each bake.
    if (g.fogLightMapped) vkUnmapMemory(g.device, g.fogLightMem);
    if (g.fogLightBuf)    vkDestroyBuffer(g.device, g.fogLightBuf, nullptr);
    if (g.fogLightMem)    vkFreeMemory(g.device, g.fogLightMem, nullptr);
    // DOOM-0289: the retained CPU-side field, which owns the per-cell geometry cache
    // the clearance-only rebuild marches over. It has no GPU lifetime of its own, so
    // it goes here beside the image it feeds.
    RB_FreeSeepField(g.seepField);
    g.seepField = nullptr;
    CancelFogLightBake();                // DOOM-0359: a sliced bake read that field
    // INV-6 verify accumulator + readback (step 4d).
    if (g.rtAccumView)  vkDestroyImageView(g.device, g.rtAccumView, nullptr);
    if (g.rtAccum)      vkDestroyImage(g.device, g.rtAccum, nullptr);
    if (g.rtAccumMem)   vkFreeMemory(g.device, g.rtAccumMem, nullptr);
    if (g.rtReadback)   vkDestroyBuffer(g.device, g.rtReadback, nullptr);
    if (g.rtReadbackMem) vkFreeMemory(g.device, g.rtReadbackMem, nullptr);
    if (g.shotBuf)      vkDestroyBuffer(g.device, g.shotBuf, nullptr);   // DOOM-0202
    if (g.shotBufMem)   vkFreeMemory(g.device, g.shotBufMem, nullptr);
    // GI bake pipeline (step 4b-ii).
    if (g.bakePipeline)   vkDestroyPipeline(g.device, g.bakePipeline, nullptr);
    if (g.bakePipeLayout) vkDestroyPipelineLayout(g.device, g.bakePipeLayout, nullptr);
    if (g.bakeDsPool)     vkDestroyDescriptorPool(g.device, g.bakeDsPool, nullptr);
    if (g.bakeDsLayout)   vkDestroyDescriptorSetLayout(g.device, g.bakeDsLayout, nullptr);
    // SVGF denoiser pipelines (step 6); its images are freed by DestroyRtTargets.
    if (g.svgfTemporal)   vkDestroyPipeline(g.device, g.svgfTemporal, nullptr);
    if (g.svgfAtrous)     vkDestroyPipeline(g.device, g.svgfAtrous, nullptr);
    if (g.svgfAtrousTile) vkDestroyPipeline(g.device, g.svgfAtrousTile, nullptr);
    if (g.svgfComposite)  vkDestroyPipeline(g.device, g.svgfComposite, nullptr);
    // DOOM-0345 R1 — the BLOOM_SPLIT composite variant and the pass it feeds. The two
    // extra descriptor SETS ride svgfDsPool / rtTonemapDsPool below; the images
    // (rtHdrImage) ride DestroyRtTargets.
    if (g.svgfCompositeSplit) vkDestroyPipeline(g.device, g.svgfCompositeSplit, nullptr);
    if (g.bloomExtractRtPipeline)   vkDestroyPipeline(g.device, g.bloomExtractRtPipeline, nullptr);
    if (g.bloomExtractRtPipeLayout) vkDestroyPipelineLayout(g.device, g.bloomExtractRtPipeLayout, nullptr);
    if (g.bloomExtractRtDsPool)     vkDestroyDescriptorPool(g.device, g.bloomExtractRtDsPool, nullptr);
    if (g.bloomExtractRtDsLayout)   vkDestroyDescriptorSetLayout(g.device, g.bloomExtractRtDsLayout, nullptr);
    if (g.rtTonemapPipeline)   vkDestroyPipeline(g.device, g.rtTonemapPipeline, nullptr);
    if (g.rtTonemapPipeLayout) vkDestroyPipelineLayout(g.device, g.rtTonemapPipeLayout, nullptr);
    if (g.rtTonemapDsPool)     vkDestroyDescriptorPool(g.device, g.rtTonemapDsPool, nullptr);
    if (g.rtTonemapDsLayout)   vkDestroyDescriptorSetLayout(g.device, g.rtTonemapDsLayout, nullptr);
    if (g.svgfPipeLayout) vkDestroyPipelineLayout(g.device, g.svgfPipeLayout, nullptr);
    if (g.labelPipeline)   vkDestroyPipeline(g.device, g.labelPipeline, nullptr);
    if (g.labelPipeLayout) vkDestroyPipelineLayout(g.device, g.labelPipeLayout, nullptr);
    if (g.svgfDsPool)     vkDestroyDescriptorPool(g.device, g.svgfDsPool, nullptr);
    if (g.svgfDsLayout)   vkDestroyDescriptorSetLayout(g.device, g.svgfDsLayout, nullptr);
    // Temporal upscaler (step 6-d); its images are freed by DestroyRtTargets.
    if (g.taauPipeline)   vkDestroyPipeline(g.device, g.taauPipeline, nullptr);
    if (g.rcasPipeline)   vkDestroyPipeline(g.device, g.rcasPipeline, nullptr);
    if (g.taauPipeLayout) vkDestroyPipelineLayout(g.device, g.taauPipeLayout, nullptr);
    if (g.taauDsPool)     vkDestroyDescriptorPool(g.device, g.taauDsPool, nullptr);
    if (g.taauDsLayout)   vkDestroyDescriptorSetLayout(g.device, g.taauDsLayout, nullptr);
    // Direct-lighting buffers (step 3b): per-level emitter list + WAD-global Le table.
    DestroyHostSlots(g.emitSlot);
    DestroyHostSlots(g.emitSecSlot);
    if (g.matEmisBuf)   vkDestroyBuffer(g.device, g.matEmisBuf, nullptr);
    if (g.matEmisMem)   vkFreeMemory(g.device, g.matEmisMem, nullptr);
    // GI bake probes, the per-triangle subsector map (step 4), the DOOM-0119 REJECT-cull
    // buffers and the DOOM-0170 L1b point-light slots: the set BuildProbes rebuilds.
    DestroyProbeBuffers();
}

// Materials, palette and the main descriptor set.
static void DestroyMaterialResources()
{
    if (g.dsPool)      vkDestroyDescriptorPool(g.device, g.dsPool, nullptr);
    if (g.dsLayout)    vkDestroyDescriptorSetLayout(g.device, g.dsLayout, nullptr);
    if (g.texSampler)  vkDestroySampler(g.device, g.texSampler, nullptr);
    if (g.compositeSampler) vkDestroySampler(g.device, g.compositeSampler, nullptr);
    if (g.hdSampler)   vkDestroySampler(g.device, g.hdSampler, nullptr);   // DOOM-0042
    if (g.hdAnisoSampler) vkDestroySampler(g.device, g.hdAnisoSampler, nullptr);   // DOOM-0600
    FreeHdMaterials();                                                     // DOOM-0042: pool/images/SSBO
    if (g.hdSetLayout) vkDestroyDescriptorSetLayout(g.device, g.hdSetLayout, nullptr);
    for (VkImageView v : g.surfViews)  if (v) vkDestroyImageView(g.device, v, nullptr);
    for (VkImage    im : g.surfImages) if (im) vkDestroyImage(g.device, im, nullptr);
    if (g.surfMemory) vkFreeMemory(g.device, g.surfMemory, nullptr);
    for (VkImageView v : g.matViews)  if (v) vkDestroyImageView(g.device, v, nullptr);
    for (VkImage    im : g.matImages) if (im) vkDestroyImage(g.device, im, nullptr);
    if (g.matMemory)   vkFreeMemory(g.device, g.matMemory, nullptr);
    if (g.palView)     vkDestroyImageView(g.device, g.palView, nullptr);
    if (g.palImage)    vkDestroyImage(g.device, g.palImage, nullptr);
    if (g.palMemory)   vkFreeMemory(g.device, g.palMemory, nullptr);
}

// The menu's text, cursor and logo, and the weapon wheel's pictures.
static void DestroyMenuTextResources()
{
    // DOOM-0206 (L1b) menu-text resources. Descriptor set rides its pool.
    if (g.textPipeline)       vkDestroyPipeline(g.device, g.textPipeline, nullptr);
    if (g.textPipelineLayout) vkDestroyPipelineLayout(g.device, g.textPipelineLayout, nullptr);
    if (g.textDsPool)         vkDestroyDescriptorPool(g.device, g.textDsPool, nullptr);
    if (g.textDsLayout)       vkDestroyDescriptorSetLayout(g.device, g.textDsLayout, nullptr);
    if (g.textSampler)        vkDestroySampler(g.device, g.textSampler, nullptr);
    if (g.textAtlasView)      vkDestroyImageView(g.device, g.textAtlasView, nullptr);
    if (g.textAtlas)          vkDestroyImage(g.device, g.textAtlas, nullptr);
    if (g.textAtlasMemory)    vkFreeMemory(g.device, g.textAtlasMemory, nullptr);
    if (g.textVbufMapped)     vkUnmapMemory(g.device, g.textVbufMemory);
    if (g.textVbuf)           vkDestroyBuffer(g.device, g.textVbuf, nullptr);
    if (g.textVbufMemory)     vkFreeMemory(g.device, g.textVbufMemory, nullptr);
    // DOOM-0206 v2 crisp-cursor resources (reuse the text layout/sampler, freed above/below).
    // The descriptor set rides its own pool.
    if (g.cursorPipeline)     vkDestroyPipeline(g.device, g.cursorPipeline, nullptr);
    if (g.cursorDsPool)       vkDestroyDescriptorPool(g.device, g.cursorDsPool, nullptr);
    if (g.cursorView)         vkDestroyImageView(g.device, g.cursorView, nullptr);
    if (g.cursorImage)        vkDestroyImage(g.device, g.cursorImage, nullptr);
    if (g.cursorMemory)       vkFreeMemory(g.device, g.cursorMemory, nullptr);
    // DOOM-0206 logo sprite (no pipeline of its own — reuses cursorPipeline).
    if (g.logoDsPool)         vkDestroyDescriptorPool(g.device, g.logoDsPool, nullptr);
    if (g.logoView)           vkDestroyImageView(g.device, g.logoView, nullptr);
    if (g.logoImage)          vkDestroyImage(g.device, g.logoImage, nullptr);
    if (g.logoMemory)         vkFreeMemory(g.device, g.logoMemory, nullptr);
    // DOOM-0804 weapon pictures, as the logo.
    if (g.wheelDsPool)        vkDestroyDescriptorPool(g.device, g.wheelDsPool, nullptr);
    if (g.wheelView)          vkDestroyImageView(g.device, g.wheelView, nullptr);
    if (g.wheelImage)         vkDestroyImage(g.device, g.wheelImage, nullptr);
    if (g.wheelMemory)        vkFreeMemory(g.device, g.wheelMemory, nullptr);
}

// The pipelines, render passes and fixed-size targets of the raster view and of the passes
// drawn over either view. The window-sized targets go in DestroyFramebufferResources.
static void DestroyViewPasses()
{
    if (g.pipeline)       vkDestroyPipeline(g.device, g.pipeline, nullptr);
    if (g.noSpecPipeline)   vkDestroyPipeline(g.device, g.noSpecPipeline, nullptr);
    if (g.hdNoSpecPipeline) vkDestroyPipeline(g.device, g.hdNoSpecPipeline, nullptr);
    if (g.hdPipeline)     vkDestroyPipeline(g.device, g.hdPipeline, nullptr);
    for (auto& bySpec : g.solidPipeline)
        for (VkPipeline p : bySpec)
            if (p) vkDestroyPipeline(g.device, p, nullptr);
    if (g.spectrePipeline) vkDestroyPipeline(g.device, g.spectrePipeline, nullptr);
    if (g.rtWeaponPipeline) vkDestroyPipeline(g.device, g.rtWeaponPipeline, nullptr);
    if (g.wirePipeline)   vkDestroyPipeline(g.device, g.wirePipeline, nullptr);
    if (g.blobPipeline)   vkDestroyPipeline(g.device, g.blobPipeline, nullptr);
    if (g.skyPipeline)    vkDestroyPipeline(g.device, g.skyPipeline, nullptr);
    if (g.overlayPipeline) vkDestroyPipeline(g.device, g.overlayPipeline, nullptr);
    if (g.tintPipeline)   vkDestroyPipeline(g.device, g.tintPipeline, nullptr);
    if (g.tintPipeLayout) vkDestroyPipelineLayout(g.device, g.tintPipeLayout, nullptr);
    if (g.sharpenPipeline)   vkDestroyPipeline(g.device, g.sharpenPipeline, nullptr);
    if (g.sharpenPipeLayout) vkDestroyPipelineLayout(g.device, g.sharpenPipeLayout, nullptr);
    if (g.sharpenDsPool)     vkDestroyDescriptorPool(g.device, g.sharpenDsPool, nullptr);
    if (g.sharpenDsLayout)   vkDestroyDescriptorSetLayout(g.device, g.sharpenDsLayout, nullptr);
    if (g.gammaPipeline)  vkDestroyPipeline(g.device, g.gammaPipeline, nullptr);
    if (g.gammaPipeLayout) vkDestroyPipelineLayout(g.device, g.gammaPipeLayout, nullptr);
    if (g.gammaDsPool)    vkDestroyDescriptorPool(g.device, g.gammaDsPool, nullptr);
    if (g.gammaDsLayout)  vkDestroyDescriptorSetLayout(g.device, g.gammaDsLayout, nullptr);
    if (g.gammaInPlacePipe)     vkDestroyPipeline(g.device, g.gammaInPlacePipe, nullptr);
    if (g.gammaInPlaceLayout)   vkDestroyPipelineLayout(g.device, g.gammaInPlaceLayout, nullptr);
    if (g.gammaInPlacePool)     vkDestroyDescriptorPool(g.device, g.gammaInPlacePool, nullptr);
    if (g.gammaInPlaceDsLayout) vkDestroyDescriptorSetLayout(g.device, g.gammaInPlaceDsLayout, nullptr);
    if (g.wipePipeline)   vkDestroyPipeline(g.device, g.wipePipeline, nullptr);
    if (g.wipePipeLayout) vkDestroyPipelineLayout(g.device, g.wipePipeLayout, nullptr);
    if (g.wipeDsPool)     vkDestroyDescriptorPool(g.device, g.wipeDsPool, nullptr);
    if (g.wipeDsLayout)   vkDestroyDescriptorSetLayout(g.device, g.wipeDsLayout, nullptr);
    if (g.wipeColBuf)     vkDestroyBuffer(g.device, g.wipeColBuf, nullptr);
    if (g.wipeColMem)     vkFreeMemory(g.device, g.wipeColMem, nullptr);
    if (g.pipelineLayout) vkDestroyPipelineLayout(g.device, g.pipelineLayout, nullptr);
    // DOOM-0170 L2a composite objects (size-independent; the scene image/fb are freed by
    // DestroyFramebufferResources).
    if (g.compositePipeline)   vkDestroyPipeline(g.device, g.compositePipeline, nullptr);
    if (g.compositePipeLayout) vkDestroyPipelineLayout(g.device, g.compositePipeLayout, nullptr);
    if (g.compositeDsPool)     vkDestroyDescriptorPool(g.device, g.compositeDsPool, nullptr);
    if (g.compositeDsLayout)   vkDestroyDescriptorSetLayout(g.device, g.compositeDsLayout, nullptr);
    // DOOM-0170 L2b — SSAO pipeline/pass/descriptors (aoImage + aoFb ride DestroySceneTarget).
    if (g.aoPipeline)    vkDestroyPipeline(g.device, g.aoPipeline, nullptr);
    if (g.aoPipeLayout)  vkDestroyPipelineLayout(g.device, g.aoPipeLayout, nullptr);
    if (g.ssaoDsPool)    vkDestroyDescriptorPool(g.device, g.ssaoDsPool, nullptr);
    if (g.ssaoDsLayout)  vkDestroyDescriptorSetLayout(g.device, g.ssaoDsLayout, nullptr);
    if (g.aoPass)        vkDestroyRenderPass(g.device, g.aoPass, nullptr);
    // DOOM-0331 L2 — the bright pass's pipeline/set (the bloom IMAGES ride DestroySceneTarget).
    if (g.bloomExtractRasterPipeline) vkDestroyPipeline(g.device, g.bloomExtractRasterPipeline, nullptr);
    if (g.bloomExtractPipeLayout)     vkDestroyPipelineLayout(g.device, g.bloomExtractPipeLayout, nullptr);
    if (g.bloomExtractDsPool)         vkDestroyDescriptorPool(g.device, g.bloomExtractDsPool, nullptr);
    if (g.bloomExtractDsLayout)       vkDestroyDescriptorSetLayout(g.device, g.bloomExtractDsLayout, nullptr);
    // DOOM-0331 L3 — the blur's pipeline/sets, same size-independent lifetime.
    if (g.bloomBlurPipeline)   vkDestroyPipeline(g.device, g.bloomBlurPipeline, nullptr);
    if (g.bloomBlurPipeLayout) vkDestroyPipelineLayout(g.device, g.bloomBlurPipeLayout, nullptr);
    if (g.bloomBlurDsPool)     vkDestroyDescriptorPool(g.device, g.bloomBlurDsPool, nullptr);
    if (g.bloomBlurDsLayout)   vkDestroyDescriptorSetLayout(g.device, g.bloomBlurDsLayout, nullptr);
    // DOOM-0170 L2c flashlight shadow map (size-independent; built once in CreateShadowResources).
    if (g.shadowPipeline)   vkDestroyPipeline(g.device, g.shadowPipeline, nullptr);
    if (g.shadowSolidPipeline) vkDestroyPipeline(g.device, g.shadowSolidPipeline, nullptr);
    if (g.preDepthPipeline) vkDestroyPipeline(g.device, g.preDepthPipeline, nullptr);
    if (g.shadowPipeLayout) vkDestroyPipelineLayout(g.device, g.shadowPipeLayout, nullptr);
    if (g.shadowDsPool)     vkDestroyDescriptorPool(g.device, g.shadowDsPool, nullptr);
    if (g.shadowDsLayout)   vkDestroyDescriptorSetLayout(g.device, g.shadowDsLayout, nullptr);
    if (g.shadowFb)         vkDestroyFramebuffer(g.device, g.shadowFb, nullptr);
    if (g.shadowPass)       vkDestroyRenderPass(g.device, g.shadowPass, nullptr);
    if (g.shadowSampler)    vkDestroySampler(g.device, g.shadowSampler, nullptr);
    if (g.shadowView)       vkDestroyImageView(g.device, g.shadowView, nullptr);
    if (g.shadowImage)      vkDestroyImage(g.device, g.shadowImage, nullptr);
    if (g.shadowMemory)     vkFreeMemory(g.device, g.shadowMemory, nullptr);
    if (g.sceneUbo)        vkDestroyBuffer(g.device, g.sceneUbo, nullptr);
    if (g.sceneUboMemory)  vkFreeMemory(g.device, g.sceneUboMemory, nullptr);
    if (g.scenePass)      vkDestroyRenderPass(g.device, g.scenePass, nullptr);
    if (g.rtOverlayPass)  vkDestroyRenderPass(g.device, g.rtOverlayPass, nullptr);
    if (g.wipePass)       vkDestroyRenderPass(g.device, g.wipePass, nullptr);
    if (g.renderPass)     vkDestroyRenderPass(g.device, g.renderPass, nullptr);
}

extern "C" void RB_Vulkan_Shutdown(void)
{
    if (g.levelMesh)
    {
        RB_FreeMesh(g.levelMesh);
        g.levelMesh = nullptr;
    }

    if (!g.instance)
        return;
    if (g.device)
        // Unchecked on purpose (DOOM-0412): I_Error runs I_ShutdownGraphics, which reaches
        // here, so a Check() failing on a lost device would re-enter I_Error forever.
        vkDeviceWaitIdle(g.device);
    if (g.device) SvgfDumpFree();   // the -svgfdump readback buffer

#ifdef DOOM_DEV
    // DOOM-0294 dev screenshot readback. Outside DestroyRtResources (DOOM-0390):
    // it is created in Present whatever the GPU, so a DEV build on a non-RT GPU leaked
    // it past vkDestroyDevice.
    if (g.devShotBuf)    vkDestroyBuffer(g.device, g.devShotBuf, nullptr);
    if (g.devShotBufMem) vkFreeMemory(g.device, g.devShotBufMem, nullptr);
#endif

    if (g.rtEnabled)        DestroyAccelerationStructures();
    if (g.rtEnabled)        DestroyRtResources();
    // DOOM-0074: free every in-flight slot of the double-buffered vertex/sprite buffers.
    for (uint32_t s = 0; s < VulkanState::kFramesInFlight; s++)
    {
        if (g.vbufMappedSlot[s])    vkUnmapMemory(g.device, g.vbufMemSlot[s]);
        if (g.vbufSlot[s])          vkDestroyBuffer(g.device, g.vbufSlot[s], nullptr);
        if (g.vbufMemSlot[s])       vkFreeMemory(g.device, g.vbufMemSlot[s], nullptr);
        if (g.spriteVbufSlot[s])    vkDestroyBuffer(g.device, g.spriteVbufSlot[s], nullptr);
        if (g.spriteVbufMemSlot[s]) vkFreeMemory(g.device, g.spriteVbufMemSlot[s], nullptr);
    }
    // DOOM-0177: the level's sky backdrop mesh (DOOM-0141). BuildLevel frees it on a
    // rebuild, but nothing else did, so a tier switch leaked it past vkDestroyDevice.
    if (g.skyMeshBuf)   vkDestroyBuffer(g.device, g.skyMeshBuf, nullptr);
    if (g.skyMeshMem)   vkFreeMemory(g.device, g.skyMeshMem, nullptr);

    DestroyMaterialResources();

    // 2D HUD/menu overlay resources.
    if (g.overlayView)       vkDestroyImageView(g.device, g.overlayView, nullptr);
    if (g.overlayImage)      vkDestroyImage(g.device, g.overlayImage, nullptr);
    if (g.overlayMemory)     vkFreeMemory(g.device, g.overlayMemory, nullptr);
    if (g.overlayStaging)    vkDestroyBuffer(g.device, g.overlayStaging, nullptr);
    if (g.overlayStagingMem) vkFreeMemory(g.device, g.overlayStagingMem, nullptr);

    DestroyMenuTextResources();
    mt_reset();   // DOOM-0211: the menu queue's font, flags and display size describe a live presenter

    DestroyFramebufferResources();   // framebuffers, depth, swapchain image views
    DestroyViewPasses();
    if (g.inFlight)       vkDestroyFence(g.device, g.inFlight, nullptr);
    if (g.gpuTimerPool)   vkDestroyQueryPool(g.device, g.gpuTimerPool, nullptr);   // DOOM-0090
    for (VkSemaphore s : g.renderFinished)
        vkDestroySemaphore(g.device, s, nullptr);
    g.renderFinished.clear();
    if (g.imageAvailable) vkDestroySemaphore(g.device, g.imageAvailable, nullptr);
    if (g.cmdPool)        vkDestroyCommandPool(g.device, g.cmdPool, nullptr);
    if (g.swapchain)      vkDestroySwapchainKHR(g.device, g.swapchain, nullptr);
    if (g.device)         vkDestroyDevice(g.device, nullptr);
    if (g.surface)        vkDestroySurfaceKHR(g.instance, g.surface, nullptr);
    if (g.debug)
    {
        auto destroy = (PFN_vkDestroyDebugUtilsMessengerEXT)vkGetInstanceProcAddr(
            g.instance, "vkDestroyDebugUtilsMessengerEXT");
        if (destroy)
            destroy(g.instance, g.debug, nullptr);
    }
    vkDestroyInstance(g.instance, nullptr);

    g = VulkanState{};
}
