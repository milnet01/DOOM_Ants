// Behaviour test for the growing intercept list in p_maputl.c (DOOM-0522):
// P_InterceptRoom and P_NewIntercept. Every hitscan shot, use press and sight
// trace lists what it crosses here. The list starts at FIRSTINTERCEPTS and
// doubles; each growth may move the block, so intercept_p must be rebased onto
// the new one, and a failed growth must hand back NULL and keep what is listed.
//
// Single-TU include of p_maputl.c. realloc is swapped for a test version that
// always moves the block and keeps the old one alive and poisoned, so a missed
// rebase reads poison instead of happening to work; it can also be told to fail.
// Everything else p_maputl.c links against is stubbed and not reached.
#include "check_util.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

// ---- realloc under test control ----
static bool		realloc_fails;
static int		realloc_calls;
static std::vector<void*>	retired;	// moved-from blocks, freed at the end

// Slack after each block, so a write one past the end lands in memory the
// test owns and shows up as a failed check, not heap damage.
#define SLACK_BYTES	(64 * 1024)

static void* test_realloc (void* old, size_t size)
{
    static std::vector<std::pair<void*, size_t>>	sizes;

    realloc_calls++;
    if (realloc_fails)
	return NULL;

    void*	grown = std::calloc (1, size + SLACK_BYTES);
    if (old)
    {
	for (auto& s : sizes)
	    if (s.first == old)
	    {
		std::memcpy (grown, old, s.second < size ? s.second : size);
		std::memset (old, 0xDD, s.second);
	    }
	retired.push_back (old);
    }
    sizes.push_back ({ grown, size });
    return grown;
}

// p_maputl.c is C: realloc's void* converts silently there, not in C++.
struct VoidPtr { void* p; template<class T> operator T*() const { return (T*)p; } };
#define realloc(p, n) (VoidPtr{test_realloc (p, n)})

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wwrite-strings"
#include "../p_maputl.c"
#pragma GCC diagnostic pop
#undef realloc

// ---- Stubs for what p_maputl.c links against ----
fixed_t FixedMul (fixed_t a, fixed_t b) { return (fixed_t)(((long long) a * b) >> FRACBITS); }
fixed_t FixedDiv (fixed_t, fixed_t) { return 0; }
fixed_t		bmaporgx, bmaporgy;
int		bmapwidth, bmapheight;
mobj_t**	blocklinks;
short*		blockmap;
int		blockmapsize;
short*		blockmaplump;
int		numlines;
line_t*		lines;
int		validcount;
subsector_t* R_PointInSubsector (fixed_t, fixed_t) { return NULL; }

// ---- Cases ----
static std::vector<fixed_t>	visited;

static boolean record_frac (intercept_t* in)
{
    visited.push_back (in->frac);
    return true;
}

// Append count intercepts, frac = first + step*i, alternating line and thing.
// False if any came back out of place or NULL.
static bool append (int count, fixed_t first, fixed_t step)
{
    bool	ok = true;

    for (int i = 0; i < count; i++)
    {
	intercept_t* const	in = P_NewIntercept (first + step*i, (i & 1) == 0);
	if (in == NULL || in + 1 != intercept_p || in < intercepts)
	    ok = false;
    }
    return ok;
}

// Every entry from 0 to count holds the frac and kind append gave it.
static bool entries_intact (int count, fixed_t first, fixed_t step)
{
    for (int i = 0; i < count; i++)
	if (intercepts[i].frac != first + step*i || intercepts[i].isaline != ((i & 1) == 0))
	    return false;
    return true;
}

int main ()
{
    const int	big = FIRSTINTERCEPTS*8 + 3;	// past three doublings

    // The first trace: no list yet, so the first intercept allocates one.
    intercept_p = intercepts;
    check (append (1, 0, 0), "the first intercept of the first trace is listed");
    check_eq_int (realloc_calls, 1, "the first intercept allocates the list once");
    check_eq_int (maxintercepts, FIRSTINTERCEPTS, "the first list holds FIRSTINTERCEPTS");

    // A crowded trace: grow past FIRSTINTERCEPTS several times.
    intercept_p = intercepts;
    check (append (big, 1000, 7), "every intercept of a crowded trace is listed in place");
    check_eq_int (intercept_p - intercepts, big, "intercept_p ends one past the last entry, on the grown list");
    check (entries_intact (big, 1000, 7), "entries listed before each growth survive the move");
    check_eq_int (maxintercepts, FIRSTINTERCEPTS*16, "the list doubled to the first size past the count");
    check_eq_int (realloc_calls, 5, "the list grew four more times, once per doubling");

    // The next trace reuses the grown list without growing it.
    intercept_p = intercepts;
    check (append (big, 0, 1), "a second crowded trace is listed");
    check_eq_int (realloc_calls, 5, "a second trace of the same size does not grow the list");

    // P_TraverseIntercepts over a grown list visits nearest first.
    intercept_p = intercepts;
    append (big, big*10, -10);
    visited.clear ();
    check (P_TraverseIntercepts (record_frac, MAXINT), "a traverse over the grown list runs to the end");
    {
	bool	ascending = (int) visited.size () == big;
	for (size_t i = 1; i < visited.size (); i++)
	    if (visited[i - 1] > visited[i])
		ascending = false;
	check (ascending, "a traverse visits every entry of the grown list, nearest first");
    }

    // Memory runs out with the list full: NULL, nothing moved, nothing lost.
    intercept_p = intercepts;
    append (maxintercepts, 5, 3);
    {
	intercept_t* const	full = intercept_p;
	const int		before = maxintercepts;

	realloc_fails = true;
	check (P_NewIntercept (1, true) == NULL, "with no memory to grow, P_NewIntercept returns NULL");
	check (P_NewIntercept (1, true) == NULL, "and keeps returning NULL while memory stays short");
	realloc_fails = false;
	check (intercept_p == full, "a failed growth leaves intercept_p where it was");
	check_eq_int (maxintercepts, before, "a failed growth leaves the size alone");
	check (entries_intact (before, 5, 3), "a failed growth keeps every entry already listed");
	check (P_NewIntercept (1, true) == intercepts + before, "once memory is back, the next intercept is listed after them");
    }

    for (void* p : retired)
	std::free (p);
    return check_summary ("intercept_list_test");
}
