// name_hash.h — DOOM-0757: the eight-byte name keys, and the hash chains over them, that
// W_CheckNumForName finds a WAD lump by and R_CheckTextureNumForName a wall texture by.
//
// A WAD may hold one name many times, and which copy a lookup returns is what a PWAD's
// overrides rest on. Lumps: the last one wins, so a file added later replaces the IWAD's.
// Textures: the first one wins, as the 1997 scan did. Each table keeps the original scan
// as its answer before the chains exist, and the chains must agree with it on every name.
//
// The logic lives here, with no zone and no WAD behind it, so tests/name_hash_test.cpp can
// hold hash against scan; w_wad.c and r_data.c each supply how to read entry i's key.
#ifndef NAME_HASH_H
#define NAME_HASH_H

#include <stdlib.h>
#include <string.h>

#include "doomtype.h"   // D_ToUpper

// Writes entry i of a table as the eight bytes a lookup compares with a key.
typedef void (*name_key_fn) (const void* table, int i, char key[8]);

typedef struct
{
    int*	head;	// first entry of each chain; -1 when empty
    int*	next;	// the entry after this one on its chain; -1 ends it
    unsigned	mask;	// head has mask + 1 slots
} name_hash_t;

// A lump name as the directory compares it: the first eight characters, upper-cased,
// zero-padded. key[8] is always 0, for a name that fills all eight.
static inline void W_NameKey (const char* name, char key[9])
{
    int	i;

    for (i=0 ; i<8 && name[i] ; i++)
	key[i] = (char) D_ToUpper (name[i]);
    for ( ; i<9 ; i++)
	key[i] = 0;
}

// A texture name as strncasecmp(a, b, 8) compares it: the characters up to the first NUL
// or the eighth, upper-cased, zero-padded. Two names compare equal exactly when their
// keys do.
static inline void R_TextureKey (const char* name, char key[8])
{
    int	i;

    for (i=0 ; i<8 && name[i] ; i++)
	key[i] = (char) D_ToUpper (name[i]);
    for ( ; i<8 ; i++)
	key[i] = 0;
}

// FNV-1a over all eight bytes, exactly the bytes a lookup compares.
static inline unsigned NameHash8 (const char* key)
{
    unsigned	h = 2166136261u;
    int		i;

    for (i=0 ; i<8 ; i++)
	h = (h ^ (unsigned char)key[i]) * 16777619u;
    return h;
}

// The original lookup: the last entry whose key matches when lastWins, else the first.
static inline int NameScan (const void* table, int count, name_key_fn keyOf,
			    const char* key, int lastWins)
{
    char	k[8];
    int		i;

    for (i=0 ; i<count ; i++)
    {
	const int	at = lastWins ? count - 1 - i : i;

	keyOf (table, at, k);
	if (!memcmp (k, key, 8))
	    return at;
    }
    return -1;
}

// Builds the chains over a table's count entries, freeing any earlier ones. Each chain
// runs in the order the scan meets its entries, so the first match on it is the scan's
// answer. Returns 0 when it cannot allocate.
static inline int NameHashBuild (name_hash_t* h, const void* table, int count,
				 name_key_fn keyOf, int lastWins)
{
    unsigned	size = 1;
    int		i;

    while (size < (unsigned)count)
	size <<= 1;

    free (h->head);
    free (h->next);
    h->head = (int*) malloc (size * sizeof(*h->head));
    h->next = (int*) malloc ((count ? count : 1) * sizeof(*h->next));
    if (!h->head || !h->next)
	return 0;
    h->mask = size - 1;

    for (i=0 ; i<(int)size ; i++)
	h->head[i] = -1;

    // Each entry goes on the front of its chain, so the entry pushed last is met first:
    // push in the opposite order to the scan.
    for (i=0 ; i<count ; i++)
    {
	const int	at = lastWins ? i : count - 1 - i;
	char		k[8];
	unsigned	slot;

	keyOf (table, at, k);
	slot = NameHash8 (k) & h->mask;
	h->next[at] = h->head[slot];
	h->head[slot] = at;
    }
    return 1;
}

static inline int NameHashFind (const name_hash_t* h, const void* table,
				name_key_fn keyOf, const char* key)
{
    char	k[8];
    int		i;

    for (i = h->head[NameHash8 (key) & h->mask] ; i != -1 ; i = h->next[i])
    {
	keyOf (table, i, k);
	if (!memcmp (k, key, 8))
	    return i;
    }
    return -1;
}

#endif
