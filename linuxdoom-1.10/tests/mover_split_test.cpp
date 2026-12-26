// mover_split_test.cpp — DOOM-0808: the level mesh's still triangles come first.
//
// Why this exists: the ray-traced view puts triangles [0, numstill) in a structure that never
// updates. A door's triangle left among them would stand still in the picture until the
// renderer noticed, and a triangle parted from its subsector id would take another room's light.
//
// Contract:
//   1. Every triangle with a corner on a plane of a marked sector comes after every other one,
//      and the return value is how many others there are.
//   2. The moving ones lie a sector at a time, and *starts names where each sector's begin.
//      Within a lot the order is kept, and each triangle keeps its corners and its id.
//   3. A sector's mark counts only for a corner that follows a plane (vplane not NONE).
//   4. No moves table: nothing changes, and 0 and no lots come back.
//   5. The shaders read a hit's triangle and kind only through HIT_PRIM and HIT_KIND, which
//      undo r_vulkan.cpp's TlasIndex packing (source scrape: it needs a GPU).
#include <string>
#include <vector>

#ifndef DOOM_TESTS_ROOT
#define DOOM_TESTS_ROOT "."
#endif

#include "../mover_split.h"
#include "check_util.h"
#include "scrape_util.h"

namespace {

struct Mesh
{
    std::vector<rb_vertex_t> v;
    std::vector<int>         ss;
};

// One triangle, its id and its corners' x naming it; corner `c` follows `plane` of `sec`.
void add(Mesh& m, int id, int c, int sec, int plane)
{
    for (int k = 0; k < 3; k++)
    {
        rb_vertex_t v = {};
        v.x      = (float)(id * 10 + k);
        v.vplane = RB_PLANE_NONE;
        if (k == c) { v.vsector = sec; v.vplane = plane; }
        m.v.push_back(v);
    }
    m.ss.push_back(id);
}

Mesh sample()
{
    Mesh m;
    add(m, 0, 0, 1, RB_PLANE_CEIL);         // sector 1 moves
    add(m, 1, 0, 0, RB_PLANE_FLOOR);
    add(m, 2, 2, 1, RB_PLANE_FLOOR_STEP);   // its last corner alone moves
    add(m, 3, 1, 1, RB_PLANE_NONE);         // names sector 1 but follows no plane
    add(m, 4, 1, 2, RB_PLANE_FLOOR);
    add(m, 5, 1, 1, RB_PLANE_FLOOR);
    return m;
}

std::string order(const Mesh& m)
{
    std::string s;
    for (size_t t = 0; t < m.ss.size(); t++)
    {
        s += std::to_string(m.ss[t]);
        for (int k = 0; k < 3; k++)
            if (m.v[t * 3 + k].x != (float)(m.ss[t] * 10 + k))
                s += '!';
    }
    return s;
}

} // namespace

int main()
{
    int* starts = nullptr;
    int  n = -1;
    {
        const unsigned char moves[3] = { 0, 1, 0 };
        Mesh m = sample();
        check_eq_int(RB_SplitMovers(m.v.data(), m.ss.data(), 6, moves, &starts, &n), 3, "three triangles are still");
        check_eq_str(order(m), std::string("134025"), "still ones first, order, corners and ids kept");
        check(n == 1 && starts && starts[0] == 3, "one lot, after the still ones");
        std::free(starts);
    }
    {
        const unsigned char moves[3] = { 1, 1, 1 };
        Mesh m = sample();
        add(m, 6, 0, 0, RB_PLANE_CEIL);
        check_eq_int(RB_SplitMovers(m.v.data(), m.ss.data(), 7, moves, &starts, &n), 1, "one triangle is still");
        check_eq_str(order(m), std::string("3160254"), "a sector at a time, order kept within each");
        check(n == 3 && starts && starts[0] == 1 && starts[1] == 3 && starts[2] == 6, "each sector's lot is named");
        std::free(starts);
    }
    {
        const unsigned char moves[3] = { 0, 0, 0 };
        Mesh m = sample();
        check_eq_int(RB_SplitMovers(m.v.data(), m.ss.data(), 6, moves, &starts, &n), 6, "nothing marked: all still");
        check_eq_str(order(m), std::string("012345"), "nothing marked: order unchanged");
        check(n == 0 && !starts, "nothing marked: no lots");
    }
    {
        Mesh m = sample();
        check_eq_int(RB_SplitMovers(m.v.data(), m.ss.data(), 6, nullptr, &starts, &n), 0, "no table: none known still");
        check_eq_str(order(m), std::string("012345"), "no table: order unchanged");
        check(n == 0 && !starts, "no table: no lots");
    }
    for (const char* f : { DOOM_TESTS_ROOT "/shaders/pathtrace.comp", DOOM_TESTS_ROOT "/shaders/bake.comp" })
    {
        const std::string src = scrape_strip_comments(scrape_read(f));
        std::printf("  %s\n", f);
        check(src.find("HIT_PRIM(rq, true)") != std::string::npos, "hits are read through HIT_PRIM");
        check(src.find("PrimitiveIndexEXT") == std::string::npos
                  && src.find("InstanceCustomIndexEXT") == std::string::npos,
              "no raw primitive or custom index is read");
    }
    return check_summary("mover_split_test");
}
