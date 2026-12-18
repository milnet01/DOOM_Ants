// col_cache_test.cpp — DOOM-0762: a post clipped at the top of a composite
// column copies the texels below the clip, not the post's first ones.
//
// R_DrawColumnInCache (r_data.c) copies a patch column's posts into a
// texture's composite column at originy + topdelta. A post that starts above
// the column (a patch placed with a negative originy) loses its first
// -position rows; the bug zeroed position without advancing the source, so the
// column showed the post's top rows where its lower rows belong. Stock IWAD
// textures with a negative originy over a multi-patch column, e.g. TEKWALL1,
// GRAYVINE, SW1VINE and (DOOM II) STEP2, were drawn that way.
//
// Single-TU include of r_data.c, calling the real function on hand-built
// columns; everything else r_data.c links against is stubbed.
#include "check_util.h"

#include <stdlib.h>
#include <ctype.h>
#include <string.h>
#include <stdint.h>
#include "../doomtype.h"
#include "../i_system.h"
#include "../z_zone.h"
#include "../m_swap.h"
#include "../w_wad.h"
#include "../doomdef.h"
#include "../r_local.h"
#include "../wad_bounds.h"
#include "../patch_bounds.h"
#include "../palette_bounds.h"
#include "../p_local.h"
#include "../doomstat.h"
#include "../r_sky.h"
#include "../r_data.h"
#include "../name_hash.h"

// r_data.c is C, where a void* converts to any pointer and _Static_assert is a
// keyword; C++ needs the conversion spelled out, so its allocators hand back
// this instead.
struct any_ptr
{
    void* p;
    template <class T> operator T* () const { return static_cast<T*> (p); }
};
static any_ptr Z_Malloc_any (int size, int tag, void* ptr) { return { Z_Malloc (size, tag, ptr) }; }
static any_ptr W_CacheLumpNum_any (int lump, int tag) { return { W_CacheLumpNum (lump, tag) }; }
static any_ptr W_CacheLumpName_any (const char* name, int tag) { return { W_CacheLumpName ((char*)name, tag) }; }
static any_ptr malloc_any (size_t n) { return { malloc (n) }; }
#define Z_Malloc Z_Malloc_any
#define W_CacheLumpNum W_CacheLumpNum_any
#define W_CacheLumpName W_CacheLumpName_any
#define malloc malloc_any
#define _Static_assert static_assert

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wwrite-strings"
#pragma GCC diagnostic ignored "-Wsign-compare"
#include "../r_data.c"
#pragma GCC diagnostic pop

#undef Z_Malloc
#undef W_CacheLumpNum
#undef W_CacheLumpName
#undef malloc

// ---- Stubs for what r_data.c links against (none is reached here) ----
// noipa: the compiler must not see the null returns inside r_data.c's callers.
#define STUB __attribute__((noipa))
void I_Error (char* error, ...)
{
    printf ("  FAIL: unexpected I_Error: %s\n", error);
    exit (1);
}
boolean		demoplayback;
lumpinfo_t*	lumpinfo;
int		numsectors, numsides, numsprites, skytexture;
sector_t*	sectors;
side_t*		sides;
spritedef_t*	sprites;
thinker_t	thinkercap;
void P_MobjThinker (mobj_t*) {}
STUB void* Z_Malloc (int, int, void*) { return nullptr; }
void Z_Free (void*) {}
void Z_ChangeTag2 (void*, int) {}
STUB void* W_CacheLumpNum (int, int) { return nullptr; }
STUB void* W_CacheLumpName (char*, int) { return nullptr; }
int W_CheckNumForName (char*) { return -1; }
int W_GetNumForName (char*) { return 0; }
int W_LumpLength (int) { return 0; }
boolean W_PatchLumpOk (int) { return false; }
void W_ReadLump (int, void*) {}

namespace {

const byte kBlank = 0xEE;
const int kHeight = 16;

// One post, rows 1..len (so each texel names its row in the post), then the
// column's 0xff end marker. Layout: topdelta, length, pad, data, pad.
struct OnePost
{
    byte bytes[3 + 32 + 1 + 1];
    OnePost (int topdelta, int len)
    {
	memset (bytes, 0, sizeof bytes);
	bytes[0] = (byte)topdelta;
	bytes[1] = (byte)len;
	for (int r = 0; r < len; r++)
	    bytes[3 + r] = (byte)(r + 1);
	bytes[3 + len + 1] = 0xff;
    }
    column_t* column () { return (column_t*)bytes; }
};

// The composite column after drawing one post into a blank one, with a guard
// byte past its end.
struct Cache
{
    byte rows[kHeight + 1];
    Cache (OnePost& post, int originy)
    {
	memset (rows, kBlank, sizeof rows);
	R_DrawColumnInCache (post.column (), rows, originy, kHeight);
    }
};

} // namespace

int main ()
{
    {
	OnePost post (0, 8);
	Cache c (post, 0);
	check (c.rows[0] == 1 && c.rows[7] == 8 && c.rows[8] == kBlank,
	       "an unclipped post lands at its own rows");
    }
    {
	// Starts 3 rows above the column: its rows 4..8 are the visible ones.
	OnePost post (0, 8);
	Cache c (post, -3);
	check (c.rows[0] == 4, "a post clipped 3 rows at the top starts at its 4th texel");
	check (c.rows[4] == 8 && c.rows[5] == kBlank,
	       "the clipped post fills only the rows it still covers");
    }
    {
	// topdelta counts too: 2 - 5 puts the post's start 3 rows above.
	OnePost post (2, 8);
	Cache c (post, -5);
	check (c.rows[0] == 4 && c.rows[4] == 8 && c.rows[5] == kBlank,
	       "the clip is measured from originy + topdelta");
    }
    {
	// Entirely above the column: nothing is drawn.
	OnePost post (0, 8);
	Cache c (post, -8);
	check (c.rows[0] == kBlank, "a post wholly above the column draws nothing");
    }
    {
	// Clipped at both ends: rows 3..18 of a 20-row post fill the 16 rows.
	OnePost post (0, 20);
	Cache c (post, -2);
	check (c.rows[0] == 3 && c.rows[kHeight - 1] == 18 && c.rows[kHeight] == kBlank,
	       "a post clipped at top and bottom fills the column exactly");
    }

    return check_summary ("col_cache_test");
}
