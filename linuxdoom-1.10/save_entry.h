// save_entry.h -- whether a typed character joins a savegame name (m_menu_save.c).
// No DOOM headers, so tests/save_entry_test.cpp can call it.
#ifndef SAVE_ENTRY_H
#define SAVE_ENTRY_H

// Append ch to name (len characters, a buffer of size bytes) when the name,
// measured WITH ch by width(), is still no wider than maxWidth. A character
// that would not fit is left off. Returns 1 when ch was added.
static inline int SaveNameAppend (char* name, int* len, int size, int ch,
				  int maxWidth, int (*width)(char*))
{
    if (*len >= size - 1)
	return 0;
    name[*len] = (char)ch;
    name[*len + 1] = 0;
    if (width (name) > maxWidth)
    {
	name[*len] = 0;
	return 0;
    }
    (*len)++;
    return 1;
}

#endif
