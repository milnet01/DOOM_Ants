// save_signature_test.cpp — DOOM-0426: a savegame names the layout it was
// written in, so a build that lays those structs out differently refuses it
// instead of reading the bytes as its own.
//
// NOTE for anyone extending this: do NOT assert the engine's real sizeof()s
// here. This file compiles as C++, and doomtype.h makes `boolean` a 1-byte
// `bool` under C++ where the engine's C build gets a 4-byte enum -- measured
// 2026-09-07, sizeof(player_t) is 320 in the C build and 272 here. That
// divergence is harmless (the signature is computed inside the C engine on both
// the save and the load path, so it is self-consistent) but it means a C++ test
// cannot speak for the engine's layout. Everything below tests the two
// functions as pure arithmetic, which is all they are.
#include <cstdio>
#include <cstring>
#include <initializer_list>

#include "../save_signature.h"
#include "check_util.h"

// The engine passes an array of sizes; these keep each case on one line.
static unsigned id(std::initializer_list<unsigned> l)
{
    return SaveLayoutId(l.begin(), (int)l.size());
}

static void sigf(char* out, std::initializer_list<unsigned> l)
{
    SaveFormatSignature(out, l.begin(), (int)l.size());
}

int main()
{
    // The layout this build actually had when the item was fixed, kept as a
    // worked example rather than as a requirement -- it is here so the shape of
    // a real call is visible.
    const unsigned kMobj = 224, kPlayer = 320, kCeiling = 128, kPtr = 8;

    // ---- SaveLayoutId ----
    // A known answer. Every other check compares one computed id with another, so
    // a changed FNV constant would move them all together and stay green -- while
    // refusing every .dsg already on disk. This pins the number itself.
    check(id({kMobj, kPlayer, kCeiling, kPtr}) == 0x15b84a72u,
          "the worked-example layout hashes to its known FNV-1a id");

    check(id({kMobj, kPlayer, kCeiling, kPtr})
              == id({kMobj, kPlayer, kCeiling, kPtr}),
          "the same layout always gives the same id");

    // Each input must matter on its own, or a struct could change size without
    // the signature moving -- which is the whole failure being fixed.
    check(id({kMobj + 1, kPlayer, kCeiling, kPtr})
              != id({kMobj, kPlayer, kCeiling, kPtr}),
          "a change in mobj_t's size changes the id");
    check(id({kMobj, kPlayer + 1, kCeiling, kPtr})
              != id({kMobj, kPlayer, kCeiling, kPtr}),
          "a change in player_t's size changes the id");
    check(id({kMobj, kPlayer, kCeiling + 1, kPtr})
              != id({kMobj, kPlayer, kCeiling, kPtr}),
          "a change in ceiling_t's size changes the id");

    // The case the item names explicitly: a 32-bit build against a 64-bit one.
    check(id({kMobj, kPlayer, kCeiling, 4})
              != id({kMobj, kPlayer, kCeiling, 8}),
          "a 32-bit build and a 64-bit build get different ids");

    // No cancellation. A byte gained by one struct and lost by another must not
    // produce the same id -- a plain sum or xor would let exactly that through,
    // and it is a realistic shape for a field moving between two structs.
    check(id({kMobj + 1, kPlayer - 1, kCeiling, kPtr})
              != id({kMobj, kPlayer, kCeiling, kPtr}),
          "a byte moved from player_t to mobj_t still changes the id");

    // Position matters: two structs swapping sizes is a different layout.
    check(id({kPlayer, kMobj, kCeiling, kPtr})
              != id({kMobj, kPlayer, kCeiling, kPtr}),
          "swapping two struct sizes changes the id");

    // The C-versus-C++ divergence found while fixing this is itself a worked
    // example of the thing being detected, so it is pinned as one.
    check(id({224, 320, 128, 8}) != id({224, 272, 128, 8}),
          "the C and C++ views of player_t give different ids");

    // DOOM-0675: the signature now measures nine structs, not four values, so
    // the count is part of the layout too. A struct added at the end with a
    // size of zero bytes is not realistic, but a list that grows must not
    // collide with the shorter one.
    check(id({kMobj, kPlayer, kCeiling, kPtr, 0}) != id({kMobj, kPlayer, kCeiling, kPtr}),
          "a longer list of sizes gives a different id");

    // ---- SaveFormatSignature ----
    {
        char sig[SAVE_SIGNATURE_SIZE];
        char again[SAVE_SIGNATURE_SIZE];
        char other[SAVE_SIGNATURE_SIZE];

        std::memset(sig, 0x7f, sizeof(sig));
        sigf(sig, {kMobj, kPlayer, kCeiling, kPtr});

        check(std::strncmp(sig, "layout ", 7) == 0,
              "the field is tagged, so a human reading a .dsg can see what it is");
        check(std::strcmp(sig, "layout 15b84a72") == 0,
              "the worked-example layout formats to its known field text");

        // It must fit the fixed-width field with room for its terminator, or it
        // would run into the byte after it in the header.
        check(std::strlen(sig) == SAVE_SIGNATURE_SIZE - 1,
              "the field fills exactly its 16 bytes including the terminator");

        sigf(again, {kMobj, kPlayer, kCeiling, kPtr});
        check(std::memcmp(sig, again, SAVE_SIGNATURE_SIZE) == 0,
              "the same layout formats to the same bytes, so a save round-trips");

        sigf(other, {kMobj, kPlayer, kCeiling, 4});
        check(std::memcmp(sig, other, SAVE_SIGNATURE_SIZE) != 0,
              "a different layout formats to different bytes, so it is refused");
    }

    // A save written before this field existed has skill/episode/map bytes at
    // this offset instead. Those are small integers and cannot spell "layout ",
    // so the same comparison refuses them -- which is what makes the old files
    // fail cleanly rather than needing a separate check.
    {
        char sig[SAVE_SIGNATURE_SIZE];
        const char legacy[SAVE_SIGNATURE_SIZE] =
            { 2, 1, 1, 1, 0, 0, 0, 0, 0, '/', 0, 0, 'H', 0x7f, 0x1f, 5 };

        sigf(sig, {kMobj, kPlayer, kCeiling, kPtr});
        check(std::memcmp(sig, legacy, SAVE_SIGNATURE_SIZE) != 0,
              "a pre-signature save's header bytes cannot be mistaken for one");
    }

    return check_summary("save_signature");
}
