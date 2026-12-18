// config_setdefault_test.cpp — one line of ~/.doomrc applied to the defaults table.
//
// ConfigSetDefault (config_bounds.h) is what M_SetDefault runs for each line. The
// table, not the file, decides a setting's kind, so a value of the wrong kind,
// a malformed number or an unknown name must leave every setting as it was. A
// string value is malloc'd; a key given twice frees the earlier copy but never
// the built-in literal. malloc and free are counted here so a leak, a double
// free or a free of the literal fails a check instead of passing silently.
#include <cstdlib>
#include <cstring>
#include <stdint.h>	// config_bounds.h's own includes, read before malloc
#include <stdio.h>	// and free are renamed below
#include <stdlib.h>
#include <string.h>
#include <set>
#include <string>

static std::set<void*> g_live;		// blocks ConfigSetDefault holds
static int g_bad_frees;			// frees of a block it never allocated
static bool g_fail_malloc;

static void* counted_malloc(size_t n)
{
    if (g_fail_malloc) return nullptr;
    void* p = std::malloc(n);
    g_live.insert(p);
    return p;
}

static void counted_free(void* p)
{
    if (!p) return;
    if (!g_live.erase(p)) { g_bad_frees++; return; }
    std::free(p);
}

#define malloc counted_malloc
#define free counted_free
#include "../config_bounds.h"
#undef malloc
#undef free

#include "check_util.h"
#include "scrape_util.h"

static const char kLiteral[] = "built-in";

static int num, other;
static char* str;

static default_t table[] = {
    { (char*)"num", &num, 5, 0, 0 },
    { (char*)"other", &other, 9, 0, 0 },
    { (char*)"str", (int*)&str, (intptr_t)kLiteral, 0, 0 },
};
static const int kRows = 3;

// Apply `line` (a copy, since ConfigSetDefault writes into it) to `name`.
static int set(const char* name, const std::string& line)
{
    char buf[128];
    std::strncpy(buf, line.c_str(), sizeof buf - 1);
    buf[sizeof buf - 1] = 0;
    return ConfigSetDefault(table, kRows, name, buf);
}

int main()
{
    num = 5; other = 9; str = (char*)kLiteral;

    check(ConfigDefaultIsString(&table[2]) && !ConfigDefaultIsString(&table[0]),
	  "the table decides each setting's kind");

    // --- A number sets a number. ---
    check_eq_int(set("num", "7"), 1, "a number for a number setting is applied");
    check_eq_int(num, 7, "the number lands in its setting");
    check_eq_int(other, 9, "no other setting moves");

    // --- Wrong kind, malformed, unknown: nothing moves, nothing leaks. ---
    check_eq_int(set("num", "\"12\""), 0, "a string for a number setting is refused");
    check_eq_int(num, 7, "a refused string leaves the number as it was");
    check(g_live.empty(), "a refused string's copy is freed");
    check_eq_int(set("str", "12"), 0, "a number for a string setting is refused");
    check(str == kLiteral, "a refused number leaves the string as it was");
    check_eq_int(set("num", "abc"), 0, "a malformed number is refused");
    check_eq_int(num, 7, "a malformed number leaves the setting as it was");
    check_eq_int(set("nosuch", "3"), 0, "an unknown name with a number is ignored");
    check_eq_int(set("nosuch", "\"x\""), 0, "an unknown name with a string is ignored");
    check(num == 7 && other == 9 && str == kLiteral, "an unknown name moves nothing");
    check(g_live.empty(), "an unknown name's string copy is freed");

    // --- Strings: first set, a key given twice, the literal never freed. ---
    check_eq_int(set("str", "\"hello\""), 1, "a string for a string setting is applied");
    check(str != kLiteral && std::strcmp(str, "hello") == 0, "the string is unquoted and copied");
    check_eq_int(g_bad_frees, 0, "the built-in literal is never freed");
    char* first = str;
    check_eq_int(set("str", "\"again\""), 1, "a key given twice is applied again");
    check(std::strcmp(str, "again") == 0, "the second value wins");
    check(g_live.size() == 1 && !g_live.count(first),
	  "the first copy is freed when a key is given twice");
    check_eq_int(g_bad_frees, 0, "no block is freed that was not allocated");

    // --- A line cut by the reader's %99[^\n] keeps its text. ---
    const std::string longtext(98, 'x');
    check_eq_int(set("str", "\"" + longtext), 1, "a string cut before its closing quote is applied");
    check(str && longtext == str, "a string with no closing quote keeps every character");

    // --- Out of memory: reported, and the setting kept. ---
    char* kept = str;
    g_fail_malloc = true;
    check_eq_int(set("str", "\"oom\""), -1, "a string that cannot be copied reports out of memory");
    g_fail_malloc = false;
    check(str == kept, "an out-of-memory string leaves the setting as it was");

    counted_free(str);
    check(g_live.empty() && g_bad_frees == 0, "every block was freed exactly once");

    // M_SetDefault must apply each line through ConfigSetDefault, or the checks
    // above guard nothing the engine runs.
    {
	const std::string src = scrape_strip_code(
	    scrape_read(std::string(DOOM_TESTS_ROOT) + "/m_misc.c"));
	std::string body;
	check(scrape_body_of(src, "M_SetDefault", &body), "m_misc.c defines M_SetDefault");
	check(scrape_call_pos(body, "ConfigSetDefault") != std::string::npos,
	      "M_SetDefault applies the line through ConfigSetDefault");
    }

    return check_summary("config_setdefault");
}
