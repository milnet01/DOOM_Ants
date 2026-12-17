// Emacs style mode select   -*- C++ -*- 
//-----------------------------------------------------------------------------
//
// $Id:$
//
// Copyright (C) 1993-1996 by id Software, Inc.
//
// This source is available for distribution and/or modification
// only under the terms of the DOOM Source Code License as
// published by id Software. All rights reserved.
//
// The source is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// FITNESS FOR A PARTICULAR PURPOSE. See the DOOM Source Code License
// for more details.
//
// $Log:$
//
// Revision 1.3  1997/01/29 20:10
// DESCRIPTION:
//	Preparation of data for rendering,
//	generation of lookups, caching, retrieval by name.
//
//-----------------------------------------------------------------------------


static const char
rcsid[] __attribute__((used)) = "$Id: r_data.c,v 1.4 1997/02/03 16:47:55 b1 Exp $";

#include "i_system.h"
#include "z_zone.h"

#include "m_swap.h"

#include "w_wad.h"

#include "doomdef.h"
#include "r_local.h"

#include "wad_bounds.h"
#include "patch_bounds.h"
#include "palette_bounds.h"
#include "p_local.h"

#include "doomstat.h"
#include "r_sky.h"

#ifdef LINUX
#include  <stdlib.h>
#include  <ctype.h>
#include  <string.h>
#include  <stdint.h>
#endif


#include "r_data.h"

//
// Graphics.
// DOOM graphics for walls and sprites
// is stored in vertical runs of opaque pixels (posts).
// A column is composed of zero or more posts,
// a patch or sprite is composed of zero or more columns.
// 



//
// Texture definition.
// Each texture is composed of one or more patches,
// with patches being lumps stored in the WAD.
// The lumps are referenced by number, and patched
// into the rectangular texture space using origin
// and possibly other attributes.
//
typedef struct
{
    short	originx;
    short	originy;
    short	patch;
    short	stepdir;
    short	colormap;
} mappatch_t;


//
// Texture definition.
// A DOOM wall texture is a list of patches
// which are to be combined in a predefined order.
//
typedef struct
{
    char		name[8];
    boolean		masked;	
    short		width;
    short		height;
    // OBSOLETE and unused, but this struct is overlaid directly on the 32-bit
    // on-disk TEXTURE lump: it must stay 4 bytes (not a 64-bit pointer) or
    // patchcount and patches[] land at the wrong offset.
    int			columndirectory;
    short		patchcount;
    mappatch_t	patches[1];
} maptexture_t;


// A single patch from a texture definition,
//  basically a rectangular area within
//  the texture rectangle.
typedef struct
{
    // Block origin (allways UL),
    // which has allready accounted
    // for the internal origin of the patch.
    int		originx;	
    int		originy;
    int		patch;
} texpatch_t;


// A maptexturedef_t describes a rectangular texture,
//  which is composed of one or more mappatch_t structures
//  that arrange graphic patches.
typedef struct
{
    // Keep name for switch changing, etc.
    char	name[8];		
    short	width;
    short	height;
    
    // All the patches[patchcount]
    //  are drawn back to front into the cached texture.
    short	patchcount;
    texpatch_t	patches[1];		
    
} texture_t;



int		firstflat;
int		lastflat;
int		numflats;


int		firstspritelump;
int		lastspritelump;
int		numspritelumps;

int		numtextures;
texture_t**	textures;

// DOOM-0446: a hash chain over the texture names, so level load probes one
// short chain per sidedef slot instead of scanning every texture. Chains run
// from the LOWEST index up, because the original scan returned the first
// match and a WAD may carry duplicate names.
static int*		texturehash;	// head of each chain; -1 when empty
static int*		texturenext;	// next higher texture on the chain; -1 ends it
static unsigned		texturehashmask;

static void R_TextureKey (const char* name, char key[8]);
static int R_FindTextureByScan (const char* key);
static int R_FindTextureByHash (const char* key);
static void R_InitTextureHash (void);


int*			texturewidthmask;
// needed for texture pegging
fixed_t*		textureheight;		
int*			texturecompositesize;
// Where R_GetColumn finds column col of texture tex, checked in this order:
//   texturecolumncopy[tex][col] != NOCOPY: the composite, at that offset.
//   texturecolumnlump[tex][col] > 0: that patch lump, texturecolumnofs bytes in.
//   otherwise (-1): the composite, at texturecolumnofs.
//
// DOOM-0673: int, not short; a short lump number went negative past 32767.
int**			texturecolumnlump;
// DOOM-0432: a full lump offset. A 16-bit entry truncated the offset of a
// patch over 64K, and the masked wall walk then started mid-lump.
unsigned int**		texturecolumnofs;
// DOOM-0496: a column one patch covers, but whose first post stops short of
// the texture's height, has a copy in the composite at this offset. Solid
// walls and the sky read rows 0..height-1 straight on, so the lump would hand them the
// post's header bytes and the next post, shifted. NOCOPY: no copy, read the
// lump. The masked walk keeps the posts (texturecolumnofs).
#define NOCOPY			0xffffffffu
unsigned int**		texturecolumncopy;
byte**			texturecomposite;

// for global animation
int*		flattranslation;
int*		texturetranslation;

// needed for pre rendering
fixed_t*	spritewidth;	
fixed_t*	spriteoffset;
fixed_t*	spritetopoffset;

