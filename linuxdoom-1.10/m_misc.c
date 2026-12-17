// Emacs style mode select   -*- C++ -*- 
//-----------------------------------------------------------------------------
//
// $Id:$
//
// Copyright (C) 1993-1996 by id Software, Inc.
//
// This source is available for distribution and/or modification
// only under the terms of the DOOM Source Code License as
// published by id Software. All rights reserved.
//
// The source is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// FITNESS FOR A PARTICULAR PURPOSE. See the DOOM Source Code License
// for more details.
//
//
// $Log:$
//
// DESCRIPTION:
//	Main loop menu stuff.
//	Default Config File.
//	PCX Screenshots.
//
//-----------------------------------------------------------------------------

static const char
rcsid[] __attribute__((used)) = "$Id: m_misc.c,v 1.6 1997/02/03 22:45:10 b1 Exp $";

#include <sys/stat.h>
#include <sys/types.h>
#include <fcntl.h>
#include <stdlib.h>
#include <stdint.h>
#include <unistd.h>

#include <ctype.h>
#include <errno.h>
#include <limits.h>	// PATH_MAX (M_SaveDefaults' temp-file path)
#include <string.h>

// DOOM-0400: O_NOFOLLOW is POSIX and MinGW has no symlink to follow, so it
// costs nothing to define it away there.
#ifndef O_NOFOLLOW
#define O_NOFOLLOW 0
#endif

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN	// exclude <rpcndr.h>, which typedefs `boolean`
				// (unsigned char) and clashes with doomtype.h's
				// `typedef enum {false,true} boolean`
#include <windows.h>		// MoveFileExA (DOOM-0353 config replace)
#endif


#include "doomdef.h"
#include "doomtype.h"	// O_BINARY (DOOM-0403)

#include "config_bounds.h"

#include "z_zone.h"

#include "m_swap.h"
#include "m_argv.h"

#include "w_wad.h"

#include "i_system.h"
#include "i_video.h"
#include "v_video.h"

#include "hu_stuff.h"

// State.
#include "doomstat.h"

// Data.
#include "dstrings.h"

#include "m_misc.h"

// Renderer back-end selection (DOOM-0026) — persisted via defaults[] below.
#include "r_backend.h"
#include "gfx_settings.h"   // GfxClampSettings (DOOM-0617)

//
// M_WriteFile
//

boolean
M_WriteFile
( char const*	name,
  void*		source,
  int		length )
{
    int		handle;
    int		count;
	
    handle = open ( name, O_WRONLY | O_CREAT | O_TRUNC | O_BINARY, 0666);

    if (handle == -1)
	return false;

    count = write (handle, source, length);
    close (handle);
	
    if (count < length)
	return false;
		
    return true;
}


//
// M_WriteNewFile
// DOOM-0755: M_WriteFile, but only into a file that does not exist yet. The
// screenshot name is checked first and opened later, so a symlink planted at it
// would have had O_TRUNC write through it; this create is exclusive instead.
//
static boolean M_WriteNewFile (char const* name, void* source, int length)
{
    int		handle;
    int		count;

    handle = open (name, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_BINARY,
		   0666);
    if (handle == -1)
	return false;

    count = write (handle, source, length);
    close (handle);
    return count >= length;
}


//
// Writing a temp file beside the real one, then replacing the real one with it
// in one step, so a crash or a power cut mid-write never costs the old file.
// M_WriteFileAtomic (savegames) and M_SaveDefaults (the config) both do it.
//

// The temp name is predictable ("<name>.tmp"), so it is created exclusively and
// never opened through a symlink someone left there. A crash can leave a stale
// temp, so that is removed first. Returns the descriptor, or -1.
static int M_CreateTemp (const char* tmpfile)
{
    remove (tmpfile);
    return open (tmpfile, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_BINARY,
		 0666);
}

