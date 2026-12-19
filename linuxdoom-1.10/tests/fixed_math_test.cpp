// Behaviour test for the 16.16 fixed-point helpers in m_fixed.c: FixedMul,
// FixedDiv and FixedDiv2. The renderer and the playsim divide and multiply
// through these on every tic, and demo sync depends on each result to the bit,
// so the cases below pin the exact values, including the odd ones vanilla gives.
//
// Single-TU include. m_fixed.c needs only I_Error from the platform layer; the
// stub records the call and jumps back to the case that made it.
#include "check_util.h"

#include <csetjmp>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wwrite-strings"
#include "../m_fixed.c"
#pragma GCC diagnostic pop

static std::jmp_buf	error_jump;
static bool		error_armed;	// set only inside div2_errors
static int		errors_raised;
static const char*	last_error;	// the format I_Error was last called with

void I_Error (char* error, ...)
{
    errors_raised++;
    last_error = error;
    if (!error_armed)
    {
	std::printf ("  FAIL: unexpected I_Error: %s\n", error);
	check_summary ("fixed_math_test");
	std::exit (1);
    }
    std::longjmp (error_jump, 1);
}

// FixedDiv2 through the stub: true when it called I_Error.
static bool div2_errors (fixed_t a, fixed_t b)
{
    const int	before = errors_raised;

    error_armed = true;
    if (setjmp (error_jump) == 0)
	(void) FixedDiv2 (a, b);
    error_armed = false;
    return errors_raised != before;
}

int main ()
{
    // FixedMul: the 64-bit product shifted down 16, so it floors, not truncates.
    check_eq_int (FixedMul (3*FRACUNIT, 2*FRACUNIT), 6*FRACUNIT, "FixedMul 3.0 * 2.0 is 6.0");
    check_eq_int (FixedMul (-3*FRACUNIT, 2*FRACUNIT), -6*FRACUNIT, "FixedMul -3.0 * 2.0 is -6.0");
    check_eq_int (FixedMul (FRACUNIT/2, FRACUNIT/2), FRACUNIT/4, "FixedMul 0.5 * 0.5 is 0.25");
    check_eq_int (FixedMul (1, 1), 0, "FixedMul of the two smallest positives floors to 0");
    check_eq_int (FixedMul (-1, 1), -1, "FixedMul of -1 and 1 raw units floors to -1, not 0");
    check_eq_int (FixedMul (MAXINT, FRACUNIT), MAXINT, "FixedMul by 1.0 keeps MAXINT");
    check_eq_int (FixedMul (MININT, FRACUNIT), MININT, "FixedMul by 1.0 keeps MININT");
    // A product past 16.16 keeps its low 32 bits, as the 1997 code did.
    check_eq_int (FixedMul (0x10000*0x100, 0x10000*0x100), 0,
		  "FixedMul 256.0 * 256.0 wraps to 0 (65536.0 has no 16.16 form)");

    // FixedDiv's guard: (abs(a)>>14) >= abs(b) saturates. With a = 1.0 the
    // guard value is 4, so b = 4 saturates and b = 5 divides.
    check_eq_int (FixedDiv (FRACUNIT, 4), MAXINT, "FixedDiv 1.0 / 4 raw units saturates (guard boundary, equal)");
    check_eq_int (FixedDiv (FRACUNIT, 5), 858993459, "FixedDiv 1.0 / 5 raw units divides (one past the guard)");
    check_eq_int (FixedDiv (-FRACUNIT, 4), MININT, "a negative dividend saturates to MININT");
    check_eq_int (FixedDiv (FRACUNIT, -4), MININT, "a negative divisor saturates to MININT");
    check_eq_int (FixedDiv (-FRACUNIT, -4), MAXINT, "two negatives saturate to MAXINT");
    check_eq_int (FixedDiv (6*FRACUNIT, 3*FRACUNIT), 2*FRACUNIT, "FixedDiv 6.0 / 3.0 is 2.0");
    check_eq_int (FixedDiv (-FRACUNIT, 3*FRACUNIT), -21845, "FixedDiv -1.0 / 3.0 truncates toward zero");

    // b = 0 never reaches FixedDiv2: abs(a)>>14 >= 0 always holds.
    check_eq_int (FixedDiv (0, 0), MAXINT, "FixedDiv 0 / 0 saturates to MAXINT");
    check_eq_int (FixedDiv (1, 0), MAXINT, "FixedDiv by zero with a positive dividend is MAXINT");
    check_eq_int (FixedDiv (-1, 0), MININT, "FixedDiv by zero with a negative dividend is MININT");

    // MININT operands: abs(MININT) wraps to MININT (built -fno-strict-overflow,
    // as the engine is), so the guard reads a negative number. Vanilla does the
    // same; these lock the values demos were recorded with.
    check_eq_int (FixedDiv (MININT, MININT), MAXINT, "FixedDiv MININT / MININT saturates to MAXINT");
    check_eq_int (FixedDiv (FRACUNIT, MININT), MININT,
		  "FixedDiv 1.0 / MININT saturates (abs of the divisor wraps negative)");
    check_eq_int (FixedDiv (MININT, 2*FRACUNIT), MININT/2, "FixedDiv MININT / 2.0 slips past the guard and divides");

    // FixedDiv2's own range check: -32768.0 fits, +32768.0 does not.
    check (!div2_errors (-32768, 1), "FixedDiv2 -32768 / 1 raw unit (exactly MININT) is in range");
    check_eq_int (FixedDiv2 (-32768, 1), MININT, "FixedDiv2 -32768 / 1 raw unit is MININT");
    check (div2_errors (32768, 1), "FixedDiv2 +32768 / 1 raw unit (2^31) is out of range and calls I_Error");
    check (div2_errors (MININT, 1), "FixedDiv2 MININT / 1 raw unit is out of range and calls I_Error");
    // FixedDiv has already saturated b = 0, so FixedDiv2's error is a range error.
    check (last_error && std::strstr (last_error, "out of range"),
	   "FixedDiv2's error says the quotient is out of range");
    check (!div2_errors (32767, 1), "FixedDiv2 32767 / 1 raw unit is in range");

    return check_summary ("fixed_math_test");
}