lighttable_t	*colormaps;


//
// MAPTEXTURE_T CACHING
// When a texture is first needed,
//  it counts the number of composite columns
//  required in the texture and allocates space
//  for a column directory and any new columns.
// The directory will simply point inside other patches
//  if there is only one patch in a given column,
//  but any columns with multiple patches
//  will have new column_ts generated.
//



//
// R_TexPatchOk
// DOOM-0432: may this patch of a texture be read? The three readers below
// (R_GenerateLookup, R_GenerateComposite, R_RenderTextureToAtlas) must use or
// skip exactly the same patches: if the lookup counted one the composite then
// skipped, R_GetColumn would hand out a pointer into the refused lump. So they
// all ask here, and none asks in its own words.
//
static boolean R_TexPatchOk (const texpatch_t* patch)
{
    return W_PatchLumpOk (patch->patch);
}


//
// R_PatchColumns
// The columns of a texture `width` wide that a patch covers: from *first up
// to, not including, *end. The same three readers clip with this, so a patch
// hanging off either side of its texture is cut the same way in each.
//
static void
R_PatchColumns
( const texpatch_t*	patch,
  const patch_t*	realpatch,
  int			width,
  int*			first,
  int*			end )
{
    *first = patch->originx < 0 ? 0 : patch->originx;
    *end = patch->originx + SHORT(realpatch->width);
    if (*end > width)
	*end = width;
}


//
// R_DrawColumnInCache
// Clip and draw a column
//  from a patch into a cached post.
//
void
R_DrawColumnInCache
( column_t*	patch,
  byte*		cache,
  int		originy,
  int		cacheheight )
{
    int		count;
    int		position;
    byte*	source;

    while (patch->topdelta != 0xff)
    {
	source = (byte *)patch + 3;
	count = patch->length;
	position = originy + patch->topdelta;

	if (position < 0)
	{
	    count += position;
	    position = 0;
	}

	if (position + count > cacheheight)
	    count = cacheheight - position;

	if (count > 0)
	    memcpy (cache + position, source, count);
		
	patch = (column_t *)(  (byte *)patch + patch->length + 4); 
    }
}



//
// R_GenerateComposite
// Using the texture definition,
//  the composite texture is created from the patches,
//  and each column is cached.
//
void R_GenerateComposite (int texnum)
{
    byte*		block;
    texture_t*		texture;
    texpatch_t*		patch;	
    patch_t*		realpatch;
    int			x;
    int			x1;
    int			x2;
    int			i;
    column_t*		patchcol;
    int*		collump;
    unsigned int*	colofs;
    unsigned int*	copyofs;

    texture = textures[texnum];

    block = Z_Malloc (texturecompositesize[texnum],
		      PU_STATIC, 
		      &texturecomposite[texnum]);	

    collump = texturecolumnlump[texnum];
    colofs = texturecolumnofs[texnum];
    copyofs = texturecolumncopy[texnum];

    // DOOM-0496: rows no post covers read 0, not whatever the zone held.
    memset (block, 0, texturecompositesize[texnum]);

    // Composite the columns together.
    for (i=0 , patch = texture->patches;
	 i<texture->patchcount;
	 i++, patch++)
    {
	if (!R_TexPatchOk (patch))
	    continue;

	realpatch = W_CacheLumpNum (patch->patch, PU_CACHE);
	x1 = patch->originx;
	R_PatchColumns (patch, realpatch, texture->width, &x, &x2);

	for ( ; x<x2 ; x++)
	{
	    // Column does not have multiple patches, nor a copy (DOOM-0496)?
	    if (collump[x] >= 0 && copyofs[x] == NOCOPY)
		continue;

	    patchcol = (column_t *)((byte *)realpatch
				    + LONG(realpatch->columnofs[x-x1]));
	    R_DrawColumnInCache (patchcol,
				 block + (collump[x] >= 0 ? copyofs[x] : colofs[x]),
				 patch->originy,
				 texture->height);
	}
						
    }

    // Now that the texture has been built in column cache,
    //  it is purgable from zone memory.
    Z_ChangeTag (block, PU_CACHE);
}


