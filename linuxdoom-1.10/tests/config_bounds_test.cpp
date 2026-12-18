// config_bounds_test.cpp — DOOM-0383: what a hand-edited ~/.doomrc may say.
//
// Two decisions, both on the path from a line of that file to a global the
// engine uses as an array index:
//
//   ConfigParseInt -- did the value parse at all? Vanilla ignored sscanf's
//   return into an uninitialised `parm`, so a malformed line kept the previous
//   line's number, or stack garbage on the first line of the file.
//
//   ConfigClamp -- is the value in range? Ten key_* settings index
//   gamekeydown[NUMKEYS] every tic, mouseb_*/joyb_* index small arrays, and the
//   two volumes reach an I_Error that refuses to start the game.
//
// m_misc.c cannot be unit tested -- M_LoadDefaults wants a config file and the
// whole globals table -- so the decisions it makes live in config_bounds.h and
// are tested here, exactly as the other five *_bounds.h headers are. The
// ranges M_LoadDefaults hands ConfigClamp are read from its own source.
#include <cctype>
#include <cstdio>
#include <cstring>
#include <map>
#include <regex>
#include <string>

#include "../config_bounds.h"
#include "../gfx_settings.h"
#include "check_util.h"
#include "scrape_util.h"

#ifndef DOOM_TESTS_ROOT
#define DOOM_TESTS_ROOT "."
#endif

