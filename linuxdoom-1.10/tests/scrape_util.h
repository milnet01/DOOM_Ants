// scrape_util.h — the shared helpers for tests that read engine or shader source.
//
// A source-scrape test proves the engine CALLS a decision a header makes, where the
// caller cannot be linked into a test. Its two traps: a name in a comment counts as a
// use, and a file that fails to open reads as empty, so an absence check passes.
// These helpers close both: scrape_read counts a missing file as a failure, and the
// strippers blank comments (keeping length and newlines, so offsets and line numbers
// hold) before anything is searched.
//
#ifndef DOOM_TESTS_SCRAPE_UTIL_H
#define DOOM_TESTS_SCRAPE_UTIL_H

#include "check_util.h"

#include <cctype>
#include <cstdio>
#include <iterator>
#include <regex>
#include <string>

// The whole file. A file that cannot be opened is a failure, never an empty pass.
[[maybe_unused]] static std::string scrape_read(const std::string& path)
{
    std::FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) { std::printf("  FAIL: cannot open %s\n", path.c_str()); g_failures++; return std::string(); }
    std::string s;
    char buf[65536];
    size_t n;
    while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) s.append(buf, n);
    std::fclose(f);
    return s;
}

// Blank // and /* */ comments; with `literals`, string and character literals too.
// A // inside a string is not a comment. Length and newlines are kept.
static std::string scrape_blank(const std::string& s, bool literals)
{
    std::string o = s;
    size_t i = 0;
    while (i < s.size())
    {
        if (s[i] == '/' && i + 1 < s.size() && s[i + 1] == '/')
            while (i < s.size() && s[i] != '\n') o[i++] = ' ';
        else if (s[i] == '/' && i + 1 < s.size() && s[i + 1] == '*')
        {
            o[i] = o[i + 1] = ' '; i += 2;
            while (i < s.size() && !(s[i] == '*' && i + 1 < s.size() && s[i + 1] == '/'))
            { if (s[i] != '\n') o[i] = ' '; i++; }
            if (i < s.size()) { o[i] = ' '; if (i + 1 < s.size()) o[i + 1] = ' '; i += 2; }
        }
        else if (s[i] == '"' || s[i] == '\'')
        {
            const char q = s[i++];
            while (i < s.size() && s[i] != q && s[i] != '\n')
            {
                if (s[i] == '\\' && i + 1 < s.size()) { if (literals) o[i] = ' '; i++; }
                if (literals && s[i] != '\n') o[i] = ' ';
                i++;
            }
            if (i < s.size()) i++;
        }
        else i++;
    }
    return o;
}

// Comments blanked; string literals kept (a flag name in M_CheckParm("-x") stays).
[[maybe_unused]] static std::string scrape_strip_comments(const std::string& s)
{
    return scrape_blank(s, false);
}

// Comments and string/character literals blanked: a name in a message is not a use.
[[maybe_unused]] static std::string scrape_strip_code(const std::string& s)
{
    return scrape_blank(s, true);
}

[[maybe_unused]] static bool scrape_is_ident(char c)
{
    return std::isalnum((unsigned char)c) || c == '_';
}

[[maybe_unused]] static size_t scrape_skipws(const std::string& s, size_t i)
{
    while (i < s.size() && std::isspace((unsigned char)s[i])) i++;
    return i;
}

// Body (between the braces) of the DEFINITION of `name`: the occurrence whose next
// token is '(' and whose parameter list is followed by '{'. A call or a prototype does
// not match. Search stripped text.
[[maybe_unused]] static bool scrape_body_of(const std::string& src, const char* name, std::string* body)
{
    const std::string key(name);
    size_t at = 0;
    while ((at = src.find(key, at)) != std::string::npos)
    {
        const size_t end = at + key.size();
        const bool whole = (at == 0 || !scrape_is_ident(src[at - 1])) &&
                           (end >= src.size() || !scrape_is_ident(src[end]));
        at = end;
        if (!whole) continue;
        size_t i = scrape_skipws(src, end);
        if (i >= src.size() || src[i] != '(') continue;
        int depth = 0;
        for (; i < src.size(); i++)
        {
            if (src[i] == '(') depth++;
            else if (src[i] == ')' && --depth == 0) { i++; break; }
        }
        i = scrape_skipws(src, i);
        if (i >= src.size() || src[i] != '{') continue;
        const size_t open = i;
        depth = 0;
        for (; i < src.size(); i++)
        {
            if (src[i] == '{') depth++;
            else if (src[i] == '}' && --depth == 0)
            { *body = src.substr(open + 1, i - open - 1); return true; }
        }
    }
    return false;
}

// Position of `name` followed by '(' as a whole token at or after `from`, or npos.
[[maybe_unused]] static size_t scrape_call_pos(const std::string& s, const char* name, size_t from = 0)
{
    const std::string key(name);
    size_t at = from;
    while ((at = s.find(key, at)) != std::string::npos)
    {
        const size_t end = at + key.size();
        const bool whole = (at == 0 || !scrape_is_ident(s[at - 1])) &&
                           (end >= s.size() || !scrape_is_ident(s[end]));
        if (whole) { size_t i = scrape_skipws(s, end); if (i < s.size() && s[i] == '(') return at; }
        at = end;
    }
    return std::string::npos;
}

// Matches of `re` in `s`.
[[maybe_unused]] static int scrape_count(const std::string& s, const std::regex& re)
{
    return (int)std::distance(std::sregex_iterator(s.begin(), s.end(), re), std::sregex_iterator());
}

#endif
