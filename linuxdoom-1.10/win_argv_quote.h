// win_argv_quote.h — quote one argument for the Windows C runtime's command line.
//
// Windows hands a new process one command-line string, not an argv array:
// _spawnv joins its argv with spaces, and the child's C runtime splits the
// string again. An argument holding a space (an IWAD under
// "C:\Program Files") comes back as two, so D_RelaunchWithIwad quotes each
// argument first. The rules are the Microsoft C runtime's: inside quotes, a
// run of backslashes is literal unless a quote follows it, where each
// backslash and the quote itself need a backslash before them.
//
// No DOOM headers and no I/O, so tests/relaunch_quote_test.cpp calls it.
#ifndef WIN_ARGV_QUOTE_H
#define WIN_ARGV_QUOTE_H

#include <stddef.h>

// Append c to out (size n) at *o, keeping room for the terminator.
static inline int win_quote_put (char* out, size_t n, size_t* o, char c)
{
    if (*o + 1 >= n)
	return 0;
    out[(*o)++] = c;
    return 1;
}

// Write arg into out (size n), quoted when the C runtime would otherwise split
// or drop it. Returns 1, or 0 when the result does not fit in n bytes.
static inline int WinQuoteArg (const char* arg, char* out, size_t n)
{
    const char*	p;
    size_t	o = 0;
    size_t	backslashes;
    size_t	k;
    int		needsquotes = (arg[0] == '\0');

    for (p = arg; *p; p++)
	if (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\v' || *p == '"')
	    needsquotes = 1;

    if (!needsquotes)
    {
	for (p = arg; *p; p++)
	    if (!win_quote_put(out, n, &o, *p))
		return 0;
	out[o] = '\0';
	return 1;
    }

    if (!win_quote_put(out, n, &o, '"'))
	return 0;
    for (p = arg; ; p++)
    {
	backslashes = 0;
	while (*p == '\\')
	{
	    backslashes++;
	    p++;
	}
	// Backslashes before the closing quote or an embedded quote are doubled;
	// an embedded quote also gets one of its own.
	if (*p == '\0' || *p == '"')
	    backslashes *= 2;
	if (*p == '"')
	    backslashes++;
	for (k = 0; k < backslashes; k++)
	    if (!win_quote_put(out, n, &o, '\\'))
		return 0;
	if (*p == '\0')
	    break;
	if (!win_quote_put(out, n, &o, *p))
	    return 0;
    }
    if (!win_quote_put(out, n, &o, '"'))
	return 0;
    out[o] = '\0';
    return 1;
}

#endif
