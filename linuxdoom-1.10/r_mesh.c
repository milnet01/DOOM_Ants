// Emacs style mode select   -*- C -*-
//-----------------------------------------------------------------------------
//
// Copyright(C) 1993-1996 Id Software, Inc.
// Copyright(C) 2026 DOOM_Ants contributors
//
// This program is free software; you can redistribute it and/or
// modify it under the terms of the GNU General Public License
// as published by the Free Software Foundation; either version 2
// of the License, or (at your option) any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License for more details.
//
// DESCRIPTION:
//    DOOM-0008 geometry conversion (see r_mesh.h). Walls come from segs,
//    floor/ceiling caps from subsectors. Sky surfaces go into their own sky
//    list (emit_sky_wall, emit_sky_cap; DOOM-0141), not the solid mesh.
//
//-----------------------------------------------------------------------------

#include <stddef.h>     // offsetof
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <limits.h>
#include <math.h>

#include "doomtype.h"
#include "doomdef.h"    // SCREENHEIGHT (view-window -> NDC for the weapon)
#include "m_fixed.h"
#include "doomdata.h"   // NF_SUBSECTOR (BSP child = leaf flag)
#include "r_defs.h"
#include "r_state.h"    // segs/subsectors/sectors/nodes + counts, firstflat, textureheight
#include "r_data.h"     // R_GetColumn
#include "r_main.h"     // R_PointInSubsector (RB_SectorAtPoint)
#include "doomstat.h"   // skyflatnum, players, consoleplayer
#include "p_local.h"    // P_LineOpening + openrange (DOOM-0011 L1d's seep fill)
#include "p_mobj.h"     // mobj_t (the things billboarded as sprites)
#include "p_pspr.h"     // FF_FRAMEMASK / FF_FULLBRIGHT
#include "tables.h"     // ANG45
#include "m_swap.h"     // SHORT / LONG (sprite patch headers)
#include "i_system.h"   // I_Error
#include "w_wad.h"      // W_CacheLumpNum/Name
#include "z_zone.h"     // PU_CACHE
#include "seg_project.h" // DOOM-0180 RB_ProjectOnLine (seg -> its linedef's line)
#include "sky_seal.h"    // DOOM-0322 sky lid height, seals, upper-step kind
#include "sky_tint.h"    // DOOM-0509 the colour a sky gives the air
#include "step_wall.h"   // DOOM-0500 step walls on both sides, clamped
#include "flat_uv.h"     // DOOM-0634 which texel of a flat lands on a map point
#include "sprite_cap.h"  // DOOM-0459 nearest-first order past the sprite cap
#include "r_backend.h"  // rendermode: pickup models are Ultra art (DOOM-0539)
#include "r_mesh.h"
#include "sprite_flags.h"
#include "seep_dist.h"   // DOOM-0536 a cell's distance to an opening
#include "seep_index.h"  // DOOM-0760 openings grouped by sector, capped per sector
#include "patch_bounds.h"
#include "atlas_bounds.h"
#include "wall_relief.h"   // DOOM-0541 real depth in a wall
#include "wall_flow.h"     // DOOM-0851 one picture round a run of joined walls
#include "static_runs.h"   // DOOM-0612 runs the per-tic scan checks once
#include "mover_split.h"   // DOOM-0808 still triangles before moving ones
#include "vert_light.h"    // DOOM-0629 which sector's live light a vertex shows

// Texture geometry tables from r_data.c (no public header declares them).
// texturewidthmask+1 is the wall's tiling width (matches how R_GetColumn masks
// column lookups — non-power-of-two textures tile at this width, exactly as the
// software renderer shows them); textureheight is the wall's pixel height.
extern int*     texturewidthmask;
extern int      numtextures;
extern int      numflats;

// DOOM-0141: the level's sky wall-texture index (r_sky.c). Sky ceilings/borders are
// emitted into the RT-only sky list below with this texnum so the path tracer samples
// the same sky panorama the raster path's RB_BuildSky uses.
extern int      skytexture;

// DOOM-0119: the WAD REJECT sector->sector visibility lump, cached by P_SetupLevel
// (declared in p_local.h, not pulled in here). numsectors/sectors/subsectors/segs
// come from r_state.h.
extern byte*    rejectmatrix;

//
// Growable vertex array.
//
typedef struct
{
    rb_vertex_t* v;
    int          count;
    int          cap;
    // Per-triangle subsector id (DOOM-0009 step 4c). push_tri stamps the current
    // subsector (cur_ss) onto each triangle so a ray hit can locate its room's GI
    // probe. Parallel to the triangle list (one entry per 3 verts).
    int*         ssid;
    int          ssidcount;
    int          ssidcap;
    int          cur_ss;
    // DOOM-0141: sky backdrop tris (RT-only, separate acceleration structure). No
    // ssid/probe tag — sky is fullbright and never reflects, so it carries no GI.
    rb_vertex_t* sky;
    int          skycount;
    int          skycap;
    // DOOM-0322: the level's sky lid (the highest sky ceiling), where every sky
    // ceiling cap is emitted; haveSkyLid is 0 on a level with no sky ceiling.
    fixed_t      skyLid;
    int          haveSkyLid;
} builder_t;

static void push_vert(builder_t* b, rb_vertex_t vert)
{
    if (b->count == b->cap)
    {
        // DOOM-0546: doubling a signed int past INT_MAX is undefined; stop with a message first.
        if (b->cap > INT_MAX / 2)
            I_Error("RB_BuildLevelMesh: %d vertices, more than the mesh can hold", b->count);
        b->cap = b->cap ? b->cap * 2 : 8192;
        b->v = realloc(b->v, (size_t)b->cap * sizeof(rb_vertex_t));
        if (!b->v)
            I_Error("RB_BuildLevelMesh: out of memory at %d vertices", b->count);
    }
    b->v[b->count++] = vert;
}

static void push_ssid(builder_t* b, int ss)
{
    if (b->ssidcount == b->ssidcap)
    {
        b->ssidcap = b->ssidcap ? b->ssidcap * 2 : 4096;
        b->ssid = realloc(b->ssid, b->ssidcap * sizeof(int));
        if (!b->ssid)
            I_Error("RB_BuildLevelMesh: out of memory at %d tri-ids", b->ssidcount);
    }
    b->ssid[b->ssidcount++] = ss;
}

static rb_vertex_t mkv(float x, float y, float z,
                       float nx, float ny, float nz,
                       float u, float v, int texnum, int flags, float light)
{
    rb_vertex_t out;
    out.x = x;   out.y = y;   out.z = z;
    out.nx = nx; out.ny = ny; out.nz = nz;
    out.u = u;   out.v = v;
    out.texnum = texnum; out.flags = flags; out.light = light;
    out.vsector = 0; out.vplane = RB_PLANE_NONE;   // static unless tagged below
    out.vtexsec = 0; out.vtexplane = RB_PLANE_NONE; out.vtexoff = 0.0f;
    out.vtexside = -1; out.vtexslot = 0;           // flat/static unless emit_wall tags it
    return out;
}

static void push_tri(builder_t* b, rb_vertex_t a, rb_vertex_t c, rb_vertex_t d)
{
    push_vert(b, a); push_vert(b, c); push_vert(b, d);
    push_ssid(b, b->cur_ss);   // tag this triangle with the subsector being emitted
}

// Quad corners given counter-clockwise; split into two triangles.
static void push_quad(builder_t* b, rb_vertex_t a, rb_vertex_t c,
                      rb_vertex_t d, rb_vertex_t e)
{
    push_tri(b, a, c, d);
    push_tri(b, a, d, e);
}

// DOOM-0141: push one sky backdrop triangle (separate list, no ssid tag).
static void sky_push_tri(builder_t* b, rb_vertex_t a, rb_vertex_t c, rb_vertex_t d)
{
    if (b->skycount + 3 > b->skycap)
    {
        b->skycap = b->skycap ? b->skycap * 2 : 1024;
        b->sky = realloc(b->sky, b->skycap * sizeof(rb_vertex_t));
        if (!b->sky)
            I_Error("RB_BuildLevelMesh: out of memory at %d sky verts", b->skycount);
    }
    b->sky[b->skycount++] = a;
    b->sky[b->skycount++] = c;
    b->sky[b->skycount++] = d;
}

// DOOM-0180: a seg's endpoints, snapped back onto its linedef's exact line.
//
// Use this for EVERY piece of mesh geometry built along a seg -- walls and the
// half-planes the floor/ceiling caps are clipped to alike. The stored endpoints
// are integers, so a node-builder split of a diagonal linedef rounds off the true
// line, and because the two sides are split independently they trace different
// polylines; a wall on one and the neighbouring caps on the other then miss each
// other by up to a unit and leave a hole. seg_project.h has the full account.
static void seg_line_xy(const seg_t* seg, float* x1, float* y1,
                        float* x2, float* y2)
{
    const line_t* ld = seg->linedef;
    double ax = ld->v1->x / (double)FRACUNIT, ay = ld->v1->y / (double)FRACUNIT;
    double dx = ld->dx    / (double)FRACUNIT, dy = ld->dy    / (double)FRACUNIT;
    RB_ProjectOnLine(ax, ay, dx, dy, seg->v1->x / (double)FRACUNIT,
                     seg->v1->y / (double)FRACUNIT, x1, y1);
    RB_ProjectOnLine(ax, ay, dx, dy, seg->v2->x / (double)FRACUNIT,
                     seg->v2->y / (double)FRACUNIT, x2, y2);
}

// The seg's two ends on its linedef (seg_line_xy), its length, and its front-facing unit
// normal: the front sector is on the right-hand side walking v1->v2, so the normal is the
// direction turned -90 degrees, (dy, -dx) / len. A zero-length seg gets a zero normal.
static float seg_frame(const seg_t* seg, float* x1, float* y1, float* x2, float* y2,
                       float* nx, float* ny)
{
    float dx, dy, len;
    seg_line_xy(seg, x1, y1, x2, y2);
    dx  = *x2 - *x1; dy = *y2 - *y1;
    len = sqrtf(dx * dx + dy * dy);
    *nx = len > 0.0f ? dy / len : 0.0f;
    *ny = len > 0.0f ? -dx / len : 0.0f;
    return len;
}

// DOOM-0141: emit a sky-border wall (the vertical gap between two open-sky sectors of
// different ceiling height, where classic DOOM shows sky in place of an upper
// texture) as sky backdrop geometry. Fills the [zb, zt] span across the seg so the
// view can't see through to geometry beyond; flagged RB_MESH_SKYDOME (world-space
// sky, UVs unused) so both the tracer and the raster occluder pass paint it as sky.
// DOOM-0322: `offset` moves the quad that many map units into the seg's FRONT
// sector, along seg_frame's front normal. The quad's own normal is that one negated,
// pointing into the back sector. sky_seal.h says when a seal needs it.
static void emit_sky_wall(builder_t* bld, const seg_t* seg, fixed_t zb, fixed_t zt,
                          float offset)
{
    float x1, y1, x2, y2;
    float zbf = zb / (float)FRACUNIT, ztf = zt / (float)FRACUNIT;
    float nx, ny;
    rb_vertex_t a, b, c, d;
    if (ztf <= zbf) return;
    if (seg_frame(seg, &x1, &y1, &x2, &y2, &nx, &ny) > 0.0f)
    {
        nx = -nx; ny = -ny;               // into the back sector
    }
    x1 -= nx * offset; y1 -= ny * offset;
    x2 -= nx * offset; y2 -= ny * offset;
    a = mkv(x1, y1, zbf, nx, ny, 0.0f, 0.0f, 0.0f, skytexture, RB_MESH_SKYDOME, 1.0f);
    b = mkv(x2, y2, zbf, nx, ny, 0.0f, 0.0f, 0.0f, skytexture, RB_MESH_SKYDOME, 1.0f);
    c = mkv(x2, y2, ztf, nx, ny, 0.0f, 0.0f, 0.0f, skytexture, RB_MESH_SKYDOME, 1.0f);
    d = mkv(x1, y1, ztf, nx, ny, 0.0f, 0.0f, 0.0f, skytexture, RB_MESH_SKYDOME, 1.0f);
    sky_push_tri(bld, a, b, c);
    sky_push_tri(bld, a, c, d);
}

// DOOM-0142: fill a wall step the map left untextured ("-") with the back sector's
// flat, as GZDoom does. Classic draws nothing there and the frame shows black (or,
// in the original, whatever was drawn before); the true-3D mesh would otherwise
// leave a hole to see through. picsec/picslot name the flat to follow as it
// animates (RB_TEXSLOT_FLOORPIC / _CEILPIC); the edges follow their sectors'
// heights like any wall's. The flat is tiled in world units along the wall and
// down from world z = 0, and is never re-pegged: a flat has no pegging rule.
static void emit_flat_wall(builder_t* bld, seg_t* seg, fixed_t bottomz, fixed_t topz,
                           int picsec, int picslot,
                           int botsec, int botplane, int topsec, int topplane)
{
    float x1, y1, x2, y2, zb, zt, len, nx, ny, u0, u1, light;
    const sector_t* ps = &sectors[picsec];
    int   pic = picslot == RB_TEXSLOT_CEILPIC ? ps->ceilingpic : ps->floorpic;
    rb_vertex_t bl, br, tr, tl;

    if (topz < bottomz) return;               // inverted: skip, as emit_wall does
    if (pic < 0 || pic >= numflats) return;   // DOOM-0073-style bound on a WAD short

    len = seg_frame(seg, &x1, &y1, &x2, &y2, &nx, &ny);   // front-facing, as emit_wall
    if (len < 1e-4f) return;
    zb = bottomz / (float)FRACUNIT; zt = topz / (float)FRACUNIT;
    u0 = (seg->offset + seg->sidedef->textureoffset) / (float)FRACUNIT;
    u1 = u0 + len;

    light = RB_LevelLight(seg->frontsector->lightlevel);

    pic = flattranslation[pic];
    bl = mkv(x1, y1, zb, nx, ny, 0.0f, u0, -zb, pic, RB_MESH_FLAT, light);
    br = mkv(x2, y2, zb, nx, ny, 0.0f, u1, -zb, pic, RB_MESH_FLAT, light);
    tr = mkv(x2, y2, zt, nx, ny, 0.0f, u1, -zt, pic, RB_MESH_FLAT, light);
    tl = mkv(x1, y1, zt, nx, ny, 0.0f, u0, -zt, pic, RB_MESH_FLAT, light);
    bl.vsector = br.vsector = botsec; bl.vplane = br.vplane = botplane;
    tr.vsector = tl.vsector = topsec; tr.vplane = tl.vplane = topplane;
    bl.vtexsec  = br.vtexsec  = tr.vtexsec  = tl.vtexsec  = picsec;
    bl.vtexslot = br.vtexslot = tr.vtexslot = tl.vtexslot = picslot;
    // DOOM-0500: names the own side for an RB_PLANE_*_STEP edge.
    bl.vtexside = br.vtexside = tr.vtexside = tl.vtexside = (int)(seg->sidedef - sides);
    push_quad(bld, bl, br, tr, tl);
}

// How many whole tiles to slide a wall's U, the same for every wall on one plane. REPEAT makes
// that invisible to art of one tile. HD art spanning several (DOOM-0537) shows another stretch
// on each wall, instead of every short wall starting on the same one. 24 is a multiple of the
// spans in use. It is taken from the linedef, so all its segs agree and a mapper's alignment
// along a run of walls holds: the normal too comes from the linedef's own dx/dy, not from
// each seg's projected endpoints, which can round two segs of one line apart (DOOM-0553).
static int wall_span_tiles(const seg_t* seg)
{
    const line_t* ld  = seg->linedef;
    const float   ldx = ld->dx / (float)FRACUNIT, ldy = ld->dy / (float)FRACUNIT;
    const float   len = sqrtf(ldx * ldx + ldy * ldy);
    // The front side's normal, as emit_wall's (dy, -dx); a back-side seg runs v2->v1.
    const float   flip = (ld->sidenum[1] >= 0 && seg->sidedef == &sides[ld->sidenum[1]]) ? -1.0f : 1.0f;
    const float   nx = len > 0.0f ? flip * ldy / len : 0.0f;
    const float   ny = len > 0.0f ? -flip * ldx / len : 0.0f;
    const int d = (int)lroundf(nx * (seg->linedef->v1->x / (float)FRACUNIT)
                             + ny * (seg->linedef->v1->y / (float)FRACUNIT));
    unsigned h = (unsigned)d * 2654435761u
               ^ (unsigned)lroundf(nx * 64.0f) * 40503u ^ (unsigned)lroundf(ny * 64.0f) * 9973u;
    h ^= h >> 15;
    return (int)(h % 24u);
}

// DOOM-0851: the flowing textures, one byte a texture, and while a mesh is being built where each
// one's picture starts: per linedef, side and texture slot, or -1 for a wall that does not flow.
static unsigned char* flow_tex;
static float*         flow_u;
#define FLOW_SLOTS 3   // RB_TEXSLOT_TOP, _MID and _BOTTOM

void RB_SetFlowWalls(const int* texnums, int n)
{
    int i;
    free(flow_tex);
    flow_tex = n > 0 ? calloc((size_t)numtextures, 1) : NULL;
    for (i = 0; flow_tex && i < n; i++)
        if (texnums[i] > 0 && texnums[i] < numtextures)
            flow_tex[texnums[i]] = 1;
}

// Finds every flowing wall's start. With no memory flow_u stays NULL and each wall keeps its own.
static void flow_place_walls(void)
{
    rb_flow_edge_t* edges;
    const int places = numlines * 2 * FLOW_SLOTS;
    int*      place;   // each edge's index in flow_u
    int       p, n = 0;

    free(flow_u);
    flow_u = NULL;
    if (rendermode != RB_RT3D || !flow_tex)
        return;
    edges  = malloc((size_t)(places + 1) * sizeof *edges);
    place  = malloc((size_t)(places + 1) * sizeof *place);
    flow_u = malloc((size_t)(places + 1) * sizeof *flow_u);
    for (p = 0; edges && place && flow_u && p < places; p++)
    {
        const line_t* ld   = &lines[p / (2 * FLOW_SLOTS)];
        const int     back = p / FLOW_SLOTS % 2, slot = p % FLOW_SLOTS;
        const side_t* sd;
        int           tex;
        flow_u[p] = -1.0f;
        if (ld->sidenum[back] < 0)
            continue;
        sd  = &sides[ld->sidenum[back]];
        tex = slot == RB_TEXSLOT_TOP ? sd->toptexture
            : slot == RB_TEXSLOT_MID ? sd->midtexture : sd->bottomtexture;
        if (tex <= 0 || tex >= numtextures || !flow_tex[tex])
            continue;
        edges[n].v1     = (int)((back ? ld->v2 : ld->v1) - vertexes);
        edges[n].v2     = (int)((back ? ld->v1 : ld->v2) - vertexes);
        edges[n].len    = hypotf(ld->dx / (float)FRACUNIT, ld->dy / (float)FRACUNIT);
        edges[n].tex    = tex;
        edges[n].sector = (int)(sd->sector - sectors);
        edges[n].slot   = slot;
        place[n++] = p;
    }
    if (!edges || !place || !flow_u || !RB_FlowWalls(edges, n, numvertexes))
    {
        free(flow_u);
        flow_u = NULL;
    }
    for (p = 0; flow_u && p < n; p++)
        flow_u[place[p]] = edges[p].u;
    free(edges);
    free(place);
}

// Sets *u0 to where the seg's picture starts and returns 1 when its wall flows, else returns 0.
static int flow_start(const seg_t* seg, int slot, int texnum, float* u0)
{
    const line_t* ld = seg->linedef;
    float         start;
    int           back;
    if (!flow_u || texnum >= numtextures || !flow_tex[texnum])
        return 0;
    back  = ld->sidenum[1] >= 0 && seg->sidedef == &sides[ld->sidenum[1]];
    start = flow_u[((ld - lines) * 2 + back) * FLOW_SLOTS + slot];
    if (start < 0.0f)
        return 0;
    // Kept small for the shaders' precision: 24 tiles is a multiple of the spans in use, as in
    // wall_span_tiles.
    *u0 = fmodf(start, 24.0f * (float)(texturewidthmask[texnum] + 1)) + seg->offset / (float)FRACUNIT;
    return 1;
}

// Wall pegging kind: selects which DOOM vertical-alignment rule emit_wall
// applies (faithful to r_segs.c). One-sided mids and two-sided masked rails
// share a rule; uppers and lowers each have their own.
enum { PEG_ONESIDED, PEG_UPPER, PEG_LOWER, PEG_MID };

// The sidedef texture a wall of this pegging kind draws: one-sided walls and two-sided
// rails draw the midtexture.
static int peg_texslot(int pegkind)
{
    return pegkind == PEG_UPPER ? RB_TEXSLOT_TOP : pegkind == PEG_LOWER ? RB_TEXSLOT_BOTTOM : RB_TEXSLOT_MID;
}

// DOOM-0541: the sunk rectangles of Ultra's walls that have real depth, from relief.csv, in file
// order. A later row covers an earlier one on the same texture.
#define RELIEF_MAX_ROWS 1024
typedef struct { int texnum; char name[9]; rb_relief_rect_t rect; } relief_row_t;
static relief_row_t   relief_rows[RELIEF_MAX_ROWS];
static int            relief_count;
static unsigned char* relief_moves;   // per sector, only while a mesh is being built
static int            relief_verts;   // vertices this build's relief walls added
static int            relief_thin;    // DOOM-0545: walls left flat, thinner than their art

