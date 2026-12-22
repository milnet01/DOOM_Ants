// sfx_lump_lookup_test.cpp — DOOM-0765: I_GetSfxLumpNum (i_sound.c), the
// lookup S_StartSoundAtVolume makes the first time a sound plays.
//
//   R34: the lump name "ds" + the sound's name is built with a bounded write,
//        so a name longer than six letters cannot run past the buffer.
//   R187: a sound whose lump this IWAD lacks is skipped, never fatal: the
//        lookup is W_CheckNumForName (-1 when absent), not W_GetNumForName,
//        which I_Errors. S_sfx[].lumpnum only caches the answer; nothing
//        reads a lump through it.
//
// DOOM-0778 R370: I_InitSound logs "sound module ready" only when the audio
// device opened (sound_ok).
//
// i_sound.c needs SDL2_mixer, which the tests do not link, so this reads the
// functions' source, whitespace ignored. Method as review_wiring_test.cpp.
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
        check(n.find("returnW_CheckNumForName(namebuf);") != std::string::npos
                  && n.find("W_GetNumForName(") == std::string::npos,
              "DOOM-0765 R187: a sound lump absent from the IWAD is looked up with W_CheckNumForName, not fatally");
    }

    if (get_body("i_sound.c", scrape_strip_comments(slurp("i_sound.c")), "I_InitSound", &b))
    {
        const std::string n = nows(b);
        const std::string open = "if(sound_ok){";
        const size_t at = n.find(open);
        size_t end = at;
        if (at != std::string::npos)
        {
            int depth = 1;
            for (end = at + open.size(); end < n.size() && depth > 0; end++)
                depth += (n[end] == '{') - (n[end] == '}');
        }
        for (const char* line : { "fprintf(stderr,\"I_InitSound:\");",
                                  "fprintf(stderr,\"pre-cachedallsounddata\\n\");",
                                  "fprintf(stderr,\"I_InitSound:soundmoduleready\\n\");" })
        {
            const size_t p = n.find(line);
            check(at != std::string::npos && p != std::string::npos && p > at && p < end
                      && n.find(line, p + 1) == std::string::npos,
                  (std::string("DOOM-0778 R370: printed only when sound_ok: ") + line).c_str());
        }
    }

    return check_summary("sfx_lump_lookup_test");
}
