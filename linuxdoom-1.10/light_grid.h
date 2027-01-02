// light_grid.h — DOOM-0652 B1: the rasterised view's shared light grid.
//
// Every raster light fades to exactly nothing at a finite range, and every cell of a
// 2D grid (the seep field's) lists every light whose range reaches it. The shaders
// (raster_lights.glsl) find a point's cell from its world position and sum that cell's
// list, so a light is
// either on both sides of any line in the world or contributes zero at it: no light
// stops at a BSP split (spec INV-1).
//
// Functions that read no engine state, so tests/light_grid_test.cpp can check them
// without the engine. BuildDynLists reuses a static scratch buffer between calls, so
// call it from one thread only.
// The falloff here mirrors raster_lights.glsl's; shader_mirror_test.cpp holds the
// constants equal.
#ifndef LIGHT_GRID_H
#define LIGHT_GRID_H

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <utility>
#include <vector>

#include "nee_sampling.h"   // DOOM-0653: the lists' layout and nee_build_cdf
#include "seep_dist.h"   // RB_SeepPointSegDist (B2's wall range test)

namespace lgrid {

// How far from a raster light its falloff stays soft (world units). MUST equal
// raster_lights.glsl's RASTER_LIGHT_RADIUS (shader_mirror_test.cpp).
static const float RASTER_LIGHT_RADIUS = 16.0f;
// A light's range is where its peak channel times the falloff drops to this. One
// constant scene-wide, so two lights of equal strength reach equally far (spec 4.2).
static const float RASTER_LIGHT_CUTOFF = 0.01f;
// A static light floats LIFT off its own face, so that face's wall does not shadow it, and
// lights only what stands PLANE or more off the face: a face gives itself no light
// (DOOM-0868). PLANE also covers a packed normal's rounding. MUST equal raster_lights.glsl's.
static constexpr float RASTER_LIGHT_LIFT  = 2.0f;
static constexpr float RASTER_LIGHT_PLANE = 3.0f;
// No light reaches further than this. The window is evaluated against the capped range,
// so a cap shortens the glow smoothly rather than cutting it.
static const float RASTER_LIGHT_MAXRANGE = 512.0f;
// Lights listed per cell. Sized from the worst cell over every IWAD map (spec 7 B1),
// with room above it for the moving lights a cell takes each frame. The load log prints
// each map's worst cell and any overflow.
static const uint32_t RASTER_CELL_LIGHTS = 128;

// DOOM-0868: a static light's last word, unpackSnorm4x8 in raster_lights.glsl. Three signed
// bytes: the summed normal of its faces over its length, 2 * area; faces that look every way
// sum to nothing. The fourth: the radius of a disc of its area in world units, 0 to 127, which
// softens its falloff, because close to a big panel most of it is far away.
inline uint32_t PackLightFacing(float nx, float ny, float nz, float area)
{
    const float len = 2.0f * area;
    const float n[3] = { nx, ny, nz };
    uint32_t w = 0u;
    for (int k = 0; k < 3; k++)
    {
        const float v = len > 0.0f ? std::min(std::max(n[k] / len, -1.0f), 1.0f) : 0.0f;
        w |= (uint32_t)(uint8_t)(int8_t)std::lround(v * 127.0f) << (8 * k);
    }
    const float r = std::min(std::sqrt(std::max(area, 0.0f) / 3.14159265f), 127.0f);
    return w | (uint32_t)std::lround(r) << 24;
}

// The falloff raster_lights.glsl applies before the window, 1 / (1 + d^2 / radius^2) for a
// light no bigger than the radius. size is a bigger light's own (PackLightFacing).
inline float RasterAtt(float d2, float size = 0.0f)
{
    const float R2 = RASTER_LIGHT_RADIUS * RASTER_LIGHT_RADIUS;
    return R2 / (std::max(R2, size * size) + d2);
}

// clamp(1 - (d/R)^4, 0, 1)^2: 1 at the light, and value and slope both 0 at R.
inline float RasterWindow(float d, float R)
{
    if (!(R > 0.0f)) return 0.0f;
    const float q  = d / R;
    const float q2 = q * q;
    const float t  = std::min(std::max(1.0f - q2 * q2, 0.0f), 1.0f);
    return t * t;
}

// The range of a light whose brightest channel is `peak`: where peak * RasterAtt(d)
// falls to the cutoff, capped. 0 means the light is too faint to list at all.
inline float RasterLightRange(float peak)
{
    if (!(peak > RASTER_LIGHT_CUTOFF)) return 0.0f;
    const float R = RASTER_LIGHT_RADIUS * std::sqrt(peak / RASTER_LIGHT_CUTOFF - 1.0f);
    return std::min(R, RASTER_LIGHT_MAXRANGE);
}

// raster_lights.glsl's whole falloff for one light at distance d, before colour and
// facing: a copy of the shader's, for tests/light_grid_test.cpp. reach > 0 is a pickup, whose
// own roll-off ends at its range; anything else is windowed to its range.
inline float RasterFalloff(float d, float range, float reach, float size = 0.0f)
{
    if (reach > 0.0f)
    {
        const float w = std::min(std::max(1.0f - d / reach, 0.0f), 1.0f);
        return w * w;
    }
    return RasterAtt(d * d, size) * RasterWindow(d, range);
}

// The grid: cell (0,0)'s CENTRE at (ox, oy), as the seep field stores it.
struct Grid {
    float ox = 0.0f, oy = 0.0f, cell = 0.0f;
    int   w = 0, h = 0;
};

// The column (or row) of g whose centre is nearest coordinate v, for a grid origin o on that
// axis, held to 0 .. hi.
inline int CellOf(const Grid& g, float v, float o, int hi)
{
    return std::min(std::max((int)std::floor((v - o) / g.cell + 0.5f), 0), hi);
}

// The 2D distance from (x, y) to cell (ix, iy)'s box. A light reaches the cell when
// this is under its range; 2D is conservative, since a fragment's 3D distance is never
// shorter.
inline float BoxDist(const Grid& g, int ix, int iy, float x, float y)
{
    const float cx = g.ox + ix * g.cell, cy = g.oy + iy * g.cell, hc = 0.5f * g.cell;
    const float dx = std::max(std::fabs(x - cx) - hc, 0.0f);
    const float dy = std::max(std::fabs(y - cy) - hc, 0.0f);
    return std::sqrt(dx * dx + dy * dy);
}

struct Light2D { float x, y, range; };

struct ListStats {
    uint32_t worst    = 0;   // the longest list before the cap
    uint32_t overflow = 0;   // cells that held more than the cap
    size_t   worstCell = 0;  // where the longest list is (row-major cell index)
};

struct KeepAll { bool operator()(size_t, uint32_t) const { return true; } };

// The cells light i's range reaches, in row-major order, that keep(cell, light) allows:
// fn(cell, ix, iy) for each. A cell is reached when its box is within the range.
template <class Keep, class Fn>
inline void ForCellsInRange(const Grid& g, const Light2D* L, int i, const Keep& keep, Fn&& fn)
{
    const float R = L[i].range;
    if (!(R > 0.0f)) return;
    // The cells whose box can be within R: centres within R + half a cell.
    const float reach = R + 0.5f * g.cell;
    const int x0 = std::max(0,       (int)std::floor((L[i].x - reach - g.ox) / g.cell));
    const int x1 = std::min(g.w - 1, (int)std::ceil ((L[i].x + reach - g.ox) / g.cell));
    const int y0 = std::max(0,       (int)std::floor((L[i].y - reach - g.oy) / g.cell));
    const int y1 = std::min(g.h - 1, (int)std::ceil ((L[i].y + reach - g.oy) / g.cell));
    for (int iy = y0; iy <= y1; iy++)
    for (int ix = x0; ix <= x1; ix++)
        if (BoxDist(g, ix, iy, L[i].x, L[i].y) < R && keep((size_t)iy * g.w + ix, (uint32_t)i))
            fn((size_t)iy * g.w + ix, ix, iy);
}

// A capped cell's cut (spec INV-3): of the cnt lights in l[], keep the keepN whose window
// is largest at the cell's nearest point, written back to l[0..keepN) in light order, as an
// uncapped cell keeps them. `rank` is scratch.
inline void KeepLargestWindows(const Grid& g, const Light2D* L, int ix, int iy, uint32_t* l,
                               uint32_t cnt, uint32_t keepN,
                               std::vector<std::pair<float, uint32_t>>& rank)
{
    rank.clear();
    for (uint32_t k = 0; k < cnt; k++)
        rank.emplace_back(RasterWindow(BoxDist(g, ix, iy, L[l[k]].x, L[l[k]].y), L[l[k]].range), l[k]);
    std::stable_sort(rank.begin(), rank.end(),
                     [](const std::pair<float, uint32_t>& a,
                        const std::pair<float, uint32_t>& b) { return a.first > b.first; });
    rank.resize(keepN);
    for (uint32_t k = 0; k < keepN; k++) l[k] = rank[k].second;
    std::sort(l, l + keepN);
}

// Each cell's lists before the cap: every light in reach that keep() allows, in light order.
// BuildCellLists can hand them back so RelistCellLights can change a few lights' answers.
using FullLists = std::vector<std::vector<uint32_t>>;

// The cap and the layout BuildCellLists describes, from each cell's full list.
inline ListStats PackCellLists(const Grid& g, const Light2D* L, uint32_t cap, const FullLists& full,
                               std::vector<uint32_t>& cellsOut, std::vector<uint32_t>& idx)
{
    ListStats st;
    const size_t cells = full.size();
    cellsOut.assign(cells * 2u, 0u);
    idx.clear();
    std::vector<std::pair<float, uint32_t>> rank;
    std::vector<uint32_t> cut;
    for (size_t c = 0; c < cells; c++)
    {
        const std::vector<uint32_t>* l = &full[c];
        if (l->size() > st.worst) { st.worst = (uint32_t)l->size(); st.worstCell = c; }
        if (l->size() > cap)
        {
            st.overflow++;
            const int ix = (int)(c % (size_t)g.w), iy = (int)(c / (size_t)g.w);
            cut = *l;
            KeepLargestWindows(g, L, ix, iy, cut.data(), (uint32_t)cut.size(), cap, rank);
            cut.resize(cap);
            l = &cut;
        }
        cellsOut[2 * c]     = (uint32_t)idx.size();
        cellsOut[2 * c + 1] = (uint32_t)l->size();
        idx.insert(idx.end(), l->begin(), l->end());
    }
    return st;
}

// Fill `cells` with two words per cell, cells in row-major order: the cell's first entry
// in `idx` and its count; `idx` holds the lists end to end. A cell lists every light whose range reaches its box, in light order. A cell over
// the cap keeps the cap lights whose window is largest at the cell's nearest point and
// is counted in the overflow (spec INV-3). keep(cell, light) may veto a light the cell's
// rooms provably cannot see (the REJECT cull); the shader would skip it anyway.
template <class Keep = KeepAll>
inline ListStats BuildCellLists(const Grid& g, const Light2D* L, int n, uint32_t cap,
                                std::vector<uint32_t>& cellsOut, std::vector<uint32_t>& idx,
                                const Keep& keep = Keep(), FullLists* keepFull = nullptr)
{
    const size_t cells  = (size_t)std::max(g.w, 0) * (size_t)std::max(g.h, 0);
    FullLists lists(cells);                       // no cell size: every cell empty, as before
    if (g.cell > 0.0f)
    {
        for (int i = 0; i < n; i++)
            ForCellsInRange(g, L, i, keep, [&](size_t c, int, int) { lists[c].push_back((uint32_t)i); });
    }
    const ListStats st = PackCellLists(g, L, cap, lists, cellsOut, idx);
    if (keepFull)
        keepFull->swap(lists);
    return st;
}

// DOOM-0713: lights changed[0..nch) may now have a different keep() answer (a door redrew
// their polar maps); every other light's answers, and every light's position and range,
// are as when `full` was built. List only the changed lights again, in the cells their
// range reaches, then pack: the same lists and stats BuildCellLists gives, without walking
// every light. A `full` of the wrong size is built whole.
template <class Keep = KeepAll>
inline ListStats RelistCellLights(const Grid& g, const Light2D* L, int n, uint32_t cap,
                                  FullLists& full, const uint32_t* changed, int nch,
                                  std::vector<uint32_t>& cellsOut, std::vector<uint32_t>& idx,
                                  const Keep& keep = Keep())
{
    const size_t cells = (size_t)std::max(g.w, 0) * (size_t)std::max(g.h, 0);
    if (full.size() != cells || cells == 0 || !(g.cell > 0.0f))
        return BuildCellLists(g, L, n, cap, cellsOut, idx, keep, &full);
    for (int k = 0; k < nch; k++)
    {
        const int i = (int)changed[k];
        if (i < 0 || i >= n)
            continue;
        const uint32_t u = (uint32_t)i;
        ForCellsInRange(g, L, i, KeepAll(), [&](size_t c, int, int) {
            std::vector<uint32_t>& l = full[c];
            const auto it = std::lower_bound(l.begin(), l.end(), u);
            if (it != l.end() && *it == u) l.erase(it);
        });
        ForCellsInRange(g, L, i, keep, [&](size_t c, int, int) {
            std::vector<uint32_t>& l = full[c];
            l.insert(std::lower_bound(l.begin(), l.end(), u), u);
        });
    }
    return PackCellLists(g, L, cap, full, cellsOut, idx);
}

// A cell's static count, from BuildCellLists' `cells`.
inline uint32_t StaticCount(const std::vector<uint32_t>& cells, size_t cell)
{
    return 2 * cell + 1 < cells.size() ? cells[2 * cell + 1] : 0u;
}

// The moving lights, rebuilt every frame: `cells` gets two words per cell (first index
// into `idx`, count) and `idx` the lists end to end. A cell takes the lights that reach
// it into the room its static list left under the cap; past that it keeps the ones
// whose window is largest and counts an overflow. The touched cells are found per light,
// so the cost is the lights' footprint, not the grid's size; the caller clears `cells`.
template <class Keep = KeepAll>
inline ListStats BuildDynLists(const Grid& g, const Light2D* L, int n,
                               const std::vector<uint32_t>& staticCells, uint32_t cap,
                               std::vector<uint32_t>& cells, std::vector<uint32_t>& idx,
                               std::vector<uint32_t>& touched, const Keep& keep = Keep())
{
    ListStats st;
    idx.clear();
    touched.clear();
    const size_t ncell = (size_t)std::max(g.w, 0) * (size_t)std::max(g.h, 0);
    if (cells.size() != ncell * 2u)
        cells.assign(ncell * 2u, 0u);
    if (ncell == 0 || n <= 0 || !(g.cell > 0.0f))
        return st;

    // Pass 1: count per cell (in cells[2c+1]) and remember which cells were touched.
    // Each passing (cell, light) pair is kept in visit order, so pass 2 fills from them
    // without running the range test and keep() a second time (DOOM-0679).
    static std::vector<uint32_t> pairs;
    pairs.clear();
    for (int i = 0; i < n; i++)
        ForCellsInRange(g, L, i, keep, [&](size_t c, int, int) {
            if (cells[2 * c + 1]++ == 0) touched.push_back((uint32_t)c);
            pairs.push_back((uint32_t)c);
            pairs.push_back((uint32_t)i);
        });

    // Starts, with each cell's room under the cap.
    uint32_t total = 0;
    for (uint32_t c : touched)
    {
        const uint32_t want = cells[2 * c + 1];
        st.worst = std::max(st.worst, StaticCount(staticCells, c) + want);
        cells[2 * c] = total;
        total += want;            // every candidate gets a slot; the overflowing are cut below
    }
    idx.assign(total, 0u);
    for (uint32_t c : touched) cells[2 * c + 1] = 0;

    // Pass 2: fill.
    for (size_t p = 0; p < pairs.size(); p += 2)
    {
        const uint32_t c = pairs[p];
        idx[cells[2 * c] + cells[2 * c + 1]++] = pairs[p + 1];
    }

    // Cut the cells over the cap, keeping the largest windows, in light order.
    std::vector<std::pair<float, uint32_t>> rank;
    for (uint32_t c : touched)
    {
        const uint32_t sc   = StaticCount(staticCells, c);
        const uint32_t room = sc < cap ? cap - sc : 0u;
        uint32_t& cnt = cells[2 * c + 1];
        if (cnt <= room) continue;
        st.overflow++;
        const int ix = (int)(c % (uint32_t)g.w), iy = (int)(c / (uint32_t)g.w);
        KeepLargestWindows(g, L, ix, iy, &idx[cells[2 * c]], cnt, room, rank);
        cnt = room;
    }
    return st;
}

// Clear the cells BuildDynLists touched, so the next frame starts from zero without
// clearing the whole grid.
inline void ClearDynLists(std::vector<uint32_t>& cells, const std::vector<uint32_t>& touched)
{
    for (uint32_t c : touched) { cells[2 * c] = 0; cells[2 * c + 1] = 0; }
}

// ---------------------------------------------------------------------------------------
// DOOM-0652 B2 (spec 4.4): the polar wall map. Each light keeps, for each of
// RASTER_POLAR_BINS directions round it, the 2D distance to the nearest wall that blocks
// it. A fragment is lit by the light when it is nearer than the wall in its direction.
// The direction is a "diamond angle" -- monotonic in the true angle and free of
// trigonometry -- scaled to bins. raster_lights.glsl computes the same coordinate and
// samples the map the same way; shader_mirror_test.cpp holds the constants equal.
// ---------------------------------------------------------------------------------------

// Directions per light: at the 512-unit range cap a bin is about 8 units wide on the axes
// and 16 on the diagonals (PolarCoord is a diamond angle, not an even one). MUST
// equal raster_lights.glsl's RASTER_POLAR_BINS.
static const uint32_t RASTER_POLAR_BINS  = 256;
// A fragment is tested this far off its own surface along its geometric normal, so a wall
// facing the light is not shadowed by itself. A floor's normal has no 2D part, so floor
// light still stops at the wall's foot. MUST equal raster_lights.glsl's.
static const float    RASTER_POLAR_NBIAS = 4.0f;
// The shadow fades over this many units past the wall. MUST equal raster_lights.glsl's.
static const float    RASTER_POLAR_SOFT  = 4.0f;

// What a linedef does to light, in 2D. RB_LightWalls (r_lightwall.c) fills these.
enum : uint32_t {
    LW_OPEN     = 0,   // two-sided with an opening: light passes, past its edges (spec 4.4)
    LW_ONESIDED = 1,   // one-sided: blocks light reaching its front, right of (x1,y1)->(x2,y2)
    LW_CLOSED   = 2,   // two-sided with no opening, as a shut door: blocks from both sides
};
struct Wall2D { float x1, y1, x2, y2; uint32_t kind; };

// The diamond angle of (dx, dy) in bins, [0, bins). A probe's map (B5) uses fewer bins
// than a light's.
inline float PolarCoord(float dx, float dy, int bins = (int)RASTER_POLAR_BINS)
{
    const float s = std::fabs(dx) + std::fabs(dy);
    if (!(s > 0.0f)) return 0.0f;
    float p;
    if (dy >= 0.0f) p = dx >= 0.0f ? dy / s : 1.0f - dx / s;
    else            p = dx <  0.0f ? 2.0f - dy / s : 3.0f + dx / s;
    p *= (float)bins * 0.25f;
    return p >= (float)bins ? p - (float)bins : p;
}

// The direction of polar coordinate p (bins), with |dx| + |dy| = 1.
inline void PolarDir(float p, float& dx, float& dy, int bins = (int)RASTER_POLAR_BINS)
{
    float q = p * (4.0f / (float)bins);
    q -= 4.0f * std::floor(q * 0.25f);
    const int   quad = std::min((int)q, 3);
    const float t    = q - (float)quad;
    switch (quad)
    {
        case 0:  dx = 1.0f - t; dy = t;        break;
        case 1:  dx = -t;       dy = 1.0f - t; break;
        case 2:  dx = t - 1.0f; dy = -t;       break;
        default: dx = t;        dy = t - 1.0f; break;
    }
}

// Each bin wall w covers, seen from (lx, ly): fn(bin, t, dx, dy, wx, wy), where the bin's ray
// t * (dx, dy) meets the wall, whose span is (wx, wy). The ray is the bin's centre ray, clamped
// to the wall's own angular span. With centresOnly, only the bins whose centre ray it crosses.
template <class Fn>
inline void ForWallBins(float lx, float ly, const Wall2D& w, int B, bool centresOnly, Fn&& fn)
{
    const float ax = w.x1 - lx, ay = w.y1 - ly, bx = w.x2 - lx, by = w.y2 - ly;
    const float cr = ax * by - ay * bx;
    if (cr == 0.0f) return;                          // a line through the light hides no angle
    // Sweep counter-clockwise from s to e.
    const float sx = cr > 0.0f ? ax : bx, sy = cr > 0.0f ? ay : by;
    const float ex = cr > 0.0f ? bx : ax, ey = cr > 0.0f ? by : ay;
    const float ps = PolarCoord(sx, sy, B);
    float       pe = PolarCoord(ex, ey, B);
    if (pe < ps) pe += (float)B;
    const float wx = ex - sx, wy = ey - sy;
    for (int bb = (int)std::floor(ps); bb <= (int)std::floor(pe); bb++)
    {
        if (centresOnly && ((float)bb + 0.5f < ps || (float)bb + 0.5f > pe))
            continue;                                // centres sit at bb + 0.5
        float dx, dy;
        PolarDir(std::min(std::max((float)bb + 0.5f, ps), pe), dx, dy, B);
        // The ray t * d meets s + u * w at t = cross(s, w) / cross(d, w).
        const float den = dx * wy - dy * wx;
        if (den == 0.0f) continue;
        const float t = (sx * wy - sy * wx) / den;
        if (t > 0.0f) fn(bb % B, t, dx, dy, wx, wy);
    }
}

// Is (x, y) in front of w, on the right of (x1, y1) -> (x2, y2)?
inline bool InFrontOf(const Wall2D& w, float x, float y)
{
    return (w.x1 - x) * (w.y2 - y) - (w.y1 - y) * (w.x2 - x) < 0.0f;
}

// Fill out[bins] for a light at (lx, ly) with range R, from walls[cand[k]]
// for k < n. A bin with no blocking wall in range holds R, so the distance a fragment
// interpolates never jumps to infinity at a wall's end. A bin holds the wall distance
// along its centre ray, with the ray clamped to the wall's own angular span, so a wall
// narrower than a bin still blocks the bin it falls in.
//
// With centresOnly, a wall writes only the bins whose centre ray it crosses, with no clamp.
// A probe's map (B5) needs this: its bins are wide, and seen edge-on from a probe near it,
// every linedef of a long wall is narrower than a bin, so each clamped ray meets a joint far
// nearer than the wall along the bin's centre, and a point in front of the wall reads
// blocked. A pillar thinner than a bin can then go unseen, which errs toward light.
//
// behind moves each written distance that far past the wall, measured square to the wall,
// so a reader compares against the map with no slack of its own. Along a slanting ray the
// same depth is longer, by 1 / sin of the angle between ray and wall, capped at 4x.
//
// A one-sided wall blocks only light that reaches its front. A light behind one is inside
// solid map (a cluster centre that fell inside a pillar), and lighting the room round the
// pillar beats lighting nothing. In a closed map, the first one-sided wall any ray from
// open air meets is met from the front, so this skips no real occluder.
inline void BuildPolarMap(float lx, float ly, float R, const Wall2D* walls,
                          const uint32_t* cand, int n, float* out,
                          int bins = (int)RASTER_POLAR_BINS, bool centresOnly = false,
                          float behind = 0.0f)
{
    const int B = bins;
    for (int b = 0; b < B; b++) out[b] = R;
    for (int k = 0; k < n; k++)
    {
        const Wall2D& w = walls[cand[k]];
        if (w.kind == LW_OPEN) continue;
        if (w.kind == LW_ONESIDED && !InFrontOf(w, lx, ly)) continue;
        if (RB_SeepPointSegDist(lx, ly, w.x1, w.y1, w.x2, w.y2) >= R) continue;
        ForWallBins(lx, ly, w, B, centresOnly, [&](int b, float t, float dx, float dy, float wx, float wy) {
            const float dl = std::sqrt(dx * dx + dy * dy);
            float past = 0.0f;
            if (behind > 0.0f)
                past = std::min(behind * dl * std::sqrt(wx * wx + wy * wy) / std::fabs(dx * wy - dy * wx),
                                4.0f * behind);
            out[b] = std::min(out[b], t * dl + past);
        });
    }
}

// How lit the point (dx, dy) from the light is, in [0, 1]: the wall distance linearly
// interpolated between the two nearest bin centres, then a step RASTER_POLAR_SOFT wide
// past it. The distance is interpolated rather than the test, so a lit wall stays lit:
// the distance to a straight wall is convex in the angle, and the chord never falls short
// of it. raster_lights.glsl's copy is the one that runs; this one is what the tests read.
inline float PolarLit(const float* map, float dx, float dy)
{
    const int   B  = (int)RASTER_POLAR_BINS;
    const float p  = PolarCoord(dx, dy) - 0.5f;
    const float fl = std::floor(p);
    const int   i0 = ((int)fl + B) % B, i1 = (i0 + 1) % B;
    const float wall = map[i0] + (map[i1] - map[i0]) * (p - fl);
    const float d    = std::sqrt(dx * dx + dy * dy);
    return std::min(std::max((wall - d) / RASTER_POLAR_SOFT + 1.0f, 0.0f), 1.0f);
}

// Can any point of the box (cx +- hc, cy +- hc), grown by the normal offset, be lit by the
// light at (lx, ly)? Conservative: the most open bin any point of the box's angular span
// interpolates from, against the box's nearest point. The cell lists
// use it in place of the B1 REJECT cull, so a light shut behind a wall costs a cell nothing.
inline bool PolarBoxMaySee(const float* map, float lx, float ly, float cx, float cy, float hc)
{
    const float h  = hc + RASTER_POLAR_NBIAS + 1.0f;
    const float x0 = cx - h - lx, x1 = cx + h - lx, y0 = cy - h - ly, y1 = cy + h - ly;
    if (x0 <= 0.0f && x1 >= 0.0f && y0 <= 0.0f && y1 >= 0.0f)
        return true;                                 // the light is in the box
    const float nx = std::max(std::max(x0, -x1), 0.0f), ny = std::max(std::max(y0, -y1), 0.0f);
    const float near = std::sqrt(nx * nx + ny * ny);
    const int   B  = (int)RASTER_POLAR_BINS;
    // Seen from outside, a box spans under half a turn, so its corners' offsets from the
    // direction of its centre bound its span.
    const float pc = PolarCoord(0.5f * (x0 + x1), 0.5f * (y0 + y1));
    float lo = 0.0f, hi = 0.0f;
    const float xs[2] = { x0, x1 }, ys[2] = { y0, y1 };
    for (float x : xs) for (float y : ys)
    {
        float o = PolarCoord(x, y) - pc;
        if (o >  0.5f * B) o -= (float)B;
        if (o < -0.5f * B) o += (float)B;
        lo = std::min(lo, o); hi = std::max(hi, o);
    }
    // PolarLit at p reads bins floor(p - 0.5) and the one after, so these are every bin a
    // point of the span reads.
    const int b0 = (int)std::floor(pc + lo - 0.5f), b1 = (int)std::floor(pc + hi + 0.5f);
    for (int b = b0; b <= b1; b++)
        if (map[((b % B) + B) % B] + RASTER_POLAR_SOFT > near)
            return true;
    return false;
}

// ---------------------------------------------------------------------------------------
// DOOM-0869 (spec 4.4): the step map. An open two-sided line still has edges: a ledge's lip, a
// window's sill, a doorway's lintel. Each light keeps, per direction, the RASTER_STEP_SLOTS
// edges that hide the most, and a point past one is dark when the straight line to the light
// passes below the lip (or above the lintel).
// ---------------------------------------------------------------------------------------

// Edges kept per direction. MUST equal raster_lights.glsl's.
static const uint32_t RASTER_STEP_SLOTS = 2;
// How far a ray may pass through an edge and still be lit, so that a lit lip stays lit, and the
// least half-width of the shadow's soft edge. MUST equal raster_lights.glsl's.
static const float    RASTER_STEP_SOFT  = 4.0f;

// A line's floor and ceiling heights in front [0] and behind [1]. RB_LightWallSides fills these.
struct WallSides { float floor[2], ceil[2]; };

// An edge as the shader reads it: its height in the low 16 bits, signed; above that its distance
// from the light in 1/64 units, 15 bits; the top bit set for a lintel. 0 is no edge.
inline uint32_t PackStep(float dist, float z, bool lintel)
{
    const uint32_t d = (uint32_t)std::min(std::max((int)std::lround(dist * 64.0f), 1), 0x7fff);
    return (lintel ? 0x80000000u : 0u) | d << 16 | (uint32_t)(uint16_t)(int16_t)std::lround(z);
}

// How much of the floor behind an edge its shadow covers, for a light `above` units over the lip,
// an edge at distance t and a floor `drop` units below the lip. A lintel is the same upside down.
inline float StepShadow(float above, float drop, float t, float R)
{
    if (above <= 0.0f) return R - t;                 // the light is below the lip: all of it
    return std::min(drop * t / above, R - t);
}
// A light whose centre stands deeper than this in the ground, or in a hanging block, on its own
// side of a line (the middle of a pillar lit on every side, the gun's flash against a ledge) is
// not hidden by that line's edge. A light lying on the ground is not that deep.
static const float RASTER_STEP_INSIDE = 1.0f;

// Fill out[RASTER_POLAR_BINS * RASTER_STEP_SLOTS] for the light at (lx, ly, lz) from
// walls[cand[k]], k < n, and their heights in sides. wall is the light's polar wall map: an edge
// behind a wall hides nothing. Returns whether any edge was kept.
inline bool BuildStepMap(float lx, float ly, float lz, float R, const Wall2D* walls,
                         const WallSides* sides, const uint32_t* cand, int n, const float* wall,
                         uint32_t* out)
{
    const uint32_t S = RASTER_STEP_SLOTS;
    float cover[RASTER_POLAR_BINS * RASTER_STEP_SLOTS] = {};
    std::fill(out, out + RASTER_POLAR_BINS * S, 0u);
    bool any = false;
    for (int k = 0; k < n; k++)
    {
        const Wall2D& w = walls[cand[k]];
        if (w.kind != LW_OPEN) continue;
        const WallSides& h = sides[cand[k]];
        if (h.floor[0] == h.floor[1] && h.ceil[0] == h.ceil[1]) continue;
        if (RB_SeepPointSegDist(lx, ly, w.x1, w.y1, w.x2, w.y2) >= R) continue;
        const int   far = InFrontOf(w, lx, ly) ? 1 : 0;
        const float lip = std::max(h.floor[0], h.floor[1]), lintel = std::min(h.ceil[0], h.ceil[1]);
        const bool  buried = lz < h.floor[1 - far] - RASTER_STEP_INSIDE;
        const bool  hung   = lz > h.ceil[1 - far] + RASTER_STEP_INSIDE;
        ForWallBins(lx, ly, w, (int)RASTER_POLAR_BINS, false,
                    [&](int b, float t, float dx, float dy, float, float) {
            const float d = t * std::sqrt(dx * dx + dy * dy);
            if (d >= R || d >= wall[b]) return;
            const float hides[2] = { buried ? 0.0f : StepShadow(lz - lip, lip - h.floor[far], d, R),
                                     hung ? 0.0f : StepShadow(lintel - lz, h.ceil[far] - lintel, d, R) };
            for (int e = 0; e < 2; e++)
            {
                if (hides[e] < RASTER_STEP_SOFT) continue;
                float    c = hides[e];
                uint32_t v = PackStep(d, e ? lintel : lip, e == 1);
                any = true;
                for (uint32_t s = 0; s < S; s++)     // insert, the longest shadow first
                    if (c > cover[b * S + s])
                    {
                        std::swap(c, cover[b * S + s]);
                        std::swap(v, out[b * S + s]);
                    }
            }
        });
    }
    // The same order in every bin, so that a slot holds one edge across its neighbours.
    for (uint32_t b = 0; any && b < RASTER_POLAR_BINS; b++)
        std::sort(out + b * S, out + b * S + S, [](uint32_t a, uint32_t c) { return a > c; });
    return any;
}

// A direction's wall distance as the shader reads it: negative when its step map keeps an edge, so
// a direction with none costs no read of it.
inline float StepBinSign(float wall, const uint32_t* slots)
{
    bool any = false;
    for (uint32_t s = 0; s < RASTER_STEP_SLOTS; s++) any = any || slots[s] != 0u;
    return any ? -wall : wall;
}

// How lit a point is past edge `step`: d and z are its 2D distance from the light and its
// height, lz the light's height and size its half-extent seen from the edge. raster_lights.glsl's
// stepLit is the copy that runs; StepsLit likewise.
inline float StepLit(uint32_t step, float t, float d, float lz, float z, float size)
{
    if (step == 0u || d <= t) return 1.0f;
    const float u    = t / d;
    const float lip  = (float)(int16_t)(uint16_t)(step & 0xffffu);
    const float over = lz + (z - lz) * u - lip;      // the sight line's height over the lip
    const float soft = std::max(size * (1.0f - u), RASTER_STEP_SOFT);
    return std::min(std::max(0.5f + ((step >> 31) != 0u ? RASTER_STEP_SOFT - over : over + RASTER_STEP_SOFT)
                                    / (2.0f * soft), 0.0f), 1.0f);
}

// How lit the point (dx, dy) from the light at height z is, past every edge its direction keeps.
// Two neighbouring bins that hold the same lip are read as one edge between them, as PolarLit
// reads a wall; two that differ are blended.
inline float StepsLit(const uint32_t* map, float dx, float dy, float lz, float z, float size)
{
    const int   B  = (int)RASTER_POLAR_BINS;
    const float p  = PolarCoord(dx, dy) - 0.5f;
    const float fl = std::floor(p), f = p - fl;
    const int   i0 = ((int)fl + B) % B, i1 = (i0 + 1) % B;
    const float d  = std::sqrt(dx * dx + dy * dy);
    float lit0 = 1.0f, lit1 = 1.0f;                  // per bin, so that a bin dark behind one edge
    for (uint32_t s = 0; s < RASTER_STEP_SLOTS; s++) // and a bin dark behind another stay dark
    {
        const uint32_t a = map[i0 * RASTER_STEP_SLOTS + s], b = map[i1 * RASTER_STEP_SLOTS + s];
        if ((a | b) == 0u) continue;
        const float ta = (float)(a >> 16 & 0x7fffu) / 64.0f, tb = (float)(b >> 16 & 0x7fffu) / 64.0f;
        const float tm = ta + (tb - ta) * f;
        const bool  one = ((a ^ b) & 0x8000ffffu) == 0u && a != 0u && b != 0u;
        const float la = StepLit(a, one ? tm : ta, d, lz, z, size);
        const float lb = one ? la : StepLit(b, tb, d, lz, z, size);
        lit0 = std::min(lit0, la);
        lit1 = std::min(lit1, lb);
    }
    return lit0 + (lit1 - lit0) * f;
}

// ---------------------------------------------------------------------------------------
// B3 (spec 4.5): the bounce light's probes on a 3D lattice, blended trilinearly.
//
// The probe buffer, which the bake writes and gi_probe.glsl's giIrradianceAt reads, is
// floats end to end:
//   header  PROBE_HDR floats: origin x, y, z, cell (xy spacing), dz, nx, ny, nz
//   index   nx * ny * nz floats, x fastest: the point's record number, or -1 if none
//   records PROBE_REC floats each: pos[3], valid, SH-L1 radiance R[4] G[4] B[4],
//           reach +x -x +y -y +z -z, map start, one pad
//   maps    RB_PROBE_POLAR_BINS floats each (B5), for the probes whose map start is >= 0
// The index holds float values, not bit patterns, so no read can mistake one for a NaN.
// "valid" is the bake's verdict: 0 when the point turned out to sit inside solid map.

// Layer spacing (world units), doubled until the layers fit RB_PROBE_MAXLAYERS.
static const float RB_PROBE_DZ        = 128.0f;
static const int   RB_PROBE_MAXLAYERS = 8;
// A point is looked up this far off its surface along its normal, so a floor reads the air
// above it. MUST equal gi_probe.glsl's GI_PROBE_NBIAS (shader_mirror_test.cpp).
static const float RB_PROBE_NBIAS     = 8.0f;
// A corner's reach may fall this short of the point and still count (UT_Ants'
// PROBE_SIGHT_SLACK). MUST equal gi_probe.glsl's GI_PROBE_SLACK.
static const float RB_PROBE_SLACK     = 8.0f;
// A corner fades out over this much as a wall (XY) or a floor or ceiling (Z) comes between it
// and the point; dropped at once, it drew a hard line across a flat surface (DOOM-0476).
// Each is its slack plus RB_PROBE_NBIAS, so a wall's own face, read that far in front of the
// wall, counts in full (light_grid_test.cpp). MUST equal gi_probe.glsl's GI_PROBE_FADE_XY and GI_PROBE_FADE_Z.
static const float RB_PROBE_FADE_XY   = 22.0f;
static const float RB_PROBE_FADE_Z    = 16.0f;
// Below this much weight in sight the unmasked blend fades in, so a point that loses its last
// corner does not jump either. MUST equal gi_probe.glsl's GI_PROBE_MIN_W.
static const float RB_PROBE_MIN_W     = 0.05f;
// How far inside a column's air a moved point sits (spec 4.5).
static const float RB_PROBE_MARGIN    = 8.0f;
// A column this close to a blocking line stands on it: half its rays start behind the wall, so
// the bake would mark it inside solid map. It moves off, as a column in a wall does (DOOM-0865).
static const float RB_PROBE_ON_WALL   = 1.0f;
static const uint32_t PROBE_HDR = 8;    // MUST equal gi_probe.glsl's GI_PROBE_HDR
static const uint32_t PROBE_REC = 24;   // MUST equal gi_probe.glsl's GI_PROBE_REC
// Record float 22: the buffer index of the probe's polar map, or -1 for a probe with no wall
// in range (B5). A float index, so the whole buffer must stay under 2^24 floats.
static const uint32_t PROBE_MAP   = 22;
static const size_t   PROBE_FLOAT_LIMIT = (size_t)1 << 24;
// B5 (spec 4.5): each probe's polar wall map. Bins round the probe, few because a probe only
// answers for the cube of lattice points around it. MUST equal gi_probe.glsl's
// GI_PROBE_BINS.
static const int      RB_PROBE_POLAR_BINS  = 32;
// How far behind a wall, square to it, a probe still sees a point. Ultra's relief panels
// (relief.csv) sink a lit surface up to 12 units behind its linedef; the normal offset
// does not lift a recess's side faces out of it.
static const float    RB_PROBE_WALL_SLACK  = 14.0f;
// The map's range in lattice cells. A point a probe answers for lies within sqrt(2) cells
// of its lattice point plus the normal offset, and a moved probe sits up to half a cell's
// diagonal further off: about 2.2 cells. A bin with no wall in range holds the range, and
// the read interpolates toward it, so the range sits well past that.
static const float    RB_PROBE_POLAR_REACH = 4.0f;

struct ProbeLattice { float ox, oy, oz, cell, dz; int nx, ny, nz; };

// The lattice over the seep field's cells (centres at ox + i * cell) and the z span
// [zmin, zmax]: layers dz apart from zmin + dz / 2, dz doubled until they fit.
inline ProbeLattice MakeProbeLattice(float ox, float oy, float cell, int nx, int ny,
                                     float zmin, float zmax)
{
    ProbeLattice L = { ox, oy, 0.0f, cell, RB_PROBE_DZ, nx, ny, 1 };
    const float span = std::max(zmax - zmin, 1.0f);
    while ((int)std::ceil(span / L.dz) > RB_PROBE_MAXLAYERS)
        L.dz *= 2.0f;
    L.nz = std::max((int)std::ceil(span / L.dz), 1);
    L.oz = zmin + 0.5f * L.dz;
    return L;
}

inline size_t ProbeIndexCount(const ProbeLattice& L) { return (size_t)L.nx * L.ny * L.nz; }
inline size_t ProbeRecBase(const ProbeLattice& L)    { return PROBE_HDR + ProbeIndexCount(L); }

// Whether (x, y) lies less than d from a one-sided or shut line among walls[ids[k]], k < n.
inline bool NearBlockingWall(const Wall2D* walls, const uint32_t* ids, size_t n, float x, float y, float d)
{
    for (size_t k = 0; k < n; k++)
    {
        const Wall2D& w = walls[ids[k]];
        if (w.kind != LW_OPEN && RB_SeepPointSegDist(x, y, w.x1, w.y1, w.x2, w.y2) < d)
            return true;
    }
    return false;
}

// Where layer z's probe stands in a column whose air is [f, c], or NAN if it has none.
// A layer inside the air stays put; one less than a layer outside it moves in, so a room
// lower than dz still gets probes at its floor and ceiling (spec 4.5).
inline float ProbeLayerZ(float z, float dz, float f, float c)
{
    if (!(c > f))
        return NAN;
    const float m  = std::min(RB_PROBE_MARGIN, 0.5f * (c - f));
    const float lo = f + m, hi = c - m;
    if (z < lo - dz || z > hi + dz)
        return NAN;
    return std::min(std::max(z, lo), hi);
}

// B5: fill out[RB_PROBE_POLAR_BINS] for a probe at (px, py, pz) from walls[cand[k]], k < n.
// gapLo and gapHi hold each wall's opening (the higher floor and the lower ceiling of its
// two sides). An open two-sided line whose opening does not hold pz blocks the probe as a
// shut one would, so a probe under a ledge does not see the ledge's top. Returns whether any
// bin holds a wall nearer than R; a map with none need not be stored.
inline bool BuildProbePolarMap(float px, float py, float pz, float R, const Wall2D* walls,
                               const float* gapLo, const float* gapHi,
                               const uint32_t* cand, int n, float* out)
{
    std::vector<Wall2D>   w((size_t)std::max(n, 0));
    std::vector<uint32_t> ids((size_t)std::max(n, 0));
    for (int k = 0; k < n; k++)
    {
        const uint32_t id = cand[k];
        w[(size_t)k]   = walls[id];
        ids[(size_t)k] = (uint32_t)k;
        if (w[(size_t)k].kind == LW_OPEN && (pz < gapLo[id] || pz > gapHi[id]))
            w[(size_t)k].kind = LW_CLOSED;
    }
    BuildPolarMap(px, py, R, w.data(), ids.data(), n, out, RB_PROBE_POLAR_BINS, true,
                  RB_PROBE_WALL_SLACK);
    for (int b = 0; b < RB_PROBE_POLAR_BINS; b++)
        if (out[b] < R) return true;
    return false;
}

// B5: how much of a probe the point (dx, dy) from it sees across its map: 1 in the clear,
// fading to 0 over RB_PROBE_FADE_XY as a wall comes between. The wall distance is
// interpolated between the two nearest bins, as PolarLit does; the map already holds
// RB_PROBE_WALL_SLACK past each wall. gi_probe.glsl's giProbeSees is the copy that runs.
inline float ProbeSeesAcross(const float* map, float dx, float dy)
{
    const int   B  = RB_PROBE_POLAR_BINS;
    const float p  = PolarCoord(dx, dy, B) - 0.5f;
    const float fl = std::floor(p);
    const int   i0 = ((int)fl + B) % B, i1 = (i0 + 1) % B;
    const float wall = map[i0] + (map[i1] - map[i0]) * (p - fl);
    return std::clamp((wall - std::sqrt(dx * dx + dy * dy)) / RB_PROBE_FADE_XY, 0.0f, 1.0f);
}

// The 12 SH-L1 coefficients blended at world point p (already offset along its normal)
// from the 8 corners around it: a corner without a valid probe is dropped, and one fades out
// as a wall comes between it and p (B5: its polar map across, its z reach up and down); the
// weight left is renormalised. If every present corner is blocked, they are blended unmasked
// rather than giving black (UT_Ants' indirectAt).
// Returns false with sh zeroed when no corner has a probe. gi_probe.glsl's
// giIrradianceAt is the copy that runs; this one is what the tests read.
inline bool ProbeBlendSH(const float* buf, float px, float py, float pz, float sh[12])
{
    for (int k = 0; k < 12; k++) sh[k] = 0.0f;
    const ProbeLattice L = { buf[0], buf[1], buf[2], buf[3], buf[4],
                             (int)buf[5], (int)buf[6], (int)buf[7] };
    const size_t rec0 = ProbeRecBase(L);
    const float cx = (px - L.ox) / L.cell, cy = (py - L.oy) / L.cell, cz = (pz - L.oz) / L.dz;
    const float bx = std::floor(cx), by = std::floor(cy), bz = std::floor(cz);
    const float f[3] = { cx - bx, cy - by, cz - bz };
    float sum[12] = {}, all[12] = {};
    float wSum = 0.0f, wAll = 0.0f;
    for (int corner = 0; corner < 8; corner++)
    {
        const int o[3] = { corner & 1, (corner >> 1) & 1, (corner >> 2) & 1 };
        const int ix = (int)bx + o[0], iy = (int)by + o[1], iz = (int)bz + o[2];
        if (ix < 0 || iy < 0 || iz < 0 || ix >= L.nx || iy >= L.ny || iz >= L.nz)
            continue;
        const float idx = buf[PROBE_HDR + ((size_t)iz * L.ny + iy) * L.nx + ix];
        if (idx < 0.0f)
            continue;
        const float* r = buf + rec0 + (size_t)idx * PROBE_REC;
        if (r[3] == 0.0f)
            continue;
        float w = 1.0f;
        for (int a = 0; a < 3; a++) w *= o[a] ? f[a] : 1.0f - f[a];
        // B5: across by the probe's polar map, up and down by its z reach (spec 4.5).
        const float d[3] = { px - r[0], py - r[1], pz - r[2] };
        const float reach = d[2] >= 0.0f ? r[20] : r[21];
        float sees = std::clamp((reach + RB_PROBE_SLACK - std::fabs(d[2])) / RB_PROBE_FADE_Z, 0.0f, 1.0f);
        if (sees > 0.0f && r[PROBE_MAP] >= 0.0f)
            sees *= ProbeSeesAcross(buf + (size_t)r[PROBE_MAP], d[0], d[1]);
        for (int k = 0; k < 12; k++) all[k] += w * r[4 + k];
        wAll += w;
        for (int k = 0; k < 12; k++) sum[k] += w * sees * r[4 + k];
        wSum += w * sees;
    }
    // A little of the unmasked blend, more as the last corner in sight fades out.
    const float blind = std::max(RB_PROBE_MIN_W - wSum, 0.0f);
    if (wAll > 0.0f)
        for (int k = 0; k < 12; k++) sh[k] = (sum[k] + blind * all[k]) / (wSum + blind * wAll);
    return wAll > 0.0f;
}

// ---------------------------------------------------------------------------------------
// DOOM-0653 (spec 4.1): the traced view's per-cell light lists. Each cell lists the static
// light clusters that reach it, ranked by their estimate there, and the megakernel draws
// most of its static-light samples from that list (nee_sampling.h, the mixture pick).
// ---------------------------------------------------------------------------------------

// Clusters listed per cell. NEE_CELL_LIGHTS, NEE_NEAR and NEE_LIST_RANGE are set in
// docs/specs/DOOM-0653-cell-light-pick.md § 5.
static const uint32_t NEE_CELL_LIGHTS = 32;
// The estimate's distance floor, so a cluster at the cell does not take its whole list.
static const float    NEE_NEAR        = 16.0f;
// No cluster further than this from a cell's box is listed in it.
static const float    NEE_LIST_RANGE  = 2048.0f;
// Cells ranked together by BuildNeeCellLists, per side (a speed setting: the lists do not
// depend on it).
static const int      NEE_BLOCK       = 8;

inline uint32_t NeeBits(float f) { uint32_t u; std::memcpy(&u, &f, sizeof u); return u; }

// One estimate in a cell's list: its value and the cluster it is of.
typedef std::pair<float, uint32_t> NeeEstimate;

// a before b: the larger estimate, ties to the lower id. A std heap keeps the element that
// sorts LAST under its order at the front, so a heap in this order has its worst there.
struct NeeBetter
{
    bool operator()(const NeeEstimate& a, const NeeEstimate& b) const
    {
        return a.first != b.first ? a.first > b.first : a.second < b.second;
    }
};

// The emitters grouped by cluster: cluster c's are member[first[c] .. first[c + 1]), in
// emitter order.
struct NeeClusters
{
    std::vector<uint32_t> first, member;
    std::vector<double>   power;    // per cluster: the sum of its emitters' powers
    std::vector<float>    triCdf;   // per member: the cdf inside its cluster
    std::vector<float>    inPdf;    // per emitter: its share of its cluster's power
};

inline NeeClusters NeeGroupClusters(int nc, const int32_t* emitCluster, const float* emitW, int ne)
{
    NeeClusters cl;
    std::vector<uint32_t>& first  = cl.first;
    std::vector<double>&   power  = cl.power;
    std::vector<uint32_t>& member = cl.member;
    std::vector<float>&    triCdf = cl.triCdf;
    std::vector<float>&    inPdf  = cl.inPdf;
    first.assign((size_t)nc + 1, 0u);
    power.assign((size_t)nc, 0.0);
    for (int e = 0; e < ne; e++)
    {
        const int32_t c = emitCluster[e];
        if (c < 0 || c >= nc) continue;
        first[(size_t)c + 1]++;
        power[(size_t)c] += (double)std::max(emitW[e], 0.0f);
    }
    for (int c = 0; c < nc; c++) first[(size_t)c + 1] += first[(size_t)c];
    member.resize(first[(size_t)nc]);
    {
        std::vector<uint32_t> fill(first.begin(), first.end() - 1);
        for (int e = 0; e < ne; e++)
        {
            const int32_t c = emitCluster[e];
            if (c >= 0 && c < nc) member[fill[(size_t)c]++] = (uint32_t)e;
        }
    }
    triCdf.resize(member.size());
    inPdf.assign((size_t)ne, 0.0f);
    std::vector<float> w, cdf, pdf;
    for (int c = 0; c < nc; c++)
    {
        const uint32_t a = first[(size_t)c], n = first[(size_t)c + 1] - a;
        if (n == 0) continue;
        w.resize(n); cdf.resize(n); pdf.resize(n);
        for (uint32_t k = 0; k < n; k++) w[k] = std::max(emitW[member[a + k]], 0.0f);
        nee_build_cdf(w.data(), (int)n, cdf.data(), pdf.data());
        for (uint32_t k = 0; k < n; k++)
        {
            triCdf[a + k]            = cdf[k];
            inPdf[member[a + k]]     = pdf[k];
        }
    }
    return cl;
}

// Fill `order` with the clusters of `live` in range of the block of cells bx0..bx1 by
// by0..by1, sorted by the largest estimate any of its cells could get.
inline void NeeRankBlock(const Grid& g, int bx0, int by0, int bx1, int by1,
                         const float* cx, const float* cy, const std::vector<double>& power,
                         const std::vector<int>& live, std::vector<NeeEstimate>& order)
{
    const float near2 = NEE_NEAR * NEE_NEAR, range2 = NEE_LIST_RANGE * NEE_LIST_RANGE;
    const float hc = 0.5f * g.cell;
    const float lx = g.ox + bx0 * g.cell - hc, hx = g.ox + bx1 * g.cell + hc;
    const float ly = g.oy + by0 * g.cell - hc, hy = g.oy + by1 * g.cell + hc;
    order.clear();
    for (int c : live)
    {
        const float dx = std::max(std::max(lx - cx[c], cx[c] - hx), 0.0f);
        const float dy = std::max(std::max(ly - cy[c], cy[c] - hy), 0.0f);
        const float d2 = dx * dx + dy * dy;
        if (!(d2 < range2)) continue;
        order.emplace_back((float)(power[(size_t)c] / std::max(d2, near2)), (uint32_t)c);
    }
    std::sort(order.begin(), order.end(), NeeBetter());
}

// Fill `l` with the cap best estimates at one cell, unsorted. `order` is its block's, so
// the walk stops once no cluster left can beat the list's worst. While it runs `l` is a
// NeeBetter heap: l.front() is the worst entry kept.
template <class See>
inline void NeeRankCell(const Grid& g, size_t cell, int ix, int iy,
                        const float* cx, const float* cy, const std::vector<double>& power,
                        const std::vector<NeeEstimate>& order, uint32_t cap, const See& see,
                        std::vector<NeeEstimate>& l)
{
    const NeeBetter better{};
    const float near2 = NEE_NEAR * NEE_NEAR, range2 = NEE_LIST_RANGE * NEE_LIST_RANGE;
    const float hc = 0.5f * g.cell;
    const float cellX = g.ox + ix * g.cell, cellY = g.oy + iy * g.cell;   // the cell's centre
    l.clear();
    for (const auto& o : order)
    {
        if (cap == 0) break;
        // o.first bounds every estimate after it: once the list is full and its
        // worst beats that bound, nothing later gets in.
        if (l.size() >= cap && o.first < l.front().first) break;
        const uint32_t c = o.second;
        const float dx = std::max(std::fabs(cx[c] - cellX) - hc, 0.0f);
        const float dy = std::max(std::fabs(cy[c] - cellY) - hc, 0.0f);
        const float d2 = dx * dx + dy * dy;
        if (!(d2 < range2)) continue;
        const NeeEstimate e((float)(power[c] / std::max(d2, near2)), c);
        if (!(e.first > 0.0f)) continue;
        const bool full = l.size() >= cap;
        if (full && !better(e, l.front())) continue;
        if (!see(cell, c)) continue;     // the wall cull, only for a keeper
        if (!full)
        {
            l.push_back(e);
            std::push_heap(l.begin(), l.end(), better);
        }
        else
        {
            std::pop_heap(l.begin(), l.end(), better);
            l.back() = e;
            std::push_heap(l.begin(), l.end(), better);
        }
    }
}

// Append the cells' entries and the cluster, member and emitter tables, and say in the
// header where each starts.
inline void NeeAppendTables(std::vector<uint32_t>& out, const std::vector<uint32_t>& entries,
                            const NeeClusters& cl, int nc, const int32_t* emitCluster, int ne)
{
    out[NEE_HDR_ENTRY_AT] = (uint32_t)out.size();
    out.insert(out.end(), entries.begin(), entries.end());
    out[NEE_HDR_CLUSTER_AT] = (uint32_t)out.size();
    for (int c = 0; c < nc; c++)
    {
        out.push_back(cl.first[(size_t)c]);
        out.push_back(cl.first[(size_t)c + 1] - cl.first[(size_t)c]);
    }
    out[NEE_HDR_TRI_AT] = (uint32_t)out.size();
    for (size_t k = 0; k < cl.member.size(); k++)
    {
        out.push_back(cl.member[k]);
        out.push_back(NeeBits(cl.triCdf[k]));
    }
    out[NEE_HDR_EMIT_AT] = (uint32_t)out.size();
    for (int e = 0; e < ne; e++)
    {
        const int32_t c = emitCluster[e];
        out.push_back(c >= 0 && c < nc ? (uint32_t)c : NEE_NO_CLUSTER);
        out.push_back(NeeBits(cl.inPdf[(size_t)e]));
    }
}

// Fill `out` with the lists' buffer (nee_sampling.h's layout) for grid g. Cluster ci's
// centre is (cx[ci], cy[ci]); static emitter e belongs to cluster emitCluster[e] (-1 for
// none) and has power emitW[e], the weight the global cdf uses. A cluster's power is the
// sum of its emitters'. Its estimate at a cell is power / max(d^2, NEE_NEAR^2), d the 2D
// distance from its centre to the cell's box, and see(cell, ci) false makes it 0 (the
// raster polar map's cull). A cell keeps its `cap` largest estimates above 0, ties to the
// lower cluster id, sorted by cluster id. The stats are upper bounds, from the clusters in
// range of each cell's NEE_BLOCK square before the cull and the cap: the largest such
// count, and the cells whose count is over the cap.
template <class See = KeepAll>
inline ListStats BuildNeeCellLists(const Grid& g, const float* cx, const float* cy, int nc,
                                   const int32_t* emitCluster, const float* emitW, int ne,
                                   uint32_t cap, std::vector<uint32_t>& out,
                                   const See& see = See())
{
    ListStats st;
    const size_t cells = (g.cell > 0.0f) ? (size_t)std::max(g.w, 0) * (size_t)std::max(g.h, 0) : 0;
    nc = std::max(nc, 0);
    ne = std::max(ne, 0);
    const NeeClusters cl = NeeGroupClusters(nc, emitCluster, emitW, ne);

    out.assign(NEE_HDR_WORDS, 0u);
    out[NEE_HDR_CELLS]    = (uint32_t)cells;
    out[NEE_HDR_EMITTERS] = (uint32_t)ne;
    out[NEE_HDR_CLUSTERS] = (uint32_t)nc;
    out[NEE_HDR_CELL_AT]  = (uint32_t)out.size();
    out.resize(out.size() + 2 * cells, 0u);
    std::vector<uint32_t> entries;
    std::vector<int> live;                       // clusters with power
    for (int c = 0; c < nc; c++) if (cl.power[(size_t)c] > 0.0) live.push_back(c);
    entries.reserve(cells * std::min<size_t>(cap, live.size()) * NEE_ENTRY_WORDS);
    // Cells are ranked a block at a time (NeeRankBlock, then NeeRankCell for each cell):
    // the lists come out as a full scan would make them, at a fraction of the scan.
    const int B = NEE_BLOCK;
    std::vector<NeeEstimate> l, order;
    std::vector<float> w, cdf, pdf;
    for (int by0 = 0; cells && by0 < g.h; by0 += B)
    for (int bx0 = 0; bx0 < g.w; bx0 += B)
    {
        const int bx1 = std::min(bx0 + B, g.w) - 1, by1 = std::min(by0 + B, g.h) - 1;
        NeeRankBlock(g, bx0, by0, bx1, by1, cx, cy, cl.power, live, order);
        // The stats: clusters in range of the block, an upper bound for each of its cells.
        const uint32_t inBlock = (uint32_t)order.size();
        if (inBlock > st.worst) { st.worst = inBlock; st.worstCell = (size_t)by0 * g.w + bx0; }
        if (inBlock > cap) st.overflow += (uint32_t)((bx1 - bx0 + 1) * (by1 - by0 + 1));
        for (int iy = by0; iy <= by1; iy++)
        for (int ix = bx0; ix <= bx1; ix++)
        {
            const size_t cell = (size_t)iy * g.w + ix;
            NeeRankCell(g, cell, ix, iy, cx, cy, cl.power, order, cap, see, l);
            std::sort(l.begin(), l.end(), [](const NeeEstimate& a, const NeeEstimate& b) {
                return a.second < b.second;
            });
            if (l.empty()) continue;
            w.resize(l.size()); cdf.resize(l.size()); pdf.resize(l.size());
            for (size_t k = 0; k < l.size(); k++) w[k] = l[k].first;
            nee_build_cdf(w.data(), (int)l.size(), cdf.data(), pdf.data());
            // Cells are filled a block at a time, so the entries are not in cell order:
            // each cell's two words say where its own run starts.
            out[NEE_HDR_WORDS + 2 * cell]     = (uint32_t)(entries.size() / NEE_ENTRY_WORDS);
            out[NEE_HDR_WORDS + 2 * cell + 1] = (uint32_t)l.size();
            for (size_t k = 0; k < l.size(); k++)
            {
                entries.push_back(l[k].second);
                entries.push_back(NeeBits(cdf[k]));
                entries.push_back(NeeBits(pdf[k]));
            }
        }
    }
    NeeAppendTables(out, entries, cl, nc, emitCluster, ne);
    return st;
}

// The most cell entries IndexWallsByCell builds (256 MiB of idx). Real maps need a few
// million at most; a crafted map with long lines can ask for more than uint32 holds.
static const size_t kMaxWallCellEntries = (size_t)1 << 26;

// DOOM-0652: list, for each cell of grid gr, the walls whose box overlaps it, as offsets
// at[cell .. cell + 1) into idx. The raster lights (B2) and the probes (B5) share it.
// DOOM-0755: the total is counted first; over kMaxWallCellEntries nothing is indexed (every
// cell's list is empty, so walls block no light) and the result is false.
inline bool IndexWallsByCell(const Grid& gr, const std::vector<Wall2D>& walls,
                             std::vector<uint32_t>& at, std::vector<uint32_t>& idx)
{
    const int n = (int)walls.size();
    const size_t cells = (size_t)gr.w * gr.h;
    at.assign(cells + 1, 0u);
    idx.clear();
    if (cells == 0) return true;   // no grid: CellOf's bound would be -1
    size_t total = 0;
    for (int i = 0; i < n; i++)
    {
        const Wall2D& w = walls[(size_t)i];
        const int x0 = CellOf(gr, std::min(w.x1, w.x2), gr.ox, gr.w - 1), x1 = CellOf(gr, std::max(w.x1, w.x2), gr.ox, gr.w - 1);
        const int y0 = CellOf(gr, std::min(w.y1, w.y2), gr.oy, gr.h - 1), y1 = CellOf(gr, std::max(w.y1, w.y2), gr.oy, gr.h - 1);
        total += (size_t)(x1 - x0 + 1) * (size_t)(y1 - y0 + 1);
        if (total > kMaxWallCellEntries) return false;
    }
    for (int pass = 0; pass < 2; pass++)
    {
        if (pass == 1)
        {
            for (size_t c = 0; c < cells; c++) at[c + 1] += at[c];
            idx.assign(at[cells], 0u);
        }
        std::vector<uint32_t> fill(pass == 1 ? cells : 0, 0u);
        for (int i = 0; i < n; i++)
        {
            const Wall2D& w = walls[(size_t)i];
            const int x0 = CellOf(gr, std::min(w.x1, w.x2), gr.ox, gr.w - 1), x1 = CellOf(gr, std::max(w.x1, w.x2), gr.ox, gr.w - 1);
            const int y0 = CellOf(gr, std::min(w.y1, w.y2), gr.oy, gr.h - 1), y1 = CellOf(gr, std::max(w.y1, w.y2), gr.oy, gr.h - 1);
            for (int iy = y0; iy <= y1; iy++)
            for (int ix = x0; ix <= x1; ix++)
            {
                const size_t c = (size_t)iy * gr.w + ix;
                if (pass == 0) at[c + 1]++;
                else           idx[at[c] + fill[c]++] = (uint32_t)i;
            }
        }
    }
    return true;
}

}  // namespace lgrid

#endif
