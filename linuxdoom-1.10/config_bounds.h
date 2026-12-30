// config_bounds.h — DOOM-0383: reading a value out of a hand-edited config.
//
// ~/.doomrc is a plain text file the game writes and the user edits, so every
// number in it is untrusted input (docs/standards/security.md). Two things go
// wrong on the way from a line of that file to a global:
//
//   1. The value never parsed. Vanilla called sscanf and ignored its return,
//      into a `parm` that was never initialised -- so a malformed line left the
//      previous line's value in place, or, on the first line of the file,
//      whatever happened to be on the stack. That is how garbage reached
//      settings that are used as array indices.
//
//   2. The value parsed but is out of range. DOOM-0254 clamped four of these;
//      DOOM-0383 is the rest of the table. The key_* settings index
//      gamekeydown[NUMKEYS] every tic (controls.c checks those), mouseb_* index
//      a four-entry array, and the two volumes reach an I_Error that refuses to
//      start the game -- which is unrecoverable from a text file, because the
//      menu is how you would have fixed it.
//
// ConfigUnquote (DOOM-0675) reads a string value's text out of its quotes,
// ConfigSetDefault applies one line of the file to the defaults table, and
// ConfigReadLine and ConfigLoadFile (DOOM-0840) read the file itself.
//
// The decisions live here, rather than inline in m_misc.c, so
// tests/config_bounds_test.cpp can hold the boundary cases against them with no
// config file and no globals -- the same reason level_bounds.h, wad_bounds.h,
// save_bounds.h, net_bounds.h and render_bounds.h exist.
#ifndef CONFIG_BOUNDS_H
#define CONFIG_BOUNDS_H

#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// Parse one config value. Returns 1 and writes *out on success, 0 on a
// malformed value -- in which case *out is 0 rather than indeterminate, so a
// caller that ignores the return still cannot propagate stack garbage.
//
// "0x" selects hex, for a hand-edited file; M_WriteDefaults writes every
// integer in decimal. Everything else goes through %i, which accepts decimal
// and octal.
static inline int ConfigParseInt (const char* text, int* out)
{
    unsigned int	hex;

    *out = 0;

    if (!text || !text[0])
	return 0;

    if (text[0] == '0' && text[1] == 'x')
    {
	// A bare "0x" has no digits and must not read as zero-and-valid.
	if (!text[2])
	    return 0;

	if (sscanf (text + 2, "%x", &hex) != 1)
	    return 0;

	*out = (int) hex;
	return 1;
    }

    return sscanf (text, "%i", out) == 1;
}

// Keep `value` if it is within [lo, hi]; otherwise fall back to `fallback`.
//
// Falling back to the setting's own default rather than to the nearest bound is
// deliberate for anything that names a control: a key index clamped to 255 is
// silently unbound, and the user has no way to tell that from a key that simply
// does not work. Returning the default leaves them a working game.
static inline int ConfigClamp (int value, int lo, int hi, int fallback)
{
    if (value < lo || value > hi)
	return fallback;

    return value;
}

// DOOM-0675: the text of a string value, which the file writes as "text".
// `text` starts with the opening quote. The closing quote is cut only when it
// is there: vanilla cut the last character blind, so "abc lost its c.
// Writes into `text`, and returns the text after the opening quote.
static inline char* ConfigUnquote (char* text)
{
    size_t	len = strlen (text);

    if (len >= 2 && text[len - 1] == '"')
	text[len - 1] = 0;

    return text + 1;
}

// One row of m_misc.c's defaults[] table: a setting's name in the file, the
// global it sets, and its built-in value.
typedef struct
{
    char*	name;
    int*	location;
    intptr_t	defaultvalue;		// holds an int, or a char* for string defaults
    int		shot;			// SHOT_*: what a golden-image run does with it
} default_t;

// What -shotverify and -shotcompare set a row to. A row that leaves the column
// out is SHOT_KEEP and keeps the player's value.
enum { SHOT_KEEP, SHOT_DEFAULT, SHOT_ZERO };

// Set every tagged row, so the player's config cannot change a golden image.
static inline void ConfigPinShot (default_t* defaults, int numdefaults)
{
    int		i;

    for (i=0 ; i<numdefaults ; i++)
	if (defaults[i].shot != SHOT_KEEP)
	    *defaults[i].location = defaults[i].shot == SHOT_ZERO
		? 0 : (int)defaults[i].defaultvalue;
}

// DOOM-0830: the settings that change a 3D frame's cost or look, as a JSON object, for a
// speed record's header: every row a golden image pins, and the ray-tracing and SSAO rows
// it leaves to the run. An object that would not fit is left out whole, as {}.
static inline void ConfigEffectsJson
( const default_t* defaults, int numdefaults, char* out, size_t n )
{
    size_t	used = 0;
    int		i;

    for (i=0 ; i<numdefaults ; i++)
    {
	const default_t* d = &defaults[i];
	if (d->shot == SHOT_KEEP && strncmp (d->name, "rt_", 3) && strcmp (d->name, "ssao"))
	    continue;
	used += (size_t)snprintf (out + used, n - used, "%s\"%s\":%d", used ? "," : "{",
				  d->name, *d->location);
	if (used + 2 > n)
	{
	    used = 0;
	    break;
	}
    }
    snprintf (out + used, n - used, "%s", used ? "}" : "{}");
}

// DOOM-0384: is this setting a string? A setting's KIND is fixed by the table,
// never by the file. defaultvalue holds a char* for a string default, which
// never falls inside the small-int range, so the magnitude decides it. Both the
// seeding loop and the file parser ask here, so the two cannot come to
// different conclusions about the same entry.
static inline int ConfigDefaultIsString (const default_t* d)
{
    return !(d->defaultvalue > -0xfff && d->defaultvalue < 0xfff);
}