// The replace is atomic for what is ON DISK, so the bytes must get there first:
// otherwise a power cut can commit the replace with the new contents still in
// the page cache, and leave an empty file.
static boolean M_SyncFd (int fd)
{
#ifdef _WIN32
    return _commit (fd) == 0;
#else
    return fsync (fd) == 0;
#endif
}

// Moves tmpfile over name in one step: rename(2) replaces an existing file on
// POSIX, but Windows' rename() refuses one, so there MoveFileExA does it. On
// failure the temp is removed; who names the caller in the message.
static boolean M_ReplaceFile (const char* tmpfile, const char* name,
			      const char* who)
{
#ifdef _WIN32
    if (!MoveFileExA (tmpfile, name, MOVEFILE_REPLACE_EXISTING))
    {
	fprintf (stderr, "%s: can't replace %s: Win32 error %lu\n",
		 who, name, (unsigned long) GetLastError ());
	remove (tmpfile);
	return false;
    }
#else
    if (rename (tmpfile, name) != 0)
    {
	fprintf (stderr, "%s: can't replace %s: %s\n",
		 who, name, strerror (errno));
	remove (tmpfile);
	return false;
    }
#endif
    return true;
}


//
// M_WriteFileAtomic
//
// M_WriteFile opens the destination with O_TRUNC, so the old file is gone
// before a single new byte exists. A savegame goes through here instead, so a
// failed write keeps the previous save.
//
boolean
M_WriteFileAtomic
( char const*	name,
  void*		source,
  int		length )
{
    char	tmpfile[PATH_MAX];
    int		handle;
    int		count;

    if ((size_t) snprintf (tmpfile, sizeof(tmpfile), "%s.tmp", name)
	>= sizeof(tmpfile))
    {
	fprintf (stderr, "M_WriteFileAtomic: %s is too long to make a temp "
		 "name for\n", name);
	return false;
    }

    handle = M_CreateTemp (tmpfile);

    if (handle == -1)
	return false;

    count = write (handle, source, length);

    if (count == length)
	count = M_SyncFd (handle) ? count : -1;

    close (handle);

    if (count < length)
    {
	remove (tmpfile);
	return false;
    }

    return M_ReplaceFile (tmpfile, name, "M_WriteFileAtomic");
}


//
// M_ReadFile
//
// DOOM-0421: the buffer is malloc'd, not zone-allocated -- free() it. Its one
// caller is G_DoLoadGame, and a large PWAD's save can be megabytes, which the
// zone heap (a few megabytes, with the level in it) cannot spare.
//
int
M_ReadFile
( char const*	name,
  byte**	buffer )
{
    int	handle, count, length;
    struct stat	fileinfo;
    byte		*buf;
	
    handle = open (name, O_RDONLY | O_BINARY, 0666);
    if (handle == -1)
	I_Error ("Couldn't read file %s", name);
    if (fstat (handle,&fileinfo) == -1)
	I_Error ("Couldn't read file %s", name);
    // DOOM-0675: st_size is 64-bit and length an int, so a file of 4 GB and
    // 100 bytes would read as 100 bytes long and load as a whole file.
    if (fileinfo.st_size > INT_MAX)
	I_Error ("%s is too large to read (%lld bytes)", name,
		 (long long) fileinfo.st_size);
    length = (int) fileinfo.st_size;
    buf = malloc (length ? length : 1);	// malloc(0) may be NULL; an empty
						// file must reach the header check
    if (!buf)
	I_Error ("Couldn't allocate %d bytes to read %s", length, name);
    count = read (handle, buf, length);
    close (handle);
	
    if (count < length)
	I_Error ("Couldn't read file %s", name);
		
    *buffer = buf;
    return length;
}


//
// DEFAULTS
//
int		usemouse;
int		usejoystick;

extern int	key_right;
extern int	key_left;
extern int	key_up;
extern int	key_down;

extern int	key_strafeleft;
extern int	key_straferight;

extern int	key_fire;
extern int	key_use;
extern int	key_strafe;
extern int	key_speed;

