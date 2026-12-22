// rb_argparse_test.cpp — a malformed -rtview / -rippletime value must leave the
// setting at its default, not silently parse as 0.
//
// Rationale. Found by check-code (finding F12): RB_ApplyTierRt in r_backend.c read
// `-rtview` with a bare `atoi(myargv[p + 1])`, and the ripple-clock override in
// r_vulkan.cpp read `-rippletime` with a bare `(float)atof(myargv[p + 1])`.
// Neither C function has a way to
// report failure — `atoi("banana")` and `atof("banana")` both return 0, exactly
// as if the player had typed "-rtview 0" / "-rippletime 0" on purpose. r_backend.c
// happens to treat 0 as a legal rtview index, so a typo silently jumps to a
// different debug view than the default the player expected. Range checking (is
// 0..6, is >= 0.0) does not catch this, because 0 is a value *inside* both valid
// ranges — the corruption is invisible to the caller's own guard. This is the
// same failure `docs/specs/DOOM-0026-renderer-backend.md` INV-3 already names
// for the renderer-backend config value: "never errors, never a blank screen" —
// a bad value must resolve to the default, not to whatever byte pattern the
// parser happened to produce.
//
// Scope. This file locks the CONTRACT of the two helpers, not the call sites.
// Both call sites now call them (RB_ApplyTierRt in r_backend.c, the ripple-clock
// override in r_vulkan.cpp), and each keeps its own RANGE test — 0..6 for rtview,
// >= 0.0 for rippletime — which is deliberately not exercised here. These two
// functions decide well-formed vs malformed and nothing else.
//
// The one place that line moves is a value no range test CAN judge, because the
// wrong value lands inside the valid range. Overflow and non-finiteness are both
// that, so both are the header's business and are locked below. The header's
// preamble carries the reasoning and the measurement (DOOM-0405).
//
// Invariants:
//   INV-1: A string that is wholly a valid integer (optional sign, at least one
//          digit, nothing else but spaces around it) is accepted: the parser
//          returns 1 and writes the value to *out.
//   INV-2: A string that is not wholly a valid integer — empty, whitespace-only,
//          non-numeric, numeric with trailing garbage (e.g. "3abc", which atoi()
//          silently reads as 3), or outside the range of int — is refused: the
//          parser returns 0 and *out is left untouched. The out-of-range half is
//          inert on LP64, where the int-bounds test already catches it, and live
//          on LLP64, where strtol saturates to LONG_MAX and that test passes.
//   INV-3: A string that is wholly a float strtod reads (optional sign, digits,
//          at most one '.', an optional exponent, spaces around it) is accepted:
//          the parser returns 1 and writes the value to *out. A value that UNDERFLOWS is accepted too — it is wholly
//          a number and 0.0 is its correct float — even though strtod reports it
//          in errno exactly as it reports an overflow.
//   INV-4: A string that is not wholly a valid float — empty, whitespace-only,
//          non-numeric, a lone sign, multiple decimal points, numeric with
//          trailing garbage (e.g. "3.5xyz", which atof() silently reads as 3.5),
//          or wholly numeric but not FINITE once narrowed to float — is refused:
//          the parser returns 0 and *out is left untouched. The last case covers
//          "inf", "infinity" and "nan", which strtod consumes wholly; "1e999",
//          which overflows the double; and "1e300", which is a finite double and
//          is inf by the time the caller receives it.
//
// Build/run: `make test` (from linuxdoom-1.10/). No WAD or GPU needed.
#include "check_util.h"

#include "../rb_argparse.h"

