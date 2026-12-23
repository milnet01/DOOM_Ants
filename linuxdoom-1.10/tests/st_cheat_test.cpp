// st_cheat_test.cpp -- DOOM-0743: every status bar cheat, typed key by key through the
// real ST_Responder, does what it did as a chain of ifs.
//
// Build/run: `make test` (from linuxdoom-1.10/). No WAD, no display.
// CHEAT_TRACE=<file> also writes the player's state after every key of a long mixed
// typing run, so two builds of st_stuff.c can be compared.
#include "check_util.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

extern "C" {
#include "../i_system.h"
#include "../w_wad.h"
#include "../z_zone.h"
}
// st_stuff.c is C, and C++ does not convert a void* lump by itself. Nothing here loads art.
struct AnyLump { template<class T> operator T*() const { return nullptr; } };
#define W_CacheLumpName(n, t) AnyLump{}
#define W_CacheLumpNum(n, t) AnyLump{}
#define _Static_assert static_assert
extern "C" {
// single-TU: the engine sources are built into the test on purpose, so it needs no link.
#define rcsid cheat_rcsid
#include "../m_cheat.c"
#undef rcsid
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wwrite-strings"
#include "../st_stuff.c"
#pragma GCC diagnostic pop
}

// --- What st_stuff.c calls or reads elsewhere. ---
static std::string g_events;   // the cheat's calls into the rest of the game
extern "C" {
player_t      players[MAXPLAYERS];
int           consoleplayer;
boolean       deathmatch;
boolean       netgame;
boolean       automapactive;
GameMode_t    gamemode;
skill_t       gameskill;
weaponinfo_t  weaponinfo[NUMWEAPONS];
byte*         screens[5];
int           SCREENWIDTH = 320;
int           WIDESCREENDELTA;

void S_ChangeMusic (int num, int looping)
{
    g_events += " music " + std::to_string(num) + "," + std::to_string(looping);
}
void G_DeferedInitNew (skill_t skill, int episode, int map)
{
    g_events += " new " + std::to_string((int)skill) + "," + std::to_string(episode)
              + "," + std::to_string(map);
}
boolean P_GivePower (player_t* player, int power)
{
    g_events += " give " + std::to_string(power);
    player->powers[power] = 1;
    return true;
}
// A WAD without any map ending in 9, so the missing-map path runs.
int W_CheckNumForName (char* name) { return name[strlen(name) - 1] == '9' ? -1 : 0; }
int W_GetNumForName (char*) { return 0; }
int M_Random (void) { return 0; }
angle_t R_PointToAngle2 (fixed_t, fixed_t, fixed_t, fixed_t) { return 0; }
void I_SetPalette (byte*) {}
void* Z_Malloc (int size, int, void*) { return calloc(1, size); }
void V_CopyRect (int, int, int, int, int, int, int, int) {}
void V_DrawPatch (int, int, int, patch_t*) {}
void STlib_init (void) {}
void STlib_initNum (st_number_t*, int, int, patch_t**, int*, boolean*, int) {}
void STlib_updateNum (st_number_t*, boolean) {}
void STlib_initPercent (st_percent_t*, int, int, patch_t**, int*, boolean*, patch_t*) {}
void STlib_updatePercent (st_percent_t*, boolean) {}
void STlib_initMultIcon (st_multicon_t*, int, int, patch_t**, int*, boolean*) {}
void STlib_updateMultIcon (st_multicon_t*, boolean) {}
void STlib_initBinIcon (st_binicon_t*, int, int, patch_t*, boolean*, boolean*) {}
void STlib_updateBinIcon (st_binicon_t*, boolean) {}
}