extern int	mousebfire;
extern int	mousebstrafe;
extern int	mousebforward;

extern int	joybfire;
extern int	joybstrafe;
extern int	joybuse;
extern int	joybspeed;

extern int	viewwidth;
extern int	viewheight;

extern int	mouseSensitivity;
extern int	showMessages;
extern int	fpsCorner;
extern int	rb_upscaler;	// DOOM-0009 6-d temporal upscaler (0 Off, 1 TAAU)
extern int	rb_renderscale;	// the Render Scale row's fixed size, percent (render_scale.h)
extern int	rb_drs;		// DOOM-0596: the row's Dynamic choice (0, 1)
extern int	rt_pace;	// DOOM-0277: the Traced Frame Pacing row (0, 1)
extern int	rb_exposure;	// DOOM-0096 Ultra/denoiser brightness slider (0..15)
extern int	rb_sharpness;	// DOOM-0599 RCAS sharpening after TAAU (0 Off .. 5)
extern int	rb_flashlight;	// DOOM-0044 player flashlight on/off (persisted)
extern int	rb_ssao;	// DOOM-0170 L2b raster SSAO (contact shadows) on/off (persisted)
extern int	rb_rtdebug;	// DOOM-0116 Ultra path-tracer view (6 = denoised; persisted)
extern int	rb_rtdebug_menu;// DOOM-0135 Debug Views toggle (0 = ~ is RT on/off; 1 = ~ cycles diagnostics)
extern int	rb_profile;	// DOOM-0090 per-pass GPU profiler toggle (0 Off; `\` key)
extern int	rb_detile;	// DOOM-0181 Ultra RT de-tile quality (0 off/1 2-tap/2 4-tap; `]` key)
extern int	rb_surface_detail;	// DOOM-0273 derived surface maps, Solid and Ultra (1 on/0 off)
extern int	rb_specular;	// DOOM-0103 specular highlights, Solid and Ultra (1 on/0 off)
extern int	rb_filth;	// DOOM-0187 Ultra RT dirt-stain filth master (1 on/0 off; `[` key)
extern int	rb_wet;		// DOOM-0183 Ultra RT wet-liquid layers (sheen/ripple/puddle; 1 on/0 off; `'` key)
extern int	rb_fog;		// DOOM-0011 RT volumetric fog strength (0 off / 1 Low / 2 Med / 3 High; `;` key)
extern int	rb_bloom;	// DOOM-0331 bloom strength (0 off / 1 Low / 2 Med / 3 High; menu row, no hotkey)

extern int	detailLevel;

extern int	screenblocks;

extern int	showMessages;

// machine-independent sound params
extern	int	numChannels;


// UNIX hack, to be removed.
#ifdef SNDSERV
extern char*	sndserver_filename;
extern int	mb_used;
#endif

extern char*	chat_macros[];



typedef struct
{
    char*	name;
    int*	location;
    intptr_t	defaultvalue;		// holds an int, or a char* for string defaults
    int		scantranslate;		// PC scan code hack
    int		untranslated;		// lousy hack
} default_t;


//
// M_DefaultIsString — DOOM-0384.
//
// A setting's KIND is fixed by this table, never by the file. defaultvalue holds
// a char* for a string default, which never falls inside the small-int range, so
// the magnitude decides it. Both the seeding loop and the file parser ask here,
// so the two cannot come to different conclusions about the same entry.
//
static boolean M_DefaultIsString (const default_t* d)
{
    return !(d->defaultvalue > -0xfff && d->defaultvalue < 0xfff);
}

