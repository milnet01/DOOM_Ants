// gfx_settings_test.cpp — DOOM-0617: the graphics preset and the ray-tracing
// settings (docs/specs/DOOM-0617-rt-effect-switches.md § 4).
//
// The menu, the `~` key and the config all reach these decisions through
// gfx_settings.h, which needs no GPU, so they are held here. B1 covers the
// preset table, the Ray Tracing row and INV-6's settings half; B5 adds the
// hardware test's decision.
#include <cctype>
#include <regex>
#include <string>

#ifndef DOOM_TESTS_ROOT
#define DOOM_TESTS_ROOT "."
#endif

#include "../gfx_settings.h"
#include "check_util.h"
#include "scrape_util.h"

// `s` with all whitespace removed, so a re-wrapped call still matches.
static std::string nows(const std::string& s)
{
    std::string o;
    for (char c : s) if (!std::isspace((unsigned char)c)) o += c;
    return o;
}

static gfx_settings_t Settings(int mode, int shadows, int ao, int quality, int scale)
{
    gfx_settings_t s = { mode, shadows, ao, quality, scale };
    return s;
}

int main()
{
    // ---- Each preset, applied, reads back as itself ----
    for (int p = GFX_LOW ; p <= GFX_ULTRA ; p++)
    {
        gfx_settings_t s = Settings(RTM_OFF, 0, 0, RTQ_QUARTER, 100);
        GfxApplyPreset(&s, p, 1);
        check_eq_int(GfxMatchPreset(&s, 1), p, gfxPresetNames[p]);
    }

    // ---- Spec § 4.4's table ----
    {
        gfx_settings_t s = Settings(RTM_FULL, 0, 0, RTQ_QUARTER, 100);
        GfxApplyPreset(&s, GFX_HIGH, 1);
        check(s.rtMode == RTM_EFFECTS && s.rtShadows == 1 && s.rtAo == 1
              && s.rtQuality == RTQ_HALF && s.renderScale == 50,
              "High is Effects, both traced effects on, half resolution, scale 50");

        s = Settings(RTM_FULL, 0, 0, RTQ_QUARTER, 100);
        GfxApplyPreset(&s, GFX_MEDIUM, 1);
        check(s.rtMode == RTM_OFF && s.renderScale == 75, "Medium is Off at scale 75");
        check(s.rtShadows == 0 && s.rtAo == 0 && s.rtQuality == RTQ_QUARTER,
              "a preset that does not use Effects leaves its rows as they were");

        GfxApplyPreset(&s, GFX_ULTRA, 1);
        check(s.rtMode == RTM_FULL && s.renderScale == 50, "Ultra is Full at scale 50");
    }

    // ---- Custom ----
    {
        gfx_settings_t s = Settings(RTM_EFFECTS, 1, 1, RTQ_HALF, 50);
        check_eq_int(GfxMatchPreset(&s, 1), GFX_HIGH, "High's rows match High");
        s.rtAo = 0;
        check_eq_int(GfxMatchPreset(&s, 1), GFX_CUSTOM, "one Effects row changed is Custom");
        s = Settings(RTM_OFF, 1, 1, RTQ_HALF, 67);
        check_eq_int(GfxMatchPreset(&s, 1), GFX_CUSTOM, "a render scale no preset uses is Custom");
        s = Settings(RTM_OFF, 0, 0, RTQ_FULL, 50);
        check_eq_int(GfxMatchPreset(&s, 1), GFX_LOW,
                     "the Effects rows do not matter outside Effects");
    }

    // ---- The Preset row's cycle ----
    check_eq_int(GfxNextPreset(GFX_LOW, 1), GFX_MEDIUM, "Low -> Medium");
    check_eq_int(GfxNextPreset(GFX_HIGH, 1), GFX_ULTRA, "High -> Ultra");
    check_eq_int(GfxNextPreset(GFX_ULTRA, 1), GFX_LOW, "Ultra wraps to Low");
    check_eq_int(GfxNextPreset(GFX_CUSTOM, 1), GFX_LOW, "Custom starts again at Low");

    // ---- The Ray Tracing row and the `~` key ----
    check_eq_int(GfxNextRtMode(RTM_OFF, 1), RTM_EFFECTS, "Off -> Effects");
    check_eq_int(GfxNextRtMode(RTM_EFFECTS, 1), RTM_FULL, "Effects -> Full");
    check_eq_int(GfxNextRtMode(RTM_FULL, 1), RTM_OFF, "Full -> Off");
    check_eq_int(GfxToggleRtMode(RTM_FULL, RTM_FULL, 1), RTM_OFF, "~ from Full is Off");
    check_eq_int(GfxToggleRtMode(RTM_OFF, RTM_FULL, 1), RTM_FULL,
                 "~ from Off returns to the last mode, Full");
    check_eq_int(GfxToggleRtMode(RTM_OFF, RTM_EFFECTS, 1), RTM_EFFECTS,
                 "~ from Off returns to the last mode, Effects");
    check_eq_int(GfxToggleRtMode(RTM_OFF, RTM_OFF, 1), RTM_EFFECTS,
                 "~ from Off with no last mode is Effects");

    // ---- Which frame each mode draws ----
    check_eq_int(GfxRtView(RTM_OFF), 0, "Off draws the rasterised frame");
    check_eq_int(GfxRtView(RTM_EFFECTS), 0, "Effects draws the rasterised frame");
    check_eq_int(GfxRtView(RTM_FULL), 6, "Full draws the traced frame");
    // The renderer has no name for its views, only numbers: hold Full's number to the
    // one the renderer labels DENOISED and runs the denoiser for.
    {
        const std::string vk = scrape_strip_comments(scrape_read(DOOM_TESTS_ROOT "/r_vulkan.cpp"));
        const std::string full = std::to_string(GfxRtView(RTM_FULL));
        check(std::regex_search(vk, std::regex("case\\s+" + full + "\\s*:\\s*return\\s+LabelGlyphs\\(\"DENOISED\"")),
              "the renderer labels Full's view DENOISED");
        check(std::regex_search(vk, std::regex("\\bdenoise\\s*=\\s*\\(\\s*rb_rtdebug\\s*==\\s*" + full + "\\s*\\)")),
              "the renderer runs the denoiser in Full's view");
    }

    // ---- INV-6: a GPU without ray tracing never reaches a traced frame ----
    for (int p = GFX_LOW ; p <= GFX_CUSTOM ; p++)
    {
        gfx_settings_t s = Settings(RTM_OFF, 1, 1, RTQ_HALF, 50);
        GfxApplyPreset(&s, p, 0);
        check_eq_int(GfxRtView(s.rtMode), 0, "no preset traces without ray tracing");
        check(GfxNextPreset(p, 0) <= GFX_MEDIUM, "the Preset row stays at Low and Medium");
    }
    for (int m = RTM_OFF ; m <= RTM_FULL ; m++)
    {
        int preset = GFX_LOW;
        gfx_settings_t s = Settings(m, 1, 1, RTQ_HALF, 50);
        GfxClampSettings(&preset, &s, 0);
        check_eq_int(s.rtMode, RTM_OFF, "rt_mode is held at Off without ray tracing");
        check_eq_int(GfxNextRtMode(m, 0), RTM_OFF, "the Ray Tracing row stays Off");
        check_eq_int(GfxToggleRtMode(m, RTM_FULL, 0), RTM_OFF, "~ stays Off");
    }
    {
        gfx_settings_t s = Settings(RTM_FULL, 1, 1, RTQ_HALF, 50);
        check_eq_int(GfxMatchPreset(&s, 0), GFX_CUSTOM,
                     "without ray tracing, Ultra's rows are not a preset");
    }

    // ---- The config load clamps with ray tracing allowed (INV-9) ----
    // Whether the GPU can trace is not known yet, so rt_mode keeps Full until RB_Init.
    {
        const std::string mm = nows(scrape_read_stripped(DOOM_TESTS_ROOT "/m_misc.c"));
        check(mm.find("GfxClampSettings(&gfx_preset,&s,1);rt_mode=s.rtMode;rt_shadows=s.rtShadows;"
                      "rt_ao=s.rtAo;rt_quality=s.rtQuality;") != std::string::npos,
              "m_misc.c clamps the loaded settings with hasRt 1 and keeps the result");
    }

    // ---- DOOM-0617 INV-9: the graphics preset and ray-tracing keys ----
    //
    // Text where a number belongs is ConfigParseInt's, held in config_bounds_test.
    // These are the ranges: each value outside its key's range takes that key's default.
    {
        int preset = -1;
        gfx_settings_t s = { -1, -1, -1, -1, 50 };
        GfxClampSettings(&preset, &s, 1);
        check(preset == GFX_LOW && s.rtMode == RTM_OFF && s.rtShadows == 1
              && s.rtAo == 1 && s.rtQuality == RTQ_HALF,
              "negative gfx/rt values each take their key's default");

        preset = GFX_CUSTOM + 1;
        s = { RTM_FULL + 1, 2, 2, RTQ_FULL + 1, 50 };
        GfxClampSettings(&preset, &s, 1);
        check(preset == GFX_LOW && s.rtMode == RTM_OFF && s.rtShadows == 1
              && s.rtAo == 1 && s.rtQuality == RTQ_HALF,
              "gfx/rt values one past the top each take their key's default");

        preset = GFX_CUSTOM;
        s = { RTM_FULL, 0, 0, RTQ_FULL, 50 };
        GfxClampSettings(&preset, &s, 1);
        check(preset == GFX_CUSTOM && s.rtMode == RTM_FULL && s.rtShadows == 0
              && s.rtAo == 0 && s.rtQuality == RTQ_FULL,
              "the top of each gfx/rt range is kept");
    }

    // ---- R172 (2026-12-17 review): one list of path-tracer views ----
    //
    // The `~` key and the Developer menu step through GfxStepRtView; -rtview and
    // RB_Init's sanitiser ask GfxRtViewIsValid. 5 is -rtverify's pass, never a view.
    {
        for (int v = -2; v <= 8; v++)
            check(GfxRtViewIsValid(v) == (v == 0 || v == 1 || v == 2 || v == 3 || v == 4 || v == 6),
                  "the valid views are 0-4 and 6");
        const int cycle[] = { 0, 1, 2, 3, 4, 6 };
        for (int i = 0; i < 6; i++)
        {
            check(GfxStepRtView(cycle[i], 1) == cycle[(i + 1) % 6], "a step forward skips 5 and wraps to 0");
            check(GfxStepRtView(cycle[i], -1) == cycle[(i + 5) % 6], "a step back skips 5 and wraps to 6");
        }
        const std::string dev = scrape_read_stripped(DOOM_TESTS_ROOT "/m_menu_dev.c");
        const std::string vid = scrape_read_stripped(DOOM_TESTS_ROOT "/i_video.c");
        check(dev.find("GfxStepRtView(rb_rtdebug, choice ? 1 : -1)") != std::string::npos,
              "the Developer menu's RT View row steps with GfxStepRtView");
        check(vid.find("GfxStepRtView(rb_rtdebug, 1)") != std::string::npos,
              "the ~ key steps with GfxStepRtView");
    }

    return check_summary("gfx_settings");
}
