// seep_index.h — DOOM-0760: the seep flood's openings grouped by sector, with a cap per sector.
//
// Apart from RB_BuildSeepField() so a test can reach it without the engine.
//
// The flood relaxes every pair of openings that share a sector, and the rasteriser measures
// each cell against every opening of its sector, so one sector's opening count enters the
// load time squared. A crafted WAD can give one sector tens of thousands of open segs and
// stall the level load. Each sector therefore keeps only its first RB_SEEP_MAX_SECTOR_PORTALS
// openings. The most any stock map has is 275 (DOOM II MAP24), so no real map reaches the cap.
#ifndef SEEP_INDEX_H
#define SEEP_INDEX_H

#define RB_SEEP_MAX_SECTOR_PORTALS 4096

typedef struct
{
    float x, y;       // world midpoint of the opening
    float x1, y1, x2, y2; // its ends, for a cell's distance to it (seep_dist.h)
    int   secA, secB; // the two sectors it joins
    float d;          // distance to outdoor air, filled by the search
} rb_portal_t;

// Groups portals by sector: sector s's portals are list[first[s] .. first[s + 1]), in portal
// order, at most RB_SEEP_MAX_SECTOR_PORTALS of them. first has numsectors + 1 entries, list
// room for 2 * np, and fill is numsectors ints of scratch. Returns how many of a portal's
// places in a sector's list the cap left out.
static inline int RB_SeepIndexSectors(const rb_portal_t* portals, int np, int numsectors,
                                      int* first, int* list, int* fill)
{
    int i, j, dropped = 0;
    for (i = 0; i <= numsectors; i++)
        first[i] = 0;
    for (i = 0; i < np; i++)
    {
        const int sec[2] = { portals[i].secA, portals[i].secB };
        for (j = 0; j < 2; j++)
        {
            if (first[sec[j]] < RB_SEEP_MAX_SECTOR_PORTALS)
                first[sec[j]]++;
            else
                dropped++;
        }
    }
    for (i = 0, j = 0; i < numsectors; i++)   // counts -> start offsets
    {
        const int c = first[i];
        first[i] = j;
        fill[i]  = j;
        j += c;
    }
    first[numsectors] = j;
    for (i = 0; i < np; i++)
    {
        const int sec[2] = { portals[i].secA, portals[i].secB };
        for (j = 0; j < 2; j++)
            if (fill[sec[j]] < first[sec[j] + 1])
                list[fill[sec[j]]++] = i;
    }
    return dropped;
}

#endif