namespace {

mobj_t g_mo;

// A fresh player, game and set of half-typed cheats.
void reset(GameMode_t mode, bool net)
{
    cheatseq_t* all[] = { &cheat_god, &cheat_ammonokey, &cheat_ammo, &cheat_mus,
                          &cheat_noclip, &cheat_commercial_noclip, &cheat_choppers,
                          &cheat_mypos, &cheat_clev };
    for (cheatseq_t* c : all) c->p = NULL;
    for (cheatseq_t& c : cheat_powerup) c.p = NULL;
    char drop[3];
    cht_GetParam(&cheat_mus, drop, sizeof drop);
    cht_GetParam(&cheat_clev, drop, sizeof drop);

    memset(&players[0], 0, sizeof players[0]);
    memset(&g_mo, 0, sizeof g_mo);
    g_mo.health = 40;
    g_mo.angle = 0x40000000u;
    g_mo.x = 0x100000;
    g_mo.y = 0x200000;
    plyr = &players[0];
    plyr->mo = &g_mo;
    plyr->health = 40;
    for (int i = 0; i < NUMAMMO; i++) plyr->maxammo[i] = 200 + i;
    gamemode = mode;
    netgame = net;
    gameskill = sk_nightmare;
    g_events.clear();
}

void press(int key)
{
    event_t ev = {};
    ev.type = ev_keydown;
    ev.data1 = key;
    ST_Responder(&ev);
}

void type(const char* keys)
{
    while (*keys) press((unsigned char)*keys++);
}

const char* message() { return plyr->message ? plyr->message : ""; }

std::string state()
{
    std::string s = "cheats " + std::to_string(plyr->cheats)
        + " health " + std::to_string(plyr->health) + "/" + std::to_string(g_mo.health)
        + " armor " + std::to_string(plyr->armorpoints) + "," + std::to_string(plyr->armortype)
        + " own";
    for (int i = 0; i < NUMWEAPONS; i++) s += " " + std::to_string((int)plyr->weaponowned[i]);
    s += " ammo";
    for (int i = 0; i < NUMAMMO; i++) s += " " + std::to_string(plyr->ammo[i]);
    s += " cards";
    for (int i = 0; i < NUMCARDS; i++) s += " " + std::to_string((int)plyr->cards[i]);
    s += " powers";
    for (int i = 0; i < NUMPOWERS; i++) s += " " + std::to_string(plyr->powers[i]);
    return s + " msg " + message() + " events" + g_events;
}

void said(const char* cheat, const char* want)
{
    char what[120];
    std::snprintf(what, sizeof what, "%s says \"%s\"", cheat, want);
    check(!std::strcmp(message(), want), what);
}

void checkEachCheat()
{
    reset(registered, false);
    type("iddqd");
    said("iddqd", STSTR_DQDON);
    check(plyr->cheats == CF_GODMODE && plyr->health == 100 && g_mo.health == 100,
          "iddqd turns god mode on at full health, in nightmare too");
    type("iddqd");
    said("iddqd twice", STSTR_DQDOFF);
    check(plyr->cheats == 0, "a second iddqd turns it off");

    reset(registered, false);
    type("idfa");
    said("idfa", STSTR_FAADDED);
    check(plyr->armorpoints == 200 && plyr->weaponowned[wp_bfg] && plyr->ammo[1] == 201
              && !plyr->cards[0], "idfa gives the arsenal and no keys");

    reset(registered, false);
    type("idkfa");
    said("idkfa", STSTR_KFAADDED);
    check(plyr->weaponowned[wp_bfg] && plyr->cards[0] && plyr->cards[NUMCARDS - 1],
          "idkfa gives the arsenal and every key");

    for (const char* clip : { "idspispopd", "idclip" })
    {
        reset(registered, false);
        type(clip);
        said(clip, STSTR_NCON);
        check(plyr->cheats == CF_NOCLIP, "noclip turns on");
        type(clip);
        said(clip, STSTR_NCOFF);
        check(plyr->cheats == 0, "and off again");
    }

    const char power[] = "vsiral";
    for (int i = 0; i < 6; i++)
    {
        const std::string keys = std::string("idbehold") + power[i];
        reset(registered, false);
        type(keys.c_str());
        said(keys.c_str(), STSTR_BEHOLDX);
        check(g_events == " give " + std::to_string(i), "the power is given");
        type(keys.c_str());
        check(plyr->powers[i] == (i == pw_strength ? 0 : 1), "typed again it ends the power");
    }

    reset(registered, false);
    type("idbehold");
    said("idbehold", STSTR_BEHOLD);

    reset(registered, false);
    type("idchoppers");
    said("idchoppers", STSTR_CHOPPERS);
    check(plyr->weaponowned[wp_chainsaw] && plyr->powers[pw_invulnerability] == 1,
          "idchoppers gives the chainsaw and invulnerability");

    reset(registered, false);
    type("idmypos");
    said("idmypos", "ang=0x40000000;x,y=(0x100000,0x200000)");

    reset(registered, false);
    type("idmus12");
    said("idmus12", STSTR_MUS);
    check(g_events == " music " + std::to_string(mus_e1m1 + 1) + ",1", "idmus12 plays E1M2's track");
    reset(commercial, false);
    type("idmus12");
    check(g_events == " music " + std::to_string(mus_runnin + 11) + ",1", "DOOM II counts tracks");

    reset(registered, false);
    type("idclev23");
    said("idclev23", STSTR_CLEV);
    check(g_events == " new " + std::to_string((int)sk_nightmare) + ",2,3",
          "idclev warps at the current skill");
    reset(commercial, false);
    type("idclev12");
    check(g_events == " new " + std::to_string((int)sk_nightmare) + ",1,12", "DOOM II takes a map");

    for (const char* keys : { "iddqd", "idfa", "idkfa", "idmus12", "idspispopd", "idclip",
                              "idbeholdv", "idbehold", "idchoppers", "idmypos", "idclev23" })
    {
        reset(registered, true);
        const std::string before = state();
        type(keys);
        check(state() == before, "no cheat works in a netgame");
        // Keys seen in a netgame do not count toward a cheat.
        netgame = true;
        reset(registered, true);
        type("iddq");
        netgame = false;
        type("d");
        check(plyr->cheats == 0, "a netgame's keys are not remembered");
    }
}

// A long run of whole cheats, halves of cheats and stray keys, in every game mode. It
// writes the state after each key, so any change to which keys a cheat sees shows.
void writeTrace(FILE* out)
{
    const char* parts[] = { "iddqd", "idfa", "idkfa", "idmus", "idspispopd", "idclip",
        "idbehold", "idbeholdv", "idbeholds", "idbeholdi", "idbeholdr", "idbeholda",
        "idbeholdl", "idchoppers", "idclev", "idmypos", "id", "i", "d", "q", "f", "a", "k",
        "v", "s", "r", "l", "b", "c", "h", "o", "0", "1", "2", "3", "9" };
    const GameMode_t modes[] = { shareware, registered, retail, commercial };
    uint32_t seed = 12345u;
    auto rnd = [&seed](uint32_t n) { seed = seed * 1664525u + 1013904223u; return (seed >> 8) % n; };
    for (int run = 0; run < 400; run++)
    {
        reset(modes[run % 4], run % 13 == 12);
        for (int i = 0; i < 60; i++)
        {
            const char* p = parts[rnd(sizeof parts / sizeof *parts)];
            size_t n = std::strlen(p);
            if (rnd(4) == 0) n = 1 + rnd((uint32_t)n);   // a cheat cut short
            for (size_t k = 0; k < n; k++)
            {
                press((unsigned char)p[k]);
                std::fprintf(out, "%d %c %s\n", run, p[k], state().c_str());
            }
        }
    }
}

}  // namespace

int main()
{
    checkEachCheat();
    if (const char* path = std::getenv("CHEAT_TRACE"))
        if (FILE* f = std::fopen(path, "w"))
        {
            writeTrace(f);
            std::fclose(f);
        }
    return check_summary("st_cheat");
}