//
// R_RenderTextureToAtlas  (DOOM-0008)
//
// Composite a wall texture's patches straight into the 3D renderer's paletted
// atlas slot at (ox,oy) in a dstw-stride buffer, one patch at a time like
// R_GenerateComposite. Only the patches' actual posts are written, so any
// texel a masked texture leaves uncovered keeps whatever the caller pre-cleared
// the slot to (the atlas is calloc'd, so that is index 0 = transparent). That
// is what lets two-sided middle textures (grates, fences) read see-through in
// the raster path, while fully-covered textures come out opaque as before.
// Writes are clamped to the tilew x tileh slot.
//
// DOOM-0273: the surface-map derive needs to know which texels a patch covers,
// and the atlas cannot say (an uncovered texel and a real black one are both
// index 0). So `covered`, when given, is set to 1 wherever a post is written,
// at the same offsets as dst. `name`, when given, receives the texture's name
// (9 bytes, NUL-terminated): textures[] is private to this file.
//
void
R_RenderTextureToAtlas
( int		texnum,
  byte*		dst,
  byte*		covered,
  int		dstw,
  int		ox,
  int		oy,
  int		tilew,
  int		tileh,
  char*		name )
{
    texture_t*	texture = textures[texnum];
    int		i;

    if (name)
    {
	memcpy (name, texture->name, 8);
	name[8] = 0;
    }

    for (i = 0; i < texture->patchcount; i++)
    {
	texpatch_t*	patch     = &texture->patches[i];
	patch_t*	realpatch;
	int		x1, x2, x;

	if (!R_TexPatchOk (patch))
	    continue;

	realpatch = W_CacheLumpNum (patch->patch, PU_CACHE);
	x1 = patch->originx;
	R_PatchColumns (patch, realpatch, tilew, &x, &x2);

	for ( ; x < x2; x++)
	{
	    column_t*	col = (column_t *)((byte *)realpatch
			    + LONG(realpatch->columnofs[x - x1]));

	    // Walk the column's posts (same masked format as a sprite patch).
	    while (col->topdelta != 0xff)
	    {
		const byte*	src = (const byte *)col + 3;
		int		top = patch->originy + col->topdelta;
		int		r;

		for (r = 0; r < col->length; r++)
		{
		    int ty = top + r;
		    if (ty >= 0 && ty < tileh)
		    {
			dst[(oy + ty) * dstw + (ox + x)] = src[r];
			if (covered)
			    covered[(oy + ty) * dstw + (ox + x)] = 1;
		    }
		}
		col = (column_t *)((byte *)col + col->length + 4);
	    }
	}
    }
}



//
// R_GenerateLookup
//
void R_GenerateLookup (int texnum)
{
    texture_t*		texture;
    texpatch_t*		patch;
    patch_t*		realpatch;
    int			x;
    int			x1;
    int			x2;
    int			i;
    int*		collump;
    unsigned int*	colofs;
	
    texture = textures[texnum];

    // Composited texture not created yet.
    texturecomposite[texnum] = 0;
    
    texturecompositesize[texnum] = 0;
    collump = texturecolumnlump[texnum];
    colofs = texturecolumnofs[texnum];
    
    // Now count the number of columns
    //  that are covered by more than one patch.
    // Fill in the lump / offset, so columns
    //  with only a single patch are all done.
    // R_InitTextures refuses a width below 1, so this VLA is defined.
    byte		patches_on_column[texture->width];
    memset (patches_on_column, 0, texture->width);
    for (i=0 , patch = texture->patches;
	 i<texture->patchcount;
	 i++, patch++)
    {
	if (!R_TexPatchOk (patch))
	    continue;

	realpatch = W_CacheLumpNum (patch->patch, PU_CACHE);
	x1 = patch->originx;
	R_PatchColumns (patch, realpatch, texture->width, &x, &x2);
	for ( ; x<x2 ; x++)
	{
	    // Only none, one or several matters. Held at 2, so a byte cannot
	    // wrap: 256 read as none and 257 as one (DOOM-0729).
	    if (patches_on_column[x] < 2)
		patches_on_column[x]++;
	    collump[x] = patch->patch;
	    colofs[x] = LONG(realpatch->columnofs[x-x1])+3;
	}
    }
	
    // DOOM-0402: a column no patch covers gets a composite slot, as a
    // multi-patch one does, so collump/colofs are set for every column. It is
    // a warning, not a fatal error: real broken WADs carry such columns.
    boolean		warned = false;

    for (x=0 ; x<texture->width ; x++)
    {
	if (!patches_on_column[x] && !warned)
	{
	    printf ("R_GenerateLookup: column without a patch (%.8s)\n",
		    texture->name);
	    warned = true;
	}

	if (patches_on_column[x] != 1)
	{
	    // Use the cached block.
	    collump[x] = -1;	
	    colofs[x] = texturecompositesize[texnum];
	    
	    if (texturecompositesize[texnum] > 0x10000-texture->height)
	    {
		I_Error ("R_GenerateLookup: texture %i is >64k",
			 texnum);
	    }
	    
	    texturecompositesize[texnum] += texture->height;
	}
    }

    // DOOM-0496: copies go after the columns above, so id's 64k test still
    // sees exactly id's composite. The offsets are unsigned int, so the
    // copies need no limit of their own. Read topdelta before length: an
    // empty column's 0xff may be the lump's last byte.
    for (x=0 ; x<texture->width ; x++)
    {
	const column_t*	post;

	texturecolumncopy[texnum][x] = NOCOPY;
	if (patches_on_column[x] != 1)
	    continue;
	post = (const column_t *)((byte *)W_CacheLumpNum (collump[x], PU_CACHE)
				  + colofs[x] - 3);
	if (post->topdelta != 0xff && post->length >= texture->height)
	    continue;
	texturecolumncopy[texnum][x] = texturecompositesize[texnum];
	texturecompositesize[texnum] += texture->height;
    }
}




//
// R_GetPostColumn
// DOOM-0432: the start of a texture column's post chain, for the masked wall
// walk -- or NULL when the column has none. Only a column exactly one patch
// covers is lump data with posts; any other lives in the composite as raw
// texels (and a column whose only patch was refused is in that group too).
//
byte*
R_GetPostColumn
( int		tex,
  int		col )
{
    int		lump;

    col &= texturewidthmask[tex];
    lump = texturecolumnlump[tex][col];

    if (lump <= 0)
	return NULL;

    // The stored offset is past the three-byte post header (R_GenerateLookup).
    return (byte *)W_CacheLumpNum(lump,PU_CACHE) + texturecolumnofs[tex][col] - 3;
}


