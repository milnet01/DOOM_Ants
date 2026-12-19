// relaunch_quote_test.cpp — DOOM-0764 (C124): the Windows game-select relaunch
// quotes its arguments, so an IWAD path with a space reaches the new engine whole.
//
// _spawnv joins argv with spaces and the child's C runtime splits the line again.
// split_like_msvcrt below is that split, written from Microsoft's documented
// rules, so each case runs the round trip the relaunch depends on. The scrape at
// the end checks D_RelaunchWithIwad hands _spawnv the quoted copies.
//
// Build/run: `make test` (from linuxdoom-1.10/).
#include "../win_argv_quote.h"
#include "scrape_util.h"

#include <cstring>
#include <string>
#include <vector>

// Split a command line the way the Microsoft C runtime builds argv for
// arguments after the first: whitespace separates outside quotes; 2n
// backslashes before a quote give n and the quote opens or closes; 2n+1 give n
// and a literal quote; backslashes before anything else are literal.
static std::vector<std::string> split_like_msvcrt(const std::string& line)
{
    std::vector<std::string> out;
    size_t i = 0;
    while (true)
    {
        while (i < line.size() && (line[i] == ' ' || line[i] == '\t')) i++;
        if (i >= line.size()) break;
        std::string arg;
        bool inquotes = false;
        while (i < line.size() && (inquotes || (line[i] != ' ' && line[i] != '\t')))
        {
            size_t bs = 0;
            while (i < line.size() && line[i] == '\\') { bs++; i++; }
            if (i < line.size() && line[i] == '"')
            {
                arg.append(bs / 2, '\\');
                if (bs % 2) arg += '"';
                else inquotes = !inquotes;
                i++;
            }
            else
            {
                arg.append(bs, '\\');
                if (i < line.size() && (inquotes || (line[i] != ' ' && line[i] != '\t')))
                    arg += line[i++];
            }
        }
        out.push_back(arg);
    }
    return out;
}

// Quote each argument, join them as _spawnv does, split as the child does.
static std::vector<std::string> round_trip(const std::vector<std::string>& args)
{
    std::string line;
    for (const std::string& a : args)
    {
        char buf[512];
        if (!WinQuoteArg(a.c_str(), buf, sizeof buf))
            return {};
        if (!line.empty()) line += ' ';
        line += buf;
    }
    return split_like_msvcrt(line);
}

static void expect_round_trip(const std::vector<std::string>& args, const char* what)
{
    const std::vector<std::string> back = round_trip(args);
    check(back == args, what);
}

int main()
{
    expect_round_trip({"-iwad", "C:\\Program Files\\DOOM\\doom2.wad"},
                      "an IWAD path with a space reaches the new engine as one argument");
    expect_round_trip({"-iwad", "C:\\Games\\doom.wad"},
                      "a path with no space reaches the new engine unchanged");
    expect_round_trip({"-iwad", "C:\\My Dir\\"},
                      "a trailing backslash before the closing quote survives");
    expect_round_trip({"-iwad", "a\\\"b c"},
                      "a backslash and an embedded quote survive");
    expect_round_trip({"-iwad", ""},
                      "an empty argument stays an argument");
    expect_round_trip({"-iwad", "tab\there"},
                      "an argument holding a tab stays one argument");

    {
        char buf[64];
        check(WinQuoteArg("-iwad", buf, sizeof buf) && std::strcmp(buf, "-iwad") == 0,
              "an argument that needs no quotes is copied as it is");
        check(WinQuoteArg("a b", buf, sizeof buf) && std::strcmp(buf, "\"a b\"") == 0,
              "an argument with a space is wrapped in quotes");
        char small[5];
        check(!WinQuoteArg("a b c", small, sizeof small),
              "a quoted argument that does not fit is refused, not cut short");
        check(!WinQuoteArg("abcde", small, sizeof small),
              "a plain argument that does not fit is refused, not cut short");
        check(WinQuoteArg("abcd", small, sizeof small) && std::strcmp(small, "abcd") == 0,
              "a plain argument that exactly fits is kept");
    }

    // The relaunch hands _spawnv the quoted copies, not the raw argv.
    {
        const std::string src = scrape_read_stripped(DOOM_TESTS_ROOT "/d_main.c");
        std::string body;
        if (scrape_body_of(src, "D_RelaunchWithIwad", &body))
        {
            const size_t quote = scrape_call_pos(body, "WinQuoteArg");
            const size_t spawn = scrape_call_pos(body, "_spawnv");
            check(quote != std::string::npos && spawn != std::string::npos && quote < spawn,
                  "D_RelaunchWithIwad quotes the arguments before _spawnv");
            check(spawn != std::string::npos
                  && body.find("spawnargv", spawn) != std::string::npos
                  && body.find("newargv", spawn) > body.find(';', spawn),
                  "_spawnv is given the quoted arguments");
        }
        else
            check(false, "d_main.c defines D_RelaunchWithIwad");
    }

    return check_summary("relaunch_quote_test");
}
