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
// M_WriteFileAtomic
//
// DOOM-0399: M_WriteFile opens the destination with O_TRUNC, so the old file is
// destroyed before a single new byte exists. For a savegame that means a crash
// or a power cut mid-write takes the previous save with it -- the one the player
// would want back. Write a temp beside it, get the bytes onto the disk, then
// replace in one step, which is the same dance M_SaveDefaults does for the
// config (DOOM-0353) and for the same reason.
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

    // DOOM-0675: the temp name is predictable, so it is created exclusively and
    // never opened through a symlink someone left there -- the same guard
    // M_SaveDefaults has (DOOM-0400). A crash can leave a stale temp, so it is
    // removed first.
    remove (tmpfile);
    handle = open (tmpfile, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_BINARY,
		   0666);

    if (handle == -1)
	return false;

    count = write (handle, source, length);

    // The replace below is atomic with respect to what is ON DISK, so the bytes
    // have to reach it first -- otherwise a power cut can leave the rename
    // committed and the new file's contents still in the page cache, which is
    // the outcome the whole dance exists to prevent.
    if (count == length)
    {
#ifdef _WIN32
	count = _commit (handle) == 0 ? count : -1;
#else
	count = fsync (handle) == 0 ? count : -1;
#endif
    }

    close (handle);

    if (count < length)
    {
	remove (tmpfile);
	return false;
    }

#ifdef _WIN32
    if (!MoveFileExA (tmpfile, name, MOVEFILE_REPLACE_EXISTING))
    {
	fprintf (stderr, "M_WriteFileAtomic: can't replace %s: Win32 error "
		 "%lu\n", name, (unsigned long) GetLastError ());
	remove (tmpfile);
	return false;
    }
#else
    if (rename (tmpfile, name) != 0)
    {
	fprintf (stderr, "M_WriteFileAtomic: can't replace %s: %s\n",
		 name, strerror (errno));
	remove (tmpfile);
	return false;
    }