void RB_LoadWallRelief(const char* path)
{
    FILE* f = path ? fopen(path, "r") : NULL;
    char  line[128];
    int   i, j, kept;
    relief_count = 0;
    if (!f)
        return;
    while (fgets(line, sizeof line, f))
    {
        char             name[9];
        rb_relief_rect_t r;
        int              tex;
        if (!RB_ReliefParseLine(line, name, &r))
            continue;
        tex = R_CheckTextureNumForName(name);
        if (tex <= 0)
            continue;             // this game's WAD has no such wall
        // DOOM-0546: a later row wins, so dropping the rows past the cap would change the
        // walls without a word. Refuse the file instead, and every wall stays flat.
        if (relief_count == RELIEF_MAX_ROWS)
        {
            printf("RB_LoadWallRelief: %s has more than %d rows; no wall gets depth.\n",
                   path, RELIEF_MAX_ROWS);
            relief_count = 0;
            break;
        }
        relief_rows[relief_count].texnum = tex;
        memcpy(relief_rows[relief_count].name, name, sizeof name);
        relief_rows[relief_count].rect   = r;
        relief_count++;
    }
    fclose(f);

    // DOOM-0546: the same for one texture past RB_RELIEF_MAX_RECTS rows: its walls stay flat.
    // Counted for every row before any is dropped, so dropping cannot change a later count.
    {
        static int rows[RELIEF_MAX_ROWS];
        for (i = 0; i < relief_count; i++)
        {
            int first = 1;   // the texture's first row, so it is warned about once
            rows[i] = 0;
            for (j = 0; j < relief_count; j++)
            {
                rows[i] += relief_rows[j].texnum == relief_rows[i].texnum;
                first &= j >= i || relief_rows[j].texnum != relief_rows[i].texnum;
            }
            if (first && rows[i] > RB_RELIEF_MAX_RECTS)
                printf("RB_LoadWallRelief: %s has %d rows, over %d; its walls stay flat.\n",
                       relief_rows[i].name, rows[i], RB_RELIEF_MAX_RECTS);
        }
        kept = 0;
        for (i = 0; i < relief_count; i++)
            if (rows[i] <= RB_RELIEF_MAX_RECTS)
                relief_rows[kept++] = relief_rows[i];
        relief_count = kept;
    }
}

int RB_WallReliefLoaded(void)
{
    return relief_count > 0;
}

// Line specials that build stairs (7 and 8: 8 units a step; 100 and 127: turbo, 16 units) or
// make a donut (9). 7, 9 and 127 are switches, 8 and 100 walk-over lines (p_switch.c, p_spec.c).
enum { LS_STAIRS_SWITCH = 7, LS_STAIRS_WALK = 8, LS_DONUT = 9,
       LS_TURBO_STAIRS_WALK = 100, LS_TURBO_STAIRS_SWITCH = 127 };

// Which sectors can move. Relief vertices stand still, so a wall on such a sector stays a plain
// quad that follows it. Better a flat wall than one that a door leaves hanging in the air.
// A line's tagged sectors come from the playsim's tag chains (P_FindSectorFromLineTag, DOOM-0682),
// and the stair walk follows each sector's own lines, so a big map costs about lines + sectors per
// mover rather than lines x sectors (DOOM-0681).
// relief_moves[] holds bits: RELIEF_MOVES for a sector that can move, and RELIEF_FRONTIER
// for one already queued by the stair or donut walk in progress (cleared to RELIEF_MOVES
// when that walk ends).
#define RELIEF_MOVES    1
#define RELIEF_FRONTIER 2

#define FOR_TAGGED(ld, s) \
    for (s = P_FindSectorFromLineTag(ld, -1); s >= 0; s = P_FindSectorFromLineTag(ld, s))

// Stairs and donuts also move sectors with no tag of their own. A stair spreads across two-sided
// lines to neighbours with the same floor picture; a donut moves the tagged sector's neighbours.
// queue has room for numsectors entries.
static void relief_mark_walks(int* queue)
{
    int i, s, k, n;
    for (i = 0; i < numlines; i++)
    {
        const int sp = lines[i].special;
        if (!lines[i].tag || !(sp == LS_STAIRS_SWITCH || sp == LS_STAIRS_WALK || sp == LS_DONUT
                              || sp == LS_TURBO_STAIRS_WALK || sp == LS_TURBO_STAIRS_SWITCH))
            continue;
        n = 0;
        FOR_TAGGED(&lines[i], s)
        {
            relief_moves[s] |= RELIEF_FRONTIER;
            queue[n++] = s;
        }
        for (k = 0; k < n; k++)             // a donut only reads the tagged sectors
        {
            const sector_t* sec = &sectors[queue[k]];
            int             j;
            for (j = 0; j < sec->linecount; j++)
            {
                const line_t* ld = sec->lines[j];
                int           o;
                if (!ld->frontsector || !ld->backsector)
                    continue;
                o = (int)((ld->frontsector == sec ? ld->backsector : ld->frontsector) - sectors);
                if (relief_moves[o] & RELIEF_FRONTIER)
                    continue;
                if (sp == LS_DONUT)      // a donut moves every neighbour; stairs spread by floor picture
                    relief_moves[o] |= RELIEF_MOVES;
                else if (sectors[o].floorpic == sec->floorpic)
                {
                    relief_moves[o] |= RELIEF_FRONTIER;
                    queue[n++] = o;
                }
            }
        }
        for (k = 0; k < n; k++)
            relief_moves[queue[k]] = RELIEF_MOVES;
    }
}

static void relief_mark_moving(void)
{
    int    i, s;
    int *  queue;
    relief_verts = 0;
    relief_thin  = 0;
    free(relief_moves);
    relief_moves = calloc((size_t)numsectors, 1);
    if (!relief_moves)
        return;
    queue = malloc((size_t)(numsectors ? numsectors : 1) * sizeof(*queue));
    if (!queue)
    {
        free(relief_moves);   // no table: no wall gets relief, as when the calloc fails
        relief_moves = NULL;
        return;
    }
    for (s = 0; s < numsectors; s++)
        if (sectors[s].tag == 666 || sectors[s].tag == 667     // boss deaths move these
            || RB_ReliefSectorSpecialMoves(sectors[s].special)  // DOOM-0544: timed doors
            || sectors[s].specialdata)   // DOOM-0808: moving now, its line perhaps already spent
            relief_moves[s] = RELIEF_MOVES;
    for (i = 0; i < numlines; i++)
    {
        const line_t* ld = &lines[i];
        if (!RB_ReliefSpecialMoves(ld->special))
            continue;
        // DOOM-0544: a hand-opened door opens its back sector, whatever its tag says.
        if (RB_ReliefManualDoor(ld->special))
        {
            if (ld->backsector)
                relief_moves[ld->backsector - sectors] = RELIEF_MOVES;
            continue;
        }
        // Any other mover moves every sector with its tag, tag 0 too:
        // P_FindSectorFromLineTag has no tag-0 guard. The back sector is marked as
        // well, at the cost of a flat wall, for a tag-0 line whose special is unknown.
        if (ld->tag == 0 && ld->backsector)
            relief_moves[ld->backsector - sectors] = RELIEF_MOVES;
        FOR_TAGGED(ld, s)
            relief_moves[s] = RELIEF_MOVES;
    }
    relief_mark_walks(queue);
    free(queue);
}
#undef FOR_TAGGED

typedef struct
{
    builder_t* bld;
    float      x1, y1, ux, uy, nx, ny, u0, zt, vtop, light;
    int        texnum, flags, side, slot;
} relief_ctx_t;

static void relief_emit(const rb_relief_vert_t q[4], void* user)
{
    const relief_ctx_t* c = (const relief_ctx_t*)user;
    rb_vertex_t         o[4];
    int                 k;
    for (k = 0; k < 4; k++)
    {
        const rb_relief_vert_t* v = &q[k];
        const float             t = v->u - c->u0;
        o[k] = mkv(c->x1 + c->ux * t + c->nx * v->d, c->y1 + c->uy * t + c->ny * v->d,
                   c->zt - (v->v - c->vtop),
                   c->ux * v->nu + c->nx * v->nd, c->uy * v->nu + c->ny * v->nd, -v->nv,
                   v->tu, v->tv, c->texnum, c->flags, c->light);
        o[k].vtexside = c->side;
        o[k].vtexslot = c->slot;
    }
    push_quad(c->bld, o[0], o[1], o[2], o[3]);
}

static int relief_fits_behind(const relief_ctx_t* c, float len, float depth, float zb, float zt);

// Draws this wall with real depth and returns 1, or returns 0 and the caller draws it flat. Ultra
// only, as the depth belongs to its art; RB_Vulkan_TierChanged rebuilds the mesh on a switch.
static int emit_relief_wall(builder_t* bld, const seg_t* seg, int texnum, int flags, int pegkind,
                            const relief_ctx_t* base, float u1, float vbot)
{
    rb_relief_rect_t rects[RB_RELIEF_MAX_RECTS];
    relief_ctx_t     c = *base;
    int              i, n = 0, built;
    const int        verts0 = bld->count, ssid0 = bld->ssidcount;

    // PEG_MID is a sheet with open space on both sides (a grate, a walk-through secret
    // wall): the depth goes in behind the face, so it would stick out on the far side.
    if (rendermode != RB_RT3D || !relief_count || !relief_moves || pegkind == PEG_MID || vbot <= c.vtop
        || relief_verts > RB_RELIEF_MAX_LEVEL_VERTS)
        return 0;
    if (relief_moves[seg->frontsector - sectors]
        || (seg->backsector && relief_moves[seg->backsector - sectors]))
        return 0;
    for (i = 0; i < relief_count && n < RB_RELIEF_MAX_RECTS; i++)
        if (relief_rows[i].texnum == texnum)
            rects[n++] = relief_rows[i].rect;
    if (!n)
        return 0;
    {
        float deepest = 0.0f;
        for (i = 0; i < n; i++)
            deepest = fmaxf(deepest, rects[i].depth);
        if (!relief_fits_behind(&c, u1 - c.u0, deepest, c.zt - (vbot - c.vtop), c.zt))
        {
            relief_thin++;
            return 0;
        }
    }

    c.bld = bld;
    c.texnum = texnum;
    c.flags = flags;
    // A seg that stops mid-linedef carries on along the same line, so its end stays open.
    built = RB_ReliefBuild(rects, n, (float)(texturewidthmask[texnum] + 1),
                           textureheight[texnum] / (float)FRACUNIT, c.u0, u1, c.vtop, vbot,
                           seg->offset == 0,
                           seg->v2 == seg->linedef->v1 || seg->v2 == seg->linedef->v2,
                           relief_emit, &c);
    if (!built)
        return 0;
    // A crafted relief.csv can give every wall millions of faces, so the level's total
    // is capped. The wall that crosses it is taken back and drawn flat, as is every
    // later one; the per-wall RB_RELIEF_MAX_CELLS bounds how far that one wall reached.
    relief_verts += bld->count - verts0;
    if (relief_verts > RB_RELIEF_MAX_LEVEL_VERTS)
    {
        bld->count     = verts0;
        bld->ssidcount = ssid0;
        printf("RB_BuildLevelMesh: relief walls passed %d vertices; the rest stay flat.\n",
               RB_RELIEF_MAX_LEVEL_VERTS);
        return 0;
    }
    return 1;
}

// Where a wall's texture sits: the texel V at the quad's top edge, and the sector plane
// the texture is pegged to, with row 0's height above that plane (rb_vertex_t.vtexoff).
typedef struct
{
    float vtop, vtexoff;
    int   anchorsec, anchorplane;
} wall_peg_t;

// V (vertical) origin of an emit_wall quad: faithfully port DOOM's wall
// pegging (r_segs.c). The texture's top row sits at a world height that depends on the wall kind and
// the linedef's ML_DONTPEG* flags. Without this every default upper texture
// (DOOM bottom-pegs them) and every DONTPEGBOTTOM switch/step face samples
// the wrong rows, sliding its art out of the visible band -- e.g. a wall
// switch whose button graphic scrolls off. vtop is the texel V at the quad's
// top edge; 1 world unit == 1 texel, and the shader REPEAT-wraps the rest.
static wall_peg_t peg_wall_texture(const seg_t* seg, fixed_t bottomz, fixed_t topz,
                                   int texnum, int pegkind,
                                   int botsec, int botplane, int topsec, int topplane)
{
    wall_peg_t out;
    float vtop, vtexoff;
    int   anchorsec, anchorplane;
    const float zt = topz / (float)FRACUNIT;
    float texH = textureheight[texnum] / (float)FRACUNIT;
    // The edges the texture pegs to: a step's far edge is built clamped, but
    // Classic pegs the art to the other sector's own plane (step_wall.h). The
    // same as zb/zt wherever the step shows at load.
    const float zbPeg = RB_StepPegEdge(bottomz, botplane == RB_PLANE_CEIL_STEP,
                                       sectors[botsec].ceilingheight) / (float)FRACUNIT;
    const float ztPeg = RB_StepPegEdge(topz, topplane == RB_PLANE_FLOOR_STEP,
                                       sectors[topsec].floorheight) / (float)FRACUNIT;
    float h    = ztPeg - zbPeg;
    int   lf   = seg->linedef->flags;
    float rowz;
    // vtop = texel V at the top edge; anchorsec/anchorplane = the sector
    // plane the texture is pegged to (the top edge, the bottom edge, or --
    // for a DONTPEGBOTTOM lower -- a ceiling). On a door/lift that
    // anchor plane slides and the texture rides with it (DOOM-0067).
    switch (pegkind)
    {
      case PEG_UPPER:   // default: texture bottom at the lower (back) ceiling
        if (lf & ML_DONTPEGTOP) { vtop = 0.0f;     anchorsec = topsec; anchorplane = topplane; }
        else                    { vtop = texH - h; anchorsec = botsec; anchorplane = botplane; }
        break;
      case PEG_LOWER:   // default: texture top at the step top (back floor)
        if (lf & ML_DONTPEGBOTTOM)
        {
            // The front ceiling, or the back one under two skies (step_wall.h).
            const sector_t* peg = seg->backsector
                && RB_LowerPegFromBack(seg->frontsector->ceilingpic == skyflatnum,
                                       seg->backsector->ceilingpic == skyflatnum)
                ? seg->backsector : seg->frontsector;
            vtop = peg->ceilingheight / (float)FRACUNIT - ztPeg;
            anchorsec = (int)(peg - sectors); anchorplane = RB_PLANE_CEIL;
        }
        else { vtop = 0.0f; anchorsec = topsec; anchorplane = topplane; }
        break;
      default:          // PEG_ONESIDED / PEG_MID: default texture top at top
        if (lf & ML_DONTPEGBOTTOM) { vtop = texH - h; anchorsec = botsec; anchorplane = botplane; }
        else                       { vtop = 0.0f;     anchorsec = topsec; anchorplane = topplane; }
        break;
    }
    vtop += seg->sidedef->rowoffset / (float)FRACUNIT;
    // DOOM-0500: a step's far edge is clamped, but its texture pegs to the
    // other sector's own plane, as Classic's does.
    if (anchorplane == RB_PLANE_FLOOR_STEP)     anchorplane = RB_PLANE_FLOOR;
    else if (anchorplane == RB_PLANE_CEIL_STEP) anchorplane = RB_PLANE_CEIL;
    // Texture row 0 sits at world height rowz in texels(==world units); store
    // it relative to the anchor plane's build height so RB_UpdateMeshHeights
    // can re-derive v from the live anchor height. vtop is then the texel V at
    // the quad's built top edge, which a hidden step has clamped.
    rowz = vtop + ztPeg;
    if (ztPeg != zt)
        vtop = rowz - zt;
    {
        float anchorz = (anchorplane == RB_PLANE_CEIL
                         ? sectors[anchorsec].ceilingheight
                         : sectors[anchorsec].floorheight) / (float)FRACUNIT;
        vtexoff = rowz - anchorz;
    }
    out.vtop = vtop;
    out.vtexoff = vtexoff;
    out.anchorsec = anchorsec;
    out.anchorplane = anchorplane;
    return out;
}

//
// One vertical wall quad between bottomz and topz along the seg.
//
// botsec/botplane and topsec/topplane tag which moving sector plane the quad's
// bottom and top edges follow, so doors/lifts can be re-heighted per frame
// (DOOM-0049). The bottom edge sits at bottomz (== that sector plane's height
// at build time); the top edge at topz.
static void emit_wall(builder_t* bld, seg_t* seg, fixed_t bottomz, fixed_t topz,
                      int texnum, int flags, int pegkind,
                      int botsec, int botplane, int topsec, int topplane)
{
    float x1, y1, x2, y2, zb, zt;
    float len, nx, ny;
    float u0, u1, vtop, vbot, light;
    wall_peg_t peg;
    // The sidedef and texture slot this wall draws, for the relief walls and the
    // per-frame live-texture refresh (DOOM-0066).
    const int side = (int)(seg->sidedef - sides);
    const int slot = peg_texslot(pegkind);
    rb_vertex_t bl, br, tr, tl;

    // Keep zero-height walls (topz == bottomz): a closed door/lift sector
    // collapses its own walls to zero, but those walls must exist in the mesh so
    // the DOOM-0049 per-frame re-height can grow them as the sector opens --
    // otherwise the doorway side (the jamb/track) is a void hole (DOOM-0052).
    // A zero-height quad is degenerate (the GPU draws nothing) until it grows.
    // Still drop inverted spans (topz < bottomz) and untextured walls.
    if (topz < bottomz)    return;   // inverted: skip
    if (texnum <= 0)       return;   // "-" / no texture: nothing to draw here

    len = seg_frame(seg, &x1, &y1, &x2, &y2, &nx, &ny);   // front-facing normal
    if (len < 1e-4f) return;         // degenerate seg
    zb = bottomz / (float)FRACUNIT; zt = topz / (float)FRACUNIT;

    // U (horizontal) in DOOM texels: along the wall from the seg + sidedef
    // offset. The shader divides by texture size; REPEAT wraps.
    if (!flow_start(seg, slot, texnum, &u0))
        u0 = (seg->offset + seg->sidedef->textureoffset) / (float)FRACUNIT
           + wall_span_tiles(seg) * (float)(texturewidthmask[texnum] + 1);
    u1 = u0 + len;

    peg = peg_wall_texture(seg, bottomz, topz, texnum, pegkind, botsec, botplane, topsec, topplane);
    vtop = peg.vtop;
    vbot = vtop + (zt - zb);
    light = RB_LevelLight(seg->frontsector->lightlevel);   // DOOM-0406 clamp

    {
        relief_ctx_t c = { 0 };
        // Along the seg, v1->v2: the normal turned back +90 degrees.
        c.x1 = x1; c.y1 = y1; c.ux = -ny; c.uy = nx; c.nx = nx; c.ny = ny;
        c.u0 = u0; c.zt = zt; c.vtop = vtop; c.light = light;
        c.side = side;
        c.slot = slot;
        if (emit_relief_wall(bld, seg, texnum, flags, pegkind, &c, u1, vbot))
            return;
    }

    bl = mkv(x1, y1, zb, nx, ny, 0.0f, u0, vbot, texnum, flags, light);
    br = mkv(x2, y2, zb, nx, ny, 0.0f, u1, vbot, texnum, flags, light);
    tr = mkv(x2, y2, zt, nx, ny, 0.0f, u1, vtop, texnum, flags, light);
    tl = mkv(x1, y1, zt, nx, ny, 0.0f, u0, vtop, texnum, flags, light);
    // Bottom edge follows botsec/botplane, top edge follows topsec/topplane.
    bl.vsector = br.vsector = botsec; bl.vplane = br.vplane = botplane;
    tr.vsector = tl.vsector = topsec; tr.vplane = tl.vplane = topplane;
    bl.vtexsec   = br.vtexsec   = tr.vtexsec   = tl.vtexsec   = peg.anchorsec;
    bl.vtexplane = br.vtexplane = tr.vtexplane = tl.vtexplane = peg.anchorplane;
    bl.vtexoff   = br.vtexoff   = tr.vtexoff   = tl.vtexoff   = peg.vtexoff;
    // Tag the live-texture source so switches/animations refresh per frame
    // (DOOM-0066). The slot follows the pegkind (peg_texslot).
    bl.vtexside = br.vtexside = tr.vtexside = tl.vtexside = side;
    bl.vtexslot = br.vtexslot = tr.vtexslot = tl.vtexslot = slot;
    push_quad(bld, bl, br, tr, tl);
}

//
// Floor/ceiling caps via BSP carve.
//
// A subsector is a convex BSP leaf, but only PART of its boundary is made of
// segs -- the remaining edges are invisible BSP partition lines that carry no
// seg, and some subsectors have fewer than three segs at all. Fanning seg
// endpoints (or their convex hull) therefore leaves the partition edges open,
// showing the sky backdrop through the floor/ceiling, and drops the seg-poor
// subsectors entirely. The exact convex cell of every leaf is instead recovered
// the canonical way (as GZDoom/Eternity build flat polygons): start from a
// map-sized quad and clip it by each ancestor partition line on the way down
// the node tree. Every subsector seg lies on one of those ancestor partitions,
// so the carved polygon reproduces the full floor/ceiling outline with no gaps.
//

enum { POLYMAX = 64 };
typedef struct { int n; float x[POLYMAX], y[POLYMAX]; } poly_t;

// Clip `in` to one side of the line through (ox,oy) with direction (dx,dy).
// keepRight != 0 keeps the front/right half-plane (DOOM's side 0, where a seg's
// front sector sits); else the back/left (side 1). Sutherland-Hodgman; boundary
// points are kept on both sides so the two children share the cut edge exactly.
static poly_t clip_poly(const poly_t* in, float ox, float oy,
                        float dx, float dy, int keepRight)
{
    poly_t out;
    float  sgn = keepRight ? 1.0f : -1.0f;
    int    i, trunc = 0;
    out.n = 0;
    for (i = 0; i < in->n; i++)
    {
        int   j  = (i + 1 == in->n) ? 0 : i + 1;
        float fi = sgn * (dx * (in->y[i] - oy) - dy * (in->x[i] - ox));
        float fj = sgn * (dx * (in->y[j] - oy) - dy * (in->x[j] - ox));
        int   ini = fi <= 0.0f, inj = fj <= 0.0f;   // inside == front half-plane
        if (ini)
        {
            if (out.n < POLYMAX)
            { out.x[out.n] = in->x[i]; out.y[out.n] = in->y[i]; out.n++; }
            else trunc = 1;
        }
        if (ini != inj)                             // edge crosses: add the hit
        {
            if (out.n < POLYMAX)
            {
                float t = fi / (fi - fj);
                out.x[out.n] = in->x[i] + t * (in->x[j] - in->x[i]);
                out.y[out.n] = in->y[i] + t * (in->y[j] - in->y[i]);
                out.n++;
            }
            else trunc = 1;
        }
    }
    // DOOM-0073: a half-plane clip of a convex poly adds at most one vertex, so a
    // carved cell stays well under POLYMAX on stock maps (<=8 verts on E1M1). A
    // pathological custom sector could overflow the fixed buffer; rather than
    // silently return a truncated (malformed) polygon that emit_cap_poly would fan
    // into garbage triangles, drop the cell (n=0) so every caller skips it.
    if (trunc)
        out.n = 0;
    return out;
}

