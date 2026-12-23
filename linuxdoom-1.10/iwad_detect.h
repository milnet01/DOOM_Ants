// iwad_detect.h — DOOM-0060 game-select: pure IWAD-family classification.
//
// No DOOM headers and no I/O, so it is shared verbatim by d_iwad.c (which does the
// directory scan + relaunch) and tests/game_select_test.cpp (which unit-tests the
// classifier). See docs/specs/DOOM-0060-game-select.md.
#ifndef IWAD_DETECT_H
#define IWAD_DETECT_H

enum { IWAD_NONE = 0, IWAD_DOOM1 = 1, IWAD_DOOM2 = 2 };

// Case-insensitive whole-string equality (ASCII).
static inline int iwad_streqi(const char* a, const char* b)
{
    for (; *a && *b; a++, b++)
    {
        int ca = *a, cb = *b;
        if (ca >= 'A' && ca <= 'Z') ca += 'a' - 'A';
        if (cb >= 'A' && cb <= 'Z') cb += 'a' - 'A';
        if (ca != cb) return 0;
    }
    return *a == '\0' && *b == '\0';
}

// The filename part of an IWAD path; either separator ends the directory part.
static inline const char* iwad_base(const char* path)
{
    const char* base = path;
    const char* p;

    for (p = path; *p; p++)
        if (*p == '/' || *p == '\\')
            base = p + 1;
    return base;
}

// Every IWAD the engine looks for and its family, in the order it looks: French
// DOOM II, DOOM 2, Plutonia, TNT, then retail (doomu), registered and shareware
// DOOM, then Freedoom, the free stand-in data, after id's own. IdentifyVersion
// loads the first one present; the game-select chooser offers the first present
// of each family. NULL-terminated. (static const in a header -> one private copy
// per translation unit; the array is tiny.)
typedef struct
{
    const char* name;
    int         family;
} iwad_name_t;

static const iwad_name_t IWAD_CANDIDATES[] =
{
    { "doom2f.wad",    IWAD_DOOM2 },
    { "doom2.wad",     IWAD_DOOM2 },
    { "plutonia.wad",  IWAD_DOOM2 },
    { "tnt.wad",       IWAD_DOOM2 },
    { "doomu.wad",     IWAD_DOOM1 },
    { "doom.wad",      IWAD_DOOM1 },
    { "doom1.wad",     IWAD_DOOM1 },
    { "freedoom2.wad", IWAD_DOOM2 },
    { "freedoom1.wad", IWAD_DOOM1 },
    { (const char*)0,  IWAD_NONE }
};

// The family of an IWAD path or bare filename, by exact (case-insensitive)
// basename match against IWAD_CANDIDATES. Any other name -> none.
static inline int D_IwadFamily(const char* path)
{
    const char* base;
    int         i;

    if (!path)
        return IWAD_NONE;
    base = iwad_base(path);

    for (i = 0; IWAD_CANDIDATES[i].name; i++)
        if (iwad_streqi(base, IWAD_CANDIDATES[i].name))
            return IWAD_CANDIDATES[i].family;
    return IWAD_NONE;
}

// French DOOM II (doom2f.wad) is the one IWAD that also sets the language.
static inline int D_IwadIsFrench(const char* path)
{
    return path && iwad_streqi(iwad_base(path), "doom2f.wad");
}

// "Is this candidate basename actually installed?" — supplied by the caller so the
// selection loop below stays free of I/O. `ctx` is passed through untouched.
typedef int (*iwad_present_fn)(const char* name, void* ctx);

// Walk IWAD_CANDIDATES in order and take the FIRST present member of
// each family. Writes the winning candidate's index into *doom1 / *doom2, or -1
// when that family has no installed member.
//
// This loop lives here, rather than inside D_DetectIwads, so the engine and
// tests/game_select_test.cpp run the SAME code: the engine passes a predicate that
// builds a path and calls access(), the test passes an in-memory present-set. The
// test used to hold a hand-copied mirror of the loop, which meant changing the real
// one in d_iwad.c could not fail the test (DOOM-0244, 2026-07-26 test audit).
static inline void iwad_select_reps(iwad_present_fn present, void* ctx,
                                    int* doom1, int* doom2)
{
    int i;

    *doom1 = *doom2 = -1;
    for (i = 0; IWAD_CANDIDATES[i].name; i++)
    {
        int  fam  = IWAD_CANDIDATES[i].family;
        int* slot = (fam == IWAD_DOOM2) ? doom2
                  : (fam == IWAD_DOOM1) ? doom1 : (int*)0;

        if (!slot || *slot >= 0)        // unknown family, or family already found
            continue;
        if (present(IWAD_CANDIDATES[i].name, ctx))
            *slot = i;
    }
}

#endif // IWAD_DETECT_H