namespace {

// check_eq_int (check_util.h) only takes long; add the float sibling so a
// mismatch prints what was actually written to *out, not just that it differed.
[[maybe_unused]] static void check_eq_float(float got, float want, const char* what)
{
    if (got != want)
    {
        std::printf("  FAIL: %s (got %f, want %f)\n", what, (double)got, (double)want);
        g_failures++;
    }
}

// Sentinel values a malformed call must NOT disturb. Chosen well away from 0 —
// the value atoi()/atof() silently produce for garbage input — so a helper that
// (bug) always writes *out shows up as a mismatch against the sentinel rather
// than by accident matching it.
const int   kIntSentinel   = 777;
const float kFloatSentinel = 777.5f;

void case_int_well_formed_accepted()
{
    int out = 0;

    out = kIntSentinel;
    check(RB_ParseIntArg("0", &out) == 1, "INV-1: \"0\" is accepted");
    check_eq_int(out, 0, "INV-1: \"0\" parses to 0");

    out = kIntSentinel;
    check(RB_ParseIntArg("42", &out) == 1, "INV-1: \"42\" is accepted");
    check_eq_int(out, 42, "INV-1: \"42\" parses to 42");

    out = kIntSentinel;
    check(RB_ParseIntArg("-17", &out) == 1, "INV-1: \"-17\" is accepted");
    check_eq_int(out, -17, "INV-1: \"-17\" parses to -17");

    // The extremes are LEGAL ints and must be accepted. A guard spelled
    // -2147483647 rejects INT_MIN and drops the caller to its default -- the
    // same silent wrong value this header exists to stop, pointed the other
    // way. This case is what makes that spelling go red.
    out = kIntSentinel;
    check(RB_ParseIntArg("-2147483648", &out) == 1, "INV-1: INT_MIN is accepted");
    check_eq_int(out, -2147483648LL, "INV-1: \"-2147483648\" parses to INT_MIN");

    out = kIntSentinel;
    check(RB_ParseIntArg("2147483647", &out) == 1, "INV-1: INT_MAX is accepted");
    check_eq_int(out, 2147483647, "INV-1: \"2147483647\" parses to INT_MAX");

    // Surrounding space, as a shell passes a quoted " 3 ": strtol skips the
    // leading space and the parser skips the trailing one.
    out = kIntSentinel;
    check(RB_ParseIntArg(" 3 ", &out) == 1, "INV-1: \" 3 \" is accepted");
    check_eq_int(out, 3, "INV-1: \" 3 \" parses to 3");
}

// The headline case: exactly the failure mode the bug report names. A typo'd
// -rtview value must not silently become 0 -- it must be refused so the caller
// keeps rb_rtdebug at its default.
void case_int_malformed_refused()
{
    const char* bad[] = { nullptr, "", "   ", "banana", "3abc", "12.5", "--5", "5-5",
                          "9999999999", "-9999999999",
                          "99999999999999999999999999",
                          // Between INT_MAX and LONG_MAX. This is the input that
                          // proves BOTH halves of the int guard are load-bearing:
                          // on LP64 it fits a long, so errno stays clear and only
                          // the bounds comparison refuses it; on LLP64 it
                          // saturates, so the comparison cannot see it and only
                          // errno does. Drop either check and this case goes red
                          // on exactly one of the two targets.
                          "3000000000", "-3000000000" };
    for (const char* s : bad)
    {
        char msg[128];
        int out = kIntSentinel;
        int rc = RB_ParseIntArg(s, &out);
        const char* shown = s ? s : "(null)";
        std::snprintf(msg, sizeof msg,
                      "INV-2: malformed int \"%s\" is refused (rc == 0, got rc=%d)", shown, rc);
        check(rc == 0, msg);
        std::snprintf(msg, sizeof msg,
                      "INV-2: malformed int \"%s\" leaves *out untouched", shown);
        check_eq_int(out, kIntSentinel, msg);
    }
}

void case_float_well_formed_accepted()
{
    float out = 0.0f;

    out = kFloatSentinel;
    check(RB_ParseFloatArg("0", &out) == 1, "INV-3: \"0\" is accepted");
    check_eq_float(out, 0.0f, "INV-3: \"0\" parses to 0.0");

    out = kFloatSentinel;
    check(RB_ParseFloatArg("3.5", &out) == 1, "INV-3: \"3.5\" is accepted");
    check_eq_float(out, 3.5f, "INV-3: \"3.5\" parses to 3.5");

    out = kFloatSentinel;
    check(RB_ParseFloatArg("-2.25", &out) == 1, "INV-3: \"-2.25\" is accepted");
    check_eq_float(out, -2.25f, "INV-3: \"-2.25\" parses to -2.25");

    // Underflow is not malformed. strtod sets ERANGE here, but the value is
    // wholly a number and its float is 0.0 -- the right answer. Refusing it
    // would leave the caller on its default instead of the ~0 that was asked
    // for, which is the same class of silent wrong value this header exists to
    // stop, pointed the other way.
    out = kFloatSentinel;
    check(RB_ParseFloatArg("1e-999", &out) == 1, "INV-3: underflowing \"1e-999\" is accepted");
    check_eq_float(out, 0.0f, "INV-3: \"1e-999\" parses to 0.0");

    // Surrounding space, as a shell passes a quoted " 3 ".
    out = kFloatSentinel;
    check(RB_ParseFloatArg(" 3 ", &out) == 1, "INV-3: \" 3 \" is accepted");
    check_eq_float(out, 3.0f, "INV-3: \" 3 \" parses to 3.0");
}

// The other headline case: a typo'd -rippletime value must not silently become
// 0.0, which the r_vulkan.cpp guard (>= 0.0f) would then happily accept.
void case_float_malformed_refused()
{
    const char* bad[] = { nullptr, "", "   ", "banana", "3.5xyz", "1.2.3", "-", "xyz",
                          "inf", "-inf", "infinity", "nan", "-nan",
                          "1e999", "-1e999", "1e300", "-1e300" };
    for (const char* s : bad)
    {
        char msg[128];
        float out = kFloatSentinel;
        int rc = RB_ParseFloatArg(s, &out);
        const char* shown = s ? s : "(null)";
        std::snprintf(msg, sizeof msg,
                      "INV-4: malformed float \"%s\" is refused (rc == 0, got rc=%d)", shown, rc);
        check(rc == 0, msg);
        std::snprintf(msg, sizeof msg,
                      "INV-4: malformed float \"%s\" leaves *out untouched", shown);
        check_eq_float(out, kFloatSentinel, msg);
    }
}

}  // namespace

int main()
{
    case_int_well_formed_accepted();
    case_int_malformed_refused();
    case_float_well_formed_accepted();
    case_float_malformed_refused();
    return check_summary("rb_argparse");
}