// One corner of a cap: `like` moved to point k of the cell. A flat tiles on the fixed 64x64
// world grid (world-xy texel coords); sky keeps its unused zero UVs.
static rb_vertex_t cap_corner(const poly_t* p, int k, rb_vertex_t like)
{
    like.x = p->x[k];
    like.y = p->y[k];
    if (like.flags & RB_MESH_FLAT)
        RB_FlatUV(like.x, like.y, &like.u, &like.v);
    return like;
}

// Triangulate a carved cell as a fan at `height`, through `push` (push_tri or sky_push_tri).
// up != 0 -> floor (normal +z, CCW from above); else ceiling (normal -z, reversed winding).
// Every corner copies `like`, less its position, its normal z and, on a flat, its UVs.
static void emit_cap_fan(builder_t* bld, const poly_t* p, fixed_t height, int up, rb_vertex_t like,
                         void (*push)(builder_t*, rb_vertex_t, rb_vertex_t, rb_vertex_t))
{
    rb_vertex_t pivot;
    int k;
    if (p->n < 3) return;
    like.z  = height / (float)FRACUNIT;
    like.nz = up ? 1.0f : -1.0f;
    pivot = cap_corner(p, 0, like);
    for (k = 1; k < p->n - 1; k++)
    {
        rb_vertex_t va = cap_corner(p, k, like);
        rb_vertex_t vb = cap_corner(p, k + 1, like);
        if (up) push(bld, pivot, va, vb);
        else    push(bld, pivot, vb, va);   // flip winding so -z faces down
    }
}

// A floor or ceiling cap in the world mesh, tagged with the sector plane it follows.
static void emit_cap_poly(builder_t* bld, const poly_t* p, fixed_t height,
                          int up, int flatnum, float light,
                          int secidx, int plane)
{
    rb_vertex_t like = mkv(0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                           flatnum, RB_MESH_FLAT, light);
    like.vsector = secidx; like.vplane = plane;
    emit_cap_fan(bld, p, height, up, like, push_tri);
}

// DOOM-0141: emit a sky-flat cap (a sector floor/ceiling textured F_SKY1) as sky
// backdrop geometry — same convex cell as a normal cap, but flagged RB_MESH_SKYDOME with
// the sky wall-texture so the tracer shades it as the panorama (fullbright; UVs
// unused, the panorama is keyed on screen/ray yaw). `up` picks the normal direction
// (a sky ceiling faces down).
static void emit_sky_cap(builder_t* bld, const poly_t* p, fixed_t height, int up)
{
    emit_cap_fan(bld, p, height, up,
                 mkv(0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                     skytexture, RB_MESH_SKYDOME, 1.0f),
                 sky_push_tri);
}

// Emit a subsector's floor and ceiling from its carved convex cell. A sky-flat cap
// goes to the separate sky list (emit_sky_cap), not the world mesh.
static void emit_subsector_caps(builder_t* bld, int ssnum, const poly_t* cell)
{
    subsector_t* ss  = &subsectors[ssnum];
    sector_t*    sec = ss->sector;
    float        light;
    int          secidx, i;
    poly_t       clipped;
    if (!sec || cell->n < 3) return;

    bld->cur_ss = ssnum;   // tag this subsector's floor/ceiling caps (step 4c)

    // The partition-only carve reproduces the convex BSP leaf, but a seg is not a
    // BSP partition: where a wall bounds the cell nothing trims it, so the cell
    // overshoots past the wall -- out to the map-box edge at a one-sided wall, or
    // into the neighbour past a two-sided one. Classic never overshoots (its
    // visplane spans are clipped to each seg's on-screen extent), so the stray cap
    // shows only in 3D, floating past walls in open views (DOOM-0065). Trim the
    // cell to every seg's front (right) half-plane: each seg is an edge of the
    // convex leaf, so the sector lies entirely on its front and clipping removes
    // only the overshoot, never valid interior. Two-sided neighbours clip to the
    // same shared line from opposite sides, so their caps still meet exactly (any
    // height step between them is covered by the wall quad on that seg).
    clipped = *cell;
    for (i = 0; i < ss->numlines; i++)
    {
        seg_t* sg = &segs[ss->firstline + i];
        float  ox, oy, ex, ey;
        // DOOM-0180: the seg's linedef line, NOT its stored (rounded) endpoints --
        // the neighbouring sector's cap clips to this same line from the other
        // side, and they only meet exactly if both use the linedef's own.
        seg_line_xy(sg, &ox, &oy, &ex, &ey);
        clipped = clip_poly(&clipped, ox, oy, ex - ox, ey - oy, 1);  // keep front side
        if (clipped.n < 3) return;                          // trimmed to nothing
    }

    light  = RB_LevelLight(sec->lightlevel);
    secidx = (int)(sec - sectors);   // for the per-frame dynamic-height update
    // DOOM-0141: a sky-flat cap becomes RT-only sky backdrop geometry (occludes the
    // view like classic's sky) instead of being omitted; a normal flat caps as before.
    if (sec->floorpic != skyflatnum)
        emit_cap_poly(bld, &clipped, sec->floorheight, 1, sec->floorpic, light,
                      secidx, RB_PLANE_FLOOR);
    else
        emit_sky_cap(bld, &clipped, sec->floorheight, 1);
    if (sec->ceilingpic != skyflatnum)
        emit_cap_poly(bld, &clipped, sec->ceilingheight, 0, sec->ceilingpic, light,
                      secidx, RB_PLANE_CEIL);
    else
        emit_sky_cap(bld, &clipped, bld->skyLid, 0);   // DOOM-0322: one lid height
}

// Walk the BSP, carrying the convex cell clipped by every ancestor partition.
// children[0] is the front/right half-space, children[1] the back/left (DOOM's
// R_PointOnSide convention); at a leaf the carried cell is the subsector's
// exact floor/ceiling outline.
//
// DOOM-0665: a loop over a heap list of pending cells, not recursion. A map's
// BSP may be a chain thousands of nodes deep, and a ~520-byte cell per level
// ran off the thread stack at load. The list holds at most depth + 1 cells, and
// p_setup.c's LevelBspIsTree check bounds the depth by numnodes. The back child
// is pushed before the front, so leaves are emitted in the recursive order.
typedef struct { int node; poly_t cell; } carve_item_t;

static void carve_caps(builder_t* bld, int root, const poly_t* box)
{
    const int     cap   = numnodes + 2;
    carve_item_t* stack = malloc((size_t)cap * sizeof(*stack));
    int           top   = 0;

    if (!stack)
        I_Error("carve_caps: out of memory for %d BSP cells", cap);
    stack[top].node = root;
    stack[top].cell = *box;
    top++;
    while (top > 0)
    {
        node_t* nd;
        float   ox, oy, dx, dy;
        carve_item_t* it = &stack[--top];
        if (it->cell.n < 3)
            continue;
        if (it->node & NF_SUBSECTOR)
        {
            emit_subsector_caps(bld, it->node & ~NF_SUBSECTOR, &it->cell);
            continue;
        }
        if (top + 2 > cap)
            I_Error("carve_caps: BSP deeper than its %d nodes", numnodes);
        nd = &nodes[it->node];
        ox = nd->x  / (float)FRACUNIT; oy = nd->y  / (float)FRACUNIT;
        dx = nd->dx / (float)FRACUNIT; dy = nd->dy / (float)FRACUNIT;
        // `it` is the slot at `top`, so read its cell into both children
        // before the first push overwrites it.
        {
            const poly_t parent = it->cell;
            stack[top].node = nd->children[1];
            stack[top].cell = clip_poly(&parent, ox, oy, dx, dy, 0);
            top++;
            stack[top].node = nd->children[0];
            stack[top].cell = clip_poly(&parent, ox, oy, dx, dy, 1);
            top++;
        }
    }
    free(stack);
}

// Reverse map seg -> subsector for the per-triangle GI tag: subsectors own
// contiguous seg ranges (firstline..firstline+numlines), so invert that once.
// A wall's lit face is in its seg's subsector, so that's the probe to sample.
static int* seg_subsector_map(void)
{
    int* seg2ss = malloc(numsegs * sizeof(int));
    int  i, s, k;
    if (!seg2ss)
        I_Error("RB_BuildLevelMesh: out of memory for seg->subsector map");
    for (i = 0; i < numsegs; i++) seg2ss[i] = -1;
    for (s = 0; s < numsubsectors; s++)
        for (k = 0; k < subsectors[s].numlines; k++)
            seg2ss[subsectors[s].firstline + k] = s;
    return seg2ss;
}

// DOOM-0322: every sky ceiling cap sits at one height, the level's highest
// sky ceiling, so a taller sky area shows over a lower one (sky_seal.h).
static void level_sky_lid(builder_t* bld)
{
    int*           ceil  = malloc((numsectors + 1) * sizeof(int));
    unsigned char* isSky = malloc(numsectors + 1);
    int            lid   = 0;
    int            i;
    if (!ceil || !isSky)
        I_Error("RB_BuildLevelMesh: out of memory for the sky lid");
    for (i = 0; i < numsectors; i++)
    {
        ceil[i]  = sectors[i].ceilingheight;
        isSky[i] = (unsigned char)(sectors[i].ceilingpic == skyflatnum);
    }
    bld->haveSkyLid = RB_SkyLidHeight(ceil, isSky, numsectors, &lid);
    bld->skyLid     = lid;
    free(ceil);
    free(isSky);
}

// One seg's walls: the sky seal, then a one-sided wall, or a two-sided line's upper step,
// lower step and middle rail. side and front are non-NULL.
static void emit_seg_walls(builder_t* bld, seg_t* seg)
{
    side_t*   side  = seg->sidedef;
    sector_t* front = seg->frontsector;
    sector_t* back  = seg->backsector;

    // Sector indices for the per-frame dynamic-height update (DOOM-0049):
    // each wall edge is tagged with the sector + plane whose height set it.
    int fi = (int)(front - sectors);

    // DOOM-0322: seal a sky front's edge from its ceiling up to the lid,
    // wherever the other side is not sky, so a view over a raised lid cannot
    // escape over this edge (sky_seal.h).
    if (bld->haveSkyLid)
    {
        fixed_t zb, zt;
        int     backSide;
        if (RB_SkySeal(front->ceilingpic == skyflatnum, front->ceilingheight,
                       back != NULL, back && back->ceilingpic == skyflatnum,
                       back ? back->ceilingheight : 0, bld->skyLid,
                       &zb, &zt, &backSide))
            emit_sky_wall(bld, seg, zb, zt,
                          backSide ? RB_SKY_SEAL_OFFSET : 0.0f);
    }

    if (!back)
    {
        // One-sided solid wall: front floor..ceiling, mid texture.
        emit_wall(bld, seg, front->floorheight,
                  front->ceilingheight, side->midtexture, 0, PEG_ONESIDED,
                  fi, RB_PLANE_FLOOR, fi, RB_PLANE_CEIL);
        return;
    }

    int bi = (int)(back - sectors);

    // Upper step: the wall between the two ceilings. RB_UpperStepKind
    // (sky_seal.h) picks what fills it. Both ceilings sky -> nothing: DOOM's
    // outdoor height-change hack (r_segs.c), where Classic draws sky in the
    // gap; the raised lid gives the 3D view the same (DOOM-0322). Otherwise a
    // top texture is drawn when the side has one -- including when only the
    // front ceiling is sky, a doorway cut into an outdoor wall (the lintel
    // above E1M1's exit door) -- else the back ceiling's flat or the sky.
    // DOOM-0500: built whichever ceiling is higher now. Top edge = front
    // ceiling; bottom edge = RB_PLANE_CEIL_STEP, never above the front
    // ceiling, so a step that is not showing has zero height and grows if a
    // ceiling moves past its neighbour's (step_wall.h), and a rising door
    // ceiling shrinks it. The sky fill is static: emit_sky_wall builds it only
    // if the step shows at load.
    {
        fixed_t stepz = RB_UpperStepBottom(front->ceilingheight,
                                           back->ceilingheight);
        switch (RB_UpperStepKind(front->ceilingpic == skyflatnum,
                                 back->ceilingpic == skyflatnum,
                                 side->toptexture > 0))
        {
        case RB_UPPER_WALL:
            emit_wall(bld, seg, stepz, front->ceilingheight,
                      side->toptexture, 0, PEG_UPPER,
                      bi, RB_PLANE_CEIL_STEP, fi, RB_PLANE_CEIL);
            break;
        // DOOM-0142: untextured upper step -- the back ceiling's flat, or the
        // sky where that ceiling is sky.
        case RB_UPPER_SKY:
            emit_sky_wall(bld, seg, back->ceilingheight,
                          front->ceilingheight, 0.0f);
            break;
        case RB_UPPER_FLAT:
            emit_flat_wall(bld, seg, stepz, front->ceilingheight,
                           bi, RB_TEXSLOT_CEILPIC,
                           bi, RB_PLANE_CEIL_STEP, fi, RB_PLANE_CEIL);
            break;
        default:   // RB_UPPER_NONE
            break;
        }
    }

    // Lower step: bottom = front floor, top = back floor (a lift floor
    // raising/lowering changes the relevant edge). Built on BOTH sides of
    // every line, whichever floor is higher at load: the top edge is
    // RB_PLANE_FLOOR_STEP, never below the front floor, so a step that is not
    // showing has zero height and grows when a floor moves past its
    // neighbour's -- a lift built level with its neighbour (DOOM-0068), or
    // E1M8's star sinking below the floors around it (DOOM-0500, step_wall.h).
    // Classic re-derives the step each frame.
    {
        fixed_t stepz = RB_LowerStepTop(front->floorheight, back->floorheight);
        if (side->bottomtexture > 0)
            emit_wall(bld, seg, front->floorheight, stepz,
                      side->bottomtexture, 0, PEG_LOWER,
                      fi, RB_PLANE_FLOOR, bi, RB_PLANE_FLOOR_STEP);
        // DOOM-0142: untextured lower step -- the back floor's flat, or the
        // sky where that floor is sky. The sky fill is static: emit_sky_wall
        // builds it only if the step shows at load.
        else if (back->floorpic == skyflatnum)
            emit_sky_wall(bld, seg, front->floorheight,
                          back->floorheight, 0.0f);
        else
            emit_flat_wall(bld, seg, front->floorheight, stepz,
                           bi, RB_TEXSLOT_FLOORPIC,
                           fi, RB_PLANE_FLOOR, bi, RB_PLANE_FLOOR_STEP);
    }

    // Middle (rails/grates): alpha-tested, spans the shared opening. The
    // bottom edge follows the higher floor, the top edge the lower ceiling.
    if (side->midtexture)
    {
        int     bsec = front->floorheight > back->floorheight ? fi : bi;
        int     tsec = front->ceilingheight < back->ceilingheight ? fi : bi;
        fixed_t zb = front->floorheight > back->floorheight
                   ? front->floorheight : back->floorheight;
        fixed_t zt = front->ceilingheight < back->ceilingheight
                   ? front->ceilingheight : back->ceilingheight;
        emit_wall(bld, seg, zb, zt, side->midtexture, RB_MESH_MASKED, PEG_MID,
                  bsec, RB_PLANE_FLOOR, tsec, RB_PLANE_CEIL);
    }
}

// DOOM-0011: the outdoor fog layer's base altitude — the lowest floor under open
// sky. See rb_mesh_t's field comment for why this must be one level-wide number.
static float lowest_sky_floor(void)
{
    fixed_t lowest = 0;
    int     found  = 0;
    int     i;
    for (i = 0; i < numsectors; i++)
    {
        if (sectors[i].ceilingpic != skyflatnum)
            continue;
        if (!found || sectors[i].floorheight < lowest)
            lowest = sectors[i].floorheight;
        found = 1;
    }
    return found ? lowest / (float)FRACUNIT : 0.0f;
}

// DOOM-0300: this level's wisp heading. A pure function of the map's own identity, so
// the same map always draws the same angle and different maps differ -- see the field
// comment in r_mesh.h for why this must not be a real roll. Two rounds of an integer
// avalanche mix, because episode and map are small adjacent integers and the low bits
// of a plain multiply would walk the angle in step with the map number.
static float level_wisp_angle(void)
{
    unsigned int h = (unsigned int)gameepisode * 2654435761u
                   + (unsigned int)gamemap     * 2246822519u;
    h ^= h >> 15;  h *= 2654435761u;  h ^= h >> 13;
    return (float)(h & 0xFFFFu) * ((float)(2.0 * M_PI) / 65536.0f);
}

static void level_sky_tint(float out[3]);   // below, beside the atlas

rb_mesh_t* RB_BuildLevelMesh(void)
{
    builder_t bld = { 0 };
    rb_mesh_t* mesh;
    int* seg2ss;
    int i;

    bld.cur_ss = -1;   // untagged until a wall/cap sets it (step 4c)
    relief_mark_moving();

    seg2ss = seg_subsector_map();
    level_sky_lid(&bld);
    flow_place_walls();

    // Walls.
    for (i = 0; i < numsegs; i++)
    {
        if (!segs[i].sidedef || !segs[i].frontsector)
            continue;
        bld.cur_ss = seg2ss[i];   // tag this seg's wall quads (step 4c)
        emit_seg_walls(&bld, &segs[i]);
    }

    // Floor/ceiling caps: carve each subsector's exact convex cell out of the
    // BSP, clipping a map-sized quad down through the node tree. The root is the
    // last node (or subsector 0 for a node-less single-sector map). B spans
    // DOOM's signed-16-bit coordinate range, so the box contains the whole map.
    {
        const float B = 32768.0f;
        poly_t box;
        int    root;
        box.n = 4;                       // CCW with y up
        box.x[0] = -B; box.y[0] = -B;
        box.x[1] =  B; box.y[1] = -B;
        box.x[2] =  B; box.y[2] =  B;
        box.x[3] = -B; box.y[3] =  B;
        root = (numnodes > 0) ? (numnodes - 1) : NF_SUBSECTOR;
        carve_caps(&bld, root, &box);
    }

    free(seg2ss);
    free(flow_u);
    flow_u = NULL;

    mesh = malloc(sizeof(rb_mesh_t));
    if (!mesh)
        I_Error("RB_BuildLevelMesh: out of memory allocating mesh handle");
    mesh->verts    = bld.v;
    mesh->numverts = bld.count;
    mesh->numtris  = bld.count / 3;
    mesh->tri_ss   = bld.ssid;   // one subsector id per triangle (step 4c)
    // Before the runs below, which index the vertices.
    mesh->numstill = RB_SplitMovers(bld.v, bld.ssid, mesh->numtris, relief_moves,
                                    &mesh->movers, &mesh->nummovers);
    // DOOM-0612: two passes, one to size the array and one to fill it.
    mesh->numruns  = RB_FindStaticRuns(bld.v, bld.count, 2, NULL);
    mesh->runs     = NULL;
    if (mesh->numruns)
    {
        mesh->runs = malloc((size_t)mesh->numruns * sizeof *mesh->runs);
        if (!mesh->runs)
            I_Error("RB_BuildLevelMesh: out of memory allocating %d vertex runs", mesh->numruns);
        RB_FindStaticRuns(bld.v, bld.count, 2, mesh->runs);
    }
    mesh->sky      = bld.sky;     // DOOM-0141: RT-only sky backdrop tris
    mesh->numsky   = bld.skycount;

    mesh->fogFloorZ = lowest_sky_floor();
    mesh->wispAngle = level_wisp_angle();
    level_sky_tint(mesh->skyTint);
    if (rendermode == RB_RT3D && relief_count)
        printf("RB_BuildLevelMesh: relief walls - %d vertices, %d wall(s) too thin for "
               "their art left flat.\n", relief_verts, relief_thin);
    return mesh;
}

void RB_FreeMesh(rb_mesh_t* mesh)
{
    if (!mesh)
        return;
    free(mesh->verts);
    free(mesh->tri_ss);
    free(mesh->movers);
    free(mesh->runs);
    free(mesh->sky);
    free(mesh);
}

// DOOM-0009 build step 4: place one GI-bake irradiance probe per subsector. The
// position is the mean of the subsector's seg endpoints (a point inside the
// convex BSP leaf) at the owning sector's mid-height. subsectors[].sector is
// filled for every subsector by P_GroupLines at level load (DOOM-0444).
int RB_BuildProbes(rb_probe_t* out, int maxprobes)
{
    int n = (numsubsectors < maxprobes) ? numsubsectors : maxprobes;
    int i;
    for (i = 0; i < n; i++)
    {
        subsector_t* ss = &subsectors[i];
        double cx = 0.0, cy = 0.0;
        int    j;

        if (ss->numlines <= 0)        // degenerate leaf: park at origin, never hit
        {
            out[i].x = out[i].y = out[i].z = 0.0f;
            continue;
        }

        for (j = 0; j < ss->numlines; j++)
        {
            seg_t* seg = &segs[ss->firstline + j];
            cx += (seg->v1->x + seg->v2->x) / (double)FRACUNIT;
            cy += (seg->v1->y + seg->v2->y) / (double)FRACUNIT;
        }
        cx /= (double)(ss->numlines * 2);
        cy /= (double)(ss->numlines * 2);

        {
            sector_t* sec = ss->sector;
            out[i].x = (float)cx;
            out[i].y = (float)cy;
            out[i].z = 0.5f * (sec->floorheight + sec->ceilingheight) / (float)FRACUNIT;
        }
    }
    return n;
}

int RB_NumSubsectors(void)
{
    return numsubsectors;
}

// DOOM-0119: REJECT-lump visibility, used by the path tracer to cull lights a
// shading point can't see.
int RB_NumSectors(void)
{
    return numsectors;
}

const unsigned char* RB_RejectMatrix(int* sizeBytes)
{
    // DOOM packs the matrix as numsectors*numsectors bits, row-major, LSB-first
    // (see P_CheckSight): bit (s1*numsectors+s2) set => s2 invisible from s1.
    // 64-bit: the int product overflows past 46340 sectors. P_SetupLevel refused a
    // matrix past MAXINT bytes, so the result fits.
    if (sizeBytes)
        *sizeBytes = (int)(((long long)numsectors * numsectors + 7) / 8);
    return (const unsigned char*)rejectmatrix;
}

// Map units -> fixed_t, clamped: a float at or past +-32768 does not fit, and
// the cast of an out-of-range float is undefined, not a wrap. A lit sprite
// within a few units of the map's coordinate limit can put its centroid there.
// NaN fails both comparisons, so it is mapped to 0 first.
static fixed_t RB_FloatToFixedClamped(float v)
{
    const float lim = 32767.0f;
    if (v != v)   v = 0.0f;
    if (v > lim)  v = lim;
    if (v < -lim) v = -lim;
    return (fixed_t)(v * FRACUNIT);
}