//
// R_GetColumn
//
byte*
R_GetColumn
( int		tex,
  int		col )
{
    int		lump;
    int		ofs;
	
    col &= texturewidthmask[tex];
    lump = texturecolumnlump[tex][col];
    ofs = texturecolumnofs[tex][col];

    // DOOM-0496: a short single-patch column reads its composite copy.
    if (texturecolumncopy[tex][col] != NOCOPY)
    {
	lump = -1;
	ofs = texturecolumncopy[tex][col];
    }

    if (lump > 0)
	return (byte *)W_CacheLumpNum(lump,PU_CACHE)+ofs;

    if (!texturecomposite[tex])
	R_GenerateComposite (tex);

    return texturecomposite[tex] + ofs;
}




//
// R_LoadPatchLookup
// Reads PNAMES into a table from each patch number TEXTURE1/2 use to its lump
// number (-1 where the WAD has no such lump). The caller frees it.
//
static int* R_LoadPatchLookup (int* nummappatches)
{
    char		name[9];
    char*		names;
    char*		name_p;
    int*		patchlookup;
    int			i;

    name[8] = 0;	
    names = W_CacheLumpName ("PNAMES", PU_STATIC);
    name_p = names+4;
    // DOOM-0254: PNAMES declares its own entry count, so a crafted lump can
    // claim more 8-byte names than it actually holds. Bound it by the lump.
    // DOOM-0402 moved the arithmetic into wad_bounds.h, where the TEXTURE
    // directory shares it.
    {
	int	pnameslen = W_LumpLength (W_GetNumForName ("PNAMES"));

	// The count is the lump's first four bytes, so a lump shorter than
	// that has no count to read; -1 is one WadCountFitsLump refuses.
	*nummappatches = pnameslen < 4 ? -1 : LONG ( *((int *)names) );
	if (!WadCountFitsLump (*nummappatches, pnameslen, 4, 8))
	    I_Error ("R_InitTextures: PNAMES declares %d patches but the lump "
		     "holds %d", *nummappatches, (pnameslen - 4) / 8);
    }
    // alloca() is obsolete and nummappatches comes from the (untrusted)
    // PNAMES lump, so use a checked heap allocation.
    patchlookup = malloc (*nummappatches*sizeof(*patchlookup));
    if (!patchlookup)
	I_Error ("R_InitTextures: couldn't malloc patchlookup");
    
    for (i=0 ; i<*nummappatches ; i++)
    {
	strncpy (name,name_p+i*8, 8);
	patchlookup[i] = W_CheckNumForName (name);
    }
    Z_Free (names);
    return patchlookup;
}


//
// R_StartLoadingBar
// Prints the empty bar the startup dots fill. It must be exactly as wide as
// the dots printed after it: one per 64 textures (R_InitTextures) plus one
// per 64 sprite lumps (R_InitSpriteLumps), each an (i&63) test.
//
static void R_StartLoadingBar (void)
{
    int		firstsprite;
    int		lastsprite;
    int		dots;
    int		i;

    firstsprite = W_GetNumForName ("S_START");
    lastsprite = W_GetNumForName ("S_END") - 1;
    dots = ((lastsprite-firstsprite+63)/64) + ((numtextures+63)/64);
    printf("[");
    for (i = 0; i < dots; i++)
	printf(" ");
    printf("         ]");
    for (i = 0; i < dots; i++)
	printf("\x8");
    printf("\x8\x8\x8\x8\x8\x8\x8\x8\x8\x8");	
}


