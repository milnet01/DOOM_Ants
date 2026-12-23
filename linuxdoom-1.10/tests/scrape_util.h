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

// The directive word on the line that starts at `ls` ("if", "endif", ...), or "" when the
// line is not a preprocessor directive.
static std::string scrape_directive(const std::string& s, size_t ls)
{
    size_t i = ls;
    while (i < s.size() && (s[i] == ' ' || s[i] == '\t')) i++;
    if (i >= s.size() || s[i] != '#') return std::string();
    i++;
    while (i < s.size() && (s[i] == ' ' || s[i] == '\t')) i++;
    const size_t w = i;
    while (i < s.size() && std::isalpha((unsigned char)s[i])) i++;
    return s.substr(w, i - w);
}

// At `i`, the '#' of an `#if 0` line: blank the dead branch up to its #else, #elif or
// #endif, counting nested #if. The conditional directive lines stay, so a scrape that
// walks them still sees them balanced; a #define inside is blanked like code. Returns where scanning goes on.
static size_t scrape_blank_if0(const std::string& s, std::string& o, size_t i)
{
    size_t ls = i;
    while (ls > 0 && (s[ls - 1] == ' ' || s[ls - 1] == '\t')) ls--;
    if ((ls > 0 && s[ls - 1] != '\n') || scrape_directive(s, i) != "if") return i + 1;
    size_t z = s.find("if", i) + 2;
    while (z < s.size() && (s[z] == ' ' || s[z] == '\t')) z++;
    if (z >= s.size() || s[z] != '0' || (z + 1 < s.size() && (std::isalnum((unsigned char)s[z + 1]) || s[z + 1] == '_' || s[z + 1] == '.')))
        return i + 1;
    for (i = z + 1; i < s.size() && s[i] != '\n'; i++) o[i] = ' ';   // a comment after the 0
    int depth = 1;
    while (i < s.size())
    {
        ls = i + 1;                                     // the next line
        const std::string d = scrape_directive(s, ls);
        if (d == "if" || d == "ifdef" || d == "ifndef") depth++;
        else if (d == "endif" && --depth == 0) return ls;
        else if ((d == "else" || d == "elif") && depth == 1) return ls;
        const bool cond = d == "if" || d == "ifdef" || d == "ifndef" || d == "else" || d == "elif" || d == "endif";
        for (i = ls; i < s.size() && s[i] != '\n'; i++) if (!cond) o[i] = ' ';
    }
    return i;
}

// Blank // and /* */ comments and the dead branch of an `#if 0`; with `literals`, string
// and character literals too. A // inside a string is not a comment. Length and newlines
// are kept.
static std::string scrape_blank(const std::string& s, bool literals)
{
    std::string o = s;
    size_t i = 0;
    while (i < s.size())
    {
        if (s[i] == '#')
            i = scrape_blank_if0(s, o, i);
        else if (s[i] == '/' && i + 1 < s.size() && s[i + 1] == '/')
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

// The file with comments blanked: the text a scrape test searches.
[[maybe_unused]] static std::string scrape_read_stripped(const std::string& path)
{
    return scrape_strip_comments(scrape_read(path));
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

// `x` with every whitespace character removed, so a check can match an
// expression however it is spaced.
[[maybe_unused]] static std::string nows(const std::string& x)
{
    std::string c;
    for (char ch : x) if (!std::isspace((unsigned char)ch)) c += ch;
    return c;
}

// Braces of the first DEFINITION of `name` at or after `from`: the occurrence whose
// next token is '(' and whose parameter list is followed by '{'. A call or a prototype
// does not match. *open and *close are the two braces.
static bool scrape_def_braces(const std::string& src, const char* name, size_t from,
                              size_t* open, size_t* close)
{
    const std::string key(name);
    size_t at = from;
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
        *open = i;
        depth = 0;
        for (; i < src.size(); i++)
        {
            if (src[i] == '{') depth++;
            else if (src[i] == '}' && --depth == 0) { *close = i; return true; }
        }
    }
    return false;
}

// Body (between the braces) of the DEFINITION of `name`; search stripped text. A
// second definition (one per #ifdef branch, say) is a failure: only the first body
// would be checked, so a scrape could pass while the other branch breaks it.
[[maybe_unused]] static bool scrape_body_of(const std::string& src, const char* name, std::string* body)
{
    size_t open, close;
    if (!scrape_def_braces(src, name, 0, &open, &close)) return false;
    *body = src.substr(open + 1, close - open - 1);
    size_t open2, close2;
    if (scrape_def_braces(src, name, close + 1, &open2, &close2))
    {
        std::printf("  FAIL: %s is defined more than once; a scrape reads only the first body\n", name);
        g_failures++;
    }
    return true;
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
