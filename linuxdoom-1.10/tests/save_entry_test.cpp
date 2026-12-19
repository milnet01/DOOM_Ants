// save_entry_test.cpp -- R54 (2026-12-17 review): a savegame name stays inside
// its slot's border. Vanilla measured the name BEFORE adding the typed glyph, so
// a wide last character could overshoot the width cap by up to one glyph.
// SaveNameAppend (save_entry.h) measures with the glyph in place.
#include <cstring>

#include "../save_entry.h"
#include "check_util.h"

// A stand-in for M_StringWidth: 8 pixels a character, 16 for 'W'.
static int width8(char* s)
{
    int w = 0;
    for (; *s; s++) w += (*s == 'W') ? 16 : 8;
    return w;
}

int main()
{
    const int size = 24, cap = (size - 2) * 8;   // m_menu_save.c's SAVESTRINGSIZE and cap
    char name[size];
    int len = 0;
    name[0] = 0;

    for (int i = 0; i < 21; i++)
        SaveNameAppend(name, &len, size, 'A', cap, width8);
    check_eq_int(len, 21, "21 narrow characters (168 px) fit under the 176 px cap");

    check(SaveNameAppend(name, &len, size, 'W', cap, width8) == 0,
          "a 16 px glyph that would make the name 184 px is refused");
    check(len == 21 && std::strlen(name) == 21 && width8(name) <= cap,
          "a refused glyph leaves the name as it was");

    check(SaveNameAppend(name, &len, size, 'A', cap, width8) == 1 && width8(name) == cap,
          "an 8 px glyph that lands exactly on the cap is taken");
    check(SaveNameAppend(name, &len, size, 'A', cap, width8) == 0,
          "nothing more fits once the cap is reached");

    // The buffer bound holds even when the width would allow more.
    char small[4] = "";
    int n = 0;
    for (int i = 0; i < 10; i++)
        SaveNameAppend(small, &n, sizeof small, 'A', 1000, width8);
    check(n == 3 && std::strcmp(small, "AAA") == 0,
          "a name never outgrows its buffer, whatever the width allows");

    return check_summary("save_entry");
}