//
// R_ParseTexture
// Builds texture i from its TEXTURE1/2 entry at `offset` in the lump
// `maptex` (`maxoff` bytes long), refusing an entry that does not fit.
//
static texture_t*
R_ParseTexture
( int		i,
  int*		maptex,
  int		offset,
  int		maxoff,
  const int*	patchlookup,
  int		nummappatches )
{
    maptexture_t*	mtexture;
    texture_t*		texture;
    mappatch_t*		mpatch;
    texpatch_t*		patch;
    int			j;

    // A negative offset passes an unsigned-free `> maxoff` test and then
    // reads in front of the lump.
    if (offset < 0 || offset > maxoff - (int)sizeof(maptexture_t))
	I_Error ("R_InitTextures: bad texture directory");
    
    mtexture = (maptexture_t *) ( (byte *)maptex + offset);

    // patchcount is WAD-supplied and sizes the allocation below ((patchcount-1)
    // underflows at 0, and -1 gives a block too small for the header written
    // into it), so it is checked first (DOOM-0755); the width/height feed the
    // column allocations in R_InitTextures.
    if (SHORT(mtexture->patchcount) <= 0 || SHORT(mtexture->width) <= 0
	|| SHORT(mtexture->height) <= 0)
	I_Error ("R_InitTextures: bad texture header (%dx%d, %d patches)",
		 SHORT(mtexture->width), SHORT(mtexture->height),
		 SHORT(mtexture->patchcount));

    texture =
	Z_Malloc (sizeof(texture_t)
		  + sizeof(texpatch_t)*(SHORT(mtexture->patchcount)-1),
		  PU_STATIC, 0);
    
    texture->width = SHORT(mtexture->width);
    texture->height = SHORT(mtexture->height);
    texture->patchcount = SHORT(mtexture->patchcount);

    // DOOM-0402: the offset check above only proved the fixed header fits.
    // The patch loop below walks patchcount records past it, so the record
    // array needs its own bound -- patchcount is a signed short from the
    // WAD and reaches 32767. sizeof(maptexture_t) already covers the first
    // patch, which is why the remainder is (patchcount-1).
    if (!WadLumpFits (offset,
		      (long)sizeof(maptexture_t)
		      + (long)(texture->patchcount-1)*sizeof(mappatch_t),
		      maxoff))
	I_Error ("R_InitTextures: texture %d claims %d patches, past the "
		 "end of its lump", i, texture->patchcount);

    memcpy (texture->name, mtexture->name, sizeof(texture->name));
    mpatch = &mtexture->patches[0];
    patch = &texture->patches[0];

    for (j=0 ; j<texture->patchcount ; j++, mpatch++, patch++)
    {
	patch->originx = SHORT(mpatch->originx);
	patch->originy = SHORT(mpatch->originy);
	// The patch number indexes patchlookup[]; SHORT() is signed, so an
	// unchecked value reads either side of the table.
	if (SHORT(mpatch->patch) < 0
	    || SHORT(mpatch->patch) >= nummappatches)
	    I_Error ("R_InitTextures: texture %.8s names patch %d of %d",
		     texture->name, SHORT(mpatch->patch), nummappatches);
	patch->patch = patchlookup[SHORT(mpatch->patch)];
	if (patch->patch == -1)
	{
	    I_Error ("R_InitTextures: Missing patch in texture %.8s",
		     texture->name);
	}
    }		
    return texture;
}


//
// R_InitTextures
// Initializes the texture list
//  with the textures from the world map.
//
void R_InitTextures (void)
{
    texture_t*		texture;

    int			i;
    int			j;

    int*		maptex;
    int*		maptex2;
    int*		maptex1;
    
    int*		patchlookup;
    
    int			nummappatches;
    int			maxoff;
    int			maxoff2;
    int			numtextures1;
    int			numtextures2;

    int*		directory;

    
    // Load the patch names from pnames.lmp.
    patchlookup = R_LoadPatchLookup (&nummappatches);
    
    // Load the map texture definitions from textures.lmp.
    // The data is contained in one or two lumps,
    //  TEXTURE1 for shareware, plus TEXTURE2 for commercial.
    maptex = maptex1 = W_CacheLumpName ("TEXTURE1", PU_STATIC);
    maxoff = W_LumpLength (W_GetNumForName ("TEXTURE1"));
    // As PNAMES (R_LoadPatchLookup): no count to read in a lump shorter than one.
    numtextures1 = maxoff < 4 ? -1 : LONG(*maptex);
    // DOOM-0402: the same self-declared-count shape PNAMES has, and it
    // was unbounded. The walk below steps `directory` once per texture and
    // reads it BEFORE the per-entry offset check can judge anything, so a
    // crafted count reads past the cached lump whatever those offsets say.
    if (!WadCountFitsLump (numtextures1, maxoff, 4, 4))
	I_Error ("R_InitTextures: TEXTURE1 declares %d textures but the lump "
		 "holds %d", numtextures1, (maxoff - 4) / 4);
    directory = maptex+1;
	
    if (W_CheckNumForName ("TEXTURE2") != -1)
    {
	maptex2 = W_CacheLumpName ("TEXTURE2", PU_STATIC);
	maxoff2 = W_LumpLength (W_GetNumForName ("TEXTURE2"));
	numtextures2 = maxoff2 < 4 ? -1 : LONG(*maptex2);
	if (!WadCountFitsLump (numtextures2, maxoff2, 4, 4))
	    I_Error ("R_InitTextures: TEXTURE2 declares %d textures but the "
		     "lump holds %d", numtextures2, (maxoff2 - 4) / 4);
    }
    else
    {
	maptex2 = NULL;
	numtextures2 = 0;
	maxoff2 = 0;
    }
    numtextures = numtextures1 + numtextures2;
    // DOOM-0402: both halves are now bounded above, but a WAD may still
    // declare zero of each, and R_PrecacheLevel builds a variable-length array
    // of numtextures -- undefined at zero. A WAD with no wall textures cannot
    // draw a level anyway, so refuse here rather than later and less clearly.
    if (numtextures < 1)
	I_Error ("R_InitTextures: the WAD declares no wall textures");
	
    // Sized by sizeof(*ptr), never a literal 4: several are pointer arrays.
    textures = Z_Malloc (numtextures*sizeof(*textures), PU_STATIC, 0);
    texturecolumnlump = Z_Malloc (numtextures*sizeof(*texturecolumnlump), PU_STATIC, 0);
    texturecolumnofs = Z_Malloc (numtextures*sizeof(*texturecolumnofs), PU_STATIC, 0);
    texturecolumncopy = Z_Malloc (numtextures*sizeof(*texturecolumncopy), PU_STATIC, 0);
    texturecomposite = Z_Malloc (numtextures*sizeof(*texturecomposite), PU_STATIC, 0);
    texturecompositesize = Z_Malloc (numtextures*sizeof(*texturecompositesize), PU_STATIC, 0);
    texturewidthmask = Z_Malloc (numtextures*sizeof(*texturewidthmask), PU_STATIC, 0);
    textureheight = Z_Malloc (numtextures*sizeof(*textureheight), PU_STATIC, 0);

    R_StartLoadingBar ();
	
    for (i=0 ; i<numtextures ; i++, directory++)
    {
	if (!(i&63))
	    printf (".");

	if (i == numtextures1)
	{
	    // Start looking in second texture file.
	    maptex = maptex2;
	    maxoff = maxoff2;
	    directory = maptex+1;
	}
		
	texture = textures[i] = R_ParseTexture (i, maptex, LONG(*directory), maxoff,
						patchlookup, nummappatches);

	texturecolumnlump[i] = Z_Malloc (texture->width*sizeof(**texturecolumnlump), PU_STATIC,0);
	texturecolumnofs[i] = Z_Malloc (texture->width*sizeof(**texturecolumnofs), PU_STATIC,0);
	texturecolumncopy[i] = Z_Malloc (texture->width*sizeof(**texturecolumncopy), PU_STATIC,0);

	j = 1;
	while (j*2 <= texture->width)
	    j<<=1;

	texturewidthmask[i] = j-1;
	textureheight[i] = texture->height<<FRACBITS;
    }

    free (patchlookup);

    Z_Free (maptex1);
    if (maptex2)
	Z_Free (maptex2);
    
    // Precalculate whatever possible.	
    for (i=0 ; i<numtextures ; i++)
	R_GenerateLookup (i);
    
    // Create translation table for global animation.
    texturetranslation = Z_Malloc ((numtextures+1)*sizeof(*texturetranslation), PU_STATIC, 0);
    
    for (i=0 ; i<numtextures ; i++)
	texturetranslation[i] = i;

    R_InitTextureHash ();
}



