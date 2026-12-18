// name_hash_test.cpp — DOOM-0757: the lump and texture lookups find the entry the original
// scan found.
//
// Why this exists: W_CheckNumForName and R_CheckTextureNumForName look names up through hash
// chains (name_hash.h). A WAD may carry one name many times, and a PWAD replaces the IWAD's art
// only because the LAST lump of a name wins; a texture's FIRST definition wins. A chain built in
// the wrong order still finds a name, just the wrong copy, which shows only as wrong art with a
// PWAD loaded.
//
// Contract:
//   1. W_NameKey keeps the first eight characters, upper-cased, zero-padded, with a ninth byte
//      of 0: for a 3-, 8- and 9-character name and a mixed-case one.
//   2. R_TextureKey does the same in eight bytes, for a 1-, 8- and 9-character name.
//   3. For every name in a table with duplicates, and for absent names, the chains give the
//      scan's answer: the last copy when the last wins (lumps), the first when the first
//      wins (textures). A small table and a large one, so chains are both short and shared.
//   4. Building twice gives the same answers, so a rebuild after a reload is safe.
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "../name_hash.h"
#include "check_util.h"

namespace {

std::string keyText(const char* key, int n)
{
    return std::string(key, (size_t)n);
}

void keys()
{
    char k9[9];
    W_NameKey("e1m", k9);
    check_eq_str(keyText(k9, 9), std::string("E1M\0\0\0\0\0\0", 9), "a 3-character lump name is padded");
    W_NameKey("LINEDEFS", k9);
    check_eq_str(keyText(k9, 9), std::string("LINEDEFS\0", 9), "an 8-character lump name fills the key");
    W_NameKey("SIDEDEFSX", k9);
    check_eq_str(keyText(k9, 9), std::string("SIDEDEFS\0", 9), "a 9-character lump name loses its ninth");
    W_NameKey("pLaYpAl", k9);
    check_eq_str(keyText(k9, 9), std::string("PLAYPAL\0\0", 9), "a mixed-case lump name is upper-cased");

    char k8[8];
    R_TextureKey("a", k8);
    check_eq_str(keyText(k8, 8), std::string("A\0\0\0\0\0\0\0", 8), "a 1-character texture name is padded");
    R_TextureKey("startan3", k8);
    check_eq_str(keyText(k8, 8), std::string("STARTAN3", 8), "an 8-character texture name fills the key");
    R_TextureKey("BigDoor2Extra", k8);
    check_eq_str(keyText(k8, 8), std::string("BIGDOOR2", 8), "a longer texture name keeps its first eight");
}

// A table of raw eight-byte names, as lumpinfo holds them.
struct Table { std::vector<std::string> names; };

void keyOf(const void* table, int i, char key[8])
{
    std::memcpy(key, static_cast<const Table*>(table)->names[(size_t)i].data(), 8);
}

std::string pad(const char* name)
{
    char k[9];
    W_NameKey(name, k);
    return std::string(k, 8);
}

// Every name in t, and three it lacks, finds the scan's answer through the chains.
bool agrees(const name_hash_t& h, const Table& t, int lastWins)
{
    bool ok = true;
    std::vector<std::string> probe = t.names;
    for (const char* absent : { "NOTHERE", "E9M9", "" })
        probe.push_back(pad(absent));
    for (const std::string& k : probe)
        ok = ok && NameHashFind(&h, &t, keyOf, k.data())
                       == NameScan(&t, (int)t.names.size(), keyOf, k.data(), lastWins);
    return ok;
}

void lookups(int lastWins)
{
    const char* what = lastWins ? "every lump name finds the scan's answer through the chains"
                                : "every texture name finds the scan's answer through the chains";
    Table t;
    for (const char* n : { "PLAYPAL", "THINGS", "E1M1", "THINGS", "LINEDEFS", "STARTAN3", "THINGS", "E1M2" })
        t.names.push_back(pad(n));
    name_hash_t h = { nullptr, nullptr, 0 };
    check(NameHashBuild(&h, &t, (int)t.names.size(), keyOf, lastWins) == 1, "the chains build");

    const int want = lastWins ? 6 : 1;
    check_eq_int(NameHashFind(&h, &t, keyOf, pad("things").data()), want,
                 lastWins ? "the last lump of a name wins" : "the first texture of a name wins");
    check_eq_int(NameScan(&t, (int)t.names.size(), keyOf, pad("things").data(), lastWins), want,
                 lastWins ? "the scan returns the last lump of a name" : "the scan returns the first texture of a name");
    check_eq_int(NameHashFind(&h, &t, keyOf, pad("e1m3").data()), -1, "an absent name is not found");
    check(agrees(h, t, lastWins), what);

    // Many names, a fifth of them repeated, so most chains hold more than one entry.
    Table big;
    for (int i = 0; i < 1000; i++)
    {
        char n[9];
        std::snprintf(n, sizeof n, "T%05d", i % 800);
        big.names.push_back(pad(n));
    }
    check(NameHashBuild(&h, &big, (int)big.names.size(), keyOf, lastWins) == 1, "the chains rebuild");
    check(agrees(h, big, lastWins), what);
    check_eq_int(NameHashFind(&h, &big, keyOf, pad("T00005").data()), lastWins ? 805 : 5,
                 "a repeated name in a large table resolves to the right copy");

    check(NameHashBuild(&h, &t, (int)t.names.size(), keyOf, lastWins) == 1, "the chains build again");
    check(agrees(h, t, lastWins), what);
    std::free(h.head);
    std::free(h.next);
}

}  // namespace

int main()
{
    keys();
    lookups(1);
    lookups(0);
    return check_summary("name_hash_test");
}
