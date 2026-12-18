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

    return check_summary("enemy_rules");
}
