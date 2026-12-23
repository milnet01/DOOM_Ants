// sw_drawers_test.cpp — DOOM-0762: the low-detail drawers write inside their span.
//
// Single-TU include of r_draw.c: the real R_DrawSpanLow and R_DrawColumnLow
// draw into a small frame with guard bytes around it.
//   1. R_DrawSpanLow writes exactly two pixels per span column, from 2*ds_x1
//      to 2*ds_x2+1, and leaves the globals ds_x1 and ds_x2 as it found them.
//      It took its count after doubling them, so it wrote 4(x2-x1)+2 bytes
//      where 2(x2-x1)+2 was right, running past the span's end.
//   2. The range checks of both low-detail drawers refuse a column whose
//      doubled pair would be at or past SCREENWIDTH: they tested the halved
//      coordinate against the full width.
#include "check_util.h"

#include <cstdio>
#include <cstring>
#include <stdexcept>

#include "../doomtype.h"
#include "../doomdef.h"
#include "../z_zone.h"
#include "../w_wad.h"

// r_draw.c is C, where a void* return converts to any pointer; C++ needs the
// conversion spelled out, so its two allocators hand back this instead.
struct any_ptr
{
    void* p;
    template <class T> operator T* () const { return static_cast<T*> (p); }
};
static any_ptr Z_Malloc_any (int size, int tag, void* ptr) { return { Z_Malloc (size, tag, ptr) }; }
static any_ptr W_CacheLumpName_any (const char* name, int tag) { return { W_CacheLumpName ((char*)name, tag) }; }
#define Z_Malloc Z_Malloc_any
#define W_CacheLumpName W_CacheLumpName_any

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wwrite-strings"
#pragma GCC diagnostic ignored "-Wsign-compare"
#include "../r_draw.c"
#pragma GCC diagnostic pop

#undef Z_Malloc
#undef W_CacheLumpName

// ---- Stubs for what r_draw.c links against ----
// I_Error is noreturn: it throws, so a test can see a range check fire.
struct range_error : std::runtime_error { using std::runtime_error::runtime_error; };
void I_Error (char* error, ...) { throw range_error (error); }
int		SCREENWIDTH = 0;
byte*		screens[5];
int		detailshift;
int		centery;
GameMode_t	gamemode;
lighttable_t*	colormaps;
// Not reached: the frame border and translation tables are never built here.
void* Z_Malloc (int, int, void*) { return nullptr; }
void* W_CacheLumpName (char*, int) { return nullptr; }
int W_GetNumForName (char*) { return 0; }
byte* R_CacheFlat (int, int) { return nullptr; }
void V_DrawPatchAbs (int, int, int, patch_t*) {}
void V_MarkRect (int, int, int, int) {}

namespace {

const int kW = 40;		// a narrow frame: only the bounds matter
const int kRows = 4;
const int kGuard = 64;		// wide enough to catch the old overrun whole
const byte kBlank = 0xAA;
const byte kInk = 0x11;

byte g_buf[kGuard + kW * kRows + kGuard];
byte g_colormap[256];
byte g_flat[64 * 64];
byte g_column[128];

void reset_frame ()
{
    SCREENWIDTH = kW;
    std::memset (g_buf, kBlank, sizeof g_buf);
    for (int y = 0; y < kRows; y++)
	ylookup[y] = g_buf + kGuard + y * kW;
    for (int x = 0; x < kW; x++)
	columnofs[x] = x;
    for (int i = 0; i < 256; i++)
	g_colormap[i] = kInk;
}

// Columns of row y that the last draw changed, as a bitmask; -1 if a guard
// byte or another row changed.
long long drawn_in_row (int y)
{
    long long mask = 0;
    for (int i = 0; i < (int)sizeof g_buf; i++)
    {
	if (g_buf[i] == kBlank)
	    continue;
	const int at = i - kGuard;
	if (at < 0 || at >= kW * kRows || at / kW != y)
	    return -1;
	mask |= 1LL << (at % kW);
    }
    return mask;
}

long long pixels (int from, int to)
{
    long long m = 0;
    for (int x = from; x <= to; x++)
	m |= 1LL << x;
    return m;
}

bool span_refused (int x1, int x2)
{
    reset_frame ();
    ds_y = 1; ds_x1 = x1; ds_x2 = x2;
    try { R_DrawSpanLow (); } catch (const range_error&) { return true; }
    return false;
}

bool column_refused (int x)
{
    reset_frame ();
    dc_x = x; dc_yl = 0; dc_yh = 1;
    try { R_DrawColumnLow (); } catch (const range_error&) { return true; }
    return false;
}

} // namespace

int main ()
{
    reset_frame ();
    ds_colormap = g_colormap;
    ds_source = g_flat;
    ds_xfrac = ds_yfrac = 0;
    ds_xstep = ds_ystep = FRACUNIT;
    dc_colormap = g_colormap;
    dc_source = g_column;
    dc_iscale = FRACUNIT;
    dc_texturemid = 0;

    // ---- 1. R_DrawSpanLow's width ----
    ds_y = 1; ds_x1 = 3; ds_x2 = 6;
    R_DrawSpanLow ();
    check (drawn_in_row (1) == pixels (6, 13),
	   "a low-detail span 3..6 fills frame pixels 6..13 and nothing else");
    check (ds_x1 == 3 && ds_x2 == 6, "R_DrawSpanLow leaves ds_x1 and ds_x2 as they were");

    reset_frame ();
    ds_y = 2; ds_x1 = 5; ds_x2 = 5;
    R_DrawSpanLow ();
    check (drawn_in_row (2) == pixels (10, 11), "a one-column low-detail span fills two pixels");

    // The widest legal span reaches the frame's last pixel and no further.
    reset_frame ();
    ds_y = 3; ds_x1 = 0; ds_x2 = kW / 2 - 1;
    R_DrawSpanLow ();
    check (drawn_in_row (3) == pixels (0, kW - 1), "the widest low-detail span fills the row exactly");

    // ---- 2. The range checks bound the doubled pair ----
    check (!span_refused (0, kW / 2 - 1), "R_DrawSpanLow admits a span ending at the last pair");
    check (span_refused (0, kW / 2), "R_DrawSpanLow refuses a span whose pair is past SCREENWIDTH");
    check (!column_refused (kW / 2 - 1), "R_DrawColumnLow admits the last pair's column");
    check (column_refused (kW / 2), "R_DrawColumnLow refuses a column whose pair is past SCREENWIDTH");

    // R_NextPost (r_defs.h) lands past the header, the texels and both pads.
    {
	byte post[] = { 0, 3, 0, 1, 2, 3, 0, 0xff };
	check (R_NextPost ((column_t*)post)->topdelta == 0xff,
	       "R_NextPost steps length + 4 bytes to the next post");
    }

    return check_summary ("sw_drawers_test");
}
