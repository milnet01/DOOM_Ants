// start_args_test.cpp — DOOM-0839: start-up flags that misbehaved.
#include <cstring>
#include <string>

#include "../start_args.h"
#include "check_util.h"
#include "scrape_util.h"

static std::string compact(const char* file, const char* function)
{
    const std::string src = scrape_strip_code(scrape_read(std::string(DOOM_TESTS_ROOT) + "/" + file));
    std::string body, out;
    scrape_body_of(src, function, &body);
    for (char c : body)
        if (!std::isspace((unsigned char)c))
            out += c;
    return out;
}

int main()
{
    // The uncapped loop compares gametic with maketic, which count in different
    // units under -dup, and froze the world there.
    check(compact("d_main.c", "D_DoomLoop").find("rendermode!=RB_CLASSIC&&ticdup==1;") != std::string::npos,
          "the uncapped loop runs only when a tic command covers one tic");

    // -turbo's number is optional: a following flag is not it.
    check_eq_int(StartTurboScale("-warp"), 200, "-turbo before another flag keeps its default");
    check_eq_int(StartTurboScale(nullptr), 200, "-turbo at the end keeps its default");
    check_eq_int(StartTurboScale("120"), 120, "-turbo's number is taken");
    check_eq_int(StartTurboScale("1"), 10, "too slow a scale is raised to the floor");
    check_eq_int(StartTurboScale("9999"), 400, "too fast a scale is held to the ceiling");
    check(compact("d_main.c", "D_ParseCdromAndTurbo").find("StartTurboScale(") != std::string::npos,
          "-turbo is read through StartTurboScale");

    // A response file saved with a byte-order mark keeps its first flag.
    const char bom[] = "\xEF\xBB\xBF-iwad";
    check_eq_int(StartBomLength(bom, 8), 3, "a UTF-8 byte-order mark is skipped");
    check_eq_int(StartBomLength("-iwad", 5), 0, "a file without one is read from its start");
    check_eq_int(StartBomLength(bom, 2), 0, "a file shorter than the mark has none");
    check(compact("d_main.c", "FindResponseFile").find("k=StartBomLength(file,size);") != std::string::npos,
          "FindResponseFile starts its first token past the mark");

    return check_summary("start_args");
}
