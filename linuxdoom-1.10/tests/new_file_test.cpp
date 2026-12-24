// new_file_test.cpp — DOOM-0840: the screenshot's file name and write.
//
// new_file.h is what M_ScreenShot writes through. A dangling symlink at the next
// name must not block later screenshots or be written through, and a write cut
// short must leave nothing using up a name.
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <string>
#include <sys/resource.h>
#include <sys/stat.h>

#include "../new_file.h"
#include "check_util.h"
#include "scrape_util.h"

static bool there(const std::string& path)
{
    struct stat st;
    return lstat(path.c_str(), &st) == 0;
}

int main()
{
    char tmpl[] = "new_file_test.XXXXXX";
    const std::string dir = mkdtemp(tmpl);
    std::string name = dir + "/DOOM00.pcx";
    const int at = (int)name.size() - 6;
    const std::string first = name, second = dir + "/DOOM01.pcx", target = dir + "/target";
    char buf[4096];
    std::memset(buf, 'x', sizeof buf);

    check(symlink("target", first.c_str()) == 0, "the dangling link is planted");
    check_eq_int(NewFileWriteNumbered(&name[0], at, buf, 16), 1, "a dangling link does not block the write");
    check(name == second && there(second), "the next free name is used and reported");
    check(!there(target), "nothing is written through the link");

    check_eq_int(NewFileWrite(second.c_str(), buf, 4), NEWFILE_TAKEN, "a held name is reported as taken");

    // A file size limit stands in for a full disk: the write comes back short.
    std::signal(SIGXFSZ, SIG_IGN);
    struct rlimit old, small;
    getrlimit(RLIMIT_FSIZE, &old);
    small = old;
    small.rlim_cur = 100;
    setrlimit(RLIMIT_FSIZE, &small);
    const int got = NewFileWriteNumbered(&name[0], at, buf, sizeof buf);
    const std::string cut = name;
    setrlimit(RLIMIT_FSIZE, &old);
    check_eq_int(got, 0, "a short write is a failure");
    check(!there(cut), "a short write leaves no file");

    for (int i = 0; i < 100; i++)
    {
        name[at] = '0' + i / 10;
        name[at + 1] = '0' + i % 10;
        if (!there(name)) NewFileWrite(name.c_str(), buf, 1);
    }
    check_eq_int(NewFileWriteNumbered(&name[0], at, buf, 4), NEWFILE_TAKEN, "all hundred names taken is reported");

    for (int i = 0; i < 100; i++)
    {
        name[at] = '0' + i / 10;
        name[at + 1] = '0' + i % 10;
        std::remove(name.c_str());
    }
    rmdir(dir.c_str());

    const std::string src = scrape_strip_code(
        scrape_read(std::string(DOOM_TESTS_ROOT) + "/m_misc.c"));
    std::string body;
    scrape_body_of(src, "WritePCXfile", &body);
    check(scrape_call_pos(body, "NewFileWriteNumbered") != std::string::npos,
          "WritePCXfile writes through NewFileWriteNumbered");

    return check_summary("new_file");
}