#endif

    return true;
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
	if (defaults[i].defaultvalue > -0xfff
	    && defaults[i].defaultvalue < 0xfff)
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

    // DOOM-0400: fopen("w") follows a symlink, and this temp path is entirely
    // predictable -- "<config>.tmp". Harmless for ~/.doomrc, but -config
    // /tmp/foo puts it somewhere another user can pre-create the link. O_EXCL
    // refuses to open anything that already exists, symlink included, so the
    // stale temp is removed first (a crash can leave one) and the create is
    // then exclusive. O_NOFOLLOW closes the dangling-symlink race where the
    // platform has it.
    remove (tmpfile);
    {
	int	fd = open (tmpfile,
			   O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_BINARY,
			   0666);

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

    // DOOM-0400: the replace below is atomic with respect to what is ON DISK, so
    // the bytes have to reach it first. Without this a power loss can commit the
    // rename with the new contents still in the page cache and leave an empty
    // config -- exactly the outcome the temp-plus-rename exists to prevent.
    if (fflush (f) != 0
#ifdef _WIN32
	|| _commit (fileno (f)) != 0
#else
	|| fsync (fileno (f)) != 0
#endif
	)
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

    // DOOM-0353: rename(2) silently replaces an existing destination on POSIX,
    // which is what makes the temp-file dance above atomic. Windows' rename()
    // does NOT — it fails with EEXIST once a config exists — so every settings
    // change was dropped from the second launch onward. MoveFileExA with
    // MOVEFILE_REPLACE_EXISTING is the Win32 equivalent, and keeps the
    // replace-in-one-step property; remove()-then-rename() would not.
#ifdef _WIN32
    if (!MoveFileExA (tmpfile, defaultfile, MOVEFILE_REPLACE_EXISTING))
    {
	fprintf (stderr, "M_SaveDefaults: can't replace %s: Win32 error %lu\n",
		 defaultfile, (unsigned long) GetLastError ());
	remove (tmpfile);
    }
#else
    if (rename (tmpfile, defaultfile) != 0)
    {
	fprintf (stderr, "M_SaveDefaults: can't replace %s: %s\n",
		 defaultfile, strerror (errno));
	remove (tmpfile);
    }
#endif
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
    char*	newstring;
    int		parm;
    boolean	isstring;
    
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
	    isstring = false;
	    if (fscanf (f, "%79s %99[^\n]\n", def, strparm) == 2)
	    {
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
		// DOOM-0383: vanilla ignored sscanf's return into a `parm` it
		// never initialised, so a malformed value silently kept the
		// PREVIOUS line's number -- and on the first line of the file,
		// whatever was on the stack. That is how indeterminate values
		// reached settings used as array indices. config_bounds.h owns
		// the parse and its own tests.
		else if (!ConfigParseInt (strparm, &parm))
		{
		    printf ("M_LoadDefaults: ignoring %s -- \"%s\" is not a "
			    "number, keeping the default\n", def, strparm);
		    continue;
		}
		for (i=0 ; i<numdefaults ; i++)
		    if (!strcmp(def, defaults[i].name))
		    {
			// DOOM-0384: the file said what KIND this value is and
			// nothing checked it against the table. Quoting a
			// numeric setting (`usegamma "x"`) wrote a pointer
			// through an int*, four bytes past it and over the
			// adjacent global; leaving a string setting unquoted
			// (`chatmacro0 5`) wrote an int into a char*, leaving a
			// truncated pointer that HU_Init later hands to strcpy.
			//
			// Keep the built-in default and carry on, rather than
			// refusing to start: this file is one the game itself
			// writes, so a mismatch means it was corrupted or
			// hand-edited, and that is the same posture the clamps
			// below take (DOOM-0254).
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
		// DOOM-0403: nothing owns newstring when the key matches no
		// entry -- the loop runs to numdefaults and falls out, and the
		// only two frees are inside it. A config carrying an unknown
		// quoted key leaks one allocation per such line. i is the
		// loop's own counter, so reaching numdefaults is exactly the
		// no-match case; both in-loop paths break with i below it.
		if (isstring && i == numdefaults)
		    free (newstring);
	    }
	}

	fclose (f);
    }

    // DOOM-0254: ~/.doomrc is a plain text file the user (or anything else on
    // the machine) can edit, and these four are used as array indices or as an
    // allocation size — usegamma indexes gammatable[5] during I_SetPalette,
    // screenblocks drives R_SetViewSize, detailLevel picks a column function,
    // snd_channels sizes the channel table. Clamp them once, here, rather than
    // at every use site. DOOM-0253 tracks sweeping the rest of the table.
    if (usegamma < 0 || usegamma > 4)
	usegamma = 0;
    if (screenblocks < 3)
	screenblocks = 3;
    if (screenblocks > 11)
	screenblocks = 11;
    if (detailLevel < 0 || detailLevel > 1)
	detailLevel = 0;
    if (numChannels < 1 || numChannels > 32)
	numChannels = 3;

    // DOOM-0383: the rest of the table DOOM-0253 asked about. The answer is
    // yes -- twelve more are used as array indices or reach an I_Error.
    //
    // The volumes are the worst of them: S_SetSfxVolume calls I_Error outside
    // 0..127, and S_Init runs it at STARTUP, so a bad number here refuses to
    // launch the game -- and the menu, which is how you would put it back, is
    // behind the thing that will not start. The menu's own range is 0..15.
    snd_SfxVolume   = ConfigClamp (snd_SfxVolume,   0, 15, 15);
    snd_MusicVolume = ConfigClamp (snd_MusicVolume, 0, 15, 8);

    // Every key_* indexes gamekeydown[NUMKEYS] in G_BuildTiccmd, once per tic.
    // The WRITE side is already guarded (g_game.c, `if (ev->data1 < NUMKEYS)`);
    // this is the config-fed READ, which was not.
    key_right       = ConfigClamp (key_right,       0, NUMKEYS-1, KEY_RIGHTARROW);
    key_left        = ConfigClamp (key_left,        0, NUMKEYS-1, KEY_LEFTARROW);
    key_up          = ConfigClamp (key_up,          0, NUMKEYS-1, KEY_UPARROW);
    key_down        = ConfigClamp (key_down,        0, NUMKEYS-1, KEY_DOWNARROW);
    key_strafeleft  = ConfigClamp (key_strafeleft,  0, NUMKEYS-1, ',');
    key_straferight = ConfigClamp (key_straferight, 0, NUMKEYS-1, '.');
    key_fire        = ConfigClamp (key_fire,        0, NUMKEYS-1, KEY_RCTRL);
    key_use         = ConfigClamp (key_use,         0, NUMKEYS-1, ' ');
    key_strafe      = ConfigClamp (key_strafe,      0, NUMKEYS-1, KEY_RALT);
    key_speed       = ConfigClamp (key_speed,       0, NUMKEYS-1, KEY_RSHIFT);

    // mousebuttons is &mousearray[1] over boolean[4] and joybuttons is
    // &joyarray[1] over boolean[5] -- the offset is deliberate, so that -1
    // ("unbound") is a legal index. That makes the ranges -1..2 and -1..3.
    mousebfire    = ConfigClamp (mousebfire,    -1, 2, 0);
    mousebstrafe  = ConfigClamp (mousebstrafe,  -1, 2, 1);
    mousebforward = ConfigClamp (mousebforward, -1, 2, 2);

    joybfire   = ConfigClamp (joybfire,   -1, 3, 0);
    joybstrafe = ConfigClamp (joybstrafe, -1, 3, 1);
    joybuse    = ConfigClamp (joybuse,    -1, 3, 3);
    joybspeed  = ConfigClamp (joybspeed,  -1, 3, 2);

    // The cycling render settings. Their hotkeys step them with `(v + 1) % n`,
    // and C's % keeps the sign, so a negative value from the file stays
    // negative through every press: rt_fog -2 makes `;` index fog_msg[-1] in
    // I_GetEvent and hand that pointer to strncpy, and rt_detile does the same
    // to det_name[] on `]`. Bring them into range here, once, as above.
    rb_detile = ConfigClamp (rb_detile, 0, 2, 2);
    rb_fog    = ConfigClamp (rb_fog,    0, 3, 2);
    rb_bloom  = ConfigClamp (rb_bloom,  0, 3, 2);
    rb_drs    = ConfigClamp (rb_drs,    0, 1, 1);
    rt_pace   = ConfigClamp (rt_pace,   0, 1, 1);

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
// DOOM-0675: returns M_WriteFile's result, which was dropped, so a failed
// write still showed "screen shot".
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
    ok = M_WriteFile (filename, pcx, length);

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