int RB_SectorAtPoint(float x, float y)
{
    subsector_t* ss = R_PointInSubsector(RB_FloatToFixedClamped(x), RB_FloatToFixedClamped(y));
    if (!ss || ss->numlines <= 0)
        return -1;
    return (int)(ss->sector - sectors);
}

// ---------------------------------------------------------------------------
// DOOM-0011 L1d: the outdoor-proximity seep field (spec §4.3a amendment).
//
// The question this answers is "how far is this patch of floor from outdoor air,
// walking?" -- so that fog can drift in through a doorway and thin as you go
// deeper, while a sealed room that merely shares a WALL with the courtyard stays
// clear. Straight-line distance cannot tell those two apart; only connectivity can.
//
// Nodes are PORTALS (open two-sided segs), not sectors and not subsectors. A
// sector-indexed search settles one distance per sector, which is the flat-per-room
// answer this feature exists to avoid. A subsector graph breaks differently:
// vanilla DOOM has no minisegs (P_LoadSegs gives every seg a linedef), so two BSP
// leaves of the same room share no seg and every multi-leaf hall comes out
// disconnected. Distance is then resolved per GRID CELL, not per node, so it varies
// smoothly across a room instead of stepping at its boundary.
// ---------------------------------------------------------------------------

#define RB_SEEP_MAXDIM   256      // texture side cap; the cell size doubles until it fits
#define RB_SEEP_CELL0    64.0f    // starting cell size (a DOOM flat's own 64x64 period)

// Lazy-deletion binary min-heap over portal indices. Lazy because a portal can be
// pushed more than once as shorter routes to it turn up; the pop checks the entry
// against the node's settled distance and drops it if it has been beaten.
typedef struct { float d; int node; } rb_heapent_t;

// DOOM-0289: what the sun-clearance march needs to know about a cell, cached in the
// pass that already descends the BSP. The march itself then reads plain arrays -- the
// whole ~3.5k-cell rasterise costs 0.6 ms on E1M1, so a march re-querying the BSP per
// step would cost tens of milliseconds and land on DOOM-0281's door-open frame as a
// visible hitch.
typedef struct
{
    float         fz, cz;      // this cell's floor / ceiling, world units
    int           sec;         // owning sector index, or -1 for the void ring
    unsigned char sky;         // sky ceiling?
    unsigned char isvoid;      // centre lies inside a wall / out past the map
    unsigned char solid;       // no air here: isvoid, or a shut door / pillar (cz <= fz)
} rb_cellgeom_t;

// DOOM-0289. The sun's fixed horizontal heading (out) and its slope (returned), derived
// from r_mesh.h's mirror of kSunDir. Both are invariant under a uniform scale of the
// triple, which is why the mirror need not be normalised.
static float RB_SunSlopeAndHeading(float* ux, float* uy)
{
    float ulen = sqrtf(RB_SUN_DIR_X * RB_SUN_DIR_X + RB_SUN_DIR_Y * RB_SUN_DIR_Y);
    // A sun with no horizontal component (a hypothetical "straight overhead" tune) has
    // no heading to march along and would divide by zero here. Not a state the shipped
    // constant can reach; the guard is one line and a NaN would propagate through the
    // whole field and then through sigma. A degenerate heading has no march to run:
    // every OPEN-SKY cell escapes at its own ceiling and every roofed cell falls to the
    // never-sentinel (m = 1e30 drives any ceiling bound to -inf, so `lo > hi` fires at
    // k = 0).
    if (ulen < 1e-6f) { *ux = 1.0f; *uy = 0.0f; return 1e30f; }
    *ux = RB_SUN_DIR_X / ulen;
    *uy = RB_SUN_DIR_Y / ulen;
    return RB_SUN_DIR_Z / ulen;                           // 2.357 at the shipped kSunDir
}

// DOOM-0289. Returns EXACTLY the sector index RB_SectorAtPoint would, and additionally
// fills the geometry the clearance march needs -- from the same single subsector lookup,
// so the BSP is descended once per cell rather than twice.
//
// ONE lookup, TWO independent verdicts, and they must not contaminate each other. The
// sector index is what the seep has always used and it comes out unchanged; the `solid`
// flag is new and is the clearance march's alone. Returning -1 for a void cell would be
// the natural-looking shortcut and it is a LOOK REGRESSION: the rasterise loop gates on
// `sec >= 0`, so a wall-interior cell would flip from a real seep distance to
// RB_SEEP_DMAX and from its BSP leaf's sky mask to 0 -- silently changing a shipped,
// user-signed-off feature.
static int RB_CellGeomAtPoint(float x, float y, fixed_t nudgeX, fixed_t nudgeY,
                              rb_cellgeom_t* out)
{
    fixed_t      fx = RB_FloatToFixedClamped(x), fy = RB_FloatToFixedClamped(y);
    subsector_t* ss = R_PointInSubsector(fx, fy);
    sector_t*    sc;
    int          i;

    out->fz = 0.0f; out->cz = 0.0f; out->sec = -1;
    out->sky = 0; out->isvoid = 1; out->solid = 1;
    if (!ss || ss->numlines <= 0)
        return -1;                          // same answer RB_SectorAtPoint gives

    sc = ss->sector;
    out->sec    = (int)(sc - sectors);
    out->fz     = sc->floorheight   / (float)FRACUNIT;
    out->cz     = sc->ceilingheight / (float)FRACUNIT;
    out->sky    = (unsigned char)(sc->ceilingpic == skyflatnum);
    out->isvoid = 0;
    out->solid  = (unsigned char)(out->cz <= out->fz);   // a shut door, a solid pillar

    // VOID TEST -- sets `isvoid`/`solid`, and NOTHING ELSE. DOOM's BSP partitions the
    // whole plane, so a point inside a wall or out past the map still lands in SOME leaf
    // and R_PointInSubsector hands back a NEIGHBOURING room's sector. The seep can live
    // with that -- it decided connectivity on the portal graph before rasterising -- but
    // the clearance march reads these heights directly, and without this test a solid
    // building in a courtyard casts no shadow, which is exactly the shaft the feature
    // exists to draw.
    //
    // The descent already guarantees the point is on the correct side of every node
    // split, so the segs are the only remaining half of the leaf's boundary, and a convex
    // leaf's segs face inward: behind any one of them means outside the leaf.
    for (i = 0; i < ss->numlines; i++)
    {
        seg_t* sg = &segs[ss->firstline + i];
        int    side;
        // The flood loop guards `!ld` before touching a linedef and so must this:
        // "vanilla has no minisegs" is a statement about WAD content, not an engine
        // guarantee, and a PWAD built by a modern node builder can carry them.
        if (!sg->linedef)
            continue;
        // A self-referencing sector (deep water / fake wall) names the SAME sector on
        // both sides, so `side` below cannot distinguish them and would come out 0 for
        // every seg -- misjudging about half of them as walls and stamping a spurious
        // shadow across the room. The point is in that sector's air either way, so the
        // seg simply carries no information here. RB_BuildSeepField excludes the same
        // case from the portal graph, for a different reason.
        if (sg->linedef->frontsector == sg->linedef->backsector)
            continue;
        side = (sg->linedef->frontsector == sg->frontsector) ? 0 : 1;
        // ON-THE-LINE IS NOT A RARE CASE HERE, and P_PointOnLineSide resolves it to 1
        // (back) -- which would mark a doorway-threshold cell solid and delete the very
        // shaft this feature exists to draw. The caller nudges the sample off the line
        // along +u by RB_SUN_NUDGE.
        //
        // The nudge is ONE WORLD UNIT, and the size is load-bearing rather than a taste
        // call: `ss` was resolved at the UN-nudged point, so this test is only meaningful
        // while the nudged point is still inside that leaf. Leaves are much smaller than
        // the 64-unit cell, so a quarter-cell nudge walks out of them routinely and the
        // "behind a seg" verdict then means "in the next room", not "in the void".
        if (P_PointOnLineSide(fx + nudgeX, fy + nudgeY, sg->linedef) != side)
        {
            out->isvoid = 1;
            out->solid  = 1;                // in the void -- but `sc` is still returned
            break;
        }
    }
    return (int)(sc - sectors);
}

// A cell RB_CellGeomAtPoint already resolved, brought up to date: its sector and void
// verdict are geometry, which does not move in DOOM, so they are kept rather than found
// again by a BSP descent; the heights and sky come from the live sector.
static int RB_CellGeomRefresh(const rb_cellgeom_t* prev, rb_cellgeom_t* out)
{
    const sector_t* sc;
    *out = *prev;
    if (prev->sec < 0)
        return -1;                          // no leaf: nothing here moves
    sc = &sectors[prev->sec];
    out->fz    = sc->floorheight   / (float)FRACUNIT;
    out->cz    = sc->ceilingheight / (float)FRACUNIT;
    out->sky   = (unsigned char)(sc->ceilingpic == skyflatnum);
    out->solid = (unsigned char)(out->isvoid || out->cz <= out->fz);
    return prev->sec;
}

// DOOM-0545: whether a relief wall's recesses stay inside it. Nothing else checks how
// much room is behind a wall, and DOOM walls are often thinner than a recess is deep, so
// the faces would show in the next room. Probe behind the wall, one unit past the
// deepest recess, every RELIEF_PROBE_STEP units along it: where a probe finds air
// within the wall's height span, the wall is too thin and stays flat. The span test
// covers every kind: behind a lower step the back floor stands above it, behind an upper
// step the back ceiling hangs below it, and behind a one-sided wall is the void.
#define RELIEF_PROBE_STEP 8.0f
static int relief_fits_behind(const relief_ctx_t* c, float len, float depth, float zb, float zt)
{
    const float back  = depth + 1.0f;
    const int   steps = (int)ceilf(len / RELIEF_PROBE_STEP);
    int         k;
    for (k = 0; k <= steps; k++)
    {
        // Inset one unit from each end, so a probe never sits on the next wall's line.
        const float   t = fminf(fmaxf((float)k * RELIEF_PROBE_STEP, 1.0f), fmaxf(len - 1.0f, 1.0f));
        rb_cellgeom_t g;
        RB_CellGeomAtPoint(c->x1 + c->ux * t - c->nx * back, c->y1 + c->uy * t - c->ny * back,
                           0, 0, &g);
        if (!g.solid && g.fz < zt && g.cz > zb)
            return 0;
    }
    return 1;
}

// DOOM-0289 (spec §4.4's 2026-07-30 amendment). A ray leaving height z is at
// h(s) = z + m*s. Inside a crossed cell it is LOWEST at the entry and HIGHEST at the
// exit, so each cell contributes exactly one bound at exactly one end:
//   floor          -> z >  floor - m*sIn    (lower bound; lo is a running MAX)
//   ceiling, solid -> z <  ceil  - m*sOut   (upper bound; hi is a running MIN)
//   ceiling, sky   -> z >= ceil  - m*sOut   ESCAPES
// The march must NOT stop at the first sky cell: an open courtyard's first cell escapes
// only above head height, and it is the second and third that bring the answer down to
// the floor. Store the convex hull of the NON-EMPTY escape windows -- the `wLo <= hi`
// guard below is load-bearing, because a later sky sector with a higher ceiling raises
// zEsc, so the first sky cell reached is not necessarily the first that escapes, and
// taking its `hi` would report air as lit that a ceiling in between blocks. The hull's
// remaining error is one-sided (over-lights a gap between two separated openings, never
// leaves a hole), which is the right direction for a beam.
static void RB_SunClearance(const rb_cellgeom_t* geom, int gw, int gh,
                            int ix, int iy, float cell,
                            float ux, float uy, float m,
                            float* outLo, float* outHi)
{
    const rb_cellgeom_t* own = &geom[iy * gw + ix];
    float lo = -1e30f, hi = 1e30f;        // running bounds
    float zLo = 1e30f, zHi = -1e30f;      // the hull, empty. hi only falls, so the first
                                          // window's hi is final (the saturation exit relies on it)
    float s = 0.0f;                       // entry distance of the current cell, world units
    float tMaxX, tMaxY, tDeltaX, tDeltaY;
    int   cx = ix, cy = iy, stepX, stepY, k;

    // Distances are carried in CELLS and scaled by `cell` on use; u is a unit vector, so
    // one unit of t is one cell of world travel. An axis-aligned sun (a component of 0)
    // never crosses that axis' boundaries -- 1e30 is the "never" that expresses it.
    //
    // A cell is entered every cell/(|ux|+|uy|) world units on average -- 45.3 at the
    // shipped 45-degree heading, NOT 64 -- so the rise per cell entered is m*45.3 = 107.
    // At exactly 45 degrees tMaxX and tMaxY tie at every corner and the `else` branch
    // takes it, so the walk staircases one axis at a time and sOut repeats in pairs
    // (45.3, 45.3, 135.8, 135.8, ...). That is correct, not a degeneracy: both cells of
    // each pair are genuinely crossed and both must contribute their bounds.
    stepX   = (ux > 0.0f) ? 1 : -1;
    stepY   = (uy > 0.0f) ? 1 : -1;
    tDeltaX = (ux != 0.0f) ? (1.0f / fabsf(ux)) : 1e30f;
    tDeltaY = (uy != 0.0f) ? (1.0f / fabsf(uy)) : 1e30f;
    tMaxX   = 0.5f * tDeltaX;             // centre -> first boundary is half a cell
    tMaxY   = 0.5f * tDeltaY;

    for (k = 0; k < RB_SUN_MARCH_MAX; k++)
    {
        const rb_cellgeom_t* g = &geom[cy * gw + cx];
        float sOut;

        if (g->solid)
            break;                        // wall, void or a shut door: blocked here

        if (g->fz - m * s > lo)
            lo = g->fz - m * s;
        if (lo > hi)
            break;

        if (tMaxX < tMaxY) { sOut = tMaxX * cell; tMaxX += tDeltaX; cx += stepX; }
        else               { sOut = tMaxY * cell; tMaxY += tDeltaY; cy += stepY; }

        if (g->sky)
        {
            // DOOM-0406: the ring escapes UNCONDITIONALLY, which is the whole reason
            // DOOM-0289 wrote it as open sky. Its cz is 1e30, so the general formula
            // gives zEsc ~1e30 and the `wLo <= hi` window below is empty for every
            // finite hi -- the escape never registered and a march that reached the
            // ring kept a truncated air interval and read unlit. Past the map's
            // bounding box there is no geometry, so there is no ceiling bound to
            // apply: hand the full remaining window through.
            float zEsc = (g->sec < 0) ? -RB_SUN_NEVER : g->cz - m * sOut;
            float wLo  = (zEsc > lo) ? zEsc : lo;
            if (wLo <= hi)                // a non-empty escape window
            {
                if (wLo < zLo) zLo = wLo; // hull: the lowest escape wins
                if (hi  > zHi) zHi = hi;  // hull: the first (and highest) hi wins
            }
        }
        else
        {
            if (g->cz - m * sOut < hi)
                hi = g->cz - m * sOut;
            if (lo > hi)
                break;
        }

        // SATURATION EXIT, and it is not an optimisation. Once the march leaves roofed
        // air, `hi` stops falling (a sky cell contributes no ceiling bound) and `lo`
        // stops rising, so the `lo > hi` exits above can never fire -- without this test
        // every cell whose sun line reaches sky marches to RB_SUN_MARCH_MAX, the doorway
        // case included.
        //
        // The condition is "a window was captured AND zLo has bottomed out", NOT
        // "zHi >= own->cz": zHi is pinned below the cell's own ceiling for any ROOFED
        // cell, so that form can never fire where it is needed most. This form is exact
        // -- `hi` is non-increasing, so zHi (the FIRST non-empty window's hi) is already
        // final once one window exists, and zLo is at the clamp floor.
        if (zHi > -1e29f && zLo <= own->fz)
            break;

        if (cx < 0 || cy < 0 || cx >= gw || cy >= gh)
            break;                        // walked off the padded grid
        s = sOut;
    }

    // Clamp to the cell's OWN air column. A march sample always lies between the camera
    // and a real geometry hit, so the interval is never consulted outside it -- and the
    // clamp is what bounds the dynamic range RB_SUN_NEVER is sized against (INV-13).
    // The shader carries the one correction this needs: an OPEN-SKY cell's "ceiling" is a
    // sky plane rather than a barrier, so it tests `p.z <= zHi || openSky`.
    if (zLo <= zHi)
    {
        float a = (zLo > own->fz) ? zLo : own->fz;
        float b = (zHi < own->cz) ? zHi : own->cz;
        if (a <= b) { *outLo = a; *outHi = b; return; }
    }
    // Never: an interval that is empty by construction, expressed relative to this cell's
    // own column so it blends the same way in a corridor and in a hall. FINITE, for the
    // reason dMax is (§4.3a): a half-float inf under a zero bilinear weight is a NaN, and
    // a NaN in sigma blows the whole march.
    *outLo = own->cz + RB_SUN_NEVER;
    *outHi = own->fz - RB_SUN_NEVER;
}

// DOOM-0289: run the clearance march over every cell of an already-rasterised field.
// Factored out because DOOM-0281's clearance-only rebuild needs exactly this and nothing
// else -- no portal graph, no Dijkstra.
static void RB_SunClearanceMarchAll(rb_seep_t* field)
{
    const rb_cellgeom_t* geom = (const rb_cellgeom_t*)field->geom;
    float ux, uy, m = RB_SunSlopeAndHeading(&ux, &uy);
    int   ix, iy;

    for (iy = 0; iy < field->h; iy++)
        for (ix = 0; ix < field->w; ix++)
        {
            // The ring is written explicitly by the rasterise loop -- open sky in the
            // clearance's reading of it -- and marching from it would only walk further
            // out of the map.
            if (ix == 0 || iy == 0 || ix == field->w - 1 || iy == field->h - 1)
                continue;
            RB_SunClearance(geom, field->w, field->h, ix, iy, field->cell, ux, uy, m,
                            &field->zLo[iy * field->w + ix],
                            &field->zHi[iy * field->w + ix]);
        }
}

int RB_RefreshSunClearance(rb_seep_t* field)
{
    rb_cellgeom_t* geom;
    float          ux, uy, m;
    int            i, w, h, moved = 0;
    int            x0, x1, y0, y1, ix, iy;

    if (!field || !field->geom || !field->zLo || !field->zHi)
        return 0;
    geom = (rb_cellgeom_t*)field->geom;
    w = field->w;
    h = field->h;
    x0 = w; x1 = -1; y0 = h; y1 = -1;   // the box of cells whose heights changed, empty

    // Refresh the cached HEIGHTS from the live sectors. The void verdict is geometry,
    // not height -- walls do not move in DOOM -- so it is kept from the build rather than
    // re-derived, which is the whole reason the cache is retained: re-deriving it means
    // re-descending the BSP once per cell.
    for (i = 0; i < w * h; i++)
    {
        rb_cellgeom_t c;
        if (geom[i].sec < 0)
            continue;                        // the void ring: written once, never moves
        RB_CellGeomRefresh(&geom[i], &c);
        if (c.fz == geom[i].fz && c.cz == geom[i].cz && c.sky == geom[i].sky && c.solid == geom[i].solid)
            continue;
        geom[i] = c;
        if (i % w < x0) x0 = i % w;
        if (i % w > x1) x1 = i % w;
        if (i / w < y0) y0 = i / w;
        if (i / w > y1) y1 = i / w;
    }
    if (x1 < 0)
        return 0;                            // no cell moved: the clearance cannot have either

    // DOOM-0679: re-march only the cells whose march can reach a changed cell. A march
    // steps one cell at a time toward the sun, never back, and visits at most
    // RB_SUN_MARCH_MAX cells, so it starts at most that many cells sunward-behind any
    // cell it reads. Every other cell would march to the answer it already holds.
    m = RB_SunSlopeAndHeading(&ux, &uy);
    if (ux > 0.0f) x0 -= RB_SUN_MARCH_MAX; else x1 += RB_SUN_MARCH_MAX;
    if (uy > 0.0f) y0 -= RB_SUN_MARCH_MAX; else y1 += RB_SUN_MARCH_MAX;
    if (x0 < 1) x0 = 1;
    if (y0 < 1) y0 = 1;
    if (x1 > w - 2) x1 = w - 2;              // the ring is not marched (RB_SunClearanceMarchAll)
    if (y1 > h - 2) y1 = h - 2;
    for (iy = y0; iy <= y1; iy++)
        for (ix = x0; ix <= x1; ix++)
        {
            const int c = iy * w + ix;
            float lo, hi;
            RB_SunClearance(geom, w, h, ix, iy, field->cell, ux, uy, m, &lo, &hi);
            if (memcmp(&lo, &field->zLo[c], sizeof lo) != 0 || memcmp(&hi, &field->zHi[c], sizeof hi) != 0)
            {
                field->zLo[c] = lo;
                field->zHi[c] = hi;
                moved = 1;
            }
        }
    return moved;
}

// DOOM-0281, defined with the rest of the change detector below the flood.
static void RB_SeepSeedOpenings(void);
static int  RB_SeepLineOpen(line_t* ld);

static void RB_HeapPush(rb_heapent_t* h, int* n, float d, int node)
{
    int i = (*n)++;
    h[i].d = d; h[i].node = node;
    while (i > 0)
    {
        int parent = (i - 1) / 2;
        rb_heapent_t t;
        if (h[parent].d <= h[i].d)
            break;
        t = h[parent]; h[parent] = h[i]; h[i] = t;
        i = parent;
    }
}

static rb_heapent_t RB_HeapPop(rb_heapent_t* h, int* n)
{
    rb_heapent_t top = h[0];
    int i = 0;
    h[0] = h[--(*n)];
    for (;;)
    {
        int l = 2 * i + 1, r = l + 1, small = i;
        rb_heapent_t t;
        if (l < *n && h[l].d < h[small].d) small = l;
        if (r < *n && h[r].d < h[small].d) small = r;
        if (small == i)
            break;
        t = h[small]; h[small] = h[i]; h[i] = t;
        i = small;
    }
    return top;
}

