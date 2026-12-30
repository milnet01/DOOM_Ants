// shot_pin_test.cpp -- DOOM-0733: what a golden-image run sets, and from where.
//
// -shotverify and -shotcompare must draw the same picture whatever the player's
// config says. m_misc.c's defaults[] tags the settings that feed that picture, and
// ConfigPinShot (config_bounds.h) sets each tagged row. This drives ConfigPinShot,
// and searches m_misc.c for the tags, since the table cannot be linked into a test.
#include <map>
#include <regex>
#include <string>

#include "../config_bounds.h"
#include "wiring_util.h"

static void pin_sets_tagged_rows()
{
    static int kept = 7, at_default = 7, at_zero = 7;
    static default_t table[] = {
        { (char*)"kept",       &kept,       2 },
        { (char*)"at_default", &at_default, 3, SHOT_DEFAULT },
        { (char*)"at_zero",    &at_zero,    4, SHOT_ZERO },
    };
    ConfigPinShot(table, 3);
    check_eq_int(kept, 7, "an untagged setting keeps the player's value");
    check_eq_int(at_default, 3, "SHOT_DEFAULT sets the row's default");
    check_eq_int(at_zero, 0, "SHOT_ZERO sets 0");
}

// DOOM-0830: a speed record lists the same rows, and the ray-tracing ones a run keeps.
static void record_lists_effects()
{
    static int sfx = 7, fog = 2, mode = 1, ssao = 0;
    static default_t table[] = {
        { (char*)"sfx_volume", &sfx,  15 },
        { (char*)"specular",   &fog,  1, SHOT_DEFAULT },
        { (char*)"rt_mode",    &mode, 0 },
        { (char*)"ssao",       &ssao, 1 },
    };
    char out[64];
    ConfigEffectsJson(table, 4, out, sizeof out);
    check_eq_str(out, "{\"specular\":2,\"rt_mode\":1,\"ssao\":0}", "the effect rows, and only those");
    ConfigEffectsJson(table, 4, out, 30);
    check_eq_str(out, "{}", "a list that does not fit is left out whole");
    ConfigEffectsJson(table, 1, out, sizeof out);
    check_eq_str(out, "{}", "no effect row, an empty object");
}

static void table_tags()
{
    const std::string misc = scrape_strip_comments(slurp("m_misc.c"));
    const std::regex row("\\{\"(\\w+)\",\\s*&\\w+,\\s*(\\w+),\\s*(SHOT_\\w+)\\}");
    std::map<std::string, std::string> got;
    for (std::sregex_iterator it(misc.begin(), misc.end(), row), end; it != end; ++it)
        got[(*it)[1]] = (*it)[3] == "SHOT_ZERO" ? "0" : (*it)[2].str();

    const std::map<std::string, std::string> want = {
        { "rt_view", "6" },        { "rt_debug_views", "0" }, { "rt_profile", "0" },
        { "upscaler", "1" },       { "render_scale", "50" },  { "render_scale_dynamic", "0" },
        { "rt_brightness", "10" }, { "rt_sharpness", "0" },   { "rt_detile", "2" },
        { "rt_filth", "1" },       { "rt_wet", "1" },         { "rt_bloom", "2" },
        { "rt_bloom_traced", "1" },
        { "rt_fog", "2" },         { "flashlight", "0" },     { "specular", "1" },
        { "surface_detail", "1" }, { "usegamma", "0" },       { "widescreen", "1" },
    };
    for (const auto& w : want)
        check_eq_str(got.count(w.first) ? got[w.first] : "not pinned", w.second, w.first.c_str());
    check_eq_int((int)got.size(), (int)want.size(), "no other setting is pinned");
}

int main()
{
    pin_sets_tagged_rows();
    record_lists_effects();
    table_tags();

    // Both places a run needs it: the load, ahead of the settings start-up reads
    // once, and the first frame, after whatever start-up changed.
    body_has("m_misc.c", "M_LoadDefaults",
             "if(M_CheckParm(\"-shotverify\")||M_CheckParm(\"-shotcompare\"))M_PinShotSettings();",
             "a golden-image run pins as the settings load", true);
    body_has("m_misc.c", "M_PinShotSettings", "ConfigPinShot(defaults,numdefaults);",
             "the pin walks the whole table");
    body_has("r_vulkan.cpp", "ArmShotVerify", "M_PinShotSettings();",
             "and pins again on the first frame");

    // DOOM-0519: picture N is the same moment in every run: one tic a picture, and
    // nothing drawn from the real clock.
    body_has("d_main.c", "D_ParseStartParms",
             "if(M_CheckParm(\"-shotverify\")||M_CheckParm(\"-shotcompare\"))"
             "{M_NoSaveDefaults=true;singletics=true;}",
             "a golden-image run plays one tic a picture", true);
    body_has("d_main.c", "D_ParseStartParms", "if(M_CheckParm(\"-devshot\"))singletics=true;",
             "so does a -devshot run", true);
    body_has("d_main.c", "D_Display", "if(singletics)tics=1;", "the melt steps once a picture then");
    body_has("r_vulkan.cpp", "EffectsSeconds", "if(ticSec>=0.0)effectsSec=EffectsClockWrap(ticSec);",
             "the moving effects follow the tics then");
    body_has("r_vulkan.cpp", "WriteSceneUboFrame",
             "flags[3]=(uint32_t)(RB_TicClockSeconds()>=0.0?gametic:I_GetTimeMS()/28);",
             "and so does the spectre's fuzz");
    return check_summary("shot_pin_test");
}
