// start_args_test.cpp — DOOM-0839: start-up flags that misbehaved.
#include <cstring>
#include <string>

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

    return check_summary("start_args");
}
