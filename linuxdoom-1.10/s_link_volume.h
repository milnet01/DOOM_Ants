// s_link_volume.h — the volume of a linked sound.
//
// A linked sound (one sfxinfo standing in for another) adds its own volume
// offset to the caller's volume, capped at the sfx volume. Kept here, rather
// than inline in s_sound.c, so tests/s_link_volume_test.cpp can check it with
// no sound device and no globals.
#ifndef S_LINK_VOLUME_H
#define S_LINK_VOLUME_H

#include "doomtype.h"

// Adds `offset` to *volume and caps the sum at `cap`. Returns false, leaving
// the uncapped sum in *volume, when the sum is below 1: the sound is not to be
// heard at all.
static inline boolean S_LinkedVolume (int offset, int* volume, int cap)
{
    *volume += offset;
    if (*volume < 1)
	return false;
    if (*volume > cap)
	*volume = cap;
    return true;
}

#endif