//
// R_InitFlats
//
void R_InitFlats (void)
{
    int		i;
	
    firstflat = W_GetNumForName ("F_START") + 1;
    lastflat = W_GetNumForName ("F_END") - 1;
    numflats = lastflat - firstflat + 1;

    // DOOM-0402: the count is a difference between two WAD-supplied lump
    // positions, so a PWAD placing F_END at or before F_START makes it zero or
    // negative. R_PrecacheLevel then declares a variable-length array of that
    // size, which is undefined at zero and worse below it, and memsets it with
    // the same value widened to size_t. Refuse at the source, so every user of
    // numflats can trust it.
    if (numflats < 1)
	I_Error ("R_InitFlats: F_START and F_END enclose %d flats", numflats);
	
    // Create translation table for global animation.
    flattranslation = Z_Malloc ((numflats+1)*sizeof(*flattranslation), PU_STATIC, 0);
    
    for (i=0 ; i<numflats ; i++)
    {
	int len = W_LumpLength (firstflat + i);

	flattranslation[i] = i;
	// DOOM-0665: name a short flat once, here; R_CacheFlat blanks it at
	// every read. Zero-length lumps are sub-markers such as F1_START.
	if (len > 0 && !FlatFits (len, 64, 64))
	    printf ("R_InitFlats: flat %.8s is %d bytes, not 4096; drawn blank\n",
		    lumpinfo[firstflat + i].name, len);
    }
}


//
// R_CacheFlat
// DOOM-0665: the software span drawer, the view-border fill and the finale
// background each read all 4096 bytes of a flat, and none checked the lump
// held them. A short PWAD flat is drawn as palette index 0 instead.
//
static byte blankflat[64*64];	// never written: readers only read flats

byte* R_CacheFlat (int lump, int tag)
{
    if (!FlatFits (W_LumpLength (lump), 64, 64))
	return blankflat;
    return W_CacheLumpNum (lump, tag);
}

//
// R_UncacheFlat
// DOOM-0755: makes a flat R_CacheFlat returned purgeable. The blank is not a
// zone block, and Z_ChangeTag on it ends the game with I_Error.
//
void R_UncacheFlat (byte* flat)
{
    if (flat != blankflat)
	Z_ChangeTag (flat, PU_CACHE);
}


//
// R_InitSpriteLumps
// Finds the width and hoffset of all sprites in the wad,
//  so the sprite does not need to be cached completely
//  just for having the header info ready during rendering.
//
void R_InitSpriteLumps (void)
{
    int		i;
    patch_t	*patch;
	
    firstspritelump = W_GetNumForName ("S_START") + 1;
    lastspritelump = W_GetNumForName ("S_END") - 1;
    
    numspritelumps = lastspritelump - firstspritelump + 1;
    // DOOM-0402: same shape as R_InitFlats above -- a difference between two
    // WAD-supplied positions, feeding three Z_Malloc sizes.
    if (numspritelumps < 1)
	I_Error ("R_InitSpriteLumps: S_START and S_END enclose %d lumps",
		 numspritelumps);
    spritewidth = Z_Malloc (numspritelumps*sizeof(*spritewidth), PU_STATIC, 0);
    spriteoffset = Z_Malloc (numspritelumps*sizeof(*spriteoffset), PU_STATIC, 0);
    spritetopoffset = Z_Malloc (numspritelumps*sizeof(*spritetopoffset), PU_STATIC, 0);
	
    for (i=0 ; i< numspritelumps ; i++)
    {
	if (!(i&63))
	    printf (".");

	// DOOM-0221: a lump between the markers need not be a patch -- PWADs
	// carry zero-length sub-markers there -- and vanilla read a header out
	// of it regardless. DOOM-0432: nor need a patch be well formed. Either
	// way it is an empty sprite, not a refused WAD; W_PatchLumpOk says
	// nothing about a bare marker and names a malformed patch once, here,
	// so it shows in the boot log whether or not the sprite is ever drawn.
	if (!W_PatchLumpOk (firstspritelump+i))
	{
	    spritewidth[i] = spriteoffset[i] = spritetopoffset[i] = 0;
	    continue;
	}

	patch = W_CacheLumpNum (firstspritelump+i, PU_CACHE);
	spritewidth[i] = SHORT(patch->width)<<FRACBITS;
	spriteoffset[i] = SHORT(patch->leftoffset)<<FRACBITS;
	spritetopoffset[i] = SHORT(patch->topoffset)<<FRACBITS;
    }
}



