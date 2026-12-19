// french_text_test.cpp -- the French menu strings in d_french.h.
//
// The nightmare prompt lost the backslash of its "\n", so the dialog printed
// a literal "n" and no blank line before the "press Y or N" line.
#include <cstring>

#include "check_util.h"

// d_french.h is C, where "..."PRESSYN needs no space before the macro.
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wliteral-suffix"
#include "../d_french.h"
#pragma GCC diagnostic pop

int main ()
{
    check (std::strstr (NIGHTMARE, "IMPITOYABLE!\n\n" PRESSYN) != nullptr,
	   "the nightmare prompt ends with a blank line, then the Y/N line");
    check (std::strstr (NIGHTMARE, "!n") == nullptr,
	   "the nightmare prompt prints no stray 'n'");
    return check_summary ("french_text_test");
}
