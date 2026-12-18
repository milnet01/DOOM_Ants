// m_argv_test.cpp — M_CheckParm, the command-line lookup every option uses.
//
// It returns the index of the first argument matching the name, ignoring case,
// or 0 when there is none. argv[0] is the program, never an option, so it is
// skipped and 0 can mean "not found".
//
// The .c is included rather than linked, as m_swap_test.cpp does.
#include <strings.h>	// strcasecmp, which m_argv.c takes from the C library

#include "check_util.h"
#include "../m_argv.c"

int main ()
{
    char	prog[] = "-warp";	// argv[0] that happens to look like an option
    char	a1[] = "-iwad";
    char	a2[] = "doom1.wad";
    char	a3[] = "-WARP";
    char	a4[] = "1";
    char	a5[] = "-warp";
    char*	argv[] = { prog, a1, a2, a3, a4, a5 };

    myargv = argv;
    myargc = 6;

    char	iwad[] = "-iwad";
    char	warp[] = "-warp";
    char	mixed[] = "-IwAd";
    char	nomonsters[] = "-nomonsters";
    char	wad[] = "doom1.wad";
    char	prefix[] = "-iwa";

    check_eq_int (M_CheckParm (iwad), 1, "an option present is found at its index");
    check_eq_int (M_CheckParm (mixed), 1, "the match ignores case");
    check_eq_int (M_CheckParm (warp), 3,
		  "argv[0] is skipped, and the first match, in another case, wins");
    check_eq_int (M_CheckParm (wad), 2, "a plain argument is found like an option");
    check_eq_int (M_CheckParm (nomonsters), 0, "a missing option gives 0");
    check_eq_int (M_CheckParm (prefix), 0, "a prefix of an argument does not match");

    // myargc bounds the search: an argument past it is not seen.
    myargc = 3;
    check_eq_int (M_CheckParm (warp), 0, "arguments past myargc are not searched");

    // A program run with no arguments.
    myargc = 1;
    check_eq_int (M_CheckParm (iwad), 0, "with only argv[0], nothing is found");

    return check_summary ("m_argv_test");
}