//
// R_InitColormaps
//
// The readers' reach, in palette_bounds.h's terms: every light level, plus the
// one fixedcolormap index past them (INVERSECOLORMAP, p_user.c).
_Static_assert (COLORMAP_MAPS == NUMCOLORMAPS + 1,
		"COLORMAP_MAPS must cover NUMCOLORMAPS light levels plus the "
		"inverse map");

void R_InitColormaps (void)
{
    int	lump, length;

    // Load in the light tables,
    //  256 byte align tables.
    lump = W_GetNumForName("COLORMAP");
    // A PWAD's COLORMAP is untrusted (security.md): the block was sized by the
    // lump's own length while every reader indexes 33 fixed maps, so a short
    // lump was read past its end on every rendered column. palette_bounds.h
    // owns the size; the padding past a short lump reads as black.
    length = ColormapAllocBytes (W_LumpLength (lump));
    colormaps = Z_Malloc (length + 255, PU_STATIC, 0);
    colormaps = (byte *)( ((uintptr_t)colormaps + 255)&~0xff);
    memset (colormaps, 0, length);
    W_ReadLump (lump,colormaps);
}



//
// R_InitData
// Locates all the lumps
//  that will be used by all views
// Must be called after W_Init.
//
void R_InitData (void)
{
    R_InitTextures ();
    printf ("\nInitTextures");
    R_InitFlats ();
    printf ("\nInitFlats");
    R_InitSpriteLumps ();
    printf ("\nInitSprites");
    R_InitColormaps ();
    printf ("\nInitColormaps");
}



//
// R_FlatNumForName
// Retrieval, get a flat number for a flat name.
//
int R_FlatNumForName (char* name)
{
    int		i;
    char	namet[9];

    i = W_CheckNumForName (name);

    if (i == -1)
    {
	namet[8] = 0;
	memcpy (namet, name,8);
	I_Error ("R_FlatNumForName: %s not found",namet);
    }

    // DOOM-0381: W_CheckNumForName searches the whole WAD, so a sector naming
    // any lump at all -- PLAYPAL, say -- returned an index far outside
    // [0, numflats). P_SetupLevel feeds the result straight into floorpic and
    // ceilingpic, R_PrecacheLevel then WRITES flatpresent[] with it, and
    // R_DrawPlanes reads flattranslation[] with it. The Vulkan path already
    // bounds the same values (r_mesh.c, DOOM-0073); this is P_WadIndex's
    // posture applied to the one surface the fork left open.
    if (i < firstflat || i - firstflat >= numflats)
    {
	namet[8] = 0;
	memcpy (namet, name,8);
	I_Error ("R_FlatNumForName: %s is not a flat",namet);
    }

    return i - firstflat;
}




// Makes a texture name into the form strncasecmp(a, b, 8) compares: the
// characters up to the first NUL or the eighth, upper-cased, zero-padded.
// Two names compare equal exactly when their keys do.
static void R_TextureKey (const char* name, char key[8])
{
    int	i;

    for (i=0 ; i<8 && name[i] ; i++)
	key[i] = toupper ((unsigned char)name[i]);
    for ( ; i<8 ; i++)
	key[i] = 0;
}

static unsigned R_HashOfTextureKey (const char* key)
{
    unsigned	h = 2166136261u;	// FNV-1a
    int		i;

    for (i=0 ; i<8 ; i++)
	h = (h ^ (unsigned char)key[i]) * 16777619u;
    return h;
}

// The original lookup: the first texture whose name matches.
static int R_FindTextureByScan (const char* key)
{
    int		i;
    char	k[8];

    for (i=0 ; i<numtextures ; i++)
    {
	R_TextureKey (textures[i]->name, k);
	if (!memcmp (k, key, 8))
	    return i;
    }
    return -1;
}

static int R_FindTextureByHash (const char* key)
{
    int		i;
    char	k[8];

    for (i = texturehash[R_HashOfTextureKey (key) & texturehashmask] ;
	 i != -1 ; i = texturenext[i])
    {
	R_TextureKey (textures[i]->name, k);
	if (!memcmp (k, key, 8))
	    return i;
    }
    return -1;
}

