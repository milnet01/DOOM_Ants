// debug_key_repeat_test.cpp — DOOM-0765 (C137): holding a debug key does not leak its
// auto-repeats into the game.
//
// I_HotkeyLive refuses a repeat, so I_HandleDebugKey returned false and I_GetEvent posted
// the repeat as a normal key: a held F toggled automap follow, a held light-lab digit
// switched weapons. I_HandleDebugKey now eats a repeat of any key I_IsDebugKey
// recognises. Both need SDL events, so this scrapes them: the repeat check comes first,
// and every key I_HandleDebugKey acts on is one I_IsDebugKey recognises.
#include <regex>
#include <set>
#include <string>

#include "check_util.h"
#include "scrape_util.h"

#ifndef DOOM_TESTS_ROOT
#define DOOM_TESTS_ROOT "."
#endif

static std::set<std::string> keys_in(const std::string& s)
{
    std::set<std::string> out;
    const std::regex re("SDLK_[A-Za-z0-9_]+");
    for (std::sregex_iterator it(s.begin(), s.end(), re), end; it != end; ++it)
        out.insert(it->str());
    return out;
}

int main()
{
    const std::string src = scrape_strip_code(scrape_read(std::string(DOOM_TESTS_ROOT) + "/i_video.c"));
    std::string handle, known;
    check(scrape_body_of(src, "I_HandleDebugKey", &handle), "i_video.c defines I_HandleDebugKey");
    check(scrape_body_of(src, "I_IsDebugKey", &known), "i_video.c defines I_IsDebugKey");

    const size_t rep = handle.find("key.repeat");
    const size_t first = handle.find("SDLK_");
    check(rep != std::string::npos && rep < first
              && handle.find("I_IsDebugKey", rep) < first,
          "a repeat is answered by I_IsDebugKey before any key acts");

    const std::set<std::string> acted = keys_in(handle), recognised = keys_in(known);
    for (const std::string& k : acted)
        check(recognised.count(k) == 1, ("I_IsDebugKey recognises " + k).c_str());
    check(!acted.empty(), "I_HandleDebugKey names its keys");
    // The flashlight and ray-tracing keys are the player's choice (DOOM-0803).
    for (const char* a : { "CTL_KeyIs(ctl_flashlight,", "CTL_KeyIs(ctl_raytracing," })
        check(nows(handle).find(a) != std::string::npos && nows(known).find(a) != std::string::npos,
              (std::string("I_HandleDebugKey acts on and I_IsDebugKey recognises ") + a + "key)").c_str());

    // DOOM-0275: a key that switches something says so on screen, not in the terminal alone.
    std::string say, rtview;
    check(scrape_body_of(src, "I_DebugKeyMessage", &say) && scrape_body_of(src, "I_ToggleRtView", &rtview),
          "i_video.c defines I_DebugKeyMessage and I_ToggleRtView");
    check(nows(say).find("players[consoleplayer].message=buf;") != std::string::npos,
          "I_DebugKeyMessage puts the line on the HUD");
    check(handle.find("printf(") == std::string::npos, "no debug key prints to the terminal alone");
    size_t says = 0;
    for (size_t p = handle.find("I_DebugKeyMessage("); p != std::string::npos; p = handle.find("I_DebugKeyMessage(", p + 1))
        says++;
    check(says >= 5, "the profiler, de-tile, grime, wet and fog keys each report");
    check(rtview.find("I_DebugKeyMessage(") != std::string::npos, "the ray-tracing key reports");

    return check_summary("debug_key_repeat");
}