// RB_BuildSeepField step 1: one portal node per OPEN two-sided seg, seeded at zero
// where either side is open to the sky. *np gets the count; the array has room for
// numsegs.
static rb_portal_t* seep_collect_portals(int* np)
{
    rb_portal_t* portals;
    int          i, n = 0;
    portals = (rb_portal_t*)malloc((size_t)(numsegs > 0 ? numsegs : 1) * sizeof(rb_portal_t));
    if (!portals)
        I_Error("RB_BuildSeepField: out of memory for %d portals", numsegs);

    for (i = 0; i < numsegs; i++)
    {
        seg_t*  sg = &segs[i];
        line_t* ld = sg->linedef;
        // The same test as the opening cache's (RB_SeepLineOpen), so the cache tracks
        // what this flood does with the line.
        if (!ld || !sg->backsector || !RB_SeepLineOpen(ld))
            continue;

        portals[n].x1   = sg->v1->x / (float)FRACUNIT;
        portals[n].y1   = sg->v1->y / (float)FRACUNIT;
        portals[n].x2   = sg->v2->x / (float)FRACUNIT;
        portals[n].y2   = sg->v2->y / (float)FRACUNIT;
        portals[n].x    = 0.5f * (portals[n].x1 + portals[n].x2);
        portals[n].y    = 0.5f * (portals[n].y1 + portals[n].y2);
        portals[n].secA = (int)(sg->frontsector - sectors);
        portals[n].secB = (int)(sg->backsector  - sectors);
        // Seeded at zero if EITHER side is open to the sky: standing in that opening
        // is standing in outdoor air.
        portals[n].d    = (sectors[portals[n].secA].ceilingpic == skyflatnum ||
                           sectors[portals[n].secB].ceilingpic == skyflatnum)
                        ? 0.0f : RB_SEEP_DMAX;
        n++;
    }
    *np = n;
    return portals;
}

// RB_BuildSeepField step 2: group portals by sector, so "shares a sector" is an O(1)
// lookup. Sector s's portals are (*secList)[(*secFirst)[s] .. (*secFirst)[s + 1]).
static void seep_index_sectors(const rb_portal_t* portals, int np, int** secFirstOut,
                               int** secListOut)
{
    int* secFirst = (int*)malloc(((size_t)numsectors + 1) * sizeof(int));
    int* secList  = (int*)malloc((size_t)(np * 2 > 0 ? np * 2 : 1) * sizeof(int));
    int* fill     = (int*)malloc((size_t)(numsectors > 0 ? numsectors : 1) * sizeof(int));
    int  dropped;
    if (!secFirst || !secList || !fill)
        I_Error("RB_BuildSeepField: out of memory for the sector index");
    dropped = RB_SeepIndexSectors(portals, np, numsectors, secFirst, secList, fill);
    if (dropped)
        printf("RB_BuildSeepField: %d openings past %d in one sector are left out of the seep.\n",
               dropped, RB_SEEP_MAX_SECTOR_PORTALS);
    free(fill);
    *secFirstOut = secFirst;
    *secListOut  = secList;
}

// RB_BuildSeepField step 3: Dijkstra from the whole seed set at once, leaving each
// portal's d at its distance from open sky.
// Weights are portal-to-portal distances (non-negative) and the graph is finite,
// so this terminates. An empty seed set -- a level with no open sky at all --
// simply settles nothing and every cell ends at RB_SEEP_DMAX.
static void seep_flood(rb_portal_t* portals, int np, const int* secFirst, const int* secList)
{
    // DOOM-0406: the heap GROWS rather than capping. np*4+1 was not a bound on
    // anything: with lazy deletion the push count tracks successful RELAXATIONS,
    // which scale with the edge count -- a sector with d portals contributes d^2
    // edges -- not with np. Past the old cap the relaxation still ran while the
    // push was dropped, so a node's distance fell and it was never re-expanded,
    // leaving its neighbours holding distances derived from the larger value.
    // The field then under-reported connectivity and fog failed to reach rooms
    // it should, with nothing reporting the overflow.
    int           cap   = np * 4 + 1;
    int           heapN = 0, i;
    rb_heapent_t* heap  = (rb_heapent_t*)malloc((size_t)cap * sizeof(rb_heapent_t));
    if (!heap)
        I_Error("RB_BuildSeepField: out of memory for the search heap");
    for (i = 0; i < np; i++)
        if (portals[i].d == 0.0f)
            RB_HeapPush(heap, &heapN, 0.0f, i);

    while (heapN > 0)
    {
        rb_heapent_t e = RB_HeapPop(heap, &heapN);
        int s;
        if (e.d > portals[e.node].d)
            continue;                       // beaten by a shorter route already
        for (s = 0; s < 2; s++)
        {
            int sec = (s == 0) ? portals[e.node].secA : portals[e.node].secB;
            int k;
            for (k = secFirst[sec]; k < secFirst[sec + 1]; k++)
            {
                int   v  = secList[k];
                float dx = portals[v].x - portals[e.node].x;
                float dy = portals[v].y - portals[e.node].y;
                float nd = e.d + sqrtf(dx * dx + dy * dy);
                if (nd >= portals[v].d || nd >= RB_SEEP_DMAX)
                    continue;
                portals[v].d = nd;
                if (heapN >= cap)
                {
                    rb_heapent_t* grown;
                    cap  *= 2;
                    grown = (rb_heapent_t*)realloc(heap, (size_t)cap * sizeof(rb_heapent_t));
                    if (!grown)
                        I_Error("RB_BuildSeepField: out of memory growing the search heap");
                    heap = grown;
                }
                RB_HeapPush(heap, &heapN, nd, v);
            }
        }
    }
    free(heap);
}

// RB_BuildSeepField step 4a: the field's grid over the map's bounding box plus a one-cell
// void ring, its cell size, and its arrays, unfilled.
static rb_seep_t* seep_alloc_field(void)
{
    rb_seep_t* field;
    float      minX, minY, maxX, maxY, cell;
    int        gw, gh, i;
    minX = minY =  1e30f;
    maxX = maxY = -1e30f;
    for (i = 0; i < numvertexes; i++)
    {
        float vx = vertexes[i].x / (float)FRACUNIT;
        float vy = vertexes[i].y / (float)FRACUNIT;
        if (vx < minX) minX = vx;
        if (vx > maxX) maxX = vx;
        if (vy < minY) minY = vy;
        if (vy > maxY) maxY = vy;
    }
    if (numvertexes <= 0) { minX = minY = 0.0f; maxX = maxY = 1.0f; }

    // Coarser cells only blur the seep's edge; they cannot break the sealed-room
    // guarantee, because connectivity was decided on the portal graph above --
    // before anything was rasterised.
    cell = RB_SEEP_CELL0;
    for (;;)
    {
        // CEILING, not truncation (DOOM-0276). The ring is only "outside the map" if
        // the interior cells reach PAST maxX/maxY: cell (gw-2)'s centre sits at
        // minX + ceil(dx/cell)*cell >= maxX, so no in-map sample can ever weight the
        // ring in a bilinear tap. Truncating left the last interior centre SHORT of
        // maxX by up to a cell, which handed the void's sentinel a real weight on real
        // air along the +X/+Y edges -- a thin strip of wrong seep, and, once the
        // open-sky mask rides the same texture, a strip of wrong fog.
        gw = (int)ceilf((maxX - minX) / cell) + 3;   // +1 for the partial cell, +2 for the ring
        gh = (int)ceilf((maxY - minY) / cell) + 3;
        if (gw <= RB_SEEP_MAXDIM && gh <= RB_SEEP_MAXDIM)
            break;
        cell *= 2.0f;
    }

    field = (rb_seep_t*)malloc(sizeof(rb_seep_t));
    if (!field)
        I_Error("RB_BuildSeepField: out of memory for the field");
    field->w       = gw;
    field->h       = gh;
    field->cell    = cell;
    field->originX = minX - cell;   // cell (0,0)'s CENTRE, one full cell outside the map
    field->originY = minY - cell;
    field->d       = (float*)malloc((size_t)gw * (size_t)gh * sizeof(float));
    field->sky     = (float*)malloc((size_t)gw * (size_t)gh * sizeof(float));
    field->zLo     = (float*)malloc((size_t)gw * (size_t)gh * sizeof(float));
    field->zHi     = (float*)malloc((size_t)gw * (size_t)gh * sizeof(float));
    field->geom    = malloc((size_t)gw * (size_t)gh * sizeof(rb_cellgeom_t));
    if (!field->d || !field->sky || !field->zLo || !field->zHi || !field->geom)
        I_Error("RB_BuildSeepField: out of memory for %dx%d cells", gw, gh);
    return field;
}

// One cell of the void ring round the field.
// The void ring is unreachable by construction. It has to be written
// explicitly rather than looked up: DOOM's BSP partitions the whole
// plane, so a point outside the map still lands in some leaf, and that
// leaf's sector could be an outdoor one -- which would wrap outdoor air
// onto the map edge under CLAMP_TO_EDGE.
//
// DOOM-0289: the ring plays OPPOSITE roles in the two halves of the field,
// which is why it is spelled out rather than left to a default. For the SEEP
// it is a blocker (INV-12), unchanged. For the CLEARANCE it is open sky: past
// the map's bounding box there is no geometry at all, so a march that reaches
// the ring has ESCAPED. Marking it solid -- which `fz = cz` of any form would,
// via `solid = (cz <= fz)` -- would block every march leaving the map along
// +u, and since the shipped kSunDir points at +X/+Y that carves a
// systematically unlit band two or three cells deep along exactly those edges
// of every outdoor area. The zLo/zHi writes are not optional bookkeeping
// either: the caller skips the lookup for ring cells, so they would otherwise
// reach FloatToHalf as uninitialised malloc bytes.
static void seep_ring_cell(rb_seep_t* field, int c)
{
    rb_cellgeom_t* geom = (rb_cellgeom_t*)field->geom;
    field->d[c]   = RB_SEEP_DMAX;
    field->sky[c] = 0.0f;
    field->zLo[c] = -RB_SUN_NEVER;   // maximally WIDE, not empty
    field->zHi[c] =  RB_SUN_NEVER;
    geom[c].fz     = 0.0f;
    geom[c].cz     = 1e30f;          // a sky ceiling above anything
    geom[c].sec    = -1;
    geom[c].sky    = 1;
    geom[c].isvoid = 0;
    geom[c].solid  = 0;
}

// RB_BuildSeepField step 4b: resolve d PER CELL, not per node -- each cell's distance
// through the nearest opening of its own sector -- and fill the geometry cache, from
// `prevGeom` (a same-grid field's cache) when given, else by descending the BSP.
static void seep_rasterise(rb_seep_t* field, const rb_cellgeom_t* prevGeom,
                           const rb_portal_t* portals, const int* secFirst, const int* secList)
{
    rb_cellgeom_t* geom = (rb_cellgeom_t*)field->geom;   // DOOM-0289, retained on the field
    const int      gw = field->w, gh = field->h;
    const float    cell = field->cell;
    float          sunUx, sunUy;
    fixed_t        nudgeX, nudgeY;
    int            ix, iy;
    // DOOM-0289: the tie-break nudge that keeps a doorway-threshold cell centre off the
    // linedef it sits exactly on, biased toward the air the sun ray is about to enter.
    // Hoisted out of both loops -- the heading is fixed. See RB_SUN_NUDGE on why it is one
    // unit and not a quarter cell.
    (void)RB_SunSlopeAndHeading(&sunUx, &sunUy);
    nudgeX = (fixed_t)(RB_SUN_NUDGE * sunUx * FRACUNIT);
    nudgeY = (fixed_t)(RB_SUN_NUDGE * sunUy * FRACUNIT);

    for (iy = 0; iy < gh; iy++)
    {
        for (ix = 0; ix < gw; ix++)
        {
            float cx = field->originX + ix * cell;
            float cy = field->originY + iy * cell;
            float best = RB_SEEP_DMAX;
            float sky  = 0.0f;
            int   sec, k;

            if (ix == 0 || iy == 0 || ix == gw - 1 || iy == gh - 1)
            {
                seep_ring_cell(field, iy * gw + ix);
                continue;
            }

            sec = prevGeom ? RB_CellGeomRefresh(&prevGeom[iy * gw + ix], &geom[iy * gw + ix])
                           : RB_CellGeomAtPoint(cx, cy, nudgeX, nudgeY, &geom[iy * gw + ix]);
            if (sec >= 0)
            {
                if (sectors[sec].ceilingpic == skyflatnum)
                {
                    best = 0.0f;                       // this cell IS outdoor air
                    sky  = 1.0f;                       // ...and has no roof over it
                }
                else
                {
                    for (k = secFirst[sec]; k < secFirst[sec + 1]; k++)
                    {
                        const rb_portal_t* pt = &portals[secList[k]];
                        float nd;
                        // The distance added is never negative, so an opening already as
                        // far as the best cannot beat it: most of a sealed map's openings.
                        if (pt->d >= best)
                            continue;
                        nd = pt->d + RB_SeepPointSegDist(cx, cy, pt->x1, pt->y1,
                                                         pt->x2, pt->y2);
                        if (nd < best)
                            best = nd;
                    }
                }
            }
            field->d[iy * gw + ix]   = (best < RB_SEEP_DMAX) ? best : RB_SEEP_DMAX;
            field->sky[iy * gw + ix] = sky;
        }
    }
}

rb_seep_t* RB_BuildSeepField(const rb_seep_t* prev)
{
    rb_seep_t*   field;
    rb_portal_t* portals;
    int*         secFirst;   // per-sector index into secList (numsectors + 1 entries)
    int*         secList;    // portal indices grouped by sector
    int          np;

    portals = seep_collect_portals(&np);
    seep_index_sectors(portals, np, &secFirst, &secList);
    seep_flood(portals, np, secFirst, secList);

    field = seep_alloc_field();
    // The grid is sized from the map's vertices, so a mid-play `prev` always matches;
    // the check keeps a mismatched cache from being read at the wrong cells.
    if (prev && !(prev->geom && prev->w == field->w && prev->h == field->h &&
                  prev->cell == field->cell && prev->originX == field->originX &&
                  prev->originY == field->originY))
        prev = NULL;
    seep_rasterise(field, prev ? (const rb_cellgeom_t*)prev->geom : NULL,
                   portals, secFirst, secList);

    // DOOM-0289: the clearance interval, from the geometry cache the loop above just
    // filled. A SECOND double loop, run after the rasterise has finished -- not fused
    // into it. That is not a style preference: the shipped kSunDir is (+0.30, +0.30, ...),
    // so the DDA always walks toward INCREASING ix/iy, which under a single fused loop is
    // exactly the set of cells not yet written. The march would read uninitialised malloc
    // bytes every time, not intermittently, and the resulting field would look plausible
    // rather than obviously broken.
    RB_SunClearanceMarchAll(field);

    free(portals);
    free(secFirst);
    free(secList);
    // DOOM-0281: the openings this field was flooded from are now the baseline that
    // RB_SeepOpeningsChanged diffs against. Re-seeding here (rather than at level
    // load) is what makes the answer mean "stale relative to the LIVE field" on a
    // mid-play re-flood as well as on the first build.
    RB_SeepSeedOpenings();
    return field;
}

// ---------------------------------------------------------------------------
// DOOM-0281: connectivity-change detection for the seep field.
//
// One byte per linedef: 1 if it currently has a vertical opening. A shut DOOM door
// is a two-sided linedef with openrange 0, so this bit -- not one-sidedness -- is
// what the flood treats as a wall, and a flip in it is exactly the event that
// invalidates the field. Sector movement that does NOT cross zero (a lift running
// between two open heights, a crusher not yet at the floor) flips nothing and
// costs nothing beyond the scan.
// ---------------------------------------------------------------------------

static unsigned char* rb_seepOpen  = NULL;   // one byte per linedef
static int            rb_seepOpenN = 0;      // numlines rb_seepOpen is sized for

// Is this linedef an opening the flood walks through? The flood (seep_collect_portals)
// and the cache below both ask here, so the cache tracks what the flood does.
static int RB_SeepLineOpen(line_t* ld)
{
    if (!(ld->flags & ML_TWOSIDED) || !ld->backsector)
        return 0;
    // A self-referencing sector (the vanilla deep-water / fake-wall trick) is
    // two-sided with a full-height opening, but its fake-wall form shows the player a
    // wall, and fog must not leak through it (DOOM-0310 INV-12). Light walls treat the
    // same line as open (RB_LightWalls), as they treat every masked midtexture: they
    // follow the geometric opening, not the art.
    if (ld->frontsector == ld->backsector)
        return 0;
    // A shut DOOM door is still a two-sided linedef, so one-sidedness is the
    // wrong test -- the opening is. P_LineOpening returns void and writes
    // file-scope globals, which are not re-entrant; this runs on the render thread
    // between tics, where the playsim is not mid-P_TryMove.
    P_LineOpening(ld);
    return openrange > 0;
}

// Fill the cache from the live map, discarding whatever was there.
static void RB_SeepSeedOpenings(void)
{
    int i;
    if (rb_seepOpenN != numlines)
    {
        free(rb_seepOpen);
        rb_seepOpen = (unsigned char*)malloc((size_t)(numlines > 0 ? numlines : 1));
        if (!rb_seepOpen)
            I_Error("RB_SeepSeedOpenings: out of memory for %d lines", numlines);
        rb_seepOpenN = numlines;
    }
    for (i = 0; i < numlines; i++)
        rb_seepOpen[i] = (unsigned char)RB_SeepLineOpen(&lines[i]);
}

void RB_CopySectorHeights(int* floorz, int* ceilz)
{
    int i;
    for (i = 0; i < numsectors; i++)
    {
        floorz[i] = sectors[i].floorheight;
        ceilz[i]  = sectors[i].ceilingheight;
    }
}

void RB_SwapSectorHeights(int* floorz, int* ceilz)
{
    int i;
    for (i = 0; i < numsectors; i++)
    {
        const fixed_t f = sectors[i].floorheight;
        const fixed_t c = sectors[i].ceilingheight;
        sectors[i].floorheight   = floorz[i];
        sectors[i].ceilingheight = ceilz[i];
        floorz[i] = f;
        ceilz[i]  = c;
    }
}

int RB_SeepOpeningsChanged(void)
{
    int i, changed = 0;
    // No baseline yet means no field has been flooded yet, so nothing can be stale.
    if (rb_seepOpenN != numlines)
        return 0;
    for (i = 0; i < numlines; i++)
    {
        unsigned char open = (unsigned char)RB_SeepLineOpen(&lines[i]);
        if (open != rb_seepOpen[i])
        {
            rb_seepOpen[i] = open;
            changed = 1;
        }
    }
    return changed;
}

// DOOM-0011 L3: the air column of one cell, for the fog-light bake. rb_cellgeom_t is
// private to this file -- the bake lives in r_vulkan.cpp because that is where the
// emitter set is, and it needs exactly two numbers per cell: is there air here, and
// between which heights. Everything else about the geometry cache stays behind this
// accessor rather than leaking the struct into a second translation unit.
int RB_SeepCellAir(const rb_seep_t* f, int ix, int iy, float* fz, float* cz)
{
    const rb_cellgeom_t* c;
    if (!f || !f->geom || ix < 0 || iy < 0 || ix >= f->w || iy >= f->h)
        return 0;
    c = &((const rb_cellgeom_t*)f->geom)[iy * f->w + ix];
    // DOOM-0406: `solid` alone is not the test. DOOM-0289 deliberately writes the
    // void ring as solid = 0 with cz = 1e30 so the sun-clearance march can escape
    // THROUGH it -- the two halves of this field use the ring for opposite things.
    // For an AIR query it is not air: sec < 0 is the ring, and nothing else, so the
    // ring answers the contract's "no air at all" case as documented.
    if (c->solid || c->sec < 0)
        return 0;                       // wall, void ring, or a shut door: no air to light
    if (fz) *fz = c->fz;
    if (cz) *cz = c->cz;
    return 1;
}

int RB_PointAir(float x, float y, float* fz, float* cz)
{
    rb_cellgeom_t c;
    RB_CellGeomAtPoint(x, y, 0, 0, &c);
    if (c.solid || c.sec < 0)
        return 0;
    if (fz) *fz = c.fz;
    if (cz) *cz = c.cz;
    return 1;
}

void RB_FreeSeepField(rb_seep_t* f)
{
    if (!f)
        return;
    free(f->d);
    free(f->sky);
    free(f->zLo);       // DOOM-0289
    free(f->zHi);
    free(f->geom);      // the retained per-cell geometry cache
    free(f);
}

int RB_BuildSubsectorSectors(int* out, int n)
{
    int count = (numsubsectors < n) ? numsubsectors : n;
    int i;
    for (i = 0; i < count; i++)
    {
        subsector_t* ss = &subsectors[i];
        out[i] = (ss->numlines > 0)
               ? (int)(ss->sector - sectors)
               : -1;
    }
    return count;
}

// A float changed if its bits did, so the write-when-changed below leaves dst bit-for-bit
// what the old unconditional write produced.
static int float_bits_differ(float a, float b)
{
    return memcmp(&a, &b, sizeof a) != 0;
}

// A flat's live picture id, or cur when pic is sky or out of range. DOOM-0073: the
// pic is a WAD-loaded short re-read every tic, and flattranslation is sized
// numflats, so a corrupt map must not index past it.
static int flat_live_tex(int pic, int cur)
{
    return (pic != skyflatnum && pic >= 0 && pic < numflats) ? flattranslation[pic] : cur;
}

// A wall vertex's live texture id: what the software renderer samples for its sidedef slot
// (DOOM-0066), or cur when the slot holds a WAD value out of range (DOOM-0073).
static int wall_live_tex(const rb_vertex_t* v, int cur)
{
    const side_t* sd = &sides[v->vtexside];
    int base = v->vtexslot == RB_TEXSLOT_TOP ? sd->toptexture
             : v->vtexslot == RB_TEXSLOT_BOTTOM ? sd->bottomtexture
             : sd->midtexture;
    return (base > 0 && base < numtextures) ? texturetranslation[base] : cur;
}

// DOOM-0629: a vertex's live light, from the sector vert_light.h names, or -1 for a
// vertex nothing relights. Light thinkers and switches change lightlevel each tic.
static float vert_live_light(const rb_vertex_t* v)
{
    int idx;
    switch (RB_VertLightSource(v, &idx))
    {
      case RB_LIGHT_FROM_SIDE:   return RB_LevelLight(sides[idx].sector->lightlevel);
      case RB_LIGHT_FROM_SECTOR: return RB_LevelLight(sectors[idx].lightlevel);
      default:                   return -1.0f;
    }
}

