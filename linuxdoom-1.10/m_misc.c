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
#include "controls.h"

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
#include "new_file.h"	// the screenshot's name and write (DOOM-0840)

// Renderer back-end selection (DOOM-0026) — persisted via defaults[] below.
#include "r_backend.h"
#include "rb_vulkan.h"      // the renderer settings saved below
#include "gfx_settings.h"   // GfxClampSettings (DOOM-0617)
#include "rb_exposure.h"    // RB_EXPOSURE_MIN/MAX, the Brightness slider's range
#include "rb_sharpness.h"   // RB_SHARPNESS_MIN/MAX, the Sharpness slider's range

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

extern int	mousebfire;
extern int	mousebstrafe;
extern int	mousebforward;

extern int	viewwidth;
extern int	viewheight;

extern int	mouseSensitivity;
extern int	showMessages;
extern int	fpsCorner;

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



// The fourth column tags the settings that change the picture a golden-image run
// captures (M_PinShotSettings). A new one that does takes SHOT_DEFAULT. The
// renderer row is not tagged: the run's own config chooses the tier to capture.
default_t	defaults[] =
{
    {"mouse_sensitivity",&mouseSensitivity, 5},
    {"sfx_volume",&snd_SfxVolume, 15},
    {"music_volume",&snd_MusicVolume, 8},
    {"show_messages",&showMessages, 1},
    {"fps_corner",&fpsCorner, 0},
    {"renderer",&rendermode, RB_CLASSIC},
    {"upscaler",&rb_upscaler, 1, SHOT_DEFAULT},		// DOOM-0090: default Ultra to TAAU @ 50%
    {"render_scale",&rb_renderscale, 50, SHOT_DEFAULT},	// so it boots playable, not 8 FPS at native
    {"render_scale_dynamic",&rb_drs, 1, SHOT_ZERO},	// DOOM-0596: the scale follows the frame time
    {"rt_pace",&rt_pace, 1},		// DOOM-0277: the traced view shows frames on an even beat
    {"rt_brightness",&rb_exposure, 10, SHOT_DEFAULT},
    {"rt_sharpness",&rb_sharpness, 0, SHOT_DEFAULT},	// DOOM-0599: adds shimmer, so off by default
    {"flashlight",&rb_flashlight, 0, SHOT_DEFAULT},
    {"ssao",&rb_ssao, 1},			// DOOM-0170 L2b: raster contact shadows, default on
    {"rt_view",&rb_rtdebug, 6, SHOT_DEFAULT},
    {"rt_debug_views",&rb_rtdebug_menu, 0, SHOT_DEFAULT},
    {"widescreen",&widescreen, 1, SHOT_DEFAULT},		// DOOM-0147 Part C: 0 = force 4:3 (restart)
    {"fillstretch",&fillstretch, 0},		// DOOM-0147 Part C: 1 = stretch to fill (live)
    {"rt_profile",&rb_profile, 0, SHOT_DEFAULT},
    {"rt_detile",&rb_detile, 2, SHOT_DEFAULT},		// DOOM-0181: de-tile quality, default 4-tap
    {"surface_detail",&rb_surface_detail, 1, SHOT_DEFAULT},	// DOOM-0273: derived surface maps, default on
    {"specular",&rb_specular, 1, SHOT_DEFAULT},		// DOOM-0103: specular highlights, default on
    {"rt_filth",&rb_filth, 1, SHOT_DEFAULT},		// DOOM-0187: dirt-stain filth, default on
    {"rt_wet",&rb_wet, 1, SHOT_DEFAULT},		// DOOM-0183: wet-liquid layers, default on
    {"rt_fog",&rb_fog, 2, SHOT_DEFAULT},		// DOOM-0011: volumetric fog strength 0..3, default Med
    {"rt_bloom",&rb_bloom, 2, SHOT_DEFAULT},		// DOOM-0331: bloom strength 0..3, default Medium
    {"rt_bloom_traced",&rb_bloom_rt, 1, SHOT_DEFAULT},	// DOOM-0861: the traced view's own, default Low
    // DOOM-0617: the graphics preset and ray-tracing settings (r_backend.h).
    {"gfx_preset",&gfx_preset, 0},		// 0 Low .. 3 Ultra, 4 Custom; written from the rows
    {"rt_mode",&rt_mode, 0},			// 0 Off, 1 Effects, 2 Full
    {"rt_shadows",&rt_shadows, 1},
    {"rt_ao",&rt_ao, 1},
    {"rt_quality",&rt_quality, 1},		// 0 quarter, 1 half, 2 full resolution
    {"gfx_gpu_id",(int *) &gfx_gpu_id, (intptr_t) ""},	// the GPU the hardware test measured


#ifdef NORMALUNIX
    CONTROLS_DEFAULTS				// controls.h: key_<action>, pad_<action>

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

    /* DOOM-0285: 9 is vanilla's bordered view -- a shrunken play area inside a
     * decorative wall-texture frame. Nobody wants that here (user, 2026-07-30):
     * the play area is always full width. 10 is the largest the menu allows
     * (DOOM-0148 keeps the status bar; 11 would hide it), so 10 is "borderless". */
    {"screenblocks",&screenblocks, 10},
    {"detaillevel",&detailLevel, 0},

    {"snd_channels",&numChannels, 3},



    {"usegamma",&usegamma, 0, SHOT_DEFAULT},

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
	if (!ConfigDefaultIsString (&defaults[i]))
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
// Applies one "name value" line of the config file; config_bounds.h owns the
// rules and their test. A bad line keeps the setting as it was and the game
// starts anyway, since the file is one the game writes itself and a bad line
// means it was corrupted or hand-edited.
//
static void M_SetDefault (const char* def, char* strparm)
{
    if (ConfigSetDefault (defaults, numdefaults, def, strparm) < 0)
	I_Error ("M_LoadDefaults: out of memory for string default");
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
// M_PinShotSettings
// For -shotverify and -shotcompare: sets every setting tagged in defaults[].
//
void M_PinShotSettings (void)
{
    ConfigPinShot (defaults, numdefaults);
}

void M_EffectSettingsJson (char* out, size_t n)
{
    ConfigEffectsJson (defaults, numdefaults, out, n);
}


//
// M_LoadDefaults
//
extern byte	scantokey[128];

void M_LoadDefaults (void)
{
    int		i;
    
    // set everything to base values
    numdefaults = sizeof(defaults)/sizeof(defaults[0]);
    for (i=0 ; i<numdefaults ; i++)
    {
	// String defaults carry a char* in defaultvalue (it falls outside
	// the small-int range); write it full-width so the pointer survives
	// on 64-bit. Numeric defaults write through the int* as before.
	if (!ConfigDefaultIsString (&defaults[i]))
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
    rb_bloom_rt = -1;
    if (!ConfigLoadFile (defaultfile, M_SetDefault))
	M_NoSaveDefaults = true;

    // DOOM-0861: a file from before the traced view had its own dial. Off there meant off
    // in both views; anything else takes the new default, from the clamp below.
    if (rb_bloom_rt < 0 && !rb_bloom)
	rb_bloom_rt = 0;

    // The config is a plain text file anyone can edit, and these settings are
    // used as array indices, an allocation size, or reach an I_Error. Clamp
    // them once, here, rather than at every use site: usegamma indexes
    // gammatable[5] during I_SetPalette, screenblocks drives R_SetViewSize,
    // detailLevel picks a column function, snd_channels sizes the channel table.
    M_ClampSetting (&usegamma, 0, 4);
    // To the nearest bound, not the default as M_ClampSetting would: a size out
    // of range still says which way it was meant. M_Init brings 11 down to 10.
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

    // The keys and pad buttons: a bad number goes back to its default, and an input
    // held twice is kept once (DOOM-0803).
    CTL_CheckLoaded ();

    // mousebuttons is &mousearray[1] over boolean[4] -- the offset is deliberate,
    // so that -1 ("unbound") is a legal index. That makes the range -1..2.
    M_ClampSetting (&mousebfire, -1, 2);
    M_ClampSetting (&mousebstrafe, -1, 2);
    M_ClampSetting (&mousebforward, -1, 2);

    // The cycling render settings. Their hotkeys step them with `(v + 1) % n`,
    // and C's % keeps the sign, so a negative value from the file stays
    // negative through every press: rt_fog -2 makes `;` index fog_msg[-1] in
    // I_HandleDebugKey and hand that pointer to strncpy, and rt_detile does the
    // same to det_name[] on `]`. Bring them into range here, once, as above.
    M_ClampSetting (&rb_detile, 0, 2);
    M_ClampSetting (&rb_fog, 0, 3);
    M_ClampSetting (&rb_bloom, 0, 3);
    M_ClampSetting (&rb_bloom_rt, 0, 3);
    M_ClampSetting (&rb_drs, 0, 1);
    M_ClampSetting (&rt_pace, 0, 1);

    // The menu rows step these within the ranges below and never bring a
    // value back from outside them: Messages toggles as 1 - v, so a 5 never
    // reaches Off; the sliders multiply the value into a bar width; FPS Counter
    // and Upscaler cycle with (v + 1) % n. fpsCorner's 3 is NUM_FPS_CORNERS-1
    // (m_menu_video.c).
    M_ClampSetting (&showMessages, 0, 1);
    M_ClampSetting (&mouseSensitivity, 0, 9);
    M_ClampSetting (&rb_exposure, RB_EXPOSURE_MIN, RB_EXPOSURE_MAX);
    M_ClampSetting (&rb_sharpness, RB_SHARPNESS_MIN, RB_SHARPNESS_MAX);
    M_ClampSetting (&fpsCorner, 0, 3);
    M_ClampSetting (&rb_upscaler, 0, 1);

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

    // Here for the settings start-up reads once (widescreen); the renderer
    // pins again on its first frame.
    if (M_CheckParm ("-shotverify") || M_CheckParm ("-shotcompare"))
	M_PinShotSettings ();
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
// Writes to the first free name the two digits at filename[at] can spell, and
// returns new_file.h's result, so M_ScreenShot can say what happened.
//
static int
WritePCXfile
( char*		filename,
  int		at,
  byte*		data,
  int		width,
  int		height,
  byte*		palette )
{
    int		i;
    int		length;
    int		got;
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
    got = NewFileWriteNumbered (filename, at, pcx, length);

    Z_Free (pcx);
    return got;
}


//
// M_ScreenShot
//
void M_ScreenShot (void)
{
    int		got;
    byte*	linear;
    char	lbmname[12];
    byte	palette[768];
    
    // munge planar buffer to linear
    linear = screens[2];
    I_ReadScreen (linear);
    
    // WritePCXfile picks the number.
    strcpy(lbmname,"DOOM00.pcx");

    // DOOM-0675: copied, because PLAYPAL is cached PU_CACHE and the Z_Malloc
    // inside WritePCXfile may purge it before the palette is written.
    memcpy (palette, W_CacheLumpName ("PLAYPAL",PU_CACHE), sizeof(palette));

    // save the pcx file
    got = WritePCXfile (lbmname, 4, linear,
			SCREENWIDTH, SCREENHEIGHT,
			palette);
    if (got == NEWFILE_TAKEN)
	I_Error ("M_ScreenShot: Couldn't create a PCX");
    players[consoleplayer].message = got ? "screen shot" : "screen shot failed";
}


