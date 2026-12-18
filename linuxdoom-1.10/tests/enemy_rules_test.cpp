// enemy_rules_test.cpp — DOOM-0763 (full-review batch 9, lane A): the parts of
// lane A's fixes no test runs. A_Chase's unsigned shifts change no result gcc
// gives, so only the source can show them; P_SpawnPuff's wrapper is in
// p_mobj.c. The gated fixes run in enemy_actions_test and sight_divline_test.
// Each clause reads the source, whitespace ignored, as review_wiring_test.cpp.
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

    // R57: P_SpawnPuff (p_mobj.c, not linked here) passes its punch test on;
    // enemy_actions_test runs A_Tracer's call.
    has_in_order(body_of("p_mobj.c", "P_SpawnPuff"),
                 { "P_SpawnPuffWithSpark(x,y,z,attackrange!=MELEERANGE);" },
                 "R57: P_SpawnPuff still skips the spark after a punch");
    has_in_order(body_of("p_mobj.c", "P_SpawnPuffWithSpark"),
                 { "if(!spark)P_SetMobjState(th,S_PUFF3);" },
                 "R57: P_SpawnPuffWithSpark skips the spark only when told to");

    return check_summary("enemy_rules");
}
