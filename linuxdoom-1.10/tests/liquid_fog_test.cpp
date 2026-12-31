// liquid_fog_test.cpp -- DOOM-0316: which air has mist over a liquid, how thick, what colour.
//
// Contract (spec DOOM-0316 section 8):
//   1. Each liquid's flats give their own row; blood, SLIME* and dry floors give none.
//   2. Water adds density only: no glow and a white tint (INV-7).
//   3. Every row's largest tint channel is exactly 1 (INV-11).
//   4. The air in a pool takes the full density, and the mist thins to nothing at the reach.
//   5. Mist goes through an opening and never through a wall, however near (INV-8).
//   6. A gutter too narrow to hold a cell's centre still gives mist.
//   7. Where two liquids' mist meets, the thicker wins.
//   8. A cell without air has no mist and its neighbours' mean floor.
//   9. The engine builds the field whenever a fog-light bake starts (source scrape).
#include <algorithm>
#include <cmath>
#include <vector>

#include "../liquid_fog.h"
#include "wiring_util.h"

namespace {

rb_portal_t opening(float x1, float y1, float x2, float y2, int a, int b)
{
    return { 0.5f * (x1 + x2), 0.5f * (y1 + y2), x1, y1, x2, y2, a, b, 0.0f };
}

// One row of cells 64 units apart, the first centred on (0, 0).
struct Strip
{
    std::vector<int>                    sector;
    std::vector<float>                  floor;
    std::vector<const rb_liquid_fog_t*> rows;      // per sector
    std::vector<rb_portal_t>            portals;
    std::vector<float>                  out;

    void fill()
    {
        const int np = (int)portals.size(), ns = (int)rows.size();
        std::vector<int> first(ns + 1), list(2 * np + 1), scratch(ns);
        RB_SeepIndexSectors(portals.data(), np, ns, first.data(), list.data(), scratch.data());
        const rb_liquid_cells_t cells = { (int)sector.size(), 1, 0.0f, 0.0f, 64.0f, sector.data(), floor.data() };
        out.assign(sector.size() * 4, -1.0f);
        check(RB_LiquidAirFill(&cells, rows.data(), ns, portals.data(), np, first.data(), list.data(),
                               out.data()) == 1, "the fill ran");
    }
    float density(int c) const { return std::max(out[c * 4], std::max(out[c * 4 + 1], out[c * 4 + 2])); }
};

bool near(float a, float b) { return std::fabs(a - b) < 1e-6f; }

}  // namespace

