// sfx_lump_lookup_test.cpp — DOOM-0765: I_GetSfxLumpNum (i_sound.c), the
// lookup S_StartSoundAtVolume makes the first time a sound plays.
//
//   R34: the lump name "ds" + the sound's name is built with a bounded write,
//        so a name longer than six letters cannot run past the buffer.
//
// i_sound.c needs SDL2_mixer, which the tests do not link, so this reads the
// function's source, whitespace ignored. Method as review_wiring_test.cpp.
//
// Build/run: `make test` (from linuxdoom-1.10/). No WAD, no GPU.
#include "wiring_util.h"

#include <string>

int main()
{
    std::string b;
    if (get_body("i_sound.c", scrape_strip_comments(slurp("i_sound.c")), "I_GetSfxLumpNum", &b))
    {
        const std::string n = nows(b);
        check(n.find("snprintf(namebuf,sizeof(namebuf),") != std::string::npos
                  && n.find("sprintf(namebuf") == std::string::npos,
              "DOOM-0765 R34: the sound's lump name is written with snprintf, bounded by the buffer");
    }

    return check_summary("sfx_lump_lookup_test");
}
