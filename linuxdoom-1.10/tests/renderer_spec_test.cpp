// renderer_spec_test.cpp -- DOOM-0241: rules of the shipped renderer specs that run
// with no WAD and no GPU.
//
//   DOOM-0026 INV-1  the Classic back-end hands the frame to the software renderer and
//                    presents it, leaving screens[0] alone and calling no Vulkan. (The
//                    spec's image compare needs a WAD; this is the seam's half.)
//   DOOM-0026 INV-3  a config naming an unavailable or unknown back-end starts in the
//                    best available one at or below it.
//   DOOM-0181 INV-9  pathtrace.comp's push block and RtPushConstants lay out the same,
//                    member for member, and -rtverify's prefix holds the misc5 lanes.
//
// Build/run: `make test` (from linuxdoom-1.10/). No WAD, no GPU, no display.
#include "check_util.h"
#include "scrape_util.h"

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

extern "C" {
// single-TU: the engine source is built into the test on purpose, so it needs no link.
#include "../r_backend.c"
}

#ifndef DOOM_TESTS_ROOT
#error "DOOM_TESTS_ROOT must be defined (the Makefile passes it)"
#endif

// --- What r_backend.c calls or reads elsewhere. ---
static bool        g_rt, g_raster;     // what the machine offers
static std::string g_calls;            // the drawing and presenting calls made
extern "C" {
byte*         screens[5];
int           SCREENWIDTH = 320;
int           consoleplayer, gameepisode, gamemap, numsegs, skytexture;
GameMode_t    gamemode;
player_t      players[MAXPLAYERS];
int           myargc;
char**        myargv;
int           viewwidth, viewheight, viewwindowx, viewwindowy;
int           rb_renderscale, rb_rtdebug, rb_rtdebug_menu;

int  M_CheckParm (char*) { return 0; }
void NetUpdate (void) {}
void ST_Start (void) {}
void I_FinishUpdate (void) { g_calls += " finish"; }
void I_ReinitGraphicsForClassic (void) {}
void R_RenderPlayerView (player_t*) { g_calls += " software"; }
void R_MarkAutomapLines (player_t*) {}
int  wipe_MeltColumns (const int**) { return 0; }

int  RB_Vulkan_Available (int needRT) { return needRT ? g_rt : g_raster; }
int  RB_Vulkan_Init (void) { g_calls += " vkinit"; return 1; }
int  RB_Vulkan_HdArtFound (void) { return 0; }
int  RB_VulkanProbe (void) { return 0; }
void RB_Vulkan_BuildLevel (void) { g_calls += " vk"; }
void RB_Vulkan_Present (void) { g_calls += " vk"; }
void RB_Vulkan_RenderView (const rb_view_t*) { g_calls += " vk"; }
void RB_Vulkan_SetOverlay (const byte*, int, int) { g_calls += " vk"; }
void RB_Vulkan_SetResolution (int, int) {}
void RB_Vulkan_SetTint (const float*, const float*) { g_calls += " vk"; }
void RB_Vulkan_SetWipe (const int*, int, int) { g_calls += " vk"; }
void RB_Vulkan_Shutdown (void) {}
void RB_Vulkan_TierChanged (void) {}
void RB_Vulkan_WipeStart (void) { g_calls += " vk"; }
const byte* RB_PlayPal (void) { return NULL; }
}