int rb_retexFirst[RB_RETEX_MAX], rb_retexCount[RB_RETEX_MAX];
int rb_retexN, rb_retexLost;

// DOOM-0258: record vertices [first, first + count) as retextured, joined to the last range
// when they continue it (a flat's vertices retexture one after another).
static void note_retex(int first, int count)
{
    if (rb_retexN > 0 && rb_retexFirst[rb_retexN - 1] + rb_retexCount[rb_retexN - 1] == first)
        rb_retexCount[rb_retexN - 1] += count;
    else if (rb_retexN < RB_RETEX_MAX)
    {
        rb_retexFirst[rb_retexN] = first;
        rb_retexCount[rb_retexN] = count;
        rb_retexN++;
    }
    else
        rb_retexLost = 1;
}

// Give vertices [first, end), which share v's texture and light source, their live texture
// id `newtex` and sector light, in the mesh, its GPU copy and `has`. Checked once, on `first`, and written whole.
// Returns 1 when the texture changed, which the RT back-end's emitter set must follow
// (DOOM-0082). Light moves no geometry, so it reports nothing: both views read it live.
static inline int refresh_tex_light(rb_vertex_t* v, int first, int end, int newtex,
                                    rb_vertex_t* dst, rb_vlive_t* has)
{
    const float newlight = vert_live_light(v);
    int k, retex = 0;
    if (newtex != has[first].texnum || newtex != v->texnum)
    {
        for (k = first; k < end; k++)
            v[k - first].texnum = has[k].texnum = dst[k].texnum = newtex;
        note_retex(first, end - first);
        retex = 1;
    }
    if (newlight >= 0.0f && (float_bits_differ(has[first].light, newlight)
                             || float_bits_differ(v->light, newlight)))
        for (k = first; k < end; k++)
            v[k - first].light = has[k].light = dst[k].light = newlight;
    return retex;
}

// One static wall run (DOOM-0612): vertices [first, end) share one sidedef, so one
// texture source and one sector's light (vert_light.h), and never move.
// Returns 1 when the run's texture changed.
static int update_static_run(rb_vertex_t* v, int first, int end,
                             rb_vertex_t* dst, rb_vlive_t* has)
{
    return refresh_tex_light(v, first, end, wall_live_tex(v, has[first].texnum), dst, has);
}

// One cap run (DOOM-0807): vertices [first, end) are floor or ceiling corners of one
// sector plane, so they share picture, light and height. A flat's UVs are world x and
// y, so height moves z alone. Returns this run's RB_UPD_* flags.
static int update_cap_run(rb_vertex_t* v, int first, int end,
                          rb_vertex_t* dst, rb_vlive_t* has)
{
    const sector_t* sec = &sectors[v->vsector];
    const int ceil = v->vplane == RB_PLANE_CEIL;
    const float newz = (ceil ? sec->ceilingheight : sec->floorheight) / (float)FRACUNIT;
    const int newtex = flat_live_tex(ceil ? sec->ceilingpic : sec->floorpic, has[first].texnum);
    int k, upd = 0;
    if (refresh_tex_light(v, first, end, newtex, dst, has))
        upd = RB_UPD_RETEX;
    if (has[first].z != newz || v->z != newz)
        upd |= RB_UPD_MOVED;
    if (float_bits_differ(has[first].z, newz) || float_bits_differ(v->z, newz))
        for (k = first; k < end; k++)
            v[k - first].z = has[k].z = dst[k].z = newz;
    return upd;
}

// Brings a built mesh up to date with the running game; r_mesh.h has the contract. Despite
// its name it does three jobs for each vertex, in this order:
//   1. the live texture id: switches and animated textures (refresh_tex_light)
//   2. the live sector light, in the same call
//   3. the height of a vertex on a moving plane, then the wall's V, so the texture rides
//      with the plane it is pegged to
int RB_UpdateMeshHeights(rb_mesh_t* mesh, rb_vertex_t* dst, rb_vlive_t* has)
{
    int i;
    int r = 0;              // next entry of mesh->runs (DOOM-0612)
    int moved = 0;          // any z actually changed this frame -> RT refit (step 5)
    int retex = 0;          // any live texture id changed -> NEE emitter rebuild (DOOM-0082)
    int stillMoved = 0;     // one of them was a triangle taken as still (DOOM-0808)
    if (!mesh || !dst || !has)
        return 0;
    // Doors/lifts move sector floor/ceiling heights every tic; rewrite only the
    // z of vertices tagged to a moving plane, straight to the GPU buffer (the
    // mesh stays otherwise static). mesh->verts holds the tags and the level as it is now;
    // dst[i] is one GPU copy of it, and has[i] what that copy was last given, which is
    // what gets read (DOOM-0443). Every test below asks both: a light that flickers on and
    // off between two tics leaves this copy right and the mesh wrong (DOOM-0813).
    // The scan covers every vertex, not only those on moving sectors, on purpose: it
    // also carries animated textures, switch swaps and sector light, which can touch any face. The
    // caller runs it once per game tic per vertex-buffer copy (DOOM-0569). A run of
    // still wall vertices, or of one sector plane's cap corners, is checked once
    // and written whole (static_runs.h). Do not narrow it further without the user.
    for (i = 0; i < mesh->numverts; i++)
    {
        rb_vertex_t* v = &mesh->verts[i];
        float newz;
        int newtex;
        if (r < mesh->numruns && mesh->runs[r].first == i)
        {
            const int end = i + mesh->runs[r].count;
            if (v->flags & RB_MESH_FLAT)
            {
                const int upd = update_cap_run(v, i, end, dst, has);
                if (upd & RB_UPD_MOVED)
                {
                    moved = 1;
                    stillMoved |= i < mesh->numstill * 3;
                }
                if (upd & RB_UPD_RETEX)
                    retex = 1;
            }
            else if (update_static_run(v, i, end, dst, has))
                retex = 1;
            i = end - 1;
            r++;
            continue;
        }
        // The per-vertex path. Live texture id (DOOM-0066). A pressed switch swaps the sidedef's
        // texture and animated walls/flats cycle the translation table each tic;
        // the baked texnum reflects neither. Re-derive exactly what the software
        // renderer samples: texturetranslation[sidedef tex] for walls,
        // flattranslation[sector pic] for flats. Cheap: one array read per vertex.
        newtex = has[i].texnum;
        if (v->flags & RB_MESH_FLAT)
        {
            // A plain floor/ceiling follows its own plane's picture; a filled step
            // (DOOM-0142) names the sector and plane whose picture it shows.
            int pic;
            if (v->vtexslot == RB_TEXSLOT_FLOORPIC)
                pic = sectors[v->vtexsec].floorpic;
            else if (v->vtexslot == RB_TEXSLOT_CEILPIC)
                pic = sectors[v->vtexsec].ceilingpic;
            else
                pic = (v->vplane == RB_PLANE_CEIL)
                      ? sectors[v->vsector].ceilingpic
                      : sectors[v->vsector].floorpic;
            newtex = flat_live_tex(pic, newtex);
        }
        else if (v->vtexside >= 0)
            newtex = wall_live_tex(v, newtex);
        // Switches and animated textures change the live id; flicker, strobe, glow and light
        // switches the sector light (DOOM-0629).
        if (refresh_tex_light(v, i, i + 1, newtex, dst, has))
            retex = 1;
        if (v->vplane == RB_PLANE_FLOOR)
            newz = sectors[v->vsector].floorheight / (float)FRACUNIT;
        else if (v->vplane == RB_PLANE_CEIL)
            newz = sectors[v->vsector].ceilingheight / (float)FRACUNIT;
        // DOOM-0500: a step's far edge, clamped to its own side's plane.
        else if (v->vplane == RB_PLANE_FLOOR_STEP)
            newz = RB_LowerStepTop(sides[v->vtexside].sector->floorheight,
                                   sectors[v->vsector].floorheight) / (float)FRACUNIT;
        else if (v->vplane == RB_PLANE_CEIL_STEP)
            newz = RB_UpperStepBottom(sides[v->vtexside].sector->ceilingheight,
                                      sectors[v->vsector].ceilingheight) / (float)FRACUNIT;
        else
            continue;
        if (has[i].z != newz || v->z != newz)
        {
            moved = 1;          // geometry shifted -> the BLAS is now stale
            stillMoved |= i < mesh->numstill * 3;
        }
        if (float_bits_differ(has[i].z, newz) || float_bits_differ(v->z, newz))
            v->z = has[i].z = dst[i].z = newz;
        // Walls: re-peg the texture to its (possibly moving) anchor plane so it
        // slides WITH a door/lift at 1 texel per world unit instead of stretching
        // or staying fixed in space. Texture row 0 sits at anchor_height +
        // vtexoff; v counts down from there to this vertex's z. Flats project on
        // world XY (vtexplane == NONE) and are left alone (DOOM-0067).
        if (v->vtexplane == RB_PLANE_FLOOR || v->vtexplane == RB_PLANE_CEIL)
        {
            float az = (v->vtexplane == RB_PLANE_CEIL
                        ? sectors[v->vtexsec].ceilingheight
                        : sectors[v->vtexsec].floorheight) / (float)FRACUNIT;
            float newv = (az + v->vtexoff) - newz;
            if (float_bits_differ(has[i].v, newv) || float_bits_differ(v->v, newv))
                v->v = has[i].v = dst[i].v = newv;
        }
    }
    return (moved ? RB_UPD_MOVED : 0) | (retex ? RB_UPD_RETEX : 0)
           | (stillMoved ? RB_UPD_STILL_MOVED : 0);
}

//
// Atlas packing. Each tile is a wall texture (id = texnum), a flat
// (id = numtextures + flatnum) or a sprite lump (id = numtextures + numflats +
// sprite lump index). Tiles are placed by a simple shelf packer into
// a fixed-width atlas that grows in height; a tile never bleeds into its
// neighbour because the shader wraps UVs strictly within [origin, origin+size)
// and samples nearest, so no inter-tile padding is needed.
//
#define ATLAS_WIDTH RB_ATLAS_WIDTH   // atlas_bounds.h owns the number and its limits

static void tile_size(int id, int* w, int* h)
{
    if (id < numtextures)
    {
        *w = texturewidthmask[id] + 1;            // wall tiling width
        *h = textureheight[id] >> FRACBITS;       // wall pixel height
    }
    else if (id < numtextures + numflats)
    {
        *w = *h = 64;                             // flats are always 64x64
    }
    else
    {
        // sprite lump: full patch bounding box (the gaps become transparent)
        const int      lump = firstspritelump + (id - numtextures - numflats);
        const patch_t* p    = W_CacheLumpNum(lump, PU_CACHE);

        // DOOM-0221: a lump too short to hold a patch header (a zero-length
        // marker inside S_START..S_END, say) has no size to read.
        if (PatchHasHeader(W_LumpLength(lump)))
        {
            *w = SHORT(p->width);
            *h = SHORT(p->height);
        }
        else
        {
            *w = *h = 1;
        }
    }
    // A tile wider than the atlas would overrun the shelf row in blit_tile
    // (the packer resets x to 0 but keeps the width), and one taller than a
    // device's image limit is an invalid image. Stock DOOM art is far inside
    // both, but a crafted WAD can declare either -- crop rather than corrupt
    // the heap or hand the driver a size it need not accept (DOOM-0221).
    AtlasClampTile(w, h);
}

// Palette index of the darkest non-black colour. Index 0 doubles as the
// sprite/masked transparent key, so a genuinely-black (index 0) texel inside a
// post would be discarded and punch a see-through hole in the sprite (visible
// on the player weapon/hand). Remap such opaque texels to this near-black index
// instead: visually identical, but not keyed out. Scanned once from PLAYPAL.
static int sprite_opaque_black(void)
{
    static int idx = -1;
    if (idx < 0)
    {
        const byte* pal = W_CacheLumpName("PLAYPAL", PU_CACHE);
        int i, best = 1, bestlum = 1 << 30;
        for (i = 1; i < 256; i++)
        {
            int lum = pal[i*3] + pal[i*3 + 1] + pal[i*3 + 2];
            if (lum < bestlum) { bestlum = lum; best = i; }
        }
        idx = best;
    }
    return idx;
}

// A sprite lump's tile: a posted (masked) patch. blit_tile's third kind.
static void blit_sprite_patch(rb_atlas_t* atlas, int id, int ox, int oy, int w, int h)
{
    unsigned char* dst  = atlas->pixels;
    const int      dstw = atlas->atlasw;
    int col, row;
    // The atlas slot is pre-zeroed
    // (calloc), so untouched texels stay palette index 0 = transparent; we
    // write only the opaque pixels each post lists. Same column walk the
    // software masked-column drawer uses: data at post+3, next post at
    // +length+4.
    // DOOM-0228: every offset below comes out of the lump itself, so each
    // is checked against the lump's real length before it is followed. A
    // column or post that does not fit is skipped; the slot is pre-zeroed,
    // so the result is a transparent gap rather than a read past the end.
    const int   sprnum  = firstspritelump + (id - numtextures - numflats);
    const int   sprlen  = W_LumpLength(sprnum);
    const patch_t* patch;
    // DOOM-0406: resolve the opaque-black index BEFORE caching the patch.
    // It lazily caches PLAYPAL on its first call, and Z_Malloc purges
    // PU_CACHE blocks from the rover forward to make room -- which can
    // include the very patch this branch is about to walk. Pass 2 runs in id
    // order and has cached every wall and flat by the time it reaches a
    // sprite, so PLAYPAL having been evicted is the EXPECTED state here, not
    // a remote one. Called from inside the post loop, as it was, that purge
    // freed the patch mid-walk and the walk carried on reading it.
    (void)sprite_opaque_black();

    // DOOM-0432: a patch the other readers refuse is refused here too,
    // whole, so the tiers agree. The per-read bounds below stay.
    if (!W_PatchLumpOk(sprnum))
        return;

    patch = W_CacheLumpNum(sprnum, PU_CACHE);

    if (!PatchHeaderFits(sprlen, w))
        return;

    for (col = 0; col < w; col++)
    {
        int             pos    = (int) LONG(patch->columnofs[col]);
        const column_t* column;

        if (!PatchColumnFits(pos, sprlen))
            continue;

        column = (const column_t*)((const byte*)patch + pos);
        while (column->topdelta != 0xff)
        {
            const byte* src = (const byte*)column + 3;

            if (!PatchPostFits(pos, column->length, sprlen))
                break;

            for (row = 0; row < column->length; row++)
            {
                int  y     = column->topdelta + row;
                byte texel = src[row];
                // Opaque black -> near-black, so it survives the index-0
                // transparency test instead of becoming a hole. Sprites only: why is
                // at sprite_opaque_black; walls and flats keep their index 0.
                if (texel == 0)
                    texel = (byte)sprite_opaque_black();
                if (y >= 0 && y < h)
                    dst[(oy + y) * dstw + (ox + col)] = texel;
            }
            pos += column->length + 4;
            if (!PatchColumnFits(pos, sprlen))
                break;
            column = (const column_t*)((const byte*)patch + pos);
        }
    }
}

// Copy one tile's palette indices into the atlas at (ox,oy). DOOM-0273: also
// marks a wall's covered texels and records a wall's or flat's name.
static void blit_tile(rb_atlas_t* atlas, int id, int ox, int oy, int w, int h)
{
    unsigned char* dst  = atlas->pixels;
    const int      dstw = atlas->atlasw;
    int col, row;
    if (id < numtextures)
    {
        // Composite the wall texture's patches with their real posts: opaque
        // textures fill the slot, masked ones (grates/fences) leave gaps at the
        // pre-zeroed index 0 so the shader's alpha test reads them transparent.
        R_RenderTextureToAtlas(id, dst, atlas->covered, dstw, ox, oy, w, h,
                               atlas->names[id]);
    }
    else if (id < numtextures + numflats)
    {
        // DOOM-0228: a flat is read as a fixed 64x64 block. Every stock flat is
        // exactly that, but a crafted WAD can ship a shorter one and the read
        // would run off the end. Leave the tile at its pre-zeroed value, which
        // the shader shows as transparent, rather than reading past the lump.
        const int   flatnum = firstflat + (id - numtextures);
        const byte* flat    = W_CacheLumpNum(flatnum, PU_CACHE);

        memcpy(atlas->names[id], lumpinfo[flatnum].name, 8);
        atlas->names[id][8] = 0;

        if (!FlatFits(W_LumpLength(flatnum), w, h))
            return;

        for (row = 0; row < h; row++)
            for (col = 0; col < w; col++)
                dst[(oy + row) * dstw + (ox + col)] = flat[row * 64 + col];
    }
    else
        blit_sprite_patch(atlas, id, ox, oy, w, h);
}

const unsigned char* RB_PlayPal(void)
{
    // Palette 0 of the WAD-global PLAYPAL lump (256 RGB triples). Cached, so the
    // back-end can read it at init -- before any level -- for the overlay LUT.
    return (const unsigned char*)W_CacheLumpName("PLAYPAL", PU_CACHE);
}

rb_atlas_t* RB_BuildAtlas(void)
{
    int total = numtextures + numflats + numspritelumps;
    rb_atlas_t* atlas = malloc(sizeof(rb_atlas_t));
    int x = 0, y = 0, shelf = 0, id;

    if (!atlas)
        I_Error("RB_BuildAtlas: out of memory allocating atlas handle");

    atlas->numwall   = numtextures;
    atlas->numflat   = numflats;
    atlas->numsprite = numspritelumps;
    atlas->rects     = malloc((size_t)total * sizeof(rb_rect_t));
    if (!atlas->rects)
        I_Error("RB_BuildAtlas: out of memory allocating %d rects", total);

    // Pass 1: shelf-pack to assign each tile an origin and measure the height.
    // Packed in id order (not height-sorted) so the rect array stays indexable
    // by the shader's unified id; a level's texture set wastes only a little
    // atlas area this way, paid once per session.
    for (id = 0; id < total; id++)
    {
        int w, h;
        tile_size(id, &w, &h);
        if (x + w > ATLAS_WIDTH)        // next shelf
        {
            x = 0;
            y += shelf;
            shelf = 0;
        }
        // DOOM-0221: the blitters index the atlas as row * width in int, and
        // the rects below hold the row as a float. Both are exact only while
        // the atlas stays under the ceiling, so stop before this tile's rows
        // are counted rather than after the total has already wrapped.
        if (!AtlasRowsFit((long long)y + (h > shelf ? h : shelf)))
            I_Error("RB_BuildAtlas: the WAD's textures and sprites need more "
                    "than %d atlas rows (tile %d of %d)",
                    RB_ATLAS_MAX_ROWS, id, total);
        atlas->rects[id].ox = (float)x;
        atlas->rects[id].oy = (float)y;
        atlas->rects[id].w  = (float)w;
        atlas->rects[id].h  = (float)h;
        x += w;
        if (h > shelf) shelf = h;
    }

    atlas->atlasw = ATLAS_WIDTH;
    atlas->atlash = y + shelf;
    atlas->pixels  = calloc((size_t)atlas->atlasw * atlas->atlash, 1);
    atlas->covered = calloc((size_t)atlas->atlasw * atlas->atlash, 1);
    atlas->names   = calloc((size_t)(numtextures + numflats), sizeof(*atlas->names));
    if (!atlas->pixels || !atlas->covered || !atlas->names)
        I_Error("RB_BuildAtlas: out of memory for a %dx%d atlas",
                atlas->atlasw, atlas->atlash);

    // Pass 2: blit every tile's palette indices into the packed slot.
    for (id = 0; id < total; id++)
        blit_tile(atlas, id,
                  (int)atlas->rects[id].ox, (int)atlas->rects[id].oy,
                  (int)atlas->rects[id].w, (int)atlas->rects[id].h);

    memcpy(atlas->playpal, W_CacheLumpName("PLAYPAL", PU_CACHE), sizeof(atlas->playpal));
    return atlas;
}

// DOOM-0509: this level's sky tint, from its sky texture drawn as the atlas draws it.
static void level_sky_tint(float out[3])
{
    char  name[9];
    byte* pix;
    int   w, h;

    tile_size(skytexture, &w, &h);
    pix = calloc((size_t)w * h, 2);         // the texels, then their covered flags
    if (!pix)
        I_Error("RB_BuildLevelMesh: out of memory for a %dx%d sky", w, h);
    R_RenderTextureToAtlas(skytexture, pix, pix + (size_t)w * h, w, 0, 0, w, h, name);
    RB_SkyTint(pix, w, h, W_CacheLumpName("PLAYPAL", PU_CACHE), out);
    free(pix);
}

int RB_MaterialCount(void)
{
    // Same set RB_BuildAtlas packs, in the same id order (walls, flats, sprites).
    return numtextures + numflats + numspritelumps;
}

int RB_SurfaceMapCount(void)
{
    return numtextures + numflats;
}

void RB_FreeAtlas(rb_atlas_t* atlas)
{
    if (!atlas)
        return;
    free(atlas->pixels);
    free(atlas->covered);
    free(atlas->names);
    free(atlas->rects);
    free(atlas);
}

//
// DOOM-0008 sprites. Each visible thing becomes one camera-facing billboard
// quad: a cylindrical billboard whose horizontal axis follows the camera's
// right vector and whose vertical axis is world +z (sprites stand upright). The
// quad is sized in map units from the sprite patch, positioned at the thing's
// feet via spritetopoffset, and the 8-way rotation / horizontal flip are chosen
// exactly as R_ProjectSprite does. Transparency is the shader's job (it drops
// palette index 0), so no per-sprite sorting is needed — the depth buffer plus
// alpha-test resolves occlusion. Rebuilt every frame because things move.
//

// Sprite-lump pixel sizes, cached on first use and clamped as the atlas is. r_data.c's
// spritewidth holds the header's raw width, which a crafted WAD can make wider than the
// atlas tile, so the quad reads its width here too (DOOM-0760). Offsets stay r_data.c's.
static short* sprite_w = NULL;
static short* sprite_h = NULL;

