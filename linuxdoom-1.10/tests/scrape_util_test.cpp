// scrape_util_test.cpp — the comment and literal blanking every source-scrape test relies on.
//
// A regression in scrape_blank would not fail any one scrape test: it would make them all
// pass on code that is commented out. So its rules are pinned here on known inputs:
// a // inside a string is not a comment, a /* */ may span lines, an escaped quote does not
// close a string, and blanking keeps length and newlines so offsets and line numbers hold.
//
// Build/run: `make test` (from linuxdoom-1.10/). No WAD, no GPU, no display.
#include "check_util.h"
#include "scrape_util.h"

#include <cstdio>
#include <string>

int main()
{
    // A // comment is blanked to the end of its line; the newline and the next line stay.
    check_eq_str(scrape_strip_comments("a; // b(\nc;"), "a;      \nc;", "a // comment is blanked to its line end");

    // A // inside a string is not a comment: strip_comments keeps the string whole,
    // strip_code blanks its content but keeps the quotes.
    check_eq_str(scrape_strip_comments("f(\"x // y\"); g();"), "f(\"x // y\"); g();",
                 "a // inside a string is not a comment");
    check_eq_str(scrape_strip_code("f(\"x // y\"); g();"), "f(\"      \"); g();",
                 "strip_code blanks a string's content, not its quotes");

    // A /* */ comment spanning lines keeps its newlines; the code after it stays.
    check_eq_str(scrape_strip_comments("a/* b\nc */d"), "a    \n    d", "a /* */ across lines keeps its newline");
    // An unclosed /* blanks to the end of the file.
    check_eq_str(scrape_strip_comments("a /* b"), "a     ", "an unclosed /* blanks to the end");

    // An escaped quote does not close a string, so the // after it is still inside it.
    check_eq_str(scrape_strip_comments("s = \"a\\\"//b\"; t; // c"), "s = \"a\\\"//b\"; t;     ",
                 "an escaped quote does not end the string");
    // A quote character literal does not open a string that would hide the comment.
    check_eq_str(scrape_strip_comments("c = '\"'; // x"), "c = '\"';     ",
                 "a quote in a character literal does not open a string");

    // The dead branch of an #if 0 is blanked, counting nested #if; its #if lines stay,
    // a #define in it does not.
    check_eq_str(scrape_strip_comments("a;\n#if 0 // off\nb;\n#if X\n#define C 1\n#endif\n#endif\nd;"),
                 "a;\n#if 0       \n  \n#if X\n           \n#endif\n#endif\nd;",
                 "an #if 0 block is blanked, nested #if included");
    // An #else after #if 0 is the live branch and stays.
    check_eq_str(scrape_strip_comments("#if 0\nold();\n#else\nnew();\n#endif"),
                 "#if 0\n      \n#else\nnew();\n#endif",
                 "the #else branch of an #if 0 stays");
    // #if 01 or #if 0x1 is not #if 0, and an #if 0 inside a string is not a directive.
    check_eq_str(scrape_strip_comments("#if 0x1\nb;\n#endif"), "#if 0x1\nb;\n#endif", "#if 0x1 is not #if 0");
    check_eq_str(scrape_strip_comments("s = \"#if 0\";\nb;"), "s = \"#if 0\";\nb;", "#if 0 in a string is not a directive");

    // Length is kept, so an offset in the blanked text is the same offset in the source.
    const std::string src = "int a; /* x */ int b; // y\nint c;";
    check_eq_int((long)scrape_strip_code(src).size(), (long)src.size(), "blanking keeps the length");

    // scrape_body_of finds the definition, not a prototype or a call.
    std::string body;
    const std::string fns = scrape_strip_comments("void f(int); void g() { f(1); } void f(int x) { return; }");
    check(scrape_body_of(fns, "f", &body) && body == " return; ", "scrape_body_of skips the prototype and the call");
    check(!scrape_body_of(fns, "h", &body), "scrape_body_of finds no body for an absent name");

    // scrape_call_pos matches the whole token only.
    check(scrape_call_pos("xf(1); f (2);", "f") == 7, "scrape_call_pos skips a longer name that ends in it");

    // A function defined once per #ifdef branch: checking only the first body would
    // pass a scrape the second branch fails, so a second definition is a failure.
    std::printf("  (the next line, a FAIL for two definitions of f, is expected)\n");
    const int beforeTwo = g_failures;
    const std::string twoDefs = scrape_strip_comments("#ifdef A\nvoid f() { a(); }\n#else\nvoid f() { b(); }\n#endif\n");
    const bool foundFirst = scrape_body_of(twoDefs, "f", &body) && body == " a(); ";
    const bool flagged = g_failures == beforeTwo + 1;
    g_failures = beforeTwo;
    check(foundFirst && flagged, "scrape_body_of counts a second definition of the name as a failure");

    // A file that cannot be opened is a failure, never an empty pass.
    std::printf("  (the next line, a FAIL for no_such_file.c, is expected)\n");
    const int before = g_failures;
    const std::string none = scrape_read(DOOM_TESTS_ROOT "/tests/no_such_file.c");
    const bool counted = none.empty() && g_failures == before + 1;
    g_failures = before;
    check(counted, "scrape_read counts a missing file as a failure");

    // scrape_read_stripped is scrape_read then scrape_strip_comments: this file opens with a comment.
    const std::string self = scrape_read_stripped(DOOM_TESTS_ROOT "/tests/scrape_util_test.cpp");
    check(self.compare(0, 3, "   ") == 0 && self.find("int main()") != std::string::npos,
          "scrape_read_stripped reads the file with its comments blanked");

    return check_summary("scrape_util_test");
}