int main()
{
    const rb_liquid_fog_t* slime = RB_LiquidFog("NUKAGE1");
    const rb_liquid_fog_t* lava  = RB_LiquidFog("LAVA1");
    const rb_liquid_fog_t* water = RB_LiquidFog("FWATER1");
    check(slime && lava && water && slime != lava && lava != water && slime != water,
          "1: slime, lava and water each have a row");
    if (!slime || !lava || !water)
        return check_summary("liquid_fog_test");

    // 1.
    check(RB_LiquidFog("NUKAGE3") == slime && RB_LiquidFog("nukage2") == slime && RB_LiquidFog("LAVA4") == lava &&
          RB_LiquidFog("FWATER4") == water && RB_LiquidFog("SWATER1") == water && RB_LiquidFog("SWATER4") == water,
          "1: every flat of a liquid gives its row");
    for (const char* dry : { "BLOOD1", "SLIME01", "SLIME08", "FLOOR0_1", "NUKAGE", "LAVA", "F_SKY1" })
        check(RB_LiquidFog(dry) == nullptr, "1: blood, SLIME and dry floors give no mist");

    // 2 and 3.
    check(water->glow == 0.0f && water->density > 0.0f, "2: water has mist and no glow");
    check(water->tint[0] == 1.0f && water->tint[1] == 1.0f && water->tint[2] == 1.0f, "2: water's tint is white");
    check(slime->glow == 4.0f && lava->glow == 1.0f, "slime and lava keep the fog gain they had");
    for (const rb_liquid_fog_t* r : { slime, lava, water })
        check(std::max(r->tint[0], std::max(r->tint[1], r->tint[2])) == 1.0f,
              "3: the largest tint channel is exactly 1");

    // 5. A pool, a floor beside it, and a sealed room that shares a wall with each: the
    // pool's edge at x = 96 is 32 units from the sealed room's cell and as near the floor's.
    {
        Strip s;
        s.sector  = { 2, 0, 1, 2 };
        s.floor   = { 0, 0, 0, 0 };
        s.rows    = { slime, nullptr, nullptr };
        s.portals = { opening(96, -32, 96, 32, 0, 1) };
        s.fill();
        check(s.density(2) > 0.0f, "5: the floor beside the pool gets mist");
        check(s.density(0) == 0.0f && s.density(3) == 0.0f, "5: a sealed room past the pool's wall gets none");
    }

    // 4 and 5. Sectors: 0 a slime pool, 1 the floor beside it through the opening at x = 160,
    // 2 a room on the pool's other side, behind a wall, 3 a room off the floor.
    {
        Strip s;
        s.sector  = { 2, 0, 0, 1, 1, 3, 3 };
        s.floor   = { 0, -24, -24, 0, 0, 0, 0 };
        s.rows    = { slime, nullptr, nullptr, nullptr };
        s.portals = { opening(160, -32, 160, 32, 0, 1), opening(288, -32, 288, 32, 1, 3) };
        s.fill();
        check(near(s.density(1), slime->density) && near(s.density(2), slime->density), "4: full density in the pool");
        check(near(s.density(3), slime->density * (1.0f - 32.0f / 128.0f)), "5: mist spills over the pool's edge");
        check(near(s.density(4), slime->density * (1.0f - 96.0f / 128.0f)), "4: and thins with distance");
        check(s.density(5) == 0.0f && s.density(6) == 0.0f, "4: past the reach there is none");
        check(near(s.out[1 * 4 + 0], slime->density * slime->tint[0]), "4: the mist takes the liquid's tint");
        check(s.out[1 * 4 + 3] == -24.0f && s.out[3 * 4 + 3] == 0.0f, "4: the mist lies on each cell's own floor");

        // Through a doorway: move the door close to the pool.
        s.sector = { 2, 0, 0, 3, 3, 3, 3 };
        s.portals = { opening(130, -32, 130, 32, 0, 1), opening(140, -32, 140, 32, 1, 3) };
        s.fill();
        check(near(s.density(3), slime->density * (1.0f - (10.0f + 52.0f) / 128.0f)),
              "5: mist goes on through the next opening");
    }

    // 6. A 16-unit gutter (sector 0) between two floors, with no cell of its own.
    {
        Strip s;
        s.sector  = { 1, 1, 2, 2 };
        s.floor   = { 0, 0, 0, 0 };
        s.rows    = { slime, nullptr, nullptr };
        s.portals = { opening(88, -32, 88, 32, 0, 1), opening(104, -32, 104, 32, 0, 2) };
        s.fill();
        check(near(s.density(1), slime->density * (1.0f - 24.0f / 128.0f)) &&
              near(s.density(2), slime->density * (1.0f - 24.0f / 128.0f)), "6: a narrow gutter gives mist on both sides");
    }

    // 7 and 8. Lava, a floor, slime; then two cells in a wall.
    {
        Strip s;
        s.sector  = { 0, 1, 2, -1, -1 };
        s.floor   = { -16, 0, -8, 999, 999 };
        s.rows    = { lava, nullptr, slime };
        s.portals = { opening(32, -32, 32, 32, 0, 1), opening(96, -32, 96, 32, 1, 2) };
        s.fill();
        check(near(s.out[1 * 4 + 1], slime->density * 0.75f), "7: slime, the thicker, wins the floor between");
        check(near(s.out[0], lava->density), "7: the lava keeps its own air");
        check(s.density(3) == 0.0f && s.out[3 * 4 + 3] == -8.0f, "8: a wall takes its neighbour's floor and no mist");
        check(s.out[4 * 4 + 3] == 0.0f, "8: deep in a wall the floor is a plain 0");
    }

    // 9.
    body_has("r_vulkan.cpp", "FogLightBakeBegin", "BuildLiquidAir();", "9: a fog-light bake rebuilds the mist");
    body_has("r_vulkan.cpp", "UploadSeepField", "x[kSeepXformMist]=0.0f;", "9: a new level starts with no mist");
    body_has("r_mesh.c", "RB_BuildLiquidAir", "sector[i]=geom[i].solid?-1:geom[i].sec;",
             "9: a wall or a shut door holds no mist");
    return check_summary("liquid_fog_test");
}