default_t	defaults[] =
{
    {"mouse_sensitivity",&mouseSensitivity, 5},
    {"sfx_volume",&snd_SfxVolume, 15},
    {"music_volume",&snd_MusicVolume, 8},
    {"show_messages",&showMessages, 1},
    {"fps_corner",&fpsCorner, 0},
    {"renderer",&rendermode, RB_CLASSIC},
    {"upscaler",&rb_upscaler, 1},		// DOOM-0090: default Ultra to TAAU @ 50%
    {"render_scale",&rb_renderscale, 50},	// so it boots playable, not 8 FPS at native
    {"render_scale_dynamic",&rb_drs, 1},	// DOOM-0596: the scale follows the frame time
    {"rt_pace",&rt_pace, 1},		// DOOM-0277: the traced view shows frames on an even beat
    {"rt_brightness",&rb_exposure, 10},
    {"rt_sharpness",&rb_sharpness, 0},	// DOOM-0599: adds shimmer, so off by default
    {"flashlight",&rb_flashlight, 0},
    {"ssao",&rb_ssao, 1},			// DOOM-0170 L2b: raster contact shadows, default on
    {"rt_view",&rb_rtdebug, 6},
    {"rt_debug_views",&rb_rtdebug_menu, 0},
    {"widescreen",&widescreen, 1},		// DOOM-0147 Part C: 0 = force 4:3 (restart)
    {"fillstretch",&fillstretch, 0},		// DOOM-0147 Part C: 1 = stretch to fill (live)
    {"rt_profile",&rb_profile, 0},
    {"rt_detile",&rb_detile, 2},		// DOOM-0181: de-tile quality, default 4-tap
    {"surface_detail",&rb_surface_detail, 1},	// DOOM-0273: derived surface maps, default on
    {"specular",&rb_specular, 1},		// DOOM-0103: specular highlights, default on
    {"rt_filth",&rb_filth, 1},		// DOOM-0187: dirt-stain filth, default on
    {"rt_wet",&rb_wet, 1},		// DOOM-0183: wet-liquid layers, default on
    {"rt_fog",&rb_fog, 2},		// DOOM-0011: volumetric fog strength 0..3, default Med
    {"rt_bloom",&rb_bloom, 2},		// DOOM-0331: bloom strength 0..3, default Medium
    // DOOM-0617: the graphics preset and ray-tracing settings (r_backend.h).
    {"gfx_preset",&gfx_preset, 0},		// 0 Low .. 3 Ultra, 4 Custom; written from the rows
    {"rt_mode",&rt_mode, 0},			// 0 Off, 1 Effects, 2 Full
    {"rt_shadows",&rt_shadows, 1},
    {"rt_ao",&rt_ao, 1},
    {"rt_quality",&rt_quality, 1},		// 0 quarter, 1 half, 2 full resolution
    {"gfx_gpu_id",(int *) &gfx_gpu_id, (intptr_t) ""},	// the GPU the hardware test measured


#ifdef NORMALUNIX
    {"key_right",&key_right, KEY_RIGHTARROW},
    {"key_left",&key_left, KEY_LEFTARROW},
    {"key_up",&key_up, KEY_UPARROW},
    {"key_down",&key_down, KEY_DOWNARROW},
    {"key_strafeleft",&key_strafeleft, ','},
    {"key_straferight",&key_straferight, '.'},

    {"key_fire",&key_fire, KEY_RCTRL},
    {"key_use",&key_use, ' '},
    {"key_strafe",&key_strafe, KEY_RALT},
    {"key_speed",&key_speed, KEY_RSHIFT},

// UNIX hack, to be removed. 
#ifdef SNDSERV
    {"sndserver", (int *) &sndserver_filename, (intptr_t) "sndserver"},
    {"mb_used", &mb_used, 2},
#endif
    
#endif


    {"use_mouse",&usemouse, 1},
    {"mouseb_fire",&mousebfire,0},
    {"mouseb_strafe",&mousebstrafe,1},
    {"mouseb_forward",&mousebforward,2},

    {"use_joystick",&usejoystick, 0},
    {"joyb_fire",&joybfire,0},
    {"joyb_strafe",&joybstrafe,1},
    {"joyb_use",&joybuse,3},
    {"joyb_speed",&joybspeed,2},

    /* DOOM-0285: 9 is vanilla's bordered view -- a shrunken play area inside a
     * decorative wall-texture frame. Nobody wants that here (user, 2026-07-30):
     * the play area is always full width. 10 is the largest the menu allows
     * (DOOM-0148 keeps the status bar; 11 would hide it), so 10 is "borderless". */
    {"screenblocks",&screenblocks, 10},
    {"detaillevel",&detailLevel, 0},

    {"snd_channels",&numChannels, 3},



    {"usegamma",&usegamma, 0},

    {"chatmacro0", (int *) &chat_macros[0], (intptr_t) HUSTR_CHATMACRO0 },
    {"chatmacro1", (int *) &chat_macros[1], (intptr_t) HUSTR_CHATMACRO1 },
    {"chatmacro2", (int *) &chat_macros[2], (intptr_t) HUSTR_CHATMACRO2 },
    {"chatmacro3", (int *) &chat_macros[3], (intptr_t) HUSTR_CHATMACRO3 },
    {"chatmacro4", (int *) &chat_macros[4], (intptr_t) HUSTR_CHATMACRO4 },
    {"chatmacro5", (int *) &chat_macros[5], (intptr_t) HUSTR_CHATMACRO5 },
    {"chatmacro6", (int *) &chat_macros[6], (intptr_t) HUSTR_CHATMACRO6 },
    {"chatmacro7", (int *) &chat_macros[7], (intptr_t) HUSTR_CHATMACRO7 },
    {"chatmacro8", (int *) &chat_macros[8], (intptr_t) HUSTR_CHATMACRO8 },
    {"chatmacro9", (int *) &chat_macros[9], (intptr_t) HUSTR_CHATMACRO9 }

};

