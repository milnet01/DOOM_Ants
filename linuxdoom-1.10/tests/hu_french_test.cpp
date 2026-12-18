// hu_french_test.cpp — ForeignTranslation, the French (AZERTY) chat key map.
//
// With language == french, HU_Responder runs each chat key through it. The
// table covers the 128 ASCII codes; anything from 128 up (arrows, function
// keys) must pass through, not index past the table.
#include "check_util.h"
#include "../hu_french.h"

static int tr (int ch)
{
    return (unsigned char) ForeignTranslation ((unsigned char) ch);
}

int main ()
{
    // The table's edges.
    check_eq_int (tr (0), 0, "key 0 maps to itself");
    check_eq_int (tr (31), 31, "control codes map to themselves");
    check_eq_int (tr (127), 127, "the last table entry (127) maps to itself");

    // From 128 up the key passes through untouched, as HU_Responder's
    // unsigned char reads it back.
    check_eq_int (tr (128), 128, "key 128, the first past the table, passes through");
    check_eq_int (tr (0xac), 0xac, "an arrow key code passes through");
    check_eq_int (tr (255), 255, "key 255 passes through");

    // The AZERTY swaps, both cases (lower case maps to the capital).
    check_eq_int (tr ('a'), 'Q', "'a' types Q");
    check_eq_int (tr ('q'), 'A', "'q' types A");
    check_eq_int (tr ('z'), 'W', "'z' types W");
    check_eq_int (tr ('w'), 'Z', "'w' types Z");
    check_eq_int (tr ('m'), ',', "'m' types a comma");
    check_eq_int (tr (';'), 'M', "';' types M");
    check_eq_int (tr ('A'), 'Q', "'A' types Q");
    check_eq_int (tr ('W'), 'Z', "'W' types Z");

    // Letters AZERTY leaves alone, digits and space.
    check_eq_int (tr ('b'), 'B', "'b' types B");
    check_eq_int (tr ('5'), '5', "digits map to themselves");
    check_eq_int (tr (' '), ' ', "space maps to itself");
    check_eq_int (tr (','), ';', "',' types a semicolon");

    return check_summary ("hu_french_test");
}
