// seep_flood_test.cpp — DOOM-0555: how far the fog's seep has to travel past a long opening.
//
// The search measures from opening to opening between their middles. A sky opening 1024 units
// wide with a doorway by one of its ends put that doorway half the opening's width too far,
// so the fog past it came out too thin. Long openings are now cut into pieces first.
//
// Contract:
//   1. A doorway beside one end of a wide sky opening is about the gap away from outdoor air.
//   2. The pieces of an opening cover it end to end, keep its sectors and its distance, and
//      none is longer than RB_SEEP_PIECE.
//   3. An opening no longer than a piece, or of no length, is one piece.
//   4. A room no route reaches stays at the search's far limit.
//   5. seep_collect_portals cuts openings through RB_SeepPieces and RB_SeepSplit, and leaves
//      a sector past RB_SEEP_SPLIT_MAX whole (source scrape: it needs the engine).
#include <cmath>
#include <vector>

#include "../seep_flood.h"
#include "wiring_util.h"

namespace {

const float kFar = 3072.0f;

rb_portal_t opening(float x1, float y1, float x2, float y2, int a, int b, float d)
{
    return { 0.5f * (x1 + x2), 0.5f * (y1 + y2), x1, y1, x2, y2, a, b, d };
}

std::vector<rb_portal_t> cut(const std::vector<rb_portal_t>& whole)
{
    std::vector<rb_portal_t> out;
    for (const rb_portal_t& w : whole)
    {
        const int    n  = RB_SeepPieces(w.x1, w.y1, w.x2, w.y2);
        const size_t at = out.size();
        out.resize(at + n);
        RB_SeepSplit(&w, n, &out[at]);
    }
    return out;
}

void flood(std::vector<rb_portal_t>& p, int sectors)
{
    std::vector<int> first(sectors + 1), list(2 * p.size()), fill(sectors);
    RB_SeepIndexSectors(p.data(), (int)p.size(), sectors, first.data(), list.data(), fill.data());
    check(RB_SeepFlood(p.data(), (int)p.size(), first.data(), list.data(), kFar) == 1, "the search ran");
}

}  // namespace

int main()
{
    // Sector 0 is outdoors, 1 a hall along its edge, 2 a room off the hall, 3 a sealed room.
    const std::vector<rb_portal_t> level = {
        opening(0, 0, 1024, 0, 0, 1, 0.0f),
        opening(0, 128, 64, 128, 1, 2, kFar),
        opening(5000, 5000, 5064, 5000, 3, 3, kFar),
    };

    // 1 and 4.
    {
        std::vector<rb_portal_t> p = cut(level);
        flood(p, 4);
        check(std::fabs(p[p.size() - 2].d - 128.0f) < 1.0f, "the doorway is as far as the gap to the opening");
        check_eq_int((int)p.back().d, (int)kFar, "a sealed room stays at the far limit");

        std::vector<rb_portal_t> w = level;
        flood(w, 4);
        check(w[1].d > 480.0f, "whole, the opening put it half its width away");
    }

    // 2.
    {
        const rb_portal_t w = opening(10, 20, 310, 420, 5, 6, 7.0f);   // 500 long
        const std::vector<rb_portal_t> p = cut({ w });
        check_eq_int((int)p.size(), 8, "500 units make eight pieces");
        check(p.front().x1 == w.x1 && p.front().y1 == w.y1 && p.back().x2 == w.x2 && p.back().y2 == w.y2,
              "the pieces start and end where the opening does");
        for (size_t i = 0; i < p.size(); i++)
        {
            check(std::hypot(p[i].x2 - p[i].x1, p[i].y2 - p[i].y1) <= RB_SEEP_PIECE + 0.01f, "no piece is too long");
            check(p[i].secA == 5 && p[i].secB == 6 && p[i].d == 7.0f, "a piece keeps its sectors and distance");
            check(i == 0 || (p[i].x1 == p[i - 1].x2 && p[i].y1 == p[i - 1].y2), "the pieces meet");
        }
    }

    // 3.
    check_eq_int(RB_SeepPieces(0, 0, 64, 0), 1, "a piece's length is one piece");
    check_eq_int(RB_SeepPieces(0, 0, 65, 0), 2, "a little more is two");
    check_eq_int(RB_SeepPieces(3, 3, 3, 3), 1, "no length is one piece");

    // 5.
    body_has("r_mesh.c", "seep_piece_count",
             "if(pieces[p->secA]>RB_SEEP_SPLIT_MAX||pieces[p->secB]>RB_SEEP_SPLIT_MAX)return1;"
             "returnRB_SeepPieces(p->x1,p->y1,p->x2,p->y2);",
             "a sector past the limit keeps its openings whole");
    body_has("r_mesh.c", "seep_collect_portals", "constintk=seep_piece_count(&whole,pieces);RB_SeepSplit(&whole,k,portals+n);",
             "the engine cuts its openings");
    return check_summary("seep_flood_test");
}