namespace {

void checkClassicSeam()
{
    static byte frame[320 * SCREENHEIGHT];
    for (size_t i = 0; i < sizeof frame; i++) frame[i] = (byte)(i * 7);
    screens[0] = frame;
    g_rt = g_raster = true;
    rendermode = RB_CLASSIC;
    viewwidth = 320;
    viewheight = 100;
    RB_Init();
    g_calls.clear();
    RB_RenderPlayerView(&players[0]);
    RB_Present();
    check_eq_str(g_calls, " software finish", "Classic draws in software and presents");
    bool same = true;
    for (size_t i = 0; i < sizeof frame; i++) same = same && frame[i] == (byte)(i * 7);
    check(same, "Classic leaves screens[0] as the software renderer left it");
}

void checkUnavailableTier()
{
    static byte frame[320 * SCREENHEIGHT];
    screens[0] = frame;
    for (int rt = 0; rt < 2; rt++)
        for (int raster = 0; raster < 2; raster++)
            for (int want : { -1, (int)RB_CLASSIC, (int)RB_RT3D, (int)RB_RASTER3D,
                              (int)RB_NUMMODES, 99 })
            {
                g_rt = rt;
                g_raster = raster;
                rendermode = want;
                RB_Init();
                // Ultra falls to Solid, Solid to Classic; an unknown value is Classic.
                int got = RB_CLASSIC;
                if (want == RB_RT3D && rt)
                    got = RB_RT3D;
                else if ((want == RB_RT3D || want == RB_RASTER3D) && raster)
                    got = RB_RASTER3D;
                char what[120];
                std::snprintf(what, sizeof what, "renderer %d with rt %d raster %d starts as %d",
                              want, rt, raster, got);
                check_eq_int(rendermode, got, what);
            }
}

struct Member { std::string type, name; size_t at, size; };

// The members of the block opened after `opener`, placed as std430 and C both place
// these types: each on its own alignment. `end` gets the block's size before padding.
std::vector<Member> layout(const std::string& src, const char* opener, size_t* end)
{
    std::vector<Member> out;
    size_t at = 0;
    size_t p = src.find(opener);
    if (p != std::string::npos) p = src.find('{', p);
    std::string stmt;
    for (++p; p != std::string::npos + 1 && p < src.size() && src[p] != '}'; ++p)
    {
        if (src[p] != ';') { stmt += src[p]; continue; }
        char type[32] = "", name[48] = "";
        int count = 0;
        std::sscanf(stmt.c_str(), " %31s %47[A-Za-z0-9_][%d]", type, name, &count);
        const std::string t = type;
        size_t size = 0, align = 0;
        if (t == "vec4" || t == "uvec4")          size = align = 16;
        else if (t == "float" || t == "uint32_t") { align = 4; size = 4 * (count ? count : 1); }
        else if (t == "uint")                     size = align = 4;
        else                                      size = align = 8;   // a buffer address
        at = (at + align - 1) / align * align;
        out.push_back({ t, name, at, size });
        at += size;
        stmt.clear();
    }
    *end = at;
    return out;
}

void checkPushBlock()
{
    const std::string glslSrc = scrape_read_stripped(DOOM_TESTS_ROOT "/shaders/pathtrace.comp");
    const std::string cSrc = scrape_read_stripped(DOOM_TESTS_ROOT "/r_vulkan.cpp");
    size_t glslEnd = 0, cEnd = 0;
    const auto glsl = layout(glslSrc, "layout(push_constant) uniform PC", &glslEnd);
    const auto c = layout(cSrc, "struct RtPushConstants", &cEnd);

    check(!glsl.empty() && glsl.size() == c.size(), "both push blocks have the same member count");
    check_eq_int((int)cEnd, 256, "RtPushConstants is the whole push range");
    check_eq_int((int)glslEnd, 256, "so is pathtrace.comp's PC");
    for (size_t i = 0; i < glsl.size() && i < c.size(); i++)
    {
        // An address is named after its buffer, with Addr on the C side.
        const std::string& g = glsl[i].name;
        const std::string want = g == "probes" ? "probeAddr" : g + "Addr";
        const bool named = c[i].name == g || c[i].name == want;
        char what[160];
        std::snprintf(what, sizeof what, "PC.%s (at %zu, %zu bytes) is RtPushConstants.%s (at %zu, %zu)",
                      g.c_str(), glsl[i].at, glsl[i].size, c[i].name.c_str(), c[i].at, c[i].size);
        check(named && glsl[i].at == c[i].at && glsl[i].size == c[i].size, what);
    }

    size_t prefix = 0, misc5End = 0;
    for (const Member& m : glsl)
    {
        if (m.name == "spriteVerts") prefix = m.at;
        if (m.name == "misc5") misc5End = m.at + m.size;
    }
    check_eq_int((int)prefix, 184, "-rtverify's prefix ends before spriteVerts");
    check(misc5End != 0 && misc5End <= prefix, "the misc5 lanes are inside -rtverify's prefix");
}

}  // namespace

int main()
{
    checkClassicSeam();
    checkUnavailableTier();
    checkPushBlock();
    return check_summary("renderer_spec");
}
