// Behaviour test for check_glibc_floor in packaging/appimage-floor.sh, which stops a
// release whose AppImage holds a file needing a newer glibc than the floor (DOOM-0823).
// The real script is run on real ELF files: this test's own binary, which needs some
// glibc version, so no floor of 2.0 can pass it.
#include "check_util.h"

#include <cstdlib>
#include <string>
#include <sys/wait.h>

static std::string self;

// Exit status of check_glibc_floor <args>.
static int floor_check (const std::string& args)
{
    const std::string cmd = "bash -c '. \"$1\"; shift; check_glibc_floor \"$@\"' _ \""
	DOOM_TESTS_ROOT "/../packaging/appimage-floor.sh\" " + args + " >/dev/null 2>&1";
    const int rc = std::system (cmd.c_str ());
    return WIFEXITED (rc) ? WEXITSTATUS (rc) : -1;
}

int main (int, char** argv)
{
    self = "\"" + std::string (argv[0]) + "\"";

    check_eq_int (floor_check ("99.0 " + self), 0, "a file within the floor passes");
    check_eq_int (floor_check ("2.0 " + self), 1, "a file needing a newer glibc fails");
    check_eq_int (floor_check ("2.0 " DOOM_TESTS_ROOT "/Makefile " + self), 1,
		  "one file over the floor fails the lot");
    check_eq_int (floor_check ("99.0 " DOOM_TESTS_ROOT "/Makefile"), 1,
		  "nothing to check is a failure, not a pass");

    return check_summary ("appimage_floor_test");
}
