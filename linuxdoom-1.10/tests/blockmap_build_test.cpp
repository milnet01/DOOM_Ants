// blockmap_build_test.cpp -- DOOM-0838: maps past the 1997 limits.
//
// blockmap_build.h makes the block table for a map whose BLOCKMAP lump is empty or
// too long for 16-bit offsets. A line missing from a block is a wall that things walk
// through there, so every block a line passes through must list it. The other fixes of
// the item are checked in the source, which wants a WAD to run.
#include <string>
#include <vector>

#include "../blockmap_build.h"
#include "wiring_util.h"

static std::vector<int> build(const std::vector<blockline_t>& l, blockgrid_t* g)
{
    *g = BlockGrid(l.data(), (int)l.size());
    std::vector<int> count(g->width * g->height);
    const int64_t size = BlockTableSize(l.data(), (int)l.size(), g, count.data());
    std::vector<int> table((size_t)size, -99);
    BlockTableFill(l.data(), (int)l.size(), g, count.data(), table.data());
    return table;
}

// Is line in the list of the block that holds x,y?
static bool listed(const std::vector<int>& t, const blockgrid_t& g, double x, double y, int line)
{
    const int bx = (int)((x - g.orgx) / BLOCKUNITS), by = (int)((y - g.orgy) / BLOCKUNITS);
    for (size_t at = (size_t)t[4 + by * g.width + bx]; t.at(at) != -1; at++)
        if (t[at] == line)
            return true;
    return false;
}

int main()
{
    blockgrid_t g;

    // Lines at every slant, over the whole coordinate range, and one of no length.
    std::vector<blockline_t> l = {
        { -32768, -32768, 32767, 32767 }, { 32767, -32768, -32768, 32767 },
        { 0, 0, 1000, 10 }, { 500, 900, 480, -900 }, { 64, 64, 64, 2000 },
        { -300, 120, 4000, 120 }, { 7, 7, 7, 7 },
    };
    unsigned seed = 1;
    for (int i = 0; i < 300; i++)
    {
        int v[4];
        for (int& c : v)
        {
            seed = seed * 1103515245u + 12345u;
            c = (int)((seed >> 8) % 6000) - 3000;
        }
        l.push_back({ v[0], v[1], v[2], v[3] });
    }
    std::vector<int> t = build(l, &g);
    check(t[2] == g.width && t[3] == g.height && t[0] == g.orgx, "the header is a BLOCKMAP lump's");

    int missing = 0;
    for (size_t i = 0; i < l.size(); i++)
        for (int s = 0; s <= 4000; s++)
        {
            const double f = s / 4000.0;
            missing += !listed(t, g, l[i].x1 + f * (l[i].x2 - l[i].x1),
                               l[i].y1 + f * (l[i].y2 - l[i].y1), (int)i);
        }
    check_eq_int(missing, 0, "every block a line passes through lists it");

    // Lists read in line order, stay inside the table, and fill it to the last entry.
    bool order = true;
    size_t used = 4 + (size_t)g.width * g.height;
    for (int b = 0; b < g.width * g.height; b++)
    {
        size_t at = (size_t)t[4 + b];
        order = order && at == used;
        for (; t.at(at) != -1; at++)
            order = order && (t[at + 1] == -1 || t[at + 1] > t[at]);
        used = at + 1;
    }
    check(order && used == t.size(), "each list is in line order and ends where the next begins");

    // A slanted line is not in every block of its box.
    t = build({ { 0, 0, 1280, 1280 } }, &g);
    check(!listed(t, g, 1200, 10, 0), "a block the line misses does not list it");

    t = build({}, &g);
    check(t.size() == 6 && t[4] == 5 && t[5] == -1, "a map with no lines gets one empty block");

    // --- its use, and the item's other limits ----------------------------------------
    body_has("p_setup.c", "P_LoadBlockMap", "if(count<4||count>0x10000)count=P_BuildBlockMap();",
             "an empty or over-long lump is replaced");
    in_order("p_setup.c", "P_SetupLevel", "P_LoadLineDefs(", "P_LoadBlockMap(",
             "the lines are there to build it from");
    body_has("p_setup.c", "P_SetSectorBoxes", "(int64_t)bbox[BOXRIGHT]+bbox[BOXLEFT]",
             "a sector's sound origin does not overflow far from the centre");
    body_lacks("r_data.c", "R_GenerateLookup", "I_Error", "a large texture of many patches does not end the game");
    in_order("d_main.c", "D_DoomMain", "D_LoadSettingsAndWads();", "D_RememberGame();",
             "a game is remembered once it has loaded");
    return check_summary("blockmap_build");
}
