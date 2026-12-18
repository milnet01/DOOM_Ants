// seep_index_test.cpp — DOOM-0760: the seep flood's openings grouped by sector, capped.
//
// Why this exists: the flood relaxes every pair of openings in a sector and the rasteriser
// measures each cell against every opening of its sector, so a crafted WAD with one sector of
// tens of thousands of open segs stalled the level load. Each sector now keeps at most
// RB_SEEP_MAX_SECTOR_PORTALS openings; the most a stock map has is 275 (DOOM II MAP24).
//
// Contract:
//   1. Sector s's openings are list[first[s] .. first[s + 1]), in portal order, each opening
//      in both of its sectors' lists.
//   2. A sector of stock size keeps every opening, and so does one at the cap.
//   3. A sector past the cap keeps its first RB_SEEP_MAX_SECTOR_PORTALS openings; the count
//      left out is returned; the other sector of each opening keeps it.
//   4. The cap is far above the stock maximum.
//   5. RB_BuildSeepField indexes through RB_SeepIndexSectors (source scrape: it needs the
//      engine).
#include <string>
#include <vector>

#ifndef DOOM_TESTS_ROOT
#define DOOM_TESTS_ROOT "."
#endif

#include "../seep_index.h"
#include "check_util.h"
#include "scrape_util.h"

namespace {

struct Index
{
    std::vector<int> first, list;
    int              dropped;
};

// n openings, opening i joining sector 0 to sector 1 + i % others.
Index hub(int n, int others)
{
    std::vector<rb_portal_t> p(n);
    for (int i = 0; i < n; i++)
    {
        p[i]      = rb_portal_t{};
        p[i].secA = 0;
        p[i].secB = 1 + i % others;
    }
    const int numsectors = 1 + others;
    Index     x;
    std::vector<int> fill(numsectors);
    x.first.resize(numsectors + 1);
    x.list.resize(2 * n > 0 ? 2 * n : 1);
    x.dropped = RB_SeepIndexSectors(p.data(), n, numsectors, x.first.data(), x.list.data(), fill.data());
    return x;
}

// Sector s holds openings first..first + count - 1, in order.
bool holds(const Index& x, int s, int first, int count)
{
    if (x.first[s + 1] - x.first[s] != count) return false;
    for (int k = 0; k < count; k++)
        if (x.list[x.first[s] + k] != first + k) return false;
    return true;
}

}  // namespace

int main()
{
    const int cap = RB_SEEP_MAX_SECTOR_PORTALS;

    // 1 and 2.
    {
        const Index x = hub(275, 1);
        check(holds(x, 0, 0, 275) && holds(x, 1, 0, 275) && x.dropped == 0,
              "a sector of stock size keeps every opening, in order, in both its sectors");
    }
    {
        const Index x = hub(cap, 1);
        check(holds(x, 0, 0, cap) && x.dropped == 0, "a sector at the cap keeps every opening");
    }

    // 3. Sector 0 is past the cap; sectors 1 and 2 share its openings, well under it.
    {
        const Index x = hub(cap + 10, 2);
        check(holds(x, 0, 0, cap), "a sector past the cap keeps only its first openings");
        check_eq_int(x.dropped, 10, "the openings left out are counted");
        check(x.first[2] - x.first[1] == (cap + 10 + 1) / 2 && x.first[3] - x.first[2] == (cap + 10) / 2,
              "the other sector of each opening keeps it");
        check(x.list[x.first[1] + (cap + 10 + 1) / 2 - 1] == cap + 8,
              "a sector under the cap keeps openings the full sector left out");
    }

    // 4.
    check(cap >= 8 * 275, "the cap is far above the most openings any stock sector has");

    // 5.
    {
        const std::string src = scrape_strip_comments(scrape_read(DOOM_TESTS_ROOT "/r_mesh.c"));
        std::string body;
        check(scrape_body_of(src, "seep_index_sectors", &body)
                  && scrape_call_pos(body, "RB_SeepIndexSectors") != std::string::npos,
              "RB_BuildSeepField indexes its openings through RB_SeepIndexSectors");
    }
    return check_summary("seep_index_test");
}
