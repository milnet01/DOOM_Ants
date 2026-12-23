// vert_light_test.cpp — DOOM-0629: walls and floors follow their sector's live
// light in Solid and Ultra.
//
// Why this exists: the level mesh took each sector's lightlevel once, at build,
// and RB_UpdateMeshHeights refreshed heights and textures but never light. So
// flickering, flashing, strobing and glowing sectors, and light switches, did
// nothing to walls and floors in the 3D views, while sprites (built each frame)
// still flickered.
//
// Contract:
//   1  RB_LevelLight is lightlevel / 255, clamped to 0..1.
//   2  A wall, relief wall or filled step is lit through its sidedef; a floor or
//      ceiling cap through its vsector; any other vertex is not relit. A filled
//      step's vsector names its edge's sector, so it must not be used for light.
//   3  RB_UpdateMeshHeights refreshes light on both of its paths: the per-vertex
//      walk and both kinds of run (source scrape).
#include <cstdio>
#include <string>

#include "../vert_light.h"
#include "check_util.h"
#include "scrape_util.h"

namespace {

rb_vertex_t vert(int flags, int side, int sector)
{
    rb_vertex_t v = {};
    v.flags    = flags;
    v.vtexside = side;
    v.vsector  = sector;
    return v;
}

} // namespace

int main()
{
    // ---- 1: the clamp ------------------------------------------------------
    check_eq_dbl(RB_LevelLight(0), 0.0f, "1: lightlevel 0 is black");
    check_eq_dbl(RB_LevelLight(255), 1.0f, "1: lightlevel 255 is full");
    check_eq_dbl(RB_LevelLight(160), 160 / 255.0f, "1: lightlevel 160 is 160/255");
    check_eq_dbl(RB_LevelLight(-40), 0.0f, "1: a negative WAD lightlevel clamps to 0");
    check_eq_dbl(RB_LevelLight(4000), 1.0f, "1: a lightlevel over 255 clamps to 1");

    // ---- 2: which sector lights a vertex -----------------------------------
    {
        int idx = -1;
        rb_vertex_t wall = vert(0, 7, 3);
        check_eq_int(RB_VertLightSource(&wall, &idx), RB_LIGHT_FROM_SIDE, "2: a wall is lit through its sidedef");
        check_eq_int(idx, 7, "2: the wall's own sidedef");

        idx = -1;
        rb_vertex_t step = vert(RB_MESH_FLAT, 5, 9);
        check_eq_int(RB_VertLightSource(&step, &idx), RB_LIGHT_FROM_SIDE,
                     "2: a filled step is lit through its sidedef, not its edge sector");
        check_eq_int(idx, 5, "2: the step's own sidedef");

        idx = -1;
        rb_vertex_t cap = vert(RB_MESH_FLAT, -1, 4);
        check_eq_int(RB_VertLightSource(&cap, &idx), RB_LIGHT_FROM_SECTOR, "2: a floor cap is lit by its sector");
        check_eq_int(idx, 4, "2: the cap's own sector");

        rb_vertex_t other = vert(0, -1, 2);
        check_eq_int(RB_VertLightSource(&other, &idx), RB_LIGHT_NONE, "2: an untagged vertex is not relit");
    }

    // ---- 3: the per-tic update relights both paths (source scrape) ----------
    // The static wall runs go through update_static_run and the cap runs through
    // update_cap_run; the per-vertex walk is RB_UpdateMeshHeights' own loop. Each must call refresh_tex_light, which must call
    // vert_live_light.
    {
        const std::string src = scrape_read_stripped(DOOM_TESTS_ROOT "/r_mesh.c");
        auto calls_in = [&src](const char* head, const char* call) {
            const size_t fn  = src.find(head);
            const size_t end = src.find("\n}\n", fn);
            int calls = 0;
            for (size_t at = src.find(call, fn); fn != std::string::npos && at < end;
                 at = src.find(call, at + 1))
                calls++;
            return calls;
        };
        check(calls_in("static inline int refresh_tex_light(", "= vert_live_light(v);") == 1,
              "3: refresh_tex_light reads the live light");
        check(calls_in("static int update_static_run(", "refresh_tex_light(") >= 1,
              "3: the static wall runs refresh light (update_static_run)");
        check(calls_in("static int update_cap_run(", "refresh_tex_light(") >= 1,
              "3: the cap runs refresh light (update_cap_run)");
        check(calls_in("int RB_UpdateMeshHeights(", "refresh_tex_light(") >= 1,
              "3: the per-vertex walk refreshes light (RB_UpdateMeshHeights)");
        check(src.find("update_static_run(v, i, end, dst, shadow)") != std::string::npos,
              "3: RB_UpdateMeshHeights sends the static wall runs through update_static_run");
        // ...and vert_live_light takes its sector from vert_light.h, the part tested above.
        std::string live;
        check(scrape_body_of(src, "vert_live_light", &live)
                  && live.find("switch (RB_VertLightSource(v, &idx))") != std::string::npos,
              "3: vert_live_light picks each vertex's sector with RB_VertLightSource");
    }

    return check_summary("vert_light_test");
}
