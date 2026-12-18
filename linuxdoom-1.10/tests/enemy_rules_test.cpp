// enemy_rules_test.cpp — DOOM-0763 (full-review batch 9, lane A): monster and
// sight fixes in p_enemy.c, p_sight.c and p_mobj.c. Each fix changes the
// game, so a demo keeps id's 1997 rule (DEMO_KEEPS_1997_RULES, doomstat.h) and
// normal play gets the fix. The playsim needs a whole level to run, so each
// clause reads the source and requires both branches, whitespace ignored.
// Method as review_wiring_test.cpp.
//
// Build/run: `make test` (from linuxdoom-1.10/). No WAD, no GPU.
#include "wiring_util.h"

#include <string>

// The body of `fn` in `file`, stripped of comments and whitespace, or "".
static std::string body_of(const char* file, const char* fn)
{
    std::string b;
    if (!get_body(file, scrape_strip_code(slurp(file)), fn, &b))
        return "";
    return nows(b);
}

// `body` holds each of `parts` in order.
static void has_in_order(const std::string& body, std::initializer_list<const char*> parts,
                         const char* what)
{
    size_t at = 0;
    for (const char* p : parts)
    {
        const size_t f = body.find(p, at);
        if (f == std::string::npos)
        {
            std::printf("  FAIL: %s: missing \"%s\"\n", what, p);
            g_failures++;
            return;
        }
        at = f + std::string(p).size();
    }
}

int main()
{
    // R59: the turn toward movedir shifts unsigned values, not a signed int
    // past its top bit.
    has_in_order(body_of("p_enemy.c", "A_Chase"),
                 { "actor->angle&=(7u<<29);", "delta=actor->angle-((angle_t)actor->movedir<<29);" },
                 "R59: A_Chase's 45-degree turn shifts unsigned values");

    // R56: a cube whose flight count comes out 0 or less arrives at its next
    // count in normal play; a demo keeps id's count.
    has_in_order(body_of("p_enemy.c", "A_BrainSpit"),
                 { "newmobj->reactiontime=((targ->y-mo->y)/newmobj->momy)/newmobj->state->tics;",
                   "if(!DEMO_KEEPS_1997_RULES&&newmobj->reactiontime<1)newmobj->reactiontime=1;" },
                 "R56: A_BrainSpit gives a cube at least one tic count of flight");

    // R57: the revenant tracer's smoke puff always shows its spark in normal
    // play, not only when the last line attack was not a punch.
    has_in_order(body_of("p_enemy.c", "A_Tracer"),
                 { "if(DEMO_KEEPS_1997_RULES)P_SpawnPuff(actor->x,actor->y,actor->z);",
                   "elseP_SpawnPuffWithSpark(actor->x,actor->y,actor->z,true);" },
                 "R57: A_Tracer's puff does not read the last line attack's range");
    has_in_order(body_of("p_mobj.c", "P_SpawnPuff"),
                 { "P_SpawnPuffWithSpark(x,y,z,attackrange!=MELEERANGE);" },
                 "R57: P_SpawnPuff still skips the spark after a punch");
    has_in_order(body_of("p_mobj.c", "P_SpawnPuffWithSpark"),
                 { "if(!spark)P_SetMobjState(th,S_PUFF3);" },
                 "R57: P_SpawnPuffWithSpark skips the spark only when told to");

    // R108: A_BrainScream's base height is 128 map units, as A_BrainExplode's.
    has_in_order(body_of("p_enemy.c", "A_BrainScream"),
                 { "if(DEMO_KEEPS_1997_RULES)z=128+P_Random()*2*FRACUNIT;",
                   "elsez=128*FRACUNIT+P_Random()*2*FRACUNIT;" },
                 "R108: A_BrainScream's base height is 128 map units in normal play");

    // C141: the DOOM-0672 fixes to id's slips keep id's code in a demo.
    has_in_order(body_of("p_sight.c", "P_DivlineSide"),
                 { "if(DEMO_KEEPS_1997_RULES){if(x==node->y)return2;}elseif(y==node->y)return2;" },
                 "C141: P_DivlineSide keeps id's x==node->y in a demo");
    has_in_order(body_of("p_enemy.c", "A_VileTarget"),
                 { "if(DEMO_KEEPS_1997_RULES)fog=P_SpawnMobj(actor->target->x,actor->target->x,",
                   "elsefog=P_SpawnMobj(actor->target->x,actor->target->y," },
                 "C141: A_VileTarget keeps id's x-for-y spawn in a demo");
    has_in_order(body_of("p_enemy.c", "A_BrainExplode"),
                 { "if(DEMO_KEEPS_1997_RULES)z=128+P_Random()*2*FRACUNIT;",
                   "elsez=128*FRACUNIT+P_Random()*2*FRACUNIT;" },
                 "C141: A_BrainExplode keeps id's raw 128 in a demo");

    // C142: an arch-vile raises a crushed corpse (height and radius 0) at its
    // full size in normal play, and tests the fit at that size.
    has_in_order(body_of("p_enemy.c", "PIT_VileCheck"),
                 { "if(DEMO_KEEPS_1997_RULES){corpsehit->height<<=2;",
                   "corpsehit->height=thing->info->height;corpsehit->radius=thing->info->radius;check=P_CheckPosition(corpsehit,corpsehit->x,corpsehit->y);" },
                 "C142: PIT_VileCheck tests the fit at the raised size");
    has_in_order(body_of("p_enemy.c", "A_VileChase"),
                 { "if(DEMO_KEEPS_1997_RULES)corpsehit->height<<=2;else{corpsehit->height=info->height;corpsehit->radius=info->radius;}" },
                 "C142: A_VileChase raises a corpse at its full size");

    // C144: a pain elemental spawns no lost soul past a wall in normal play.
    has_in_order(body_of("p_enemy.c", "A_PainShootSkull"),
                 { "if(!DEMO_KEEPS_1997_RULES&&!P_SkullPathClear(actor,x,y,z))return;",
                   "newmobj=P_SpawnMobj(x,y,z,MT_SKULL);" },
                 "C144: A_PainShootSkull checks the path before it spawns the soul");
    has_in_order(body_of("p_enemy.c", "PIT_SkullPathClear"),
                 { "ML_TWOSIDED", "ML_BLOCKING|ML_BLOCKMONSTERS", "P_LineOpening(ld);" },
                 "C144: a one-sided, blocking or too-small line stops the soul");

    return check_summary("enemy_rules");
}
