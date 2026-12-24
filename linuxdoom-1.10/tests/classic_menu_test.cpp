// classic_menu_test.cpp — DOOM-0211 INV-6: Classic's Video menu (ClassicVideoDef)
// lists exactly Renderer, Widescreen, Fill Screen, FPS Counter and Back, and the
// Render Effects submenu (EffectsDef) no longer exists.
//
// Why this exists: Classic reads none of the 3D tiers' settings, so a row for
// one of them on ClassicVideoDef is a control that does nothing. The rows are an
// enum in m_menu_video.c, which cannot be linked into a test (it wants the zone, the
// WAD and the video layer), so this scrapes the source, on the model of
// bounds_wiring_test.cpp.
//
// Method: strip comments and string literals first -- a comment above
// crispMenus[] names EffectsDef -- then read the members of the enum that ends
// in `classicvideo_e`, in order, and look for EffectsDef as a whole word.
//
// The enum is the row list: ClassicVideoDef.numitems is rm_end, so an entry in
// RendererMenu[] past it is never shown.
//
// Build/run: `make test` (from linuxdoom-1.10/). No WAD, no GPU.
#include "check_util.h"
#include "scrape_util.h"

#include <cctype>
#include <cstdio>
#include <string>
#include <vector>

#ifndef DOOM_TESTS_ROOT
#define DOOM_TESTS_ROOT "."
#endif

// The engine file `name`, comments and string/character literals blanked, so a name
// in a comment or message cannot satisfy or defeat a check.
static std::string code(const char* name)
{
    return scrape_strip_code(scrape_read(std::string(DOOM_TESTS_ROOT) + "/" + name));
}

// True when `word` occurs in `s` with no identifier character either side.
static bool has_word(const std::string& s, const std::string& word)
{
    size_t at = 0;
    while ((at = s.find(word, at)) != std::string::npos)
    {
        const bool l = at == 0 || !scrape_is_ident(s[at - 1]);
        const bool r = at + word.size() >= s.size() || !scrape_is_ident(s[at + word.size()]);
        if (l && r) return true;
        at += word.size();
    }
    return false;
}

// Members, in order, of the enum whose closing brace is followed by `tag`.
static std::vector<std::string> enum_members(const std::string& src, const std::string& tag)
{
    std::vector<std::string> out;
    const size_t end = src.find("} " + tag + ";");
    if (end == std::string::npos) return out;
    const size_t open = src.rfind('{', end);
    if (open == std::string::npos) return out;
    std::string cur;
    for (size_t i = open + 1; i <= end; i++)
    {
        if (i < end && scrape_is_ident(src[i])) { cur += src[i]; continue; }
        if (!cur.empty()) { out.push_back(cur); cur.clear(); }
    }
    return out;
}

int main()
{
    const std::string menu = code("m_menu_video.c");
    std::string all;
    for (const char* f : { "m_menu.c", "m_menu_game.c", "m_menu_save.c", "m_menu_video.c",
                           "m_menu_dev.c", "m_menu_local.h" })
        all += code(f) + "\n";

    const std::vector<std::string> want =
        { "rm_renderer", "rm_widescreen", "rm_fillstretch", "rm_fps", "rm_back", "rm_end" };
    const std::vector<std::string> got = enum_members(menu, "classicvideo_e");

    check(!got.empty(), "the classicvideo_e enum is found in m_menu_video.c");
    check(got == want, "classicvideo_e lists rm_renderer, rm_widescreen, rm_fillstretch, rm_fps, rm_back, rm_end in that order");
    if (got != want)
    {
        std::printf("  got:");
        for (const std::string& m : got) std::printf(" %s", m.c_str());
        std::printf("\n");
    }

    check(!has_word(all, "EffectsDef"), "EffectsDef does not appear in the menu sources outside comments");

    return check_summary("classic_menu_test");
}
