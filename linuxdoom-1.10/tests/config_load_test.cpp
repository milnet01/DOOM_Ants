// config_load_test.cpp — DOOM-0840: reading a whole ~/.doomrc.
//
// ConfigLoadFile (config_bounds.h) is what M_LoadDefaults reads the config with.
// A bad line is refused by itself and the next one still counts, and a file that
// is there but cannot be read says so, so the game does not save over it.
#include <cstdlib>
#include <cstring>
#include <string>
#include <utility>
#include <vector>
#include <sys/stat.h>
#include <unistd.h>

#include "../config_bounds.h"
#include "check_util.h"
#include "scrape_util.h"

typedef std::vector<std::pair<std::string, std::string> > Lines;
static Lines got;

static void take(const char* name, char* value) { got.push_back({ name, value }); }

// Load a config holding `text`, leaving what it applied in `got`.
static int load(const std::string& dir, const std::string& text)
{
    const std::string path = dir + "/doomrc";
    FILE* f = std::fopen(path.c_str(), "wb");
    std::fwrite(text.data(), 1, text.size(), f);
    std::fclose(f);
    got.clear();
    const int safe = ConfigLoadFile(path.c_str(), take);
    std::remove(path.c_str());
    return safe;
}

static bool is(const Lines& want) { return got == want; }

int main()
{
    char tmpl[] = "config_load_test.XXXXXX";
    const std::string dir = mkdtemp(tmpl);

    check_eq_int(load(dir, "a\t\t1\n\n  b \t\"two words\"\nc 3"), 1, "a good file is safe to save over");
    check(is({ { "a", "1" }, { "b", "\"two words\"" }, { "c", "3" } }),
          "names and values are split, blank lines skipped, the last line needs no newline");

    load(dir, "a \"x\" \r\nb 2\t \n");
    check(is({ { "a", "\"x\"" }, { "b", "2" } }),
          "spaces and a CR after a value are not part of it");

    load(dir, "a\nb 2\nc \t\nd 4\n");
    check(is({ { "b", "2" }, { "d", "4" } }),
          "a name with no value is refused without taking the next line");

    load(dir, "a \"" + std::string(200, 'y') + " tail\"\nb 2\n");
    check(is({ { "b", "2" } }), "an over-long value is refused whole, the next line kept");
    load(dir, "a " + std::string(CONFIG_VALUE_SIZE - 1, '7') + "\nb "
                  + std::string(CONFIG_VALUE_SIZE, '7') + "\n");
    check(got.size() == 1 && got[0].first == "a", "the longest value is kept, one longer refused");
    load(dir, std::string(CONFIG_NAME_SIZE, 'n') + " 1\n" + std::string(9000, ' ') + "a 1\nb 2\n");
    check(is({ { "b", "2" } }), "an over-long name or line is refused");
    load(dir, std::string("a 1\0x\nb 2\n", 10));
    check(is({ { "b", "2" } }), "a line holding a NUL is refused");

    // --- A file that cannot be read is never saved over. ---
    got.clear();
    check_eq_int(ConfigLoadFile((dir + "/none").c_str(), take), 1, "a missing file is safe to create");
    alarm(10);  // a read error that never ends the loop fails here
    check_eq_int(ConfigLoadFile(dir.c_str(), take), 0, "a folder in place of the file is not saved over");
    alarm(0);
    const std::string locked = dir + "/locked";
    std::fclose(std::fopen(locked.c_str(), "w"));
    chmod(locked.c_str(), 0);
    if (geteuid() != 0)
        check_eq_int(ConfigLoadFile(locked.c_str(), take), 0, "an unreadable file is not saved over");
    check(got.empty(), "nothing is applied from a file that cannot be read");
    std::remove(locked.c_str());
    rmdir(dir.c_str());

    const std::string src = scrape_strip_code(
        scrape_read(std::string(DOOM_TESTS_ROOT) + "/m_misc.c"));
    std::string body, nows;
    scrape_body_of(src, "M_LoadDefaults", &body);
    for (char c : body) if (!std::isspace((unsigned char)c)) nows += c;
    check(nows.find("if(!ConfigLoadFile(defaultfile,M_SetDefault))M_NoSaveDefaults=true;")
              != std::string::npos,
          "M_LoadDefaults reads through ConfigLoadFile and keeps a file it could not read");

    return check_summary("config_load");
}