static void ensure_sprite_sizes(void)
{
    int i;
    if (sprite_h)
        return;
    sprite_w = malloc((size_t)numspritelumps * sizeof(short));
    sprite_h = malloc((size_t)numspritelumps * sizeof(short));
    if (!sprite_w || !sprite_h)
        I_Error("RB_BuildSprites: out of memory for %d sprite sizes",
                numspritelumps);
    for (i = 0; i < numspritelumps; i++)
    {
        int w, h;
        // DOOM-0221: a lump shorter than a patch header has no height to read.
        if (!PatchHasHeader(W_LumpLength(firstspritelump + i)))
        {
            sprite_w[i] = sprite_h[i] = 0;
            continue;
        }
        // The atlas tile's own size, clamped as tile_size clamps it, so the quad
        // and the art it samples are the same size.
        tile_size(numtextures + numflats + i, &w, &h);
        // The width is the header's, cut to the tile: a lump r_data.c refused keeps its 0.
        sprite_w[i] = (short)((spritewidth[i] >> FRACBITS) < w ? (spritewidth[i] >> FRACBITS) : w);
        sprite_h[i] = (short)h;
    }
}

// DOOM-0112: glowing collectibles that should emit coloured light even though their
// frames aren't FF_FULLBRIGHT — the blue/green bonus potions, the powerup spheres,
// the coloured keys/skulls, and the health pickups. Plain ammo is deliberately
// absent (it stays a dark billboard). Their emission colour comes from the sprite's
// own bright texels (the per-material Le), so a blue potion glows blue.
static boolean sprite_glows(spritenum_t s)
{
    switch (s)
    {
        case SPR_BON1: case SPR_BON2:                         // health / armor bonus
        case SPR_SOUL: case SPR_MEGA: case SPR_PINV:          // soul / mega / invuln
        case SPR_PINS: case SPR_PSTR:                         // blur sphere / berserk
        case SPR_BKEY: case SPR_RKEY: case SPR_YKEY:          // keycards
        case SPR_BSKU: case SPR_RSKU: case SPR_YSKU:          // skull keys
        case SPR_STIM: case SPR_MEDI:                         // stimpack / medikit
        // DOOM-0642: not collectibles. A candle flame is too few texels for the
        // emitter gate, so these two take the same faint path or cast no light.
        case SPR_CAND: case SPR_CBRA:                         // candle / candelabra
            return true;
        default:
            return false;
    }
}

// DOOM-0157: sprite_glows() is keyed by spritenum, but the emissive back-end derives
// per-material Le keyed by ATLAS LUMP (one tile per sprite-lump). This maps each
// sprite lump back to "belongs to a glowing collectible", so ComputeMaterialEmissive
// can grant those lumps a guaranteed faint Le — their glowing bit (skull eyes, armour
// gleam) is only a few texels, below the room-lighting emitter gate, so without this
// they derive Le=0 and stay dark even in an unlit room. Built once, cached.
static boolean* sprite_lump_glow;

static void ensure_sprite_glow_map(void)
{
    int sp, fr, rot, l;
    if (sprite_lump_glow || numspritelumps <= 0)
        return;
    sprite_lump_glow = calloc((size_t)numspritelumps, sizeof(boolean));
    if (!sprite_lump_glow)
        I_Error("ensure_sprite_glow_map: out of memory for %d sprite lumps",
                numspritelumps);
    for (sp = 0; sp < numsprites; sp++)
    {
        if (!sprite_glows((spritenum_t)sp))
            continue;
        for (fr = 0; fr < sprites[sp].numframes; fr++)
        {
            spriteframe_t* f = &sprites[sp].spriteframes[fr];
            for (rot = 0; rot < 8; rot++)
            {
                l = f->lump[rot];               // -1 for an unused rotation slot
                if (l >= 0 && l < numspritelumps)
                    sprite_lump_glow[l] = true;
            }
        }
    }
}

// True when sprite-atlas lump `lump` (0-based, as carried on a billboard vertex's
// texnum) belongs to a glowing collectible. The C++ Vulkan back-end calls this across
// the seam, so it returns int (r_mesh.h stays DOOM-type-free).
int RB_SpriteLumpGlows(int lump)
{
    ensure_sprite_glow_map();
    if (!sprite_lump_glow || lump < 0 || lump >= numspritelumps)
        return 0;
    return sprite_lump_glow[lump] ? 1 : 0;
}

// DOOM-0307: which WALL textures are light sources.
//
// The emissive back-end derives Le from texels alone, and texels cannot answer this.
// DOOM's palette ramps nearly all top out at 255 in some channel, and the gate rates
// brightness by VALUE (max channel), so the palest cement highlight scores exactly as
// pure fire does. FIREWALL and AASHITTY clear the gate on the SAME two palette entries
// (#176, #175); SW1CMT clears it on the cement wall BEHIND the switch, which is why its
// Le (12.86) sat beside CEMENT1's (15.32). Measured across both IWADs 2026-08-03: no
// texel statistic separates the two classes — peak fraction, saturation, hue, tile and
// peak luminance, global contrast, local ring contrast, blob count and blob size all
// have the light/not-light ranges fully overlapping, and the best two-feature threshold
// rule still rejects FIREWALL. So the question is answered by NAME, judged from the art.
//
// This list REPLACES the peak gate for walls rather than narrowing it. The gate's job
// was to guess this and it guessed wrong in both directions: 82 of doom2's 428 walls
// emitted (nine CEMENTs, every ZZWOLF, the skin walls), while DOOM's own light panels —
// LITE3, LITE5, LITEBLU*, COMPSTA* — peak at only ~0.53 linear, never cleared it, and
// were dark. On the list, a tile emits whatever its bright texels come to; off it, a
// tile is not a light however bright its art. Flats and sprites are untouched (liquids
// are forced by name in ForceLiquidEmissive, sprites have RB_SpriteLumpGlows).
//
// Names absent from the loaded IWAD are skipped, so one table serves DOOM and DOOM II.
// wall_light_cast, wall_dim_light and wall_glow_whole below tune walls on this list.
static char wall_light_tex[][9] = {
    // Fire, lava and hell glow
    "FIREWALL", "FIREWALA", "FIREWALB", "FIREBLU1", "FIREBLU2",
    "FIRELAVA", "FIRELAV2", "FIRELAV3", "FIREMAG1", "FIREMAG2", "FIREMAG3",
    "ROCKRED1", "ROCKRED2", "ROCKRED3", "CRACKLE2", "CRACKLE4", "REDWALL1",
    "DBRAIN1",  "DBRAIN2",  "DBRAIN3",  "DBRAIN4",
    // Light panels and wall fixtures
    "LITE3",    "LITE5",    "LITEBLU1", "LITEBLU2", "LITEBLU3", "LITEBLU4",
    "LITERED",  "LITESTON", "TEKLITE",  "TEKLITE2", "BRICKLIT",
    "LITE2",    "LITE4",    "LITE96",   "LITEMET",  "EXITSIGN",   // DOOM-0642 B2
    // Ordinary walls carrying a lit strip or slot (METAL6/7 are the same strip at
    // the top and at the bottom — hence their identical texel counts)
    "METAL6",   "METAL7",   "BIGBRIK3", "BRONZE4",  "TEKGREN5", "SPCDOOR1",
    "SPCDOOR2", "TEKBRON2", "BSTONE3",  "SILVER2",  "EXITDOOR",
    // Computer screens and readouts
    "COMPSTA1", "COMPSTA2", "COMPUTE1", "COMPUTE2", "COMPUTE3", "PLANET1",
    "TEKWALL1", "TEKWALL2", "TEKWALL3", "TEKWALL4", "TEKWALL5", "TEKWALL6",
    "COMPTALL", "COMPWERD", "COMP2",    "SILVER3",                // DOOM-0642 B2
    // Switches whose face carries a LIT indicator (DOOM-0082). The SW1/SW2 skull and
    // gargoyle switches are bronze relief, not lit, and are deliberately absent.
    "SW2COMP",  "SW2EXIT",  "SW2GRAY",  "SW2STON6",
    "SW1COMP",  "SW1COMM",  "SW2COMM",  "SW1BRCOM", "SW2BRCOM",   // DOOM-0642 B2
    // The lit strips beside a key door, and their skull-key forms (DOOM-0646)
    "DOORBLU",  "DOORRED",  "DOORYEL",  "DOORBLU2", "DOORRED2", "DOORYEL2",
};

static byte* wall_tex_light;   // per-texture "is a light source" flag. Built once, cached.

static void ensure_wall_light_map(void)
{
    int i, t;
    if (wall_tex_light || numtextures <= 0)
        return;
    wall_tex_light = calloc((size_t)numtextures, sizeof(byte));
    if (!wall_tex_light)
        I_Error("ensure_wall_light_map: out of memory for %d wall textures",
                numtextures);
    for (i = 0; i < (int)(sizeof(wall_light_tex) / sizeof(wall_light_tex[0])); i++)
    {
        t = R_CheckTextureNumForName(wall_light_tex[i]);
        if (t >= 0 && t < numtextures)
            wall_tex_light[t] = 1;
    }
}

// DOOM-0511: how much light a listed wall CASTS, as a multiple of what its texels
// derive. Only the cast light moves: the visible glow of a bright light is its own
// texture at shownEmission's cap, whatever its Le. A name not here casts 1x. Only lights
// cast, so a name here must also be in wall_light_tex.
// REDWALL1: the user's references keep the room dark round a bright red cross; at 1x
// its E2M1 corridor walls measured three times the reference's brightness.
// Key-door strips (DOOM-0646): the yellow strip's texels are far brighter than the blue
// and red ones, and at 1x a yellow door lit its wall where a blue or red one barely
// did. Blue and red also read far dimmer to the eye than yellow at the same strength,
// so they are set above it: at 4x a blue strip moved 0.1% of a traced frame's pixels.
static struct { char name[9]; float cast; } wall_light_cast[] = {
    { "REDWALL1", 0.15f },
    { "DOORBLU",  12.0f }, { "DOORRED",  8.0f },
    { "DOORBLU2", 3.0f },  { "DOORRED2", 40.0f },
};

// DOOM-0646: listed walls whose brightest texels sit under the derivation's bright test,
// so they are read at its lower one (emissive_derive.h kDimLightBrightValue). A name here
// must also be in wall_light_tex.
static char wall_dim_light[][9] = { "DOORBLU", "DOORRED" };

int RB_WallTexDimLight(int texnum)
{
    int i;
    for (i = 0; i < (int)(sizeof(wall_dim_light) / sizeof(wall_dim_light[0])); i++)
        if (R_CheckTextureNumForName(wall_dim_light[i]) == texnum)
            return 1;
    return 0;
}

// DOOM-0659: listed walls that are glowing material through and through, so every
// texel shows the glow in its own colour. The bright-texel mask suits a lamp on a dark
// stand; on REDWALL1 it left the darker red of each block black beside its bright spots.
// A name here must also be in wall_light_tex.
static char wall_glow_whole[][9] = { "REDWALL1" };

int RB_WallTexGlowsWhole(int texnum)
{
    int i;
    for (i = 0; i < (int)(sizeof(wall_glow_whole) / sizeof(wall_glow_whole[0])); i++)
        if (R_CheckTextureNumForName(wall_glow_whole[i]) == texnum)
            return 1;
    return 0;
}

float RB_WallTexCastScale(int texnum)
{
    int i;
    for (i = 0; i < (int)(sizeof(wall_light_cast) / sizeof(wall_light_cast[0])); i++)
        if (R_CheckTextureNumForName(wall_light_cast[i].name) == texnum)
            return wall_light_cast[i].cast;
    return 1.0f;
}

// True when wall texture `texnum` (a unified atlas id below numwall) is a light
// source. The C++ Vulkan back-end calls this across the seam, so it returns int
// (r_mesh.h stays DOOM-type-free), mirroring RB_SpriteLumpGlows.
int RB_WallTexEmits(int texnum)
{
    ensure_wall_light_map();
    if (!wall_tex_light || texnum < 0 || texnum >= numtextures)
        return 0;
    return wall_tex_light[texnum] ? 1 : 0;
}

// The light of the sector a thing stands in, 0..1.
static float sector_light(const mobj_t* thing)
{
    return RB_LevelLight(thing->subsector->sector->lightlevel);
}

// A thing's shade: its sector's light, or full on a fullbright frame.
static float thing_light(const mobj_t* thing)
{
    return (thing->frame & FF_FULLBRIGHT) ? 1.0f : sector_light(thing);
}

// A sprite lump's size and offsets in texels, and its UVs: inset half a texel so nearest
// sampling stays inside the rect, and swapped left-right for a flipped frame. Shared by the
// world billboards (sprite_quad) and the weapon (RB_BuildPSprites).
typedef struct { float w, h, loff, toff, u0, u1, v0, v1; } sprite_patch_t;

static sprite_patch_t sprite_patch(int lump, boolean flip)
{
    sprite_patch_t p;
    p.w    = (float)sprite_w[lump];
    p.h    = (float)sprite_h[lump];
    p.loff = spriteoffset[lump]    / (float)FRACUNIT;
    p.toff = spritetopoffset[lump] / (float)FRACUNIT;
    p.u0 = 0.5f;  p.u1 = p.w - 0.5f;
    p.v0 = 0.5f;  p.v1 = p.h - 0.5f;
    if (flip) { float t = p.u0; p.u0 = p.u1; p.u1 = t; }
    return p;
}

// A quad's six vertices, from its corners in order round it: triangles (a, b, c) and
// (a, c, d), as push_quad splits a mesh quad. Billboards, the weapon and blob shadows.
static void quad_verts(rb_vertex_t* out, rb_vertex_t a, rb_vertex_t b, rb_vertex_t c,
                       rb_vertex_t d)
{
    out[0] = a; out[1] = b; out[2] = c;
    out[3] = a; out[4] = c; out[5] = d;
}

// The frame a Thing or a weapon shows, or NULL for a sprite or frame number the WAD does not
// have. `frame` may carry FF_FULLBRIGHT. The caller picks the rotation (a weapon has none)
// and must refuse a lump of -1, which is a rotation the WAD left out.
static const spriteframe_t* sprite_frame(int sprite, int frame)
{
    if ((unsigned)sprite >= (unsigned)numsprites
        || (frame & FF_FRAMEMASK) >= sprites[sprite].numframes)
        return NULL;
    return &sprites[sprite].spriteframes[frame & FF_FRAMEMASK];
}

// One thing's billboard: the six vertices (two triangles) facing the eye, written
// to q. False when the thing gets none: the player's own body, a bad sprite or frame
// number, an unassigned rotation.
static boolean sprite_quad(const rb_view_t* view, mobj_t* thing, rb_vertex_t q[6])
{
    // Camera right vector in world space, matching Mat4LookAt with up = +z:
    // right = normalize(fwd x up) = (sin a, -cos a, 0). Billboard up is +z, and
    // the normal faces the camera (placeholder shading only).
    float   a    = view->angle;
    float   rx   =  sinf(a), ry = -cosf(a);    // screen-right in world
    float   nx   = -cosf(a), ny = -sinf(a);    // billboard normal (toward eye)
    const spriteframe_t* sprframe;
    int            lump;
    int            sflags;
    boolean        flip;
    sprite_patch_t pt;
    float          cx, cy, topz, botz, ld, rd, light;

    if (thing == players[consoleplayer].mo)
        return false;                   // our own body, first person
    sprframe = sprite_frame(thing->sprite, thing->frame);
    if (!sprframe)
        return false;

    if (sprframe->rotate)
    {
        // DOOM-0073: derive the view->thing angle from float deltas. The old
        // (fixed_t)(view->x*FRACUNIT) overflowed int32 at the +/-32768 map
        // edge, giving a wrong sprite rotation for that frame. angle_t is a
        // 32-bit BAM (2^32 == 360deg); map atan2's [-pi,pi] onto it via an
        // int64 cast (negative wraps to the correct unsigned angle).
        float    dx  = thing->x / (float)FRACUNIT - view->x;
        float    dy  = thing->y / (float)FRACUNIT - view->y;
        angle_t  ang = (angle_t)(long long)
            (atan2f(dy, dx) * (4294967296.0 / (2.0 * 3.14159265358979)));
        unsigned rot = (ang - thing->angle + (unsigned)(ANG45/2)*9) >> 29;
        lump = sprframe->lump[rot];
        flip = (boolean)sprframe->flip[rot];
    }
    else
    {
        lump = sprframe->lump[0];
        flip = (boolean)sprframe->flip[0];
    }
    // DOOM-0073: an unassigned rotation is lump == -1 (R_InstallSpriteLump
    // validates at load, so this is unreachable with stock WADs); guard it
    // rather than index spritewidth[]/the atlas with a negative lump.
    if (lump < 0)
        return false;

    pt   = sprite_patch(lump, flip);
    cx   = thing->x / (float)FRACUNIT;
    cy   = thing->y / (float)FRACUNIT;
    topz = thing->z / (float)FRACUNIT + pt.toff;
    botz = topz - pt.h;
    ld   = -pt.loff;                    // left edge along right vector
    rd   = -pt.loff + pt.w;             // right edge

    light = thing_light(thing);

    // DOOM-0084: a fullbright frame marks an actual light object (lamp,
    // torch, candle, burning barrel, projectile) — NOT ammo/pickups. Only
    // these self-glow + cast NEE light in the path tracer; everything else
    // is just a depth-occluding billboard (DOOM-0100). DOOM-0112 also lights
    // the glowing collectibles (bonus potions, spheres, keys, health) which
    // aren't FF_FULLBRIGHT but should still emit their colour.
    sflags = RB_SpriteFlags(thing->flags,
                            (thing->frame & FF_FULLBRIGHT) || sprite_glows(thing->sprite),
                            MF_SPECIAL, MF_SHADOW);

    // Corners: left-top, right-top, right-bottom, left-bottom.
    quad_verts(q,
               mkv(cx + rx*ld, cy + ry*ld, topz, nx, ny, 0.0f, pt.u0, pt.v0, lump, sflags, light),
               mkv(cx + rx*rd, cy + ry*rd, topz, nx, ny, 0.0f, pt.u1, pt.v0, lump, sflags, light),
               mkv(cx + rx*rd, cy + ry*rd, botz, nx, ny, 0.0f, pt.u1, pt.v1, lump, sflags, light),
               mkv(cx + rx*ld, cy + ry*ld, botz, nx, ny, 0.0f, pt.u0, pt.v1, lump, sflags, light));
    return true;
}

// DOOM-0539: the Blender models standing in for pickup and decoration sprites (DOOM-0620), by
// sprite number. A sprite with none stays a billboard. One with several (DOOM-0641) shows
// each Thing one of them, so barrels standing together differ.
#define RB_MODEL_VARIANTS 4
static rb_model_t    sprite_model[NUMSPRITES][RB_MODEL_VARIANTS];
static unsigned char sprite_model_count[NUMSPRITES];  // how many of a sprite's entries are filled

int RB_AddSpriteModel(int sprite, rb_model_t* model)
{
    if (sprite < 0 || sprite >= NUMSPRITES || sprite_model_count[sprite] == RB_MODEL_VARIANTS)
    {
        RB_ModelFree(model);
        return 0;
    }
    sprite_model[sprite][sprite_model_count[sprite]++] = *model;
    model->floats = NULL;
    model->numVerts = model->numLights = 0;
    return 1;
}

void RB_ClearSpriteModels(void)
{
    int i, k;
    for (i = 0; i < NUMSPRITES; i++)
    {
        for (k = 0; k < sprite_model_count[i]; k++)
            RB_ModelFree(&sprite_model[i][k]);
        sprite_model_count[i] = 0;
    }
}

int RB_SpriteFirstLump(const char* name, int* sprite)
{
    int i;
    for (i = 0; i < NUMSPRITES; i++)
    {
        if (!strcmp(sprnames[i], name))
        {
            if (i >= numsprites || sprites[i].numframes <= 0)
                return -1;
            *sprite = i;
            return sprites[i].spriteframes[0].lump[0];
        }
    }
    return -1;
}

// DOOM-0626: the item each monster drops when it dies, as P_KillMobj (p_inter.c) spawns it.
// tests/model_drops_test.cpp keeps this table in step with that switch.
static const struct { mobjtype_t monster, item; } model_drops[] = {
    { MT_WOLFSS,    MT_CLIP },
    { MT_POSSESSED, MT_CLIP },
    { MT_SHOTGUY,   MT_SHOTGUN },
    { MT_CHAINGUY,  MT_CHAINGUN },
};

static unsigned char level_sprite[NUMSPRITES];   // set by RB_MarkLevelSprites

static void mark_spawn_sprite(mobjtype_t type)
{
    const int s = (int)states[mobjinfo[type].spawnstate].sprite;
    if (s >= 0 && s < NUMSPRITES)
        level_sprite[s] = 1;
}

void RB_MarkLevelSprites(void)
{
    int     s;
    size_t  k;
    mobj_t* thing;

    memset(level_sprite, 0, sizeof level_sprite);
    for (s = 0; s < numsectors; s++)
        for (thing = sectors[s].thinglist; thing; thing = thing->snext)
        {
            if ((unsigned)thing->sprite < NUMSPRITES)
                level_sprite[thing->sprite] = 1;
            mark_spawn_sprite(thing->type);
            for (k = 0; k < sizeof model_drops / sizeof model_drops[0]; k++)
                if (thing->type == model_drops[k].monster)
                    mark_spawn_sprite(model_drops[k].item);
        }
}

int RB_LevelShowsSprite(int sprite)
{
    return sprite >= 0 && sprite < NUMSPRITES && level_sprite[sprite];
}

// A number a Thing keeps for life, from where the map placed it. A shot barrel slides, and
// its model must neither turn nor change paint as it goes. A Thing the map did not place, a
// monster's drop, has no spawn point (type 0) and never moves, so where it lies serves.
static unsigned thing_hash(const mobj_t* thing)
{
    const int      placed = thing->spawnpoint.type != 0;
    const unsigned x = placed ? (unsigned)thing->spawnpoint.x << FRACBITS : (unsigned)thing->x;
    const unsigned y = placed ? (unsigned)thing->spawnpoint.y << FRACBITS : (unsigned)thing->y;
    return x * 2654435761u ^ y * 40503u;
}

// A Thing has a model when its current sprite has one, so a barrel's model gives way to the
// explosion's sprite (BEXP) when it is shot (DOOM-0620).
// With several models, which one is fixed by thing_hash, as its turn is.
static const rb_model_t* thing_model(const mobj_t* thing)
{
    unsigned n, g;
    if (rendermode != RB_RT3D
        || (unsigned)thing->sprite >= NUMSPRITES || !sprite_model_count[thing->sprite])
        return NULL;
    n = sprite_model_count[thing->sprite];
    // Mixed again (MurmurHash3's last steps): maps place Things on a grid, and thing_hash alone
    // gave grid neighbours the same model half the time, measured over both IWADs' barrels.
    g = thing_hash(thing) >> 16;
    g *= 0x85ebca6bu;  g ^= g >> 13;
    g *= 0xc2b2ae35u;  g ^= g >> 16;
    return &sprite_model[thing->sprite][g % n];
}

