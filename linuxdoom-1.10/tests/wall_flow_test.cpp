// wall_flow_test.cpp - DOOM-0851: a flowing picture carries on across the join of two walls.
//
// Contract:
//   1  Each wall starts where the wall before it stopped, whatever order the walls come in.
//   2  Walls with another picture never join, and a ring is cut once only.
//   3  At a vertex where several meet, the wall facing the same sector is followed, then the slot.
//   4  r_mesh.c gives a flowing wall that position in place of its own offset. (Source scrape:
//      emit_wall needs a level.)
#include <cmath>
#include <cstdio>
#include <string>

#ifndef DOOM_TESTS_ROOT
#define DOOM_TESTS_ROOT "."
#endif

#include "../wall_flow.h"
#include "check_util.h"
#include "scrape_util.h"

static bool is(float a, float b) { return std::fabs(a - b) < 1e-3f; }

int main()
{
    {
        // 0 -> 1 -> 2 -> 3, listed out of order.
        rb_flow_edge_t e[] = { { 1, 2, 30, 7, 0, 0, -1 }, { 0, 1, 20, 7, 0, 0, -1 }, { 2, 3, 5, 7, 0, 0, -1 } };
        check(RB_FlowWalls(e, 3, 4) == 1, "1: the run is placed");
        check(is(e[1].u, 0) && is(e[0].u, 20) && is(e[2].u, 50), "1: each wall starts where the last stopped");
    }
    {
        rb_flow_edge_t e[] = { { 0, 1, 20, 7, 0, 0, -1 }, { 1, 2, 30, 8, 0, 0, -1 } };
        RB_FlowWalls(e, 2, 3);
        check(is(e[0].u, 0) && is(e[1].u, 0), "2: another picture starts afresh");
    }
    {
        rb_flow_edge_t e[] = { { 0, 1, 10, 7, 0, 0, -1 }, { 1, 2, 20, 7, 0, 0, -1 }, { 2, 0, 30, 7, 0, 0, -1 } };
        RB_FlowWalls(e, 3, 3);
        check(is(e[0].u, 0) && is(e[1].u, 10) && is(e[2].u, 30), "2: a ring is cut once");
    }
    {
        // Both 0 and 1 end where 2 starts; 1 faces 2's sector though its slot differs.
        rb_flow_edge_t e[] = { { 0, 2, 10, 7, 4, 0, -1 }, { 1, 2, 20, 7, 5, 1, -1 }, { 2, 3, 30, 7, 5, 0, -1 } };
        RB_FlowWalls(e, 3, 4);
        check(is(e[2].u, 20), "3: the wall facing the same sector is followed");
        e[0].sector = 5;
        RB_FlowWalls(e, 3, 4);
        check(is(e[2].u, 10), "3: then the wall in the same slot");
    }
    {
        const std::string src = scrape_read_stripped(DOOM_TESTS_ROOT "/r_mesh.c");
        std::string body;
        check(scrape_body_of(src, "emit_wall", &body)
                  && body.find("if (!flow_start(seg, slot, texnum, &u0))") != std::string::npos,
              "4: emit_wall asks for the flowing position first");
        check(scrape_body_of(src, "RB_BuildLevelMesh", &body)
                  && body.find("flow_place_walls();") < body.find("emit_seg_walls("),
              "4: the walls are placed before any is built");
    }
    return check_summary("wall_flow_test");
}
