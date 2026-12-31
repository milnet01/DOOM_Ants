// liquid_fog.h -- DOOM-0316: the mist over slime, lava and water. Spec DOOM-0316
// sections 4.4 and 4.5.
//
// It holds how thick and what colour each liquid's own air is, and works out which of the
// fog's cells have that air. The renderer and the tests reach it here, without the engine.
#ifndef LIQUID_FOG_H
#define LIQUID_FOG_H

#include <stddef.h>
#include <strings.h>   // strncasecmp

#include "seep_flood.h"

typedef struct
{
    float density;   // extinction in the liquid's own air, before the fog dial
    float tint[3];   // hue of its sky-lit mist; the largest channel is exactly 1, because
                     // the shader reads the density back as the largest channel of the product
    float glow;      // fog-only gain on the surface's own light; 0 = no fog light. A point
                     // light under-reads a broad pool, so slime takes 4 (DOOM-0330). Lava is
                     // about three times brighter, and a gain hid whole rooms (DOOM-0321)
} rb_liquid_fog_t;

// How far past a pool's edge its mist reaches, in world units along open space.
#define RB_LIQUID_FOG_REACH 128.0f

// The row for a flat's name (at most 8 characters, any case), or NULL when it gives no mist.
// Every flat of one liquid gives the same pointer.
static inline const rb_liquid_fog_t* RB_LiquidFog(const char* flat)
{
    static const rb_liquid_fog_t slime = { 0.002f, { 0.705f, 1.0f, 0.675f }, 4.0f };
    static const rb_liquid_fog_t lava  = { 0.0015f, { 1.0f, 0.6f, 0.4f }, 1.0f };
    static const rb_liquid_fog_t water = { 0.002f, { 1.0f, 1.0f, 1.0f }, 0.0f };
    static const struct { const char* name; const rb_liquid_fog_t* row; } flats[] = {
        { "NUKAGE1", &slime }, { "NUKAGE2", &slime }, { "NUKAGE3", &slime },
        { "LAVA1", &lava }, { "LAVA2", &lava }, { "LAVA3", &lava }, { "LAVA4", &lava },
        { "FWATER1", &water }, { "FWATER2", &water }, { "FWATER3", &water }, { "FWATER4", &water },
        { "SWATER1", &water }, { "SWATER2", &water }, { "SWATER3", &water }, { "SWATER4", &water },
    };
    size_t i;
    for (i = 0; i < sizeof flats / sizeof flats[0]; i++)
        if (strncasecmp(flat, flats[i].name, 8) == 0)
            return flats[i].row;
    return NULL;
}

// The fog's cells, for RB_LiquidAirFill. Row-major arrays of w * h.
typedef struct
{
    int          w, h;
    float        originX, originY, cell;   // world XY of cell (0, 0)'s centre, and the cell size
    const int*   sector;                   // the sector whose air the cell holds, -1 for none
    const float* floor;                    // that sector's floor height
} rb_liquid_cells_t;

// Fills out, four floats a cell: rgb = density x tint x nearness, a = the height the mist
// lies on. rows[s] is sector s's liquid, or NULL. portals, first and list are the seep
// flood's openings; the search overwrites each portal's d. It runs once per liquid
// present, from the openings on that liquid's edge, so mist goes through a doorway and never
// through a wall. A cell takes the liquid that is thickest there. A cell without air takes
// no mist and its neighbours' mean floor, which the shader's blend between cells needs.
// Returns 0 when memory ran out.
static inline int RB_LiquidAirFill(const rb_liquid_cells_t* cells, const rb_liquid_fog_t* const* rows,
                                   int numsectors, rb_portal_t* portals, int np,
                                   const int* first, const int* list, float* out)
{
    const int w = cells->w, h = cells->h;
    int       ix, iy, dx, dy, s, i, k;

    for (iy = 0; iy < h; iy++)
        for (ix = 0; ix < w; ix++)
        {
            const int c   = iy * w + ix;
            float     sum = 0.0f;
            int       n   = 0;
            out[c * 4] = out[c * 4 + 1] = out[c * 4 + 2] = 0.0f;
            if (cells->sector[c] >= 0)
            {
                out[c * 4 + 3] = cells->floor[c];
                continue;
            }
            for (dy = -1; dy <= 1; dy++)
                for (dx = -1; dx <= 1; dx++)
                {
                    const int nx = ix + dx, ny = iy + dy;
                    if (nx < 0 || ny < 0 || nx >= w || ny >= h || cells->sector[ny * w + nx] < 0)
                        continue;
                    sum += cells->floor[ny * w + nx];
                    n++;
                }
            out[c * 4 + 3] = n ? sum / n : 0.0f;
        }

    for (s = 0; s < numsectors; s++)
    {
        const rb_liquid_fog_t* row = rows[s];
        if (!row)
            continue;
        for (i = 0; rows[i] != row; i++)
            ;
        if (i < s)
            continue;                       // this liquid is already searched from

        for (i = 0; i < np; i++)
            portals[i].d = (rows[portals[i].secA] == row || rows[portals[i].secB] == row)
                         ? 0.0f : RB_LIQUID_FOG_REACH;
        if (!RB_SeepFlood(portals, np, first, list, RB_LIQUID_FOG_REACH))
            return 0;
        for (i = 0; i < w * h; i++)
        {
            const int sec = cells->sector[i];
            float*    o   = &out[i * 4];
            float     d, sigma;
            if (sec < 0)
                continue;
            d = rows[sec] == row ? 0.0f
              : RB_SeepCellDist(portals, first, list, sec, cells->originX + (i % w) * cells->cell,
                                cells->originY + (i / w) * cells->cell, RB_LIQUID_FOG_REACH);
            sigma = row->density * (1.0f - d / RB_LIQUID_FOG_REACH);
            if (sigma > fmaxf(o[0], fmaxf(o[1], o[2])))
                for (k = 0; k < 3; k++)
                    o[k] = sigma * row->tint[k];
        }
    }
    return 1;
}

#endif