// Where a model stands: at the thing, turned by an angle its map position fixes, so a row of
// pickups does not face one way and none turns as it is passed.
typedef struct { float tx, ty, tz, cosA, sinA, light; int lump; } model_place_t;

static model_place_t model_place(const mobj_t* thing)
{
    model_place_t  p;
    const float    a = (thing_hash(thing) >> 16) / 65536.0f * 2.0f * (float)M_PI;
    p.lump  = sprites[thing->sprite].spriteframes[0].lump[0];
    p.light = sector_light(thing);   // a lamp's model is shaded; its glow is its _emis map
    p.cosA  = cosf(a);
    p.sinA  = sinf(a);
    p.tx    = thing->x / (float)FRACUNIT;
    p.ty    = thing->y / (float)FRACUNIT;
    p.tz    = thing->z / (float)FRACUNIT;
    return p;
}

// A model's triangles. Each UV is scaled by the first lump's size because the shaders divide
// by that material's size. extraFlags joins the flags as each vertex is stored, because out
// may be mapped GPU memory, which is slow to read back.
static void model_verts(const mobj_t* thing, const rb_model_t* m, rb_vertex_t* out,
                        int extraFlags)
{
    const model_place_t p = model_place(thing);
    const float         w = (float)sprite_w[p.lump];
    const float         h = (float)sprite_h[p.lump];
    const float         c = p.cosA, s = p.sinA;
    uint32_t            i;

    for (i = 0; i < m->numVerts; i++)
    {
        const float* v = RB_ModelVert(m, i);
        out[i] = mkv(p.tx + c*v[0] - s*v[1], p.ty + s*v[0] + c*v[1], p.tz + v[2],
                     c*v[3] - s*v[4], s*v[3] + c*v[4], v[5],
                     v[6] * w, v[7] * h, p.lump, RB_MESH_SPRITE | RB_MESH_MODEL | extraFlags,
                     p.light);
    }
}

// One small triangle per light, 3 vertices each. Only its position and area count: sprite
// emitters are omni. Written whether the model or its billboard draws (§4.5, INV-8).
static void model_lights(const mobj_t* thing, const rb_model_t* m, rb_vertex_t* out)
{
    const model_place_t p = model_place(thing);
    const float         c = p.cosA, s = p.sinA;
    uint32_t            i;

    for (i = 0; i < m->numLights; i++)
    {
        static const float corner[3][2] = { { -1.0f, -0.58f }, { 1.0f, -0.58f }, { 0.0f, 1.15f } };
        const float* l = RB_ModelLight(m, i);
        int          k;
        for (k = 0; k < 3; k++)
        {
            rb_vertex_t* o = &out[i * 3 + k];
            *o = mkv(p.tx + c*l[0] - s*l[1] + corner[k][0], p.ty + s*l[0] + c*l[1] + corner[k][1],
                     p.tz + l[2], l[3], l[4], l[5], 0.0f, 0.0f, p.lump,
                     RB_MESH_EMISSIVE | RB_MESH_MODEL, p.light);
            o->vtexoff = l[6];
        }
    }
}

// DOOM-0539 §4.5: a model draws only nearer than this, in squared map units. Set by
// RB_BuildSprites each call from the triangle budget and the distance cap.
#define RB_MODEL_TRI_BUDGET 12000
#define RB_MODEL_MAX_DIST   1024.0f
#define RB_MODEL_FADE_DIST  160.0f      // DOOM-0631: the model fades to its sprite over this
static float model_cut_d2;

static float thing_d2(const rb_view_t* view, const mobj_t* thing)
{
    const float dx = thing->x / (float)FRACUNIT - view->x;
    const float dy = thing->y / (float)FRACUNIT - view->y;
    return dx*dx + dy*dy;
}

// Sets model_cut_d2: the models nearest the eye that fit RB_MODEL_TRI_BUDGET, none past
// RB_MODEL_MAX_DIST.
static void set_model_cutoff(const rb_view_t* view)
{
    static rb_model_cand_t* cand;               // grows to the busiest frame, kept
    static int              candCap;
    const float             maxD2 = RB_MODEL_MAX_DIST * RB_MODEL_MAX_DIST;
    mobj_t*                 thing;
    int                     s, count = 0;

    for (s = 0; s < numsectors; s++)
    {
        for (thing = sectors[s].thinglist; thing; thing = thing->snext)
        {
            const rb_model_t* m  = thing_model(thing);
            const float       d2 = m ? thing_d2(view, thing) : maxD2;
            if (d2 >= maxD2)
                continue;
            if (count == candCap)
            {
                int              grow = candCap ? candCap * 2 : 256;
                rb_model_cand_t* p    = realloc(cand, (size_t)grow * sizeof *cand);
                if (!p)
                    I_Error("RB_BuildSprites: out of memory for %d model candidates", grow);
                cand    = p;
                candCap = grow;
            }
            cand[count].d2    = d2;
            cand[count].order = count;
            cand[count].tris  = (int)(m->numVerts / 3u);
            count++;
        }
    }
    model_cut_d2 = RB_ModelCutoff(cand, count, RB_MODEL_TRI_BUDGET, maxD2);
}

// Writes a thing's vertices to out and returns how many: 0 when it gets none, -1 when they
// do not fit in room. A Thing with a model draws it when nearer than model_cut_d2 and it
// fits; otherwise its billboard, flagged RB_MESH_HASMODEL. Over the last stretch before
// the cutoff it draws both, each carrying its share of the pixels (DOOM-0631,
// RB_ModelFadeLevel). Its lights come either way, once.
static int thing_verts_untagged(const rb_view_t* view, mobj_t* thing, int models,
                                rb_vertex_t* out, int room)
{
    rb_vertex_t       q[6];
    const rb_model_t* m      = models ? thing_model(thing) : NULL;
    const int         lights = m ? (int)(m->numLights * 3u) : 0;
    const int         fade   = m ? RB_ModelFadeLevel(thing_d2(view, thing), model_cut_d2,
                                                     RB_MODEL_FADE_DIST) : 0;
    int               quad, k;

    quad = fade < 16 && sprite_quad(view, thing, q) ? 6 : 0;
    // The model alone: nearer than the fade band, or in it with no sprite to share with.
    if (fade > 0 && !quad && (int)m->numVerts + lights <= room)
    {
        model_verts(thing, m, out, 0);
        model_lights(thing, m, out + m->numVerts);
        return (int)m->numVerts + lights;
    }
    if (fade == 16)
        quad = sprite_quad(view, thing, q) ? 6 : 0;     // the model did not fit
    if (quad + lights == 0)
        return 0;
    if (room < quad + lights)
        return -1;
    if (m)
        for (k = 0; k < quad; k++)
            q[k].flags |= RB_MESH_HASMODEL;
    if (fade > 0 && fade < 16 && quad && (int)m->numVerts + quad + lights <= room)
    {
        // DOOM-0631: in the fade band both draw, and the dither shares the pixels.
        model_verts(thing, m, out, fade << RB_MESH_FADE_SHIFT);
        for (k = 0; k < quad; k++)
            q[k].flags |= (fade << RB_MESH_FADE_SHIFT) | RB_MESH_FADE_INV;
        out += m->numVerts;
        quad += (int)m->numVerts;
        memcpy(out, q, 6 * sizeof q[0]);
        model_lights(thing, m, out + 6);
        return quad + lights;
    }
    memcpy(out, q, (size_t)quad * sizeof q[0]);
    if (m)
        model_lights(thing, m, out + quad);
    return quad + lights;
}

_Static_assert (offsetof(rb_vertex_t, vsector) == 11 * sizeof(float),
                "pathtrace.comp reads a sprite vertex's subsector as float 11");
_Static_assert (sizeof(rb_vertex_t) == 18 * sizeof(float),
                "pathtrace.comp steps through vertices 18 floats at a time");

// One thing's vertices, each carrying the thing's subsector in vsector (DOOM-0642 B4),
// so a traced hit on it can take the bounce light as a wall does.
static int thing_verts(const rb_view_t* view, mobj_t* thing, int models,
                       rb_vertex_t* out, int room)
{
    const int n  = thing_verts_untagged(view, thing, models, out, room);
    const int ss = (int)(thing->subsector - subsectors);
    int       k;

    for (k = 0; k < n; k++)
        out[k].vsector = ss;
    if (n > 0 && (thing->flags & MF_SHADOW))
        rb_spritesSpectre = 1;
    return n;
}

// Every thing in the level, nearest the view first, in a buffer that grows to the busiest
// frame and is kept. Shared by the sprite and blob overflow paths (DOOM-0557).
static int nearest_things(const rb_view_t* view, rb_sprite_cand_t** out)
{
    static rb_sprite_cand_t* cand;
    static int               candCap;
    mobj_t*                  thing;
    int                      s, count = 0;

    for (s = 0; s < numsectors; s++)
    {
        for (thing = sectors[s].thinglist; thing; thing = thing->snext)
        {
            float dx = thing->x / (float)FRACUNIT - view->x;
            float dy = thing->y / (float)FRACUNIT - view->y;
            if (count == candCap)
            {
                int               grow = candCap ? candCap * 2 : 1024;
                rb_sprite_cand_t* p    = realloc(cand, (size_t)grow * sizeof *cand);
                if (!p)
                    I_Error("nearest_things: out of memory for %d thing candidates",
                            grow);
                cand    = p;
                candCap = grow;
            }
            cand[count].d2    = dx*dx + dy*dy;
            cand[count].order = count;
            cand[count].thing = thing;
            count++;
        }
    }
    RB_SortSpritesNearest(cand, count);
    *out = cand;
    return count;
}

// DOOM-0459: the overflow path. More things want a billboard than `out` holds, so
// take them nearest first and keep as many as fit; the walk order used to decide,
// which could drop a monster beside the player and draw one across the map. Only a
// frame that overflowed pays for the sort. *dropped counts the things left out.
static int build_nearest_sprites(const rb_view_t* view, rb_vertex_t* out, int maxverts,
                                 int models, int* dropped)
{
    rb_sprite_cand_t* cand;
    int               i, n = 0;
    const int         count = nearest_things(view, &cand);

    for (i = 0; i < count; i++)
    {
        int w = thing_verts(view, (mobj_t*)cand[i].thing, models, out + n, maxverts - n);
        if (w < 0)
            (*dropped)++;                       // buffer full: this thing is not drawn
        else
            n += w;
    }
    return n;
}

int rb_spritesFull;
int rb_spritesSpectre;

int RB_BuildSprites(const rb_view_t* view, rb_vertex_t* out, int maxverts, int models,
                    int* capWarned)
{
    mobj_t*     thing;
    int         s, n = 0, dropped = 0;
    boolean     full = false;

    rb_spritesFull = 0;
    rb_spritesSpectre = 0;
    if (numspritelumps <= 0)
        return 0;
    ensure_sprite_sizes();
    if (models)
        set_model_cutoff(view);

    // The ordinary frame: every thing fits, in walk order, and nothing is sorted.
    for (s = 0; s < numsectors && !full; s++)
    {
        for (thing = sectors[s].thinglist; thing && !full; thing = thing->snext)
        {
            int w = thing_verts(view, thing, models, out + n, maxverts - n);
            if (w < 0)
                full = true;
            else
                n += w;
        }
    }
    rb_spritesFull = full;
    if (full)
    {
        rb_spritesSpectre = 0;                  // the walk starts again from nothing
        n = build_nearest_sprites(view, out, maxverts, models, &dropped);
    }

    // DOOM-0411: things past the cap used to vanish with no word. Say so once, when the
    // cap is first hit, rather than every frame.
    if (dropped && !*capWarned)
        printf("RB_BuildSprites: %d thing(s) did not fit the %d-vertex sprite buffer this frame.\n",
               dropped, maxverts);
    *capWarned = dropped != 0;
    return n;
}

int RB_BuildBakeLights(rb_vertex_t* out, int maxverts)
{
    const unsigned goes = MF_SHOOTABLE | MF_SPECIAL | MF_MISSILE | MF_COUNTKILL;
    mobj_t*        thing;
    int            s, k, n = 0;

    if (numspritelumps <= 0)
        return 0;
    ensure_sprite_sizes();
    for (s = 0; s < numsectors; s++)
    {
        for (thing = sectors[s].thinglist; thing; thing = thing->snext)
        {
            const rb_model_t* m = thing_model(thing);
            rb_vertex_t       q[6];
            rb_view_t         view = { 0 };

            // Spawned in play (a puff, a drop) or able to leave: its bounce would outlive it.
            if (thing->spawnpoint.type == 0 || (thing->flags & goes))
                continue;
            if (m)
            {
                if (n + (int)(m->numLights * 3u) <= maxverts)
                    model_lights(thing, m, out + n);
                n += (int)(m->numLights * 3u);
                continue;
            }
            // Omni lights: the billboard's facing is irrelevant, so any view will do.
            view.x = thing->x / (float)FRACUNIT - 1.0f;
            view.y = thing->y / (float)FRACUNIT;
            if (!sprite_quad(&view, thing, q) || !(q[0].flags & RB_MESH_EMISSIVE))
                continue;
            if (n + 6 <= maxverts)
                for (k = 0; k < 6; k++)
                    out[n + k] = q[k];
            n += 6;
        }
    }
    return n;
}

// DOOM-0170 L2d — blob shadows. One horizontal quad on the floor beneath each solid
// or pickup Thing (monsters, barrels, keys/items), so things read as grounded even in
// a room with no dominant light (§4.5). The quad's four corners carry [-1,1] radial UV;
// blob.frag turns |uv| into a soft dark oval and fades it by the sector light. Skips the
// player's own body, projectiles/puffs (MF_MISSILE), and non-solid non-pickup decor
// (corpses, blood), which have no grounding to cue. Returns the vertices written (6, or
// 0 for a thing with no blob), or -1 when `room` cannot hold its quad.
static int blob_verts(const mobj_t* thing, rb_vertex_t* out, int room)
{
    float cx, cy, fz, rad, light;

    if (thing == players[consoleplayer].mo)
        return 0;                               // no shadow under the first-person body
    if (!(thing->flags & (MF_SOLID | MF_SPECIAL)))
        return 0;                               // corpses/blood/decals: nothing to ground
    if (thing->flags & MF_MISSILE)
        return 0;                               // projectiles/puffs don't sit on the floor
    if (thing->flags & MF_SHADOW)
        return 0;                               // DOOM-0508: the Spectre must not give itself away
    if (room < 6)
        return -1;

    cx    = thing->x / (float)FRACUNIT;
    cy    = thing->y / (float)FRACUNIT;
    fz    = thing->floorz / (float)FRACUNIT + 1.0f;   // 1 unit up: hug floor, no z-fight
    rad   = (thing->radius / (float)FRACUNIT) * 1.35f; // a touch wider than the hitbox
    light = sector_light(thing);

    // Horizontal quad (normal +z), UV = radial corner coords for blob.frag.
    {
        rb_vertex_t a = mkv(cx - rad, cy - rad, fz, 0.0f, 0.0f, 1.0f, -1.0f, -1.0f, 0, RB_MESH_BLOB, light);
        rb_vertex_t b = mkv(cx + rad, cy - rad, fz, 0.0f, 0.0f, 1.0f,  1.0f, -1.0f, 0, RB_MESH_BLOB, light);
        rb_vertex_t c = mkv(cx + rad, cy + rad, fz, 0.0f, 0.0f, 1.0f,  1.0f,  1.0f, 0, RB_MESH_BLOB, light);
        rb_vertex_t d = mkv(cx - rad, cy + rad, fz, 0.0f, 0.0f, 1.0f, -1.0f,  1.0f, 0, RB_MESH_BLOB, light);
        quad_verts(out, a, b, c, d);
    }
    return 6;
}

// The blobs, in walk order while they fit. When they do not, they are taken nearest the
// view first, as sprites are (DOOM-0459), so the shadow under a nearby monster is never
// the one left out (DOOM-0557).
int RB_BuildBlobs(const rb_view_t* view, rb_vertex_t* out, int maxverts)
{
    rb_sprite_cand_t* cand;
    mobj_t*           thing;
    int               s, i, count, n = 0;
    boolean           full = false;

    for (s = 0; s < numsectors && !full; s++)
    {
        for (thing = sectors[s].thinglist; thing && !full; thing = thing->snext)
        {
            int w = blob_verts(thing, out + n, maxverts - n);
            if (w < 0)
                full = true;
            else
                n += w;
        }
    }
    if (!full)
        return n;

    n = 0;
    count = nearest_things(view, &cand);
    for (i = 0; i < count; i++)
    {
        int w = blob_verts((const mobj_t*)cand[i].thing, out + n, maxverts - n);
        if (w < 0)
            break;                              // every blob is 6 vertices: none after this fits
        n += w;
    }
    return n;
}


// Player weapon / muzzle-flash overlay. The psprites live in DOOM's 320x200 HUD
// space; mirror R_DrawPSprite's placement (with pspritescale = 1, i.e. straight
// into 320x200) and map that rect to Vulkan NDC over the whole frame. z=0 plants
// the quad at the near plane so the depth test (LESS) always lets it sit on top
// of the world. Screen-space, so no camera/view is needed.
_Static_assert (RB_PSPRITE_MAX_VERTS == 6 * NUMPSPRITES,
                "RB_PSPRITE_MAX_VERTS is one quad per psprite");

int RB_BuildPSprites(rb_vertex_t* out, int maxverts, float aspect)
{
    player_t* player;
    float     baselight;   // the player's sector light, 0..1
    int       i, n = 0;
    int       fl = RB_MESH_SPRITE | RB_MESH_PSPRITE;
    // DOOM's weapon lives in 320x200, displayed 4:3. x is scaled by (4/3)/aspect
    // about screen centre so the gun keeps DOOM's 1.2 pixel aspect at any width
    // (y stays full-height): 1.0 at 4:3, 0.75 at 16:9.
    float     xscale = (4.0f / 3.0f) / aspect;
    // The weapon belongs to the active view window, not the whole frame. Map the
    // 200-tall HUD canvas onto the view's vertical span [viewwindowy,
    // viewwindowy+viewheight] (physical pixels) so the lower part -- the hand --
    // sits at the view bottom and clears the status bar when one is shown (screen
    // size <= 10), exactly as the classic renderer anchors the weapon to the
    // view. At full-screen (size 11) this is the identity y/100 - 1.
    float     halfH  = SCREENHEIGHT * 0.5f;
    float     vy0    = viewwindowy / halfH - 1.0f;             // view top, NDC
    float     vyscl  = (viewheight / 200.0f) / halfH;          // canvas px -> NDC

    if (numspritelumps <= 0)
        return 0;
    ensure_sprite_sizes();

    player = &players[consoleplayer];
    if (!player->mo)
        return 0;
    baselight = sector_light(player->mo);

    for (i = 0; i < NUMPSPRITES; i++)
    {
        pspdef_t*      psp = &player->psprites[i];
        const spriteframe_t* sprframe;
        int            lump;
        boolean        flip;
        sprite_patch_t pt;
        float          light;
        float          lx, rx, ty, by;          // rect in 320x200 HUD space
        float          nx0, nx1, ny0, ny1;      // same rect in NDC

        if (!psp->state)
            continue;
        sprframe = sprite_frame(psp->state->sprite, psp->state->frame);
        if (!sprframe)
            continue;
        lump = sprframe->lump[0];               // psprites are never rotated
        flip = (boolean)sprframe->flip[0];
        if (lump < 0)                           // like sprite_quad: a missing
            continue;                           // rotation lump is -1 (OOB guard)

        pt = sprite_patch(lump, flip);
        // psp->sx / psp->sy carry the weapon bob; offsets re-centre the patch.
        lx = psp->sx / (float)FRACUNIT - pt.loff;
        ty = psp->sy / (float)FRACUNIT - pt.toff;
        rx = lx + pt.w;
        by = ty + pt.h;

        // 320 wide, 200 tall -> NDC [-1,1]; Vulkan y points down (y=0 is top).
        // x is scaled about screen centre to undo the widescreen stretch.
        nx0 = (lx / 160.0f - 1.0f) * xscale;
        nx1 = (rx / 160.0f - 1.0f) * xscale;
        ny0 = vy0 + ty * vyscl;
        ny1 = vy0 + by * vyscl;

        light = (psp->state->frame & FF_FULLBRIGHT) ? 1.0f : baselight;

        if (n + 6 > maxverts)
            return n;

        // Normal toward +z keeps the placeholder Lambert term constant for the
        // weapon. Corners: left-top, right-top, right-bottom, left-bottom.
        quad_verts(out + n,
                   mkv(nx0, ny0, 0.0f, 0.0f, 0.0f, 1.0f, pt.u0, pt.v0, lump, fl, light),
                   mkv(nx1, ny0, 0.0f, 0.0f, 0.0f, 1.0f, pt.u1, pt.v0, lump, fl, light),
                   mkv(nx1, ny1, 0.0f, 0.0f, 0.0f, 1.0f, pt.u1, pt.v1, lump, fl, light),
                   mkv(nx0, ny1, 0.0f, 0.0f, 0.0f, 1.0f, pt.u0, pt.v1, lump, fl, light));
        n += 6;
    }
    return n;
}

int RB_BuildSky(const rb_view_t* view, rb_vertex_t* out, int maxverts)
{
    int     fl = RB_MESH_SKY;
    int     sky = view->skytexnum;
    float   l = 1.0f;   // unused: the sky fragment path is fullbright

    if (maxverts < 6)
        return 0;

    // One full-screen quad in Vulkan NDC (z=0). UVs are unused here: the vertex
    // shader derives the screen position from the NDC corner, and the fragment
    // shader turns that plus the view yaw into a sky-texture texel. Corners:
    // top-left, top-right, bottom-right, then top-left, bottom-right, bottom-left.
    out[0] = mkv(-1.0f, -1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, sky, fl, l);
    out[1] = mkv( 1.0f, -1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, sky, fl, l);
    out[2] = mkv( 1.0f,  1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, sky, fl, l);
    out[3] = mkv(-1.0f, -1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, sky, fl, l);
    out[4] = mkv( 1.0f,  1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, sky, fl, l);
    out[5] = mkv(-1.0f,  1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, sky, fl, l);
    return 6;
}
