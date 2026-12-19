// wad_cloexec_test.cpp — DOOM-0764 (C123): the WAD files close across the
// game-select relaunch's exec.
//
// W_AddFile keeps each WAD's descriptor open for the whole run, and the Linux
// relaunch execs a fresh engine in the same process. Without O_CLOEXEC every
// WAD stayed open, unseen, in the new engine, which opens its own. W_AddFile
// needs the zone and the system layer to run, so this reads w_wad.c and checks
// every open() it makes, then checks the flag itself on this platform.
//
// Build/run: `make test` (from linuxdoom-1.10/).
#include "scrape_util.h"

#include <fcntl.h>
#include <unistd.h>

int main()
{
    const std::string src = scrape_strip_code(scrape_read(DOOM_TESTS_ROOT "/w_wad.c"));
    const std::regex open_call("\\bopen\\s*\\(([^;]*)\\)\\s*\\)\\s*==\\s*-1");
    int opens = 0, cloexec = 0;
    for (std::sregex_iterator it(src.begin(), src.end(), open_call), end; it != end; ++it)
    {
        opens++;
        if ((*it)[1].str().find("O_CLOEXEC") != std::string::npos)
            cloexec++;
    }
    check(opens >= 3, "the scrape finds w_wad.c's open() calls");
    check_eq_int(cloexec, opens, "every WAD open in w_wad.c asks for close-on-exec");

    // On Linux the flag is real: a descriptor opened with it is marked FD_CLOEXEC.
    const int fd = open(DOOM_TESTS_ROOT "/w_wad.c", O_RDONLY | O_CLOEXEC);
    check(fd >= 0 && (fcntl(fd, F_GETFD) & FD_CLOEXEC),
          "a file opened with O_CLOEXEC is closed across exec");
    if (fd >= 0)
        close(fd);

    return check_summary("wad_cloexec_test");
}