int main()
{
    int v;

    // ---- ConfigParseInt: values that are numbers ----
    check(ConfigParseInt("0", &v) != 0 && v == 0, "plain zero parses");
    check(ConfigParseInt("15", &v) != 0 && v == 15, "a plain decimal parses");
    check(ConfigParseInt("-1", &v) != 0 && v == -1,
          "a negative parses -- -1 is the legal \"unbound\" mouse/joy button");
    check(ConfigParseInt("0x1d", &v) != 0 && v == 0x1d,
          "hex parses, for a hand-edited config");
    check(ConfigParseInt("0xFF", &v) != 0 && v == 255, "upper-case hex parses");

    // ---- ConfigParseInt: values that are not ----
    //
    // The regression this fix is for. On every one of these the old code left
    // `parm` holding whatever it held before -- so the check is not only that
    // the call is refused, but that it did not leave a value behind.
    v = 0x5eed;
    check(ConfigParseInt("banana", &v) == 0, "a word is refused");
    check_eq_int(v, 0, "a refused parse leaves 0, never the previous value");

    v = 0x5eed;
    check(ConfigParseInt("", &v) == 0, "an empty value is refused");
    check_eq_int(v, 0, "an empty value leaves 0");

    v = 0x5eed;
    check(ConfigParseInt(nullptr, &v) == 0, "a null value is refused");
    check_eq_int(v, 0, "a null value leaves 0");

    v = 0x5eed;
    check(ConfigParseInt("0x", &v) == 0,
          "a bare 0x has no digits and is refused, not read as zero");
    check_eq_int(v, 0, "a bare 0x leaves 0");

    v = 0x5eed;
    check(ConfigParseInt("  ", &v) == 0, "whitespace alone is refused");
    check_eq_int(v, 0, "whitespace alone leaves 0");

    // ---- ConfigClamp ----
    //
    // Volumes: the menu's range is 0..15, and anything outside 0..127 kills the
    // engine at startup by way of S_SetSfxVolume's I_Error.
    check_eq_int(ConfigClamp(0, 0, 15, 15), 0, "the bottom of a range is kept");
    check_eq_int(ConfigClamp(15, 0, 15, 15), 15, "the top of a range is kept");
    check_eq_int(ConfigClamp(8, 0, 15, 15), 8, "a middling value is kept");
    check_eq_int(ConfigClamp(16, 0, 15, 15), 15, "one past the top falls back");
    check_eq_int(ConfigClamp(-1, 0, 15, 15), 15, "one below the bottom falls back");
    check_eq_int(ConfigClamp(999, 0, 15, 15), 15,
                 "the value that would have refused to launch falls back");

    // Keys: 0..NUMKEYS-1, since they index gamekeydown[NUMKEYS].
    const int kMaxKey = 255;
    check_eq_int(ConfigClamp(0, 0, kMaxKey, 0x1d), 0, "key 0 is a legal index");
    check_eq_int(ConfigClamp(kMaxKey, 0, kMaxKey, 0x1d), kMaxKey,
                 "the last key is a legal index");
    check_eq_int(ConfigClamp(kMaxKey + 1, 0, kMaxKey, 0x1d), 0x1d,
                 "one past the end of gamekeydown falls back to the default");
    check_eq_int(ConfigClamp(-1, 0, kMaxKey, 0x1d), 0x1d,
                 "a negative key index falls back");

    // Mouse and joystick buttons: the arrays are deliberately offset by one so
    // that -1 is legal, so the low bound is -1 and NOT 0.
    check_eq_int(ConfigClamp(-1, -1, 2, 0), -1,
                 "-1 is a legal mouse button -- it means unbound");
    check_eq_int(ConfigClamp(2, -1, 2, 0), 2, "the last mouse button is legal");
    check_eq_int(ConfigClamp(3, -1, 2, 0), 0,
                 "one past the mouse array falls back");
    check_eq_int(ConfigClamp(-2, -1, 2, 0), 0,
                 "one below the offset falls back");
    check_eq_int(ConfigClamp(3, -1, 3, 0), 3,
                 "the joystick array is one longer, so 3 is legal there");

    // ---- The ranges m_misc.c passes ----
    //
    // The cases above hold ConfigClamp on typed-in ranges. These hold that
    // M_LoadDefaults passes those same ranges, read from its M_ClampSetting calls,
    // and that kMaxKey is NUMKEYS-1.
    {
        const std::string root = DOOM_TESTS_ROOT;
        std::smatch m;
        const std::string doomdef = scrape_strip_code(scrape_read(root + "/doomdef.h"));
        check(std::regex_search(doomdef, m, std::regex("#define\\s+NUMKEYS\\s+(\\d+)"))
                  && std::stoi(m[1].str()) - 1 == kMaxKey,
              "kMaxKey is NUMKEYS-1 from doomdef.h");

        std::string body;
        check(scrape_body_of(scrape_strip_code(scrape_read(root + "/m_misc.c")), "M_LoadDefaults", &body),
              "m_misc.c defines M_LoadDefaults");
        std::map<std::string, std::string> range;   // setting -> "lo,hi", spaces removed
        const std::regex call("M_ClampSetting\\s*\\(\\s*&\\s*(\\w+)\\s*,([^;]*)\\)\\s*;");
        for (std::sregex_iterator it(body.begin(), body.end(), call), end; it != end; ++it)
        {
            std::string r;
            for (char ch : (*it)[2].str()) if (!std::isspace((unsigned char)ch)) r += ch;
            range[(*it)[1].str()] = r;
        }
        const struct { const char* setting; const char* lohi; } want[] = {
            { "snd_SfxVolume", "0,15" }, { "snd_MusicVolume", "0,15" },
            { "key_right", "0,NUMKEYS-1" }, { "key_left", "0,NUMKEYS-1" },
            { "key_up", "0,NUMKEYS-1" }, { "key_down", "0,NUMKEYS-1" },
            { "key_strafeleft", "0,NUMKEYS-1" }, { "key_straferight", "0,NUMKEYS-1" },
            { "key_fire", "0,NUMKEYS-1" }, { "key_use", "0,NUMKEYS-1" },
            { "key_strafe", "0,NUMKEYS-1" }, { "key_speed", "0,NUMKEYS-1" },
            { "mousebfire", "-1,2" }, { "mousebstrafe", "-1,2" }, { "mousebforward", "-1,2" },
            { "joybfire", "-1,3" }, { "joybstrafe", "-1,3" }, { "joybuse", "-1,3" }, { "joybspeed", "-1,3" },
        };
        for (const auto& w : want)
        {
            const auto it = range.find(w.setting);
            const std::string what = std::string("M_LoadDefaults clamps ") + w.setting + " to " + w.lohi;
            check(it != range.end() && it->second == w.lohi, what.c_str());
        }
    }

    // A range of exactly one value still works -- guards against a > vs >=
    // slip in either bound.
    check_eq_int(ConfigClamp(7, 7, 7, 0), 7, "a single-value range keeps it");
    check_eq_int(ConfigClamp(8, 7, 7, 0), 0, "a single-value range rejects 8");
    check_eq_int(ConfigClamp(6, 7, 7, 0), 0, "a single-value range rejects 6");

    // ---- DOOM-0617 INV-9: the graphics preset and ray-tracing keys ----
    //
    // Text where a number belongs is ConfigParseInt's, held above. These are the
    // ranges: each value outside its key's range takes that key's default.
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

    // ---- ConfigUnquote (DOOM-0675) ----
    //
    // Vanilla cut the last character off every string value whether or not it
    // was the closing quote, so `"abc` came back as `ab`.
    {
        char a[] = "\"abc\"";
        char b[] = "\"abc";
        char c[] = "\"";
        char d[] = "\"\"";
        check(std::strcmp(ConfigUnquote(a), "abc") == 0, "a quoted value loses both quotes");
        check(std::strcmp(ConfigUnquote(b), "abc") == 0,
              "a value missing its closing quote keeps its last character");
        check(std::strcmp(ConfigUnquote(c), "") == 0, "a lone quote is the empty string");
        check(std::strcmp(ConfigUnquote(d), "") == 0, "two quotes are the empty string");
    }

    return check_summary("config_bounds");
}
