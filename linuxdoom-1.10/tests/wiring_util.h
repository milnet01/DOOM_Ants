// wiring_util.h — the helpers the wiring tests share (bounds_wiring_test,
// fix_wiring_test, review_wiring_test): read an engine source, cut out a
// function's body, and find a call or a token in it. Search stripped text.
#ifndef DOOM_TESTS_WIRING_UTIL_H
#define DOOM_TESTS_WIRING_UTIL_H

#include "check_util.h"
#include "scrape_util.h"

#include <cctype>
#include <cstdio>
#include <string>

#ifndef DOOM_TESTS_ROOT
#define DOOM_TESTS_ROOT "."
#endif

[[maybe_unused]] static std::string slurp(const std::string& name)
{
    return scrape_read(std::string(DOOM_TESTS_ROOT) + "/" + name);
}

[[maybe_unused]] static size_t tok_pos(const std::string& s, const char* tok)
{
    return s.find(tok);
}

[[maybe_unused]] static bool has_include(const std::string& raw, const char* header)
{
    return raw.find(std::string("#include \"") + header + "\"") != std::string::npos;
}

[[maybe_unused]] static bool get_body(const std::string& file, const std::string& stripped,
                     const char* fn, std::string* body)
{
    if (!scrape_body_of(stripped, fn, body))
    {
        std::printf("  FAIL: cannot find the definition of %s in %s\n", fn, file.c_str());
        g_failures++;
        return false;
    }
    return true;
}

// The call must exist in `body`, and precede the first occurrence of `guarded`
// (a read it is meant to guard) when one is given. A missing guard FAILs, so the
// order check cannot shrink into a presence check.
[[maybe_unused]] static void require_call_before(const std::string& body, const char* fn, const char* call,
                                const char* guarded, const char* what)
{
    const size_t c = scrape_call_pos(body, call);
    if (c == std::string::npos)
    {
        std::printf("  FAIL: %s: %s() does not call %s\n", what, fn, call);
        g_failures++;
        return;
    }
    if (guarded)
    {
        const size_t r = tok_pos(body, guarded);
        if (r == std::string::npos)
        {
            std::printf("  FAIL: %s: %s() has no \"%s\" to guard (test out of date?)\n",
                        what, fn, guarded);
            g_failures++;
        }
        else if (r < c)
        {
            std::printf("  FAIL: %s: %s() reads \"%s\" before it calls %s\n",
                        what, fn, guarded, call);
            g_failures++;
        }
    }
}

// `x` with every whitespace character removed, so a check can match an
// expression however it is spaced.
[[maybe_unused]] static std::string nows(const std::string& x)
{
    std::string c;
    for (char ch : x) if (!std::isspace((unsigned char)ch)) c += ch;
    return c;
}

// `name` as a whole token anywhere (call or not), or npos.
[[maybe_unused]] static size_t whole_tok(const std::string& s, const char* name)
{
    const std::string key(name);
    size_t at = 0;
    while ((at = s.find(key, at)) != std::string::npos)
    {
        const size_t end = at + key.size();
        if ((at == 0 || !scrape_is_ident(s[at - 1])) && (end >= s.size() || !scrape_is_ident(s[end]))) return at;
        at = end;
    }
    return std::string::npos;
}

#endif
