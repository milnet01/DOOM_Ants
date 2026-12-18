// cgun_dry_sound_test.cpp — the chaingun's shot sound, in A_FireCGun
// (p_pspr.c).
//
// The chaingun fires on two frames of each burst. With one bullet left the
// first frame spends it and the second has none, so it fires nothing. The
// 1997 code played the shot sound before the ammo check, so that empty
// frame still sounded like a shot. The sound comes after the check now. A
// sound changes nothing a demo's sync reads (S_StartSound draws from
// M_Random, not P_Random), so no demo rule applies.
//
// Single-TU include of p_pspr.c. Everything else it links against is
// stubbed; S_StartSound counts its calls.
#include "check_util.h"

#include <cstdlib>
#include <cstring>

// p_pspr.c is C, where an int converts to an enum silently; C++ refuses.
// Parse the enums' own headers first, then read each enum type as int for
// the rest, so the C file compiles here unchanged.
#include "../doomdef.h"
#include "../info.h"
#define statenum_t int
#define mobjtype_t int
#define ammotype_t int

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wwrite-strings"
#pragma GCC diagnostic ignored "-Wsign-compare"	// A_Saw's 1997 angle test
#include "../p_pspr.c"
#pragma GCC diagnostic pop

// ---- Stubs for what p_pspr.c links against ----
fixed_t		finesine[5*FINEANGLES/4];
fixed_t*	finecosine = &finesine[FINEANGLES/4];
GameMode_t	gamemode;
int		leveltime;
mobj_t*		linetarget;
state_t		states[NUMSTATES];
weaponinfo_t	weaponinfo[NUMWEAPONS];

static int	shot_sounds;

fixed_t FixedMul (fixed_t a, fixed_t b) { return (fixed_t)(((long long) a * b) >> FRACBITS); }
fixed_t P_AimLineAttack (mobj_t*, angle_t, fixed_t) { return 0; }
void P_DamageMobj (mobj_t*, mobj_t*, mobj_t*, int) {}
void P_LineAttack (mobj_t*, angle_t, fixed_t, fixed_t, int) {}
void P_NoiseAlert (mobj_t*, mobj_t*) {}
int P_Random (void) { return 0; }
boolean P_SetMobjState (mobj_t*, int) { return true; }
mobj_t* P_SpawnMobj (fixed_t, fixed_t, fixed_t, int) { return NULL; }
void P_SpawnPlayerMissile (mobj_t*, int) {}
int P_SubRandom (void) { return 0; }
angle_t R_PointToAngle2 (fixed_t, fixed_t, fixed_t, fixed_t) { return 0; }
void S_StartSound (void*, int sfx) { if (sfx == sfx_pistol) shot_sounds++; }

static player_t	pl;
static mobj_t	body;

// One chaingun frame with `bullets` in the clip; the shot sounds it made.
static int fire_frame (int bullets)
{
    std::memset (&pl, 0, sizeof (pl));
    std::memset (&body, 0, sizeof (body));
    pl.mo = &body;
    pl.readyweapon = wp_chaingun;
    weaponinfo[wp_chaingun].ammo = am_clip;
    pl.ammo[am_clip] = bullets;
    pl.psprites[ps_weapon].state = &states[S_CHAIN2];

    shot_sounds = 0;
    A_FireCGun (&pl, &pl.psprites[ps_weapon]);
    return shot_sounds;
}

int main ()
{
    check_eq_int (fire_frame (1), 1, "a frame with a bullet fires and sounds once");
    check_eq_int (pl.ammo[am_clip], 0, "the bullet is spent");
    check_eq_int (fire_frame (0), 0, "a frame with no bullet makes no shot sound");

    return check_summary ("cgun_dry_sound_test");
}