// Apply one "name value" line of the config file to `defaults`. A value of the
// wrong kind, a malformed number or an unknown name keeps the setting as it
// was. Returns 1 when a setting was set, 0 when the line was ignored, and -1
// when a string value could not be copied for want of memory (the caller ends
// the game). Writes into strparm.
static inline int ConfigSetDefault (default_t* defaults, int numdefaults,
				    const char* def, char* strparm)
{
    int		i;
    char*	newstring = NULL;
    int		parm = 0;
    int		isstring = 0;

    if (strparm[0] == '"')
    {
	// get a string default
	char*	text = ConfigUnquote (strparm);

	isstring = 1;
	newstring = (char *) malloc(strlen(text) + 1);
	if (!newstring)
	    return -1;
	strcpy(newstring, text);
    }
    // A malformed number is refused, never read as whatever parm held before.
    else if (!ConfigParseInt (strparm, &parm))
    {
	printf ("M_LoadDefaults: ignoring %s -- \"%s\" is not a "
		"number, keeping the default\n", def, strparm);
	return 0;
    }
    for (i=0 ; i<numdefaults ; i++)
	if (!strcmp(def, defaults[i].name))
	{
	    // A pointer written through an int*, or an int through a char*,
	    // corrupts memory, so a value of the wrong kind is refused.
	    if (isstring != ConfigDefaultIsString (&defaults[i]))
	    {
		printf ("M_LoadDefaults: ignoring %s -- expected "
			"%s, keeping the default\n", def,
			ConfigDefaultIsString (&defaults[i])
			    ? "a quoted string" : "a number");
		if (isstring)
		    free (newstring);
		return 0;
	    }
	    if (!isstring)
		*defaults[i].location = parm;
	    else
	    {
		// A key given twice replaces the string an earlier
		// line malloc'd; the built-in default is a literal
		// and is never freed.
		char **slot = (char **)defaults[i].location;

		if (*slot != (char *)defaults[i].defaultvalue)
		    free (*slot);
		*slot = newstring;
	    }
	    return 1;
	}
    // No entry has this name: nothing else owns newstring.
    free (newstring);
    return 0;
}

// The longest name and value a line of the file may carry, each with its NUL.
#define CONFIG_NAME_SIZE	80
#define CONFIG_VALUE_SIZE	100

// What ConfigReadLine found.
typedef enum
{
    CONFIG_END,		// no more lines, or the read failed (ferror)
    CONFIG_PAIR,	// a name and a value
    CONFIG_BLANK,	// an empty line
    CONFIG_BAD		// no value, too long, or holding a NUL
} config_line_t;

// Reads one line and splits it into name and value, so a bad line is refused by
// itself and never takes the next one with it. Spaces and a CR around either
// are dropped. name holds CONFIG_NAME_SIZE bytes and value CONFIG_VALUE_SIZE;
// on CONFIG_BAD, name holds as much of the line's first word as fits.
static inline config_line_t ConfigReadLine (FILE* f, char* name, char* value)
{
    static const char	blanks[] = " \t\r\v\f";
    char		line[CONFIG_NAME_SIZE + CONFIG_VALUE_SIZE + 64];
    char*		p;
    char*		v;
    size_t		len = 0;
    size_t		n;
    int			bad = 0;
    int			c;

    name[0] = value[0] = 0;
    while ((c = getc (f)) != EOF && c != '\n')
    {
	if (c == 0 || len >= sizeof(line) - 1)
	    bad = 1;
	else
	    line[len++] = (char) c;
    }
    // A line cut short by a failed read is not applied.
    if (c == EOF && (ferror (f) || (!len && !bad)))
	return CONFIG_END;

    while (len && strchr (blanks, line[len - 1]))
	len--;
    line[len] = 0;

    p = line + strspn (line, blanks);
    if (!*p && !bad)
	return CONFIG_BLANK;
    n = strcspn (p, blanks);
    snprintf (name, CONFIG_NAME_SIZE, "%.*s", (int) n, p);
    v = p + n + strspn (p + n, blanks);
    if (bad || n >= CONFIG_NAME_SIZE || !*v || strlen (v) >= CONFIG_VALUE_SIZE)
	return CONFIG_BAD;

    strcpy (value, v);
    return CONFIG_PAIR;
}

// Reads the config file at path, handing each good line to apply. Returns 0 when
// something is there that could not be opened or read to its end, and the caller
// must then not save over it. A missing file returns 1.
static inline int ConfigLoadFile (const char* path,
				  void (*apply) (const char* name, char* value))
{
    char		name[CONFIG_NAME_SIZE];
    char		value[CONFIG_VALUE_SIZE];
    config_line_t	got;
    FILE*		f;
    int			whole;

    f = fopen (path, "r");
    if (!f)
    {
	if (errno == ENOENT)
	    return 1;
	printf ("M_LoadDefaults: can't open %s: %s -- settings will not be "
		"saved\n", path, strerror (errno));
	return 0;
    }

    while ((got = ConfigReadLine (f, name, value)) != CONFIG_END)
    {
	if (got == CONFIG_PAIR)
	    apply (name, value);
	else if (got == CONFIG_BAD)
	    printf ("M_LoadDefaults: ignoring the line \"%s\" -- it has no "
		    "value or is too long, keeping the default\n", name);
    }

    whole = !ferror (f);
    if (!whole)
	printf ("M_LoadDefaults: can't read %s: %s -- settings will not be "
		"saved\n", path, strerror (errno));
    fclose (f);
    return whole;
}

#endif // CONFIG_BOUNDS_H