int	numdefaults;
char*	defaultfile;


//
// M_WriteDefaults
//
void M_WriteDefaults (FILE* f)
{
    int		i;

    for (i=0 ; i<numdefaults ; i++)
    {
	if (!M_DefaultIsString (&defaults[i]))
	{
	    fprintf (f,"%s\t\t%i\n",defaults[i].name,*defaults[i].location);
	} else {
	    fprintf (f,"%s\t\t\"%s\"\n",defaults[i].name,
		     * (char **) (defaults[i].location));
	}
    }
}


//
// M_SaveDefaults
//
boolean	M_NoSaveDefaults;

void M_SaveDefaults (void)
{
    FILE*	f;
    char	tmpfile[PATH_MAX];

    if (M_NoSaveDefaults)
	return;

    // DOOM-0617: the Preset row is derived from the rows below it, so the saved
    // value is too -- a hand-changed row saves as Custom.
    gfx_preset = RB_GfxPreset ();

    // DOOM-0254: vanilla truncated the real config first and wrote into it, so
    // a crash or a full disk mid-write left the user with a half-written (or
    // empty) ~/.doomrc. Write a sibling temp file and rename it into place —
    // rename(2) is atomic within a directory.
    if ((size_t)snprintf (tmpfile, sizeof(tmpfile), "%s.tmp", defaultfile)
	>= sizeof(tmpfile))
    {
	fprintf (stderr, "M_SaveDefaults: config path too long, not saved\n");
	return;
    }

    {
	int	fd = M_CreateTemp (tmpfile);

	if (fd == -1)
	{
	    fprintf (stderr, "M_SaveDefaults: can't create %s: %s\n",
		     tmpfile, strerror (errno));
	    return;
	}

	f = fdopen (fd, "w");
	if (!f)
	{
	    fprintf (stderr, "M_SaveDefaults: can't write %s: %s\n",
		     tmpfile, strerror (errno));
	    close (fd);
	    remove (tmpfile);
	    return;
	}
    }

    M_WriteDefaults (f);

    if (fflush (f) != 0 || !M_SyncFd (fileno (f)))
    {
	fprintf (stderr, "M_SaveDefaults: can't flush %s: %s\n",
		 tmpfile, strerror (errno));
	fclose (f);
	remove (tmpfile);
	return;
    }

    if (fclose (f) != 0)
    {
	fprintf (stderr, "M_SaveDefaults: write to %s failed: %s\n",
		 tmpfile, strerror (errno));
	remove (tmpfile);
	return;
    }

    M_ReplaceFile (tmpfile, defaultfile, "M_SaveDefaults");
}