static void R_InitTextureHash (void)
{
    unsigned	size = 1;
    int		i;

    while (size < (unsigned)numtextures)
	size <<= 1;

    free (texturehash);
    free (texturenext);
    texturehash = malloc (size * sizeof(*texturehash));
    texturenext = malloc ((numtextures ? numtextures : 1) * sizeof(*texturenext));
    if (!texturehash || !texturenext)
	I_Error ("R_InitTextureHash: couldn't allocate the texture hash");
    texturehashmask = size - 1;

    for (i=0 ; i<(int)size ; i++)
	texturehash[i] = -1;

    // Backwards, pushing each texture on the front of its chain, so every
    // chain runs from the lowest index up.
    for (i=numtextures-1 ; i>=0 ; i--)
    {
	char		key[8];
	unsigned	h;

	R_TextureKey (textures[i]->name, key);
	h = R_HashOfTextureKey (key) & texturehashmask;
	texturenext[i] = texturehash[h];
	texturehash[h] = i;
    }

#ifdef DOOM_DEV
    // First-match-wins is what a wrong table breaks, and only on a WAD that
    // carries duplicate names. Every name must resolve where the scan did.
    for (i=0 ; i<numtextures ; i++)
    {
	char	key[8];

	R_TextureKey (textures[i]->name, key);
	if (R_FindTextureByHash (key) != R_FindTextureByScan (key))
	    I_Error ("R_InitTextureHash: hash and scan disagree on texture %i "
		     "(%.8s)", i, textures[i]->name);
    }
    printf ("R_InitTextureHash: hash agrees with scan on all %i textures\n",
	    numtextures);
#endif
}

//
// R_CheckTextureNumForName
// Check whether texture is available.
// Filter out NoTexture indicator.
//
int	R_CheckTextureNumForName (char *name)
{
    char	key[8];

    // "NoTexture" marker.
    if (name[0] == '-')		
	return 0;

    R_TextureKey (name, key);

    // The scan stays as the fallback for a lookup made before R_InitTextures.
    return texturehash ? R_FindTextureByHash (key) : R_FindTextureByScan (key);
}



//
// R_TextureNumForName
// Calls R_CheckTextureNumForName,
//  aborts with error message.
//
int	R_TextureNumForName (char* name)
{
    int		i;
	
    i = R_CheckTextureNumForName (name);

    if (i==-1)
    {
	// %.8s: a sidedef's texture names fill all eight bytes with no
	// terminator, so %s ran on into the next field of the WAD record.
	I_Error ("R_TextureNumForName: %.8s not found",
		 name);
    }
    return i;
}




//
// R_PrecacheLevel
// Preloads all relevant graphics for the level.
//
int		flatmemory;
int		texturememory;
int		spritememory;

void R_PrecacheLevel (void)
{
    int			i;
    int			j;
    int			k;
    int			lump;
    
    texture_t*		texture;
    thinker_t*		th;
    spriteframe_t*	sf;

    if (demoplayback)
	return;
    
    // Precache flats.
    // The VLAs below are defined because each count is at least 1: R_InitFlats
    // and R_InitTextures refuse fewer, and numsprites is the built-in name list.
    char		flatpresent[numflats];
    memset (flatpresent,0,numflats);

    for (i=0 ; i<numsectors ; i++)
    {
	flatpresent[sectors[i].floorpic] = 1;
	flatpresent[sectors[i].ceilingpic] = 1;
    }
	
    flatmemory = 0;

    for (i=0 ; i<numflats ; i++)
    {
	if (flatpresent[i])
	{
	    lump = firstflat + i;
	    flatmemory += lumpinfo[lump].size;
	    W_CacheLumpNum(lump, PU_CACHE);
	}
    }
    
    // Precache textures.
    char		texturepresent[numtextures];
    memset (texturepresent,0, numtextures);
	
    for (i=0 ; i<numsides ; i++)
    {
	texturepresent[sides[i].toptexture] = 1;
	texturepresent[sides[i].midtexture] = 1;
	texturepresent[sides[i].bottomtexture] = 1;
    }

    // Sky texture is always present.
    // Note that F_SKY1 is the name used to
    //  indicate a sky floor/ceiling as a flat,
    //  while the sky texture is stored like
    //  a wall texture, with an episode dependend
    //  name.
    texturepresent[skytexture] = 1;
	
    texturememory = 0;
    for (i=0 ; i<numtextures ; i++)
    {
	if (!texturepresent[i])
	    continue;

	texture = textures[i];
	
	for (j=0 ; j<texture->patchcount ; j++)
	{
	    lump = texture->patches[j].patch;
	    texturememory += lumpinfo[lump].size;
	    W_CacheLumpNum(lump , PU_CACHE);
	}
    }
    
    // Precache sprites.
    char		spritepresent[numsprites];
    memset (spritepresent,0, numsprites);
	
    for (th = thinkercap.next ; th != &thinkercap ; th=th->next)
    {
	if (th->function.acp1 == (actionf_p1)P_MobjThinker)
	    spritepresent[((mobj_t *)th)->sprite] = 1;
    }
	
    spritememory = 0;
    for (i=0 ; i<numsprites ; i++)
    {
	if (!spritepresent[i])
	    continue;

	for (j=0 ; j<sprites[i].numframes ; j++)
	{
	    sf = &sprites[i].spriteframes[j];
	    for (k=0 ; k<8 ; k++)
	    {
		lump = firstspritelump + sf->lump[k];
		spritememory += lumpinfo[lump].size;
		W_CacheLumpNum(lump , PU_CACHE);
	    }
	}
    }
}




