// crafted_input_test.cpp — DOOM-0755: the engine refuses what a crafted WAD, savegame or
// picture asks for, at the places the 2026-12-17 review found it did not.
//
// Each fix below sits in a C source that cannot be linked into a test (it wants the zone,
// the WAD, the renderer), so this scrapes the code, on the model of bounds_wiring_test.cpp:
// comments and literals blanked, the named function's body cut out by brace matching,
// and each check anchored on the use inside that body. The fixes with pure logic are
// unit-tested where that logic lives: net_bounds_test (the resend window),
// wad_bounds_test (the directory size), light_grid_test (the wall index cap) and
// rb_image_test (the decoder's allocation budget).
//
// Not caught: a check that exists in the right place with the wrong bound.
//
// Build/run: `make test` (from linuxdoom-1.10/). No WAD, no GPU.
#include "check_util.h"
#include "scrape_util.h"

#include <regex>
#include <string>

#ifndef DOOM_TESTS_ROOT
#define DOOM_TESTS_ROOT "."
#endif

static std::string body(const char* file, const char* fn)
{
    const std::string src = scrape_strip_code(scrape_read(std::string(DOOM_TESTS_ROOT) + "/" + file));
    std::string b;
    if (!scrape_body_of(src, fn, &b))
        std::printf("  FAIL: no definition of %s in %s\n", fn, file), g_failures++;
    return b;
}

static size_t find_re(const std::string& s, const char* re)
{
    std::smatch m;
    return std::regex_search(s, m, std::regex(re)) ? (size_t)m.position(0) : std::string::npos;
}

int main()
{
    // R_DrawPlanes released every flat with Z_ChangeTag, which I_Errors on the static
    // blank R_CacheFlat returns for a short PWAD flat. R_UncacheFlat skips the blank.
    {
        const std::string dp = body("r_plane.c", "R_DrawPlanes");
        check(scrape_call_pos(dp, "Z_ChangeTag") == std::string::npos
                  && scrape_call_pos(dp, "R_UncacheFlat") != std::string::npos,
              "R_DrawPlanes releases its flat through R_UncacheFlat, never Z_ChangeTag");
        const std::string uf = body("r_data.c", "R_UncacheFlat");
        const size_t guard = find_re(uf, R"(if\s*\(\s*flat\s*!=\s*blankflat\s*\))");
        const size_t tag = scrape_call_pos(uf, "Z_ChangeTag");
        check(guard != std::string::npos && tag != std::string::npos && guard < tag,
              "R_UncacheFlat changes the tag only of a flat that is not the static blank");
    }

    // R_ParseTexture sized its block from the WAD's patchcount before checking it, so
    // patchcount -1 gave a 4-byte block and the header writes ran past it.
    {
        const std::string pt = body("r_data.c", "R_ParseTexture");
        const size_t chk = find_re(pt, R"(patchcount\s*\)?\s*<=\s*0)");
        const size_t alloc = scrape_call_pos(pt, "Z_Malloc");
        check(chk != std::string::npos && alloc != std::string::npos && chk < alloc,
              "R_ParseTexture refuses patchcount <= 0 before it allocates from it");
    }

    // R_ScaleFromGlobalAngle shifted int angles, so a WAD seg angle made a negative
    // finesine index.
    {
        const std::string sa = body("r_main.c", "R_ScaleFromGlobalAngle");
        check(find_re(sa, R"(\bangle_t\s+anglea\b)") != std::string::npos
                  && find_re(sa, R"(\bangle_t\s+angleb\b)") != std::string::npos
                  && find_re(sa, R"(\bint\s+angle[ab]\b)") == std::string::npos,
              "R_ScaleFromGlobalAngle holds anglea and angleb as angle_t, so the finesine index is never negative");
    }

    // A saved floor mover's texture became the sector's floorpic unchecked.
    {
        const std::string us = body("p_saveg.c", "P_UnArchiveSpecials");
        const size_t a = us.find("case tc_floor"), b = us.find("case tc_plat");
        const std::string fl = (a != std::string::npos && b != std::string::npos && a < b)
                                   ? us.substr(a, b - a) : std::string();
        check(find_re(fl, R"(P_SaveIndex\s*\(\s*floor->texture\s*,\s*numflats)") != std::string::npos,
              "the tc_floor load checks floor->texture against numflats");
    }

    // M_ScreenShot's file was opened with O_TRUNC through any symlink planted at the name.
    {
        const std::string wp = body("m_misc.c", "WritePCXfile");
        check(scrape_call_pos(wp, "M_WriteFile") == std::string::npos
                  && scrape_call_pos(wp, "M_WriteNewFile") != std::string::npos,
              "WritePCXfile writes through M_WriteNewFile, not M_WriteFile");
        const std::string nf = body("m_misc.c", "M_WriteNewFile");
        check(nf.find("O_EXCL") != std::string::npos && nf.find("O_NOFOLLOW") != std::string::npos
                  && nf.find("O_TRUNC") == std::string::npos,
              "M_WriteNewFile creates exclusively, never through a symlink, never truncating");
    }

    // P_CheckSight's reject bit index s1*numsectors+s2 overflowed int past 46340 sectors.
    {
        const std::string cs = body("p_sight.c", "P_CheckSight");
        check(find_re(cs, R"(pnum\s*=\s*\(\s*long\s+long\s*\)\s*s1\s*\*\s*numsectors)") != std::string::npos
                  && find_re(cs, R"(\bint\s+pnum\b)") == std::string::npos,
              "P_CheckSight forms the reject index in long long");
    }

    // EV_DoDonut read lines[0] of a tagged sector with no lines.
    {
        const std::string dd = body("p_spec.c", "EV_DoDonut");
        const size_t guard = find_re(dd, R"(if\s*\(\s*!\s*s1->linecount\s*\)\s*continue)");
        const size_t read = find_re(dd, R"(s1->lines\[0\])");
        check(guard != std::string::npos && read != std::string::npos && guard < read,
              "EV_DoDonut skips a sector with no lines before reading lines[0]");
    }

    // M_DecodePatchRGBA allocated w*h*4 for any PWAD patch size and kept it.
    {
        const std::string mp = body("m_menu.c", "M_DecodePatchRGBA");
        const size_t cap = find_re(mp, R"(w\s*>\s*MENU_ART_MAX_EDGE\s*\|\|\s*h\s*>\s*MENU_ART_MAX_EDGE)");
        const size_t alloc = scrape_call_pos(mp, "calloc");
        check(cap != std::string::npos && alloc != std::string::npos && cap < alloc,
              "M_DecodePatchRGBA refuses menu art over MENU_ART_MAX_EDGE before allocating");
    }

    // F_DrawPatchCol bounded each post by the patch's height, not bunnyscreen's.
    {
        const std::string pc = body("f_finale.c", "F_DrawPatchCol");
        const size_t at = scrape_call_pos(pc, "V_PostInBounds");
        const size_t close = at == std::string::npos ? at : pc.find(';', at);
        check(close != std::string::npos && pc.substr(at, close - at).find("ORIGHEIGHT") != std::string::npos,
              "F_DrawPatchCol bounds each post by ORIGHEIGHT too, so a tall PFUB cannot write past bunnyscreen");
    }

    // V_BlitPatch ended the game for a flipped patch drawn off the screen (the cast call).
    {
        const std::string bp = body("v_video.c", "V_BlitPatch");
        check(scrape_call_pos(bp, "I_Error") == std::string::npos,
              "V_BlitPatch skips an off-screen patch, flipped or not, instead of I_Error");
    }

    return check_summary("crafted_input_test");
}