//
// M_SetDefault
//
// Applies one "name value" line of the config file. The table, not the file,
// decides each setting's kind (M_DefaultIsString): a value of the wrong kind, a
// malformed number or an unknown name keeps the setting as it was and the game
// starts anyway, since the file is one the game writes itself and a bad line
// means it was corrupted or hand-edited.
//
static void M_SetDefault (const char* def, char* strparm)
{
    int		i;
    char*	newstring = NULL;
    int		parm = 0;
    boolean	isstring = false;

    if (strparm[0] == '"')
    {
	// get a string default
	char*	text = ConfigUnquote (strparm);

	isstring = true;
	newstring = (char *) malloc(strlen(text) + 1);
	if (!newstring)
	    I_Error ("M_LoadDefaults: out of memory for string default");
	strcpy(newstring, text);
    }
    // config_bounds.h owns the parse and its own tests: a malformed number is
    // refused, never read as whatever parm held before.
    else if (!ConfigParseInt (strparm, &parm))
    {
	printf ("M_LoadDefaults: ignoring %s -- \"%s\" is not a "
		"number, keeping the default\n", def, strparm);
	return;
    }
    for (i=0 ; i<numdefaults ; i++)
	if (!strcmp(def, defaults[i].name))
	{
	    // A pointer written through an int*, or an int through a char*,
	    // corrupts memory, so a value of the wrong kind is refused.
	    if (isstring != M_DefaultIsString (&defaults[i]))
	    {
		printf ("M_LoadDefaults: ignoring %s -- expected "
			"%s, keeping the default\n", def,
			M_DefaultIsString (&defaults[i])
			    ? "a quoted string" : "a number");
		if (isstring)
		    free (newstring);
		break;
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
	    break;
	}
    // No entry has this name: nothing else owns newstring. Both paths inside
    // the loop break with i below numdefaults.
    if (isstring && i == numdefaults)
	free (newstring);
}


//
// M_DefaultOf
// The built-in default of the setting stored at location, from defaults[].
//
static int M_DefaultOf (const int* location)
{
    int		i;

    for (i=0 ; i<numdefaults ; i++)
	if (defaults[i].location == location)
	    return (int)defaults[i].defaultvalue;
    I_Error ("M_DefaultOf: no defaults[] row holds this setting");
    return 0;
}

// A setting outside lo..hi goes back to its built-in default.
static void M_ClampSetting (int* location, int lo, int hi)
{
    *location = ConfigClamp (*location, lo, hi, M_DefaultOf (location));
}


//
// M_LoadDefaults
//
extern byte	scantokey[128];

void M_LoadDefaults (void)
{
    int		i;
    FILE*	f;
    char	def[80];
    char	strparm[100];
    
    // set everything to base values
    numdefaults = sizeof(defaults)/sizeof(defaults[0]);
    for (i=0 ; i<numdefaults ; i++)
    {
	// String defaults carry a char* in defaultvalue (it falls outside
	// the small-int range); write it full-width so the pointer survives
	// on 64-bit. Numeric defaults write through the int* as before.
	if (!M_DefaultIsString (&defaults[i]))
	    *defaults[i].location = defaults[i].defaultvalue;
	else
	    *(char **)defaults[i].location = (char *)defaults[i].defaultvalue;
    }
    
    // check for a custom default file
    i = M_CheckParm ("-config");
    if (i && i<myargc-1)
    {
	defaultfile = myargv[i+1];
	printf ("	default file: %s\n",defaultfile);
    }
    else
	defaultfile = basedefault;
    
    // read the file in, overriding any set defaults
    f = fopen (defaultfile, "r");
    if (f)
    {
	while (!feof(f))
	{
	    if (fscanf (f, "%79s %99[^\n]\n", def, strparm) == 2)
		M_SetDefault (def, strparm);
	}

	fclose (f);
    }

    // The config is a plain text file anyone can edit, and these settings are
    // used as array indices, an allocation size, or reach an I_Error. Clamp
    // them once, here, rather than at every use site: usegamma indexes
    // gammatable[5] during I_SetPalette, screenblocks drives R_SetViewSize,
    // detailLevel picks a column function, snd_channels sizes the channel table.
    M_ClampSetting (&usegamma, 0, 4);
    if (screenblocks < 3)
	screenblocks = 3;
    if (screenblocks > 11)
	screenblocks = 11;
    M_ClampSetting (&detailLevel, 0, 1);
    M_ClampSetting (&numChannels, 1, 32);

    // The volumes are the worst of them: S_SetSfxVolume calls I_Error outside
    // 0..127, and S_Init runs it at STARTUP, so a bad number here refuses to
    // launch the game -- and the menu, which is how you would put it back, is
    // behind the thing that will not start. The menu's own range is 0..15.
    M_ClampSetting (&snd_SfxVolume, 0, 15);
    M_ClampSetting (&snd_MusicVolume, 0, 15);

    // Every key_* indexes gamekeydown[NUMKEYS] in G_BuildTiccmd, once per tic.
    // The WRITE side is already guarded (g_game.c, `if (ev->data1 < NUMKEYS)`);
    // this is the config-fed READ, which was not.
    M_ClampSetting (&key_right, 0, NUMKEYS-1);
    M_ClampSetting (&key_left, 0, NUMKEYS-1);
    M_ClampSetting (&key_up, 0, NUMKEYS-1);
    M_ClampSetting (&key_down, 0, NUMKEYS-1);
    M_ClampSetting (&key_strafeleft, 0, NUMKEYS-1);
    M_ClampSetting (&key_straferight, 0, NUMKEYS-1);
    M_ClampSetting (&key_fire, 0, NUMKEYS-1);
    M_ClampSetting (&key_use, 0, NUMKEYS-1);
    M_ClampSetting (&key_strafe, 0, NUMKEYS-1);
    M_ClampSetting (&key_speed, 0, NUMKEYS-1);

    // mousebuttons is &mousearray[1] over boolean[4] and joybuttons is
    // &joyarray[1] over boolean[5] -- the offset is deliberate, so that -1
    // ("unbound") is a legal index. That makes the ranges -1..2 and -1..3.
    M_ClampSetting (&mousebfire, -1, 2);
    M_ClampSetting (&mousebstrafe, -1, 2);
    M_ClampSetting (&mousebforward, -1, 2);

    M_ClampSetting (&joybfire, -1, 3);
    M_ClampSetting (&joybstrafe, -1, 3);
    M_ClampSetting (&joybuse, -1, 3);
    M_ClampSetting (&joybspeed, -1, 3);

    // The cycling render settings. Their hotkeys step them with `(v + 1) % n`,
    // and C's % keeps the sign, so a negative value from the file stays
    // negative through every press: rt_fog -2 makes `;` index fog_msg[-1] in
    // I_HandleDebugKey and hand that pointer to strncpy, and rt_detile does the
    // same to det_name[] on `]`. Bring them into range here, once, as above.
    M_ClampSetting (&rb_detile, 0, 2);
    M_ClampSetting (&rb_fog, 0, 3);
    M_ClampSetting (&rb_bloom, 0, 3);
    M_ClampSetting (&rb_drs, 0, 1);
    M_ClampSetting (&rt_pace, 0, 1);

    // DOOM-0617 (INV-9). Range only: whether this machine can trace at all is
    // not known until RB_Init, which holds rt_mode to Off without it.
    {
	gfx_settings_t s = { rt_mode, rt_shadows, rt_ao, rt_quality, 0 };

	GfxClampSettings (&gfx_preset, &s, 1);
	rt_mode    = s.rtMode;
	rt_shadows = s.rtShadows;
	rt_ao      = s.rtAo;
	rt_quality = s.rtQuality;
    }
}


//
// SCREEN SHOTS
//


typedef struct
{
    char		manufacturer;
    char		version;
    char		encoding;
    char		bits_per_pixel;

    unsigned short	xmin;
    unsigned short	ymin;
    unsigned short	xmax;
    unsigned short	ymax;
    
    unsigned short	hres;
    unsigned short	vres;

    unsigned char	palette[48];
    
    char		reserved;
    char		color_planes;
    unsigned short	bytes_per_line;
    unsigned short	palette_type;
    
    char		filler[58];
    unsigned char	data;		// unbounded
} pcx_t;


//
// WritePCXfile
//
// Returns whether the file was written, so M_ScreenShot can say so.
//
static boolean
WritePCXfile
( char*		filename,
  byte*		data,
  int		width,
  int		height,
  byte*		palette )
{
    int		i;
    int		length;
    boolean	ok;
    pcx_t*	pcx;
    byte*	pack;
	
    pcx = Z_Malloc (width*height*2+1000, PU_STATIC, NULL);

    pcx->manufacturer = 0x0a;		// PCX id
    pcx->version = 5;			// 256 color
    pcx->encoding = 1;			// RLE; the pack loop below writes runs of one
    pcx->bits_per_pixel = 8;		// 256 color
    pcx->xmin = 0;
    pcx->ymin = 0;
    pcx->xmax = SHORT(width-1);
    pcx->ymax = SHORT(height-1);
    pcx->hres = SHORT(width);
    pcx->vres = SHORT(height);
    memset (pcx->palette,0,sizeof(pcx->palette));
    pcx->color_planes = 1;		// chunky image
    pcx->bytes_per_line = SHORT(width);
    pcx->palette_type = SHORT(2);	// not a grey scale
    memset (pcx->filler,0,sizeof(pcx->filler));


    // pack the image
    pack = &pcx->data;
	
    for (i=0 ; i<width*height ; i++)
    {
	if ( (*data & 0xc0) != 0xc0)
	    *pack++ = *data++;
	else
	{
	    *pack++ = 0xc1;
	    *pack++ = *data++;
	}
    }
    
    // write the palette
    *pack++ = 0x0c;	// palette ID byte
    for (i=0 ; i<768 ; i++)
	*pack++ = *palette++;
    
    // write output file
    length = pack - (byte *)pcx;
    ok = M_WriteNewFile (filename, pcx, length);

    Z_Free (pcx);
    return ok;
}


//
// M_ScreenShot
//
void M_ScreenShot (void)
{
    int		i;
    byte*	linear;
    char	lbmname[12];
    byte	palette[768];
    
    // munge planar buffer to linear
    linear = screens[2];
    I_ReadScreen (linear);
    
    // find a file name to save it to
    strcpy(lbmname,"DOOM00.pcx");
		
    for (i=0 ; i<=99 ; i++)
    {
	lbmname[4] = i/10 + '0';
	lbmname[5] = i%10 + '0';
	if (access(lbmname,0) == -1)
	    break;	// file doesn't exist
    }
    if (i==100)
	I_Error ("M_ScreenShot: Couldn't create a PCX");
    
    // DOOM-0675: copied, because PLAYPAL is cached PU_CACHE and the Z_Malloc
    // inside WritePCXfile may purge it before the palette is written.
    memcpy (palette, W_CacheLumpName ("PLAYPAL",PU_CACHE), sizeof(palette));

    // save the pcx file
    if (WritePCXfile (lbmname, linear,
		      SCREENWIDTH, SCREENHEIGHT,
		      palette))
	players[consoleplayer].message = "screen shot";
    else
	players[consoleplayer].message = "screen shot failed";
}


