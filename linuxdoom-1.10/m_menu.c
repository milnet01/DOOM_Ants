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
// $Log:$
//
// DESCRIPTION:
//	DOOM selection menu, options, episode etc.
//	Sliders and icons. Kinda widget stuff.
//
//-----------------------------------------------------------------------------

static const char
rcsid[] __attribute__((used)) = "$Id: m_menu.c,v 1.7 1997/02/03 22:45:10 b1 Exp $";

#include <stdlib.h>
#include <stdint.h>
#include <ctype.h>


#include "doomdef.h"
#include "doomtype.h"
#include "dstrings.h"

#include "d_main.h"
#include "iwad_detect.h"   // DOOM-0060 game-select: IWAD_DOOM1/DOOM2 family codes

#include "i_system.h"
#include "i_video.h"
#include "z_zone.h"
#include "v_video.h"
#include "w_wad.h"

#include "r_local.h"


#include "hu_stuff.h"

#include "g_game.h"

#include "m_argv.h"
#include "m_swap.h"

#include "s_sound.h"

#include "doomstat.h"

// Data.
#include "sounds.h"

#include "m_menu.h"
#include "m_menu_local.h"
#include "controls.h"    // the Controls menu's wait for a key or button

#include "r_backend.h"   // renderer back-end toggle (DOOM-0026)
#include "st_stuff.h"    // ST_Y: 320x200 status-bar top, the classic HUD-safe bound (DOOM-0206 L6)
#include "ui_map.h"      // UI x to display x through the widescreen offset (DOOM-0676)
#include "menu_text.h"   // the crisp menu's draw queue (rb_text_*, rb_menu_*, rb_display_*)
#include "menu_layout.h" // where the Options menu's rows and banner start
#include "weapon_wheel.h" // DOOM-0804: the controller's weapon wheel
#include "menu_slider.h" // MenuSliderFill: a slider's filled width




extern boolean		chat_on;		// in heads-up code


//
// defaulted values
//
int			mouseSensitivity;       // has default

// Show messages has default, 0 = off, 1 = on
int			showMessages;

// FPS counter (DOOM-0046), has default. 0 = off, 1 = top-left,
// 2 = top-centre, 3 = top-right. Drawn by HU_DrawFPS.
int			fpsCorner;


// Blocky mode, has default, 0 = high, 1 = normal
int			detailLevel;		
int			screenblocks;		// has default

// temp for screenblocks (0-9)
int			screenSize;		

// -1 = no quicksave slot picked!
// -2 = none yet, but the next save made picks its slot (M_QuickSave sets this
// when it opens the save menu; it stays set if the player backs out)
int			quickSaveSlot;          

 // 1 = message to be printed
int			messageToPrint;
// ...and here is the message string!
char*			messageString;		

// message x & y
int			messageLastMenuActive;

// timed message = no input from user
boolean			messageNeedsInput;     

void    (*messageRoutine)(int response);


char gammamsg[5][26] =
{
    GAMMALVL0,
    GAMMALVL1,
    GAMMALVL2,
    GAMMALVL3,
    GAMMALVL4
};


boolean			inhelpscreens;
boolean			menuactive;

#define SKULLXOFF		(-32)

extern boolean		sendpause;




short		itemOn;			// menu item skull is on
short		skullAnimCounter;	// skull animation counter
short		whichSkull;		// which skull to draw

// graphic name of skulls
// warning: initializer-string for array of chars is too long
char    skullName[2][/*8*/9] = {"M_SKULL1","M_SKULL2"};

// current menudef
menu_t*	currentMenu;                          





//
// DOOM MENU
//
enum
{
    newgame = 0,
    options,
    loadgame,
    savegame,
    readthis,
    about,		// DOOM-0493: the no-piracy and trademark notice
    quitdoom,
    main_end
} main_e;

// A row's name is the graphic lump the generic loop in M_DrawClassicMenu draws for it,
// or "" when the menu's own routine draws the row. The main menu draws every row
// as text (M_DrawMainMenu, mainLabels[]), so no row names a lump.
menuitem_t MainMenu[]=
{
    {1,"",M_NewGame,'n'},
    {1,"",M_Options,'o'},
    {1,"",M_LoadGame,'l'},
    {1,"",M_SaveGame,'s'},
    {1,"",M_ReadThis,'r'},
    {1,"",M_About,'a'},
    {1,"",M_QuitDOOM,'q'},
    // DOOM-0060: "Game Select", spliced in by M_Init only when both games are
    // installed. Lives at index main_end; hidden by the default numitems.
    {1,"",M_ReturnToGameSelect,'g'}
};

menu_t  MainDef =
{
    main_end,
    NULL,
    MainMenu,
    M_DrawMainMenu,
    97,64,
    0
};



//
// OPTIONS MENU
//
// DOOM-0206 (v2 §4.6): two play-test content fixes. Graphic Detail is removed
// (a confirmed no-op on every backend -- M_ChangeDetail only prints "n.a."; the
// F5 keybind still calls it, so the handler + detailLevel var/config stay, only
// the row is gone). The FPS row is de-duplicated: it lived here AND in the Video
// menu -- it now lives only in the Video menu (3D tiers) and the Classic-only
// ClassicVideoDef (see rm_fps), so Options no longer carries it. The "Video" row
// stays -- it is the sole entry into the render menu (M_RendererMenu).
enum
{
    endgame,
    messages,
    renderer,
    scrnsize,
    option_empty1,
    mousesens,
    option_empty2,
    opt_controls,	// DOOM-0803; M_OptionsSyncRows takes it out when the font did not bake
    soundvol,
    opt_end
#ifdef DOOM_DEV
    // DOOM-0294: the "Developer" row lives past opt_end, and M_Init raises
    // numitems to reach it. Only a developer build (make DEV=1) has it at all.
    , opt_dev = opt_end
#endif
} options_e;

// Drawn as text by M_DrawOptions (optionsLabels[]), so no row names a lump.
menuitem_t OptionsMenu[]=
{
    {1,"",		M_EndGame,'e'},
    {1,"",		M_ChangeMessages,'m'},
    {1,"",		M_RendererMenu,'r'},
    {2,"",		M_SizeDisplay,'s'},
    {-1,"",0},
    {2,"",		M_ChangeSensitivity,'m'},
    {-1,"",0},
    {1,"",		M_Controls,'c'},
    {1,"",		M_Sound,'s'}
#ifdef DOOM_DEV
    , {1,"",		M_DevMenu,'d'}      // DOOM-0294, developer build only
#endif
};

menu_t  OptionsDef =
{
    opt_end,
    &MainDef,
    OptionsMenu,
    M_DrawOptions,
    60,OPTIONS_ROWS_Y,
    0
};


//
// Read This! MENU 1 & 2
//
enum
{
    rdthsempty1,
    read1_end
} read_e;

menuitem_t ReadMenu1[] =
{
    {1,"",M_ReadThis2,0}
};

menu_t  ReadDef1 =
{
    read1_end,
    &MainDef,
    ReadMenu1,
    M_DrawReadThis1,
    280,185,
    0
};

enum
{
    rdthsempty2,
    read2_end
} read_e2;

menuitem_t ReadMenu2[]=
{
    {1,"",M_FinishReadThis,0}
};

menu_t  ReadDef2 =
{
    read2_end,
    &ReadDef1,
    ReadMenu2,
    M_DrawReadThis2,
    330,175,
    0
};

//
// SOUND VOLUME MENU
//
enum
{
    sfx_vol,
    sfx_empty1,
    music_vol,
    sfx_empty2,
    sound_end
} sound_e;

menuitem_t SoundMenu[]=
{
    {2,"M_SFXVOL",M_SfxVol,'s'},
    {-1,"",0},
    {2,"M_MUSVOL",M_MusicVol,'m'},
    {-1,"",0}
};

menu_t  SoundDef =
{
    sound_end,
    &OptionsDef,
    SoundMenu,
    M_DrawSound,
    80,64,
    0
};

//
// Read This Menus
// Had a "quick hack to fix romero bug"
//
void M_DrawReadThis1(void)
{
    inhelpscreens = true;
    switch ( gamemode )
    {
      case commercial:
	V_DrawPatchDirect (0,0,0,W_CacheLumpName("HELP",PU_CACHE));
	break;
      case shareware:
      case registered:
      case retail:
	V_DrawPatchDirect (0,0,0,W_CacheLumpName("HELP1",PU_CACHE));
	break;
      default:
	break;
    }
    return;
}



//
// Read This Menus - optional second page.
//
void M_DrawReadThis2(void)
{
    inhelpscreens = true;
    switch ( gamemode )
    {
      case retail:
      case commercial:
	// This hack keeps us from having to change menus.
	V_DrawPatchDirect (0,0,0,W_CacheLumpName("CREDIT",PU_CACHE));
	break;
      case shareware:
      case registered:
	V_DrawPatchDirect (0,0,0,W_CacheLumpName("HELP2",PU_CACHE));
	break;
      default:
	break;
    }
    return;
}


//
// Change Sfx & Music volumes
//
void M_DrawSound(void)
{
    V_DrawPatchDirect (60,38,0,W_CacheLumpName("M_SVOL",PU_CACHE));

    M_DrawThermo(SoundDef.x,SoundDef.y+LINEHEIGHT*(sfx_vol+1),
		 16,snd_SfxVolume);

    M_DrawThermo(SoundDef.x,SoundDef.y+LINEHEIGHT*(music_vol+1),
		 16,snd_MusicVolume);
}

void M_Sound(int choice)
{
    M_SetupNextMenu(&SoundDef);
}

void M_SfxVol(int choice)
{
    switch(choice)
    {
      case 0:
	if (snd_SfxVolume)
	    snd_SfxVolume--;
	break;
      case 1:
	if (snd_SfxVolume < 15)
	    snd_SfxVolume++;
	break;
    }
	
    S_SetSfxVolume(snd_SfxVolume /* *8 */);
}

void M_MusicVol(int choice)
{
    switch(choice)
    {
      case 0:
	if (snd_MusicVolume)
	    snd_MusicVolume--;
	break;
      case 1:
	if (snd_MusicVolume < 15)
	    snd_MusicVolume++;
	break;
    }
	
    S_SetMusicVolume(snd_MusicVolume /* *8 */);
}




//
// M_DrawMainMenu
//
// Display-string labels for the main-menu rows, in item order. Also feeds the
// crisp 3D-tier registry (crispMenus[]). One longer than main_end: MainDef gets a +1 for
// the spliced "Game Select" row (DOOM-0060), drawn only when M_Init bumps
// MainDef.numitems. M_Init keeps this in item order across the DOOM-II reshuffle.
static const char* mainLabels[] =
{
    "New Game", "Options", "Load Game", "Save Game", "Read This!", "About",
    "Quit Game", "Game Select"
};

void M_DrawMainMenu(void)
{
    int i;

    V_DrawPatchDirect (94,2,0,W_CacheLumpName("M_DOOM",PU_CACHE));

    // DOOM-0206: draw every item in the red HUD font at one uniform "medium" size
    // (scale 2), rather than the mixed big-red graphic lumps + tiny "Game Select"
    // text. MainMenu names no lumps, so nothing draws underneath. mainLabels[] tracks
    // the item order (incl. the DOOM-II reshuffle and the spliced Game Select row),
    // so this covers whichever rows are currently visible.
    for (i = 0; i < MainDef.numitems; i++)
	M_WriteTextScaled(MainDef.x, MainDef.y + i*LINEHEIGHT,
			  (char *)mainLabels[i], 2);
}




//
// M_Options
//
// DOOM-0206 (L6 review fix): hu_font display strings for the Detail/Messages
// value columns (INV-7: value columns share the uniform row size too), drawn as
// text instead of the oversized big-red M_GD*/M_MSG* graphic lumps. Indices:
// showMessages 0=Off/1=On (the original patch truth). (detailValueNames removed
// with the Graphic Detail row -- DOOM-0206 v2 §4.6; detailLevel var itself stays.)
static const char* msgValueNames[]	= {"Off","On"};
#define NUM_MSG_VALUES	MENU_ROWS(msgValueNames)

// The Messages row's value name; out of range (a hand-edited config) reads as Off.
static const char* M_MessagesName(void)
{
    return msgValueNames[(showMessages >= 0 && showMessages < NUM_MSG_VALUES) ? showMessages : 0];
}

// Decode a WAD patch lump to a straight-alpha RGBA buffer via PLAYPAL, optionally
// brightening every colour by brightPct/100 (clamped). brightPct=100 = no brighten
// (the lump keeps its own colours). Caller owns the returned malloc'd buffer.
// Returns NULL on failure. Column walk mirrors V_DrawPatch (v_video.c).
// Menu art is drawn on a 320x200 screen; larger is refused (DOOM-0755).
enum { MENU_ART_MAX_EDGE = 1024 };
static unsigned char* M_DecodePatchRGBA(const char* lump, int brightPct, int* out_w, int* out_h)
{
    // DOOM-0432: the patch's offsets are its own; ask before following them.
    int lumpnum = W_CheckNumForName((char*)lump);   // legacy API takes char*
    if (lumpnum < 0 || !W_PatchLumpOk(lumpnum)) return NULL;
    // Both lumps are purgeable, so loading either can free the other (the DOOM-0406
    // shape). The palette is copied out first, leaving the patch the only cached lump
    // this walks (DOOM-0574).
    const byte* cachedPal = (const byte*)W_CacheLumpName("PLAYPAL", PU_CACHE);
    if (!cachedPal) return NULL;
    byte pal[768];
    memcpy(pal, cachedPal, sizeof pal);
    patch_t* p = (patch_t*)W_CacheLumpNum(lumpnum, PU_CACHE);
    if (!p) return NULL;
    int w = SHORT(p->width), h = SHORT(p->height);
    // DOOM-0755: nothing else bounds a PWAD patch's height, and this buffer is kept.
    if (w <= 0 || h <= 0 || w > MENU_ART_MAX_EDGE || h > MENU_ART_MAX_EDGE) return NULL;
    unsigned char* rgba = (unsigned char*)calloc((size_t)w * h, 4);   // transparent
    if (!rgba) return NULL;
    for (int x = 0; x < w; x++)
    {
	const column_t* col = (const column_t*)((const byte*)p + LONG(p->columnofs[x]));
	while (col->topdelta != 0xff)
	{
	    const byte* src = (const byte*)col + 3;
	    for (int i = 0; i < col->length; i++)
	    {
		int y = col->topdelta + i;
		if (y < 0 || y >= h) continue;
		int idx = src[i];
		unsigned char* d = rgba + ((size_t)y * w + x) * 4;
		for (int k = 0; k < 3; k++)
		{
		    int v = pal[idx * 3 + k] * brightPct / 100;
		    d[k] = (unsigned char)(v > 255 ? 255 : v);
		}
		d[3] = 255;
	    }
	    col = R_NextPost (col);
	}
    }
    *out_w = w; *out_h = h;
    return rgba;
}

// A menu picture decoded once and kept.
typedef struct { unsigned char* rgba; int w, h; } menuart_t;

// Decode the lump into art on first use, then hand out the kept copy. A failed
// decode keeps nothing, so the next call tries again.
static const unsigned char* M_CachedArtRGBA(menuart_t* art, const char* lump, int brightPct,
					    int* out_w, int* out_h)
{
    if (!art->rgba)
    {
	art->rgba = M_DecodePatchRGBA(lump, brightPct, &art->w, &art->h);
	if (!art->rgba)
	    return NULL;
    }
    *out_w = art->w; *out_h = art->h;
    return art->rgba;
}

// The crisp menu cursor: M_SKULL1, brightened. i_video.c and r_vulkan.cpp upload
// it as the cursor texture; r_vulkan.cpp declares it extern "C" (this file is
// compiled as C).
const unsigned char* M_CursorSkullRGBA(int* out_w, int* out_h)
{
    static menuart_t skull;
    // Brightened so the skull reads bright over the dim menu.
    return M_CachedArtRGBA(&skull, "M_SKULL1", 135, out_w, out_h);
}

// DOOM-0206: the M_DOOM logo for the crisp main-menu title, in its own colours
// (100 = no brighten).
const unsigned char* M_MenuLogoRGBA(int* out_w, int* out_h)
{
    static menuart_t logo;
    return M_CachedArtRGBA(&logo, "M_DOOM", 100, out_w, out_h);
}


// DOOM-0206 (L6): Options row labels as hu_font display strings (INV-7: one
// uniform row size), in place of the oversized big-red graphic lumps. Under the
// 3D tiers the same table feeds the crisp renderer (M_DrawCrispMenu). Spacer
// rows (option_empty*) carry "". "Video" (renderer row) shows the active tier
// name beside it; its value comes from the value provider.
static const char* optionsLabels[] =
{
    "End Game",           // endgame
    "Messages",           // messages
    "Video",              // renderer   (value = active tier name)
    "Screen Size",        // scrnsize   (status 2: thermo on the row below)
    "",                   // option_empty1
    "Mouse Sensitivity",  // mousesens  (status 2: thermo on the row below)
    "",                   // option_empty2
    "Controls",           // opt_controls
    "Sound Volume"        // soundvol
#ifdef DOOM_DEV
    , "Developer"         // opt_dev    (DOOM-0294, developer build only)
#endif
};

void M_DrawOptions(void)
{
    int i;

    // Title banner kept as art (INV-7 exempt). OptionsDef.y is the slid-up one here.
    const int bannerY = MenuBannerY(OptionsDef.y);

    if (bannerY >= 0)
	V_DrawPatchDirect (108,bannerY,0,W_CacheLumpName("M_OPTTTL",PU_CACHE));

    // Uniform hu_font row labels (INV-7) -- one size for every Options row.
    // Bounded by numitems, not opt_end, so the DOOM-0294 Developer row draws
    // when it has been spliced in and stays invisible when it has not.
    for (i = 0 ; i < OptionsDef.numitems ; i++)
	if (optionsLabels[i][0])
	    M_WriteText(OptionsDef.x,OptionsDef.y+LINEHEIGHT*i,(char *)optionsLabels[i]);

    // DOOM-0206 (L6 review fix): value columns as hu_font text, not big-red
    // patches (INV-7 uniform row size).
    M_WriteText(OptionsDef.x + 120,OptionsDef.y+LINEHEIGHT*messages,
		(char *)M_MessagesName());

    // DOOM-0206 (L3): the "Video" row (label from optionsLabels[renderer]) opens
    // the crisp VideoDef in the 3D tiers, ClassicVideoDef in Classic
    // (M_RendererMenu branches on rendermode). The value shows the active tier.
    // (v2 §4.6: the FPS row that used to sit here was removed -- it now lives in
    // the Video menu / ClassicVideoDef only.)
    M_WriteText(OptionsDef.x + 88,OptionsDef.y+LINEHEIGHT*renderer,
		(char *)RB_ModeMenuName(rendermode));

    M_DrawThermo(OptionsDef.x,OptionsDef.y+LINEHEIGHT*(mousesens+1),
		 10,mouseSensitivity);
	
    M_DrawThermo(OptionsDef.x,OptionsDef.y+LINEHEIGHT*(scrnsize+1),
		 8,screenSize);
}

// DOOM-0803: only the crisp skin can draw the Controls menu, so without its font the
// Options menu has no Controls row. The row is taken out rather than blanked: the
// bitmap menu has no room for an empty one.
static void M_OptionsSyncRows(void)
{
    static const menuitem_t	row = {1,"",M_Controls,'c'};
    static boolean		shown = true;
    const boolean		show = mt_font_ready() != 0;
    const int			below = MENU_ROWS(OptionsMenu) - opt_controls - 1;

    if (show == shown)
	return;
    shown = show;
    if (show)
    {
	memmove(&OptionsMenu[opt_controls + 1], &OptionsMenu[opt_controls], below * sizeof(OptionsMenu[0]));
	memmove(&optionsLabels[opt_controls + 1], &optionsLabels[opt_controls], below * sizeof(optionsLabels[0]));
	OptionsMenu[opt_controls] = row;
	optionsLabels[opt_controls] = "Controls";
	OptionsDef.numitems++;
	return;
    }
    memmove(&OptionsMenu[opt_controls], &OptionsMenu[opt_controls + 1], below * sizeof(OptionsMenu[0]));
    memmove(&optionsLabels[opt_controls], &optionsLabels[opt_controls + 1], below * sizeof(optionsLabels[0]));
    OptionsDef.numitems--;
    if (OptionsDef.lastOn >= OptionsDef.numitems)
	OptionsDef.lastOn = OptionsDef.numitems - 1;
    if (currentMenu == &OptionsDef && itemOn >= OptionsDef.numitems)
	itemOn = OptionsDef.numitems - 1;
}

void M_Options(int choice)
{
    M_OptionsSyncRows();
    M_SetupNextMenu(&OptionsDef);
}

static const char* soundLabels[] =
{
    "Sound Volume", "", "Music Volume", ""
};
static void M_OptionsCrispValue(int i, crispval_t* cv)
{
    switch (i)
    {
      case messages:  cv->str = M_MessagesName(); break;
      case renderer:  cv->str = (const char*)RB_ModeMenuName(rendermode); break;
      // Sliders share the classic thermo scales: Screen Size 0..7 (M_SizeDisplay),
      // Mouse Sensitivity 0..9 (thermWidth 10). See the classic M_DrawThermo calls.
      case scrnsize:  cv->slider = 1; cv->num = screenSize;       cv->den = 7; break;
      case mousesens: cv->slider = 1; cv->num = mouseSensitivity; cv->den = 9; break;
      default: break;   // endgame, soundvol = action rows (no value); spacers handled by st==-1
    }
}

static void M_SoundCrispValue(int i, crispval_t* cv)
{
    switch (i)
    {
      case sfx_vol:   cv->slider = 1; cv->num = snd_SfxVolume;   cv->den = 15; break;
      case music_vol: cv->slider = 1; cv->num = snd_MusicVolume; cv->den = 15; break;
      default: break;   // spacers handled by st==-1
    }
}


_Static_assert (main_end + 1 <= MAXCRISPROWS, "MainDef (with Game Select) exceeds MAXCRISPROWS");
_Static_assert (opt_end + 1 <= MAXCRISPROWS, "OptionsDef (with Developer) exceeds MAXCRISPROWS");
_Static_assert (sound_end <= MAXCRISPROWS, "SoundDef exceeds MAXCRISPROWS");
ASSERT_MENU_TABLES (MainMenu, mainLabels, main_end + 1);
#ifdef DOOM_DEV
ASSERT_MENU_TABLES (OptionsMenu, optionsLabels, opt_dev + 1);
#else
ASSERT_MENU_TABLES (OptionsMenu, optionsLabels, opt_end);
#endif
ASSERT_MENU_TABLES (SoundMenu, soundLabels, sound_end);

typedef struct
{
    menu_t*      menu;
    const char*  title;
    const char** labels;
    crispValFn   valueFn;   // NULL => label-only menu
    void       (*syncRows)(void);    // NULL, or bring row statuses up to date before a draw
    int        (*rowHidden)(int i);  // NULL, or nonzero for a row not drawn now
    // NULL, or what a menu with more than a value column adds: width is the display
    // width its columns need, frame moves the columns and draws what does not scroll,
    // cells draws row i's extra columns.
    int        (*width)(void);
    void       (*frame)(crisplayout_t* lay);
    void       (*cells)(int i, int sel, int y, const crisplayout_t* lay);
} crispmenu_t;

#define CRISP_SCALE	1.7f		// every menu's glyph size, where its columns fit
float crispScale = CRISP_SCALE;

// The registry IS the crisp whitelist: only menus listed here draw crisp under a
// 3D tier (M_MenuIsCrisp == membership). Everything else — the bespoke fullscreen
// help screens (ReadDef1/2), the DOOM 1-vs-2 chooser (GameSelectDef), and (for now)
// Load/Save with their editable slots — falls through to the classic bitmap path,
// exactly as under Classic. ClassicVideoDef is only ever current under Classic
// (M_RendererMenu routes 3D -> VideoDef); DOOM-0211 lists it so Classic draws it
// crisp once the SDL presenter has its font.
static const crispmenu_t crispMenus[] =
{
    { &MainDef,    "DOOM",           mainLabels,    NULL },
    { &EpiDef,     "WHICH EPISODE?", episodeLabels, NULL },
    { &NewDef,     "CHOOSE SKILL",   skillLabels,   NULL },
    { &OptionsDef, "OPTIONS",        optionsLabels, M_OptionsCrispValue,
      M_OptionsSyncRows },
    { &ControlsDef, "CONTROLS",      controlsLabels, M_ControlsCrispValue,
      NULL, NULL, M_ControlsWidth, M_ControlsFrame, M_ControlsCells },
    { &SoundDef,   "SOUND VOLUME",   soundLabels,   M_SoundCrispValue },
    { &VideoDef,   "VIDEO",          videoLabels,   M_VideoCrispValue,
      M_VideoSyncRows, M_VideoRowHidden },
    { &ClassicVideoDef, "VIDEO",         rendererLabels, M_RendererCrispValue }
#ifdef DOOM_DEV
    , { &DeveloperDef, "DEVELOPER",  developerLabels, M_DevCrispValue }
#endif
};

static const crispmenu_t* M_FindCrispMenu(menu_t* m)
{
    unsigned k;
    for (k = 0 ; k < sizeof(crispMenus) / sizeof(crispMenus[0]) ; k++)
	if (crispMenus[k].menu == m)
	    return &crispMenus[k];
    return NULL;
}

// The scroll window of a row-list menu taller than its band, derived from the
// cursor alone (INV-4): maxRows rows fit, nRows are listed, the cursor is on
// the selPos'th. When the list does not fit, the bottom slot is kept for the
// down-arrow before the rows are counted (the up-arrow sits in the gap above
// the list and costs no row), and a band too short for one row shows none.
// M_DrawCrispMenu and the Classic developer menu both scroll through this.
void M_ScrollWindow(int maxRows, int nRows, int selPos,
		    int* winRows, int* scrollTop, int* arrowRoom)
{
    if (maxRows < 0) maxRows = 0;
    *scrollTop = 0;
    if (maxRows >= nRows)
    {
	*winRows   = nRows;
	*arrowRoom = 0;
	return;
    }
    *arrowRoom = (maxRows >= 2) ? 1 : 0;   // a row AND the arrow needs two
    *winRows   = maxRows - *arrowRoom;
    if (*winRows > 0)
    {
	*scrollTop = selPos - *winRows / 2;
	if (*scrollTop > nRows - *winRows) *scrollTop = nRows - *winRows;
	if (*scrollTop < 0) *scrollTop = 0;
    }
}

// DOOM-0617: rows come and go (rowHidden). vis[] lists the rows drawn now, in
// order, and the scroll window and row positions run over it, so a hidden row
// takes no space. Returns their count; *selPos is the cursor's place among them.
static int M_CrispShownRows(const crispmenu_t* d, int nItems, int* vis, int* selPos)
{
    int k, nVis = 0;

    if (d->syncRows)
	d->syncRows();
    *selPos = 0;
    for (k = 0 ; k < nItems && nVis < MAXCRISPROWS ; k++)
    {
	if (d->rowHidden && d->rowHidden(k))
	    continue;
	if (k == itemOn)
	    *selPos = nVis;
	vis[nVis++] = k;
    }
    return nVis;
}

// Place a value menu's two columns so that no label runs into its value or slider,
// shrinking the menu's text on a picture too narrow for them at full size.
static void M_CrispValueColumns(const crispmenu_t* d, int nItems, crisplayout_t* lay)
{
    int textW = 0, barRowW = 0, j;

    for (j = 0 ; j < nItems ; j++)
    {
	crispval_t cv;
	int w = rb_text_width(d->labels[j], crispScale);

	cv.str = ""; cv.slider = 0; cv.num = 0; cv.den = 1; cv.centered = 0; cv.valcol = 0;
	if (d->menu->menuitems[j].status != -1)		// a heading or hidden row has no value
	    d->valueFn(j, &cv);
	if (cv.slider)
	{
	    if (w > barRowW) barRowW = w;
	    continue;
	}
	if (cv.centered)
	    continue;
	if (cv.str && cv.str[0])
	    w += rb_text_width(cv.str, crispScale);
	if (w > textW) textW = w;
    }

    crispScale *= MenuValueColumns(lay->dispW, textW, barRowW, MenuColumnGap(lay->rowH),
				   MenuColumnMargin(lay->rowH), &lay->colX, &lay->valRightX);
    lay->rowH = rb_text_line_height(crispScale);
}

// Fill in lay's columns and row positions from its dispW and rowH.
static void M_CrispPlaceRows(const crispmenu_t* d, int nItems, crisplayout_t* lay)
{
    // A label-only menu (main / episode / skill — no value column) reads unbalanced
    // hugging the left margin, so centre its label column as a block: every row shares
    // the left edge that centres the WIDEST label (a clean aligned column sitting in the
    // screen centre, not ragged per-row centring). Menus with a value column keep the
    // left-label / right-value span, which already fills the width.
    int labelOnly = (d->valueFn == NULL);

    lay->colX      = lay->dispW / 4;               // label column of a value menu
    lay->valRightX = lay->dispW - lay->dispW / 4;  // right-aligned value column
    // A menu with a width() lays its own columns out in its frame().
    if (!labelOnly && !d->width)
	M_CrispValueColumns(d, nItems, lay);
    lay->rowsTopY  = lay->rowH * 3;                // the title, then one blank row
    if (labelOnly)
    {
	int maxW = 0, j;
	for (j = 0 ; j < nItems ; j++)
	{
	    int w = rb_text_width(d->labels[j], crispScale);
	    if (w > maxW) maxW = w;
	}
	lay->colX = (lay->dispW - maxW) / 2;
	if (lay->colX < 0) lay->colX = 0;
    }

    // Row pitch. Label-only menus (few rows) get extra vertical breathing space so
    // rows aren't cramped and the skull cursor clears its neighbours; value menus
    // (e.g. the long Video list) stay tight so the whole list still fits above the
    // HUD without scrolling.
    lay->rowStride = labelOnly ? lay->rowH + lay->rowH / 2 : lay->rowH;
}

// The title, centred and in the rows' glyph size (INV-7). It replaces the bitmap
// banner (M_DOOM/M_OPTTTL/...), so there is no red-on-red overlap. The main menu
// draws the real M_DOOM logo lump instead, once that picture is ready.
static void M_DrawCrispTitle(const menu_t* menu, const crispmenu_t* d,
			     const crisplayout_t* lay)
{
    int titleY = lay->rowH;

    if (menu == &MainDef && rb_menu_logo_ready())
    {
	int lh = lay->rowH * 2;                    // the title row and the blank one
	int lw = rb_menu_logo_width(lh);
	rb_menu_draw_logo((lay->dispW - lw) / 2, titleY, lh);
    }
    else
    {
	int tw = rb_text_width(d->title, crispScale);

	if (titleY + lay->rowH > rb_menu_safe_bottom())	// a very short window
	    return;
	rb_text_draw(d->title, (lay->dispW - tw) / 2, titleY, crispScale, crispLabelCol);
    }
}

// Row i of the menu at height y; status is its menuitem's, sel the cursor's row.
static void M_DrawCrispRow(const crispmenu_t* d, int i, int status, int sel, int y,
			   const crisplayout_t* lay)
{
    const char* label = d->labels[i];
    unsigned lc = sel ? crispSelCol : crispLabelCol;
    crispval_t cv;

    cv.str = ""; cv.slider = 0; cv.num = 0; cv.den = 1; cv.centered = 0; cv.valcol = 0;
    if (d->valueFn)
	d->valueFn(i, &cv);

    if (status == -1)
    {
	// Section heading: CAPS + colour, no value (INV-7 keeps the size).
	rb_text_draw(label, lay->colX, y, crispScale, crispHeadCol);
    }
    else if (cv.centered)
    {
	// Centred label, no value (e.g. the Video menu's "Back" row).
	int w = rb_text_width(label, crispScale);
	rb_text_draw(label, (lay->dispW - w) / 2, y, crispScale, lc);
    }
    else if (cv.slider)
    {
	// Slider: label left, a crisp bar filling with num/den (each row supplies
	// its own scale).
	int barW = lay->dispW / 5;
	int barX = lay->valRightX - barW;
	int barH = lay->rowH / 3;
	int barY, fillW;
	if (barH < 2) barH = 2;
	barY = y + (lay->rowH - barH) / 2;
	if (barY + barH > lay->bottom) barY = lay->bottom - barH;   // INV-2 clamp
	rb_text_draw(label, lay->colX, y, crispScale, lc);
	rb_menu_fill(barX, barY, barW, barH, 0x303030FFu);            // track
	fillW = MenuSliderFill(barW, cv.num, cv.den);
	if (fillW > 0)
	    rb_menu_fill(barX, barY, fillW, barH, sel ? crispSelCol : 0xC0C0C0FFu);
    }
    else
    {
	// Label left + optional right-aligned value string. A label-only menu (NULL
	// provider) leaves cv.str "" and just draws the left label.
	rb_text_draw(label, lay->colX, y, crispScale, lc);
	if (cv.str && cv.str[0])
	{
	    unsigned vc = cv.valcol ? cv.valcol : crispValCol;
	    int w = rb_text_width(cv.str, crispScale);
	    rb_text_draw(cv.str, lay->valRightX - w, y, crispScale, vc);
	}
    }
}

// The skull beside the row whose top is rowTopY, left of the label column.
static void M_DrawCrispCursor(int rowTopY, const crisplayout_t* lay)
{
    if (rb_menu_cursor_ready())
    {
	// Crisp skull cursor: display-res, bright, sized to one text row. Sit it fully
	// left of the (maybe centred) label column with a small gap. Drawn in the crisp
	// layer (over the dim, hence bright).
	int ch = lay->rowH;
	int cw = rb_menu_cursor_width(ch);
	int cx = lay->colX - cw - lay->rowH / 3;
	if (cx < 0) cx = 0;
	rb_menu_draw_cursor(cx, rowTopY, ch);
    }
    else
    {
	// Fallback (crisp cursor sprite didn't bake): the original paletted skull in the
	// 320x200 overlay. Chunkier + dimmer, but keeps a cursor. Map the row centre back to
	// the virtual canvas, centre by the skull's real height, sit it left of the column.
	patch_t* skp = (patch_t*)W_CacheLumpName(skullName[whichSkull], PU_CACHE);
	int rowCenter = rowTopY + lay->rowH / 2;
	int vy = (int)((double)rowCenter * (double)ORIGHEIGHT / (double)lay->dispH) - SHORT(skp->height) / 2;
	int vx = UI_FromDisplayX(lay->colX, WIDESCREENDELTA, SCREENWIDTH / HIRES, lay->dispW)
		 - SHORT(skp->width) - 4;
	V_DrawPatchDirect(vx, vy, 0, skp);
    }
}

//
// DOOM-0206 (v2 §4.6): draw ANY registered row-list menu crisp, in the display-pixel
// font (rb_text_*): the dim backdrop, the title, every label with its right-aligned
// value or slider bar, and the skull cursor. The title, labels and values come from
// the registry (M_FindCrispMenu). M_Drawer routes here via M_MenuIsCrisp and skips
// its generic patch/skull loop. The font is a fixed size (INV-7); when the list is
// taller than the HUD-safe band an itemOn-derived scroll window with up/down arrows
// keeps the selection visible and every element above the bound (INV-2):
// M_ScrollWindow.
//
void M_DrawCrispMenu(menu_t* menu)
{
    const crispmenu_t* d = M_FindCrispMenu(menu);
    crisplayout_t lay;
    int maxRows, nVis, selPos, winRows, scrollTop, arrowRoom, v;
    int vis[MAXCRISPROWS];

    lay.dispW  = rb_display_width();
    lay.dispH  = rb_display_height();
    lay.bottom = rb_menu_safe_bottom();

    // Menu backdrop (dim to the HUD-safe bound). Nothing else draws if the font never baked
    // or the menu isn't registered (defensive; M_MenuIsCrisp only lets registered menus here).
    rb_menu_dim();
    crispScale = CRISP_SCALE;
    if (d && d->width && d->width() > lay.dispW)	// a window too narrow for the columns
	crispScale = CRISP_SCALE * (float)lay.dispW / (float)d->width();
    lay.rowH = rb_text_line_height(crispScale);
    if (lay.rowH < 1 || !d)
	return;

    nVis = M_CrispShownRows(d, menu->numitems, vis, &selPos);
    M_CrispPlaceRows(d, menu->numitems, &lay);
    if (d->frame)
	d->frame(&lay);

    // The rows that fit between the title and the HUD-safe bound. The window is
    // live-resizable with no minimum height and rowH is measured once, so the band
    // can be shorter than one row: M_ScrollWindow then shows none.
    maxRows = (lay.bottom - lay.rowsTopY) / lay.rowStride;
    M_ScrollWindow(maxRows, nVis, selPos, &winRows, &scrollTop, &arrowRoom);

    M_DrawCrispTitle(menu, d, &lay);

    // Up/down scroll arrows (same glyph size, INV-7), both inside the HUD-safe bound by
    // construction: up in the gap above the list, down in the reserved bottom slot.
    if (scrollTop > 0)
    {
	int aw = rb_text_width("^", crispScale);
	rb_text_draw("^", (lay.dispW - aw) / 2, lay.rowsTopY - lay.rowH,
		     crispScale, crispHeadCol);
    }
    if (arrowRoom && scrollTop + winRows < nVis)
    {
	int aw = rb_text_width("v", crispScale);
	rb_text_draw("v", (lay.dispW - aw) / 2, lay.rowsTopY + winRows * lay.rowStride,
		     crispScale, crispHeadCol);
    }

    for (v = 0 ; v < winRows ; v++)
    {
	int i = vis[scrollTop + v];
	int y = lay.rowsTopY + v * lay.rowStride;
	M_DrawCrispRow(d, i, menu->menuitems[i].status, i == itemOn, y, &lay);
	if (d->cells)
	    d->cells(i, i == itemOn, y, &lay);
    }

    // Skull cursor, only when a row was drawn for it to sit on: winRows == 0
    // means not even one row fits above the HUD-safe bound. Its visual row is
    // selPos - scrollTop, inside [0, winRows) because scrollTop is clamped from
    // selPos.
    if (winRows > 0)
	M_DrawCrispCursor(lay.rowsTopY + (selPos - scrollTop) * lay.rowStride, &lay);
}

//
//      Toggle messages on/off
//
void M_ChangeMessages(int choice)
{
    showMessages = 1 - showMessages;
	
    if (!showMessages)
	players[consoleplayer].message = MSGOFF;
    else
	players[consoleplayer].message = MSGON ;

    message_forced = true;
}


//
// M_ReadThis
//
void M_ReadThis(int choice)
{
    M_SetupNextMenu(&ReadDef1);
}

void M_ReadThis2(int choice)
{
    M_SetupNextMenu(&ReadDef2);
}

void M_FinishReadThis(int choice)
{
    M_SetupNextMenu(&MainDef);
}




void M_ChangeSensitivity(int choice)
{
    switch(choice)
    {
      case 0:
	if (mouseSensitivity)
	    mouseSensitivity--;
	break;
      case 1:
	if (mouseSensitivity < 9)
	    mouseSensitivity++;
	break;
    }
}




void M_ChangeDetail(int choice)
{
    detailLevel = 1 - detailLevel;

    // FIXME - does not work. Remove anyway?
    fprintf( stderr, "M_ChangeDetail: low detail mode n.a.\n");

    return;
    
    /*R_SetViewSize (screenblocks, detailLevel);

    if (!detailLevel)
	players[consoleplayer].message = DETAILHI;
    else
	players[consoleplayer].message = DETAILLO;*/
}

void M_SizeDisplay(int choice)
{
    switch(choice)
    {
      case 0:
	if (screenSize > 0)
	{
	    screenblocks--;
	    screenSize--;
	}
	break;
      case 1:
	// Stop at screenSize 7 -> screenblocks 10: one short of the HUD-less
	// fullscreen view (11), so the status bar can't be slid away (DOOM-0148).
	if (screenSize < 7)
	{
	    screenblocks++;
	    screenSize++;
	}
	break;
    }
	

    R_SetViewSize (screenblocks, detailLevel);
}




//
//      Menu Functions
//
void
M_DrawThermo
( int	x,
  int	y,
  int	thermWidth,
  int	thermDot )
{
    int		xx;
    int		i;
    // DOOM-0435: looked up once, not per segment (see M_DrawSaveLoadBorder).
    patch_t*	middle = W_CacheLumpName("M_THERMM",PU_CACHE);

    xx = x;
    V_DrawPatchDirect (xx,y,0,W_CacheLumpName("M_THERML",PU_CACHE));
    xx += 8;
    for (i=0;i<thermWidth;i++)
    {
	V_DrawPatchDirect (xx,y,0,middle);
	xx += 8;
    }
    V_DrawPatchDirect (xx,y,0,W_CacheLumpName("M_THERMR",PU_CACHE));

    V_DrawPatchDirect ((x+8) + thermDot*8,y,
		       0,W_CacheLumpName("M_THERMO",PU_CACHE));
}



void
M_StartMessage
( char*		string,
  void*		routine,
  boolean	input )
{
    messageLastMenuActive = menuactive;
    messageToPrint = 1;
    messageString = string;
    messageRoutine = routine;
    messageNeedsInput = input;
    menuactive = true;
    return;
}



//
// Find string width from hu_font chars
//
int M_StringWidth(char* string)
{
    int             i;
    int             w = 0;
    int             c;
	
    for (i = 0;i < strlen(string);i++)
    {
	c = D_ToUpper(string[i]) - HU_FONTSTART;
	if (c < 0 || c >= HU_FONTSIZE)
	    w += HU_SPACEWIDTH;
	else
	    w += SHORT (hu_font[c]->width);
    }
		
    return w;
}



//
//      Find string height from hu_font chars
//
int M_StringHeight(char* string)
{
    int             i;
    int             h;
    int             height = SHORT(hu_font[0]->height);
	
    h = height;
    for (i = 0;i < strlen(string);i++)
	if (string[i] == '\n')
	    h += height;
		
    return h;
}


//
// Write a string in the hu_font, each glyph at an integer `scale` multiple,
// stopping at the right edge. With clipY the string also stops at the first
// glyph above or below the screen (DOOM-0230); cy only grows, so nothing later
// in it could come back into view.
//
static void M_WriteGlyphs(int x, int y, char* string, int scale, boolean clipY)
{
    int		w;
    char*	ch;
    int		c;
    int		cx;
    int		cy;

    ch = string;
    cx = x;
    cy = y;

    while(1)
    {
	c = *ch++;
	if (!c)
	    break;
	if (c == '\n')
	{
	    cx = x;
	    cy += 12*scale;
	    continue;
	}

	c = D_ToUpper(c) - HU_FONTSTART;
	if (c < 0 || c>= HU_FONTSIZE)
	{
	    cx += HU_SPACEWIDTH*scale;
	    continue;
	}

	w = SHORT (hu_font[c]->width);
	if (cx+w*scale > ORIGWIDTH)
	    break;
	if (clipY && (cy < 0 || cy + SHORT(hu_font[c]->height)*scale > ORIGHEIGHT))
	    break;
	V_DrawPatchScaled(cx, cy, 0, hu_font[c], scale);
	cx += w*scale;
    }
}

void M_WriteText(int x, int y, char* string)
{
    M_WriteGlyphs(x, y, string, 1, false);
}

// The Classic main menu draws every item at one uniform "medium" size with this
// (DOOM-0206).
void M_WriteTextScaled(int x, int y, char* string, int scale)
{
    M_WriteGlyphs(x, y, string, scale, true);
}



//
// CONTROL PANEL
//

//
// An input event as the menu key it stands for, or -1. The pad's stick and the
// mouse step like the arrow keys, each held back by its own repeat delay; pad
// and mouse buttons select and go back, once per press. Call it once per event:
// it keeps the repeat delays, the buttons held and the mouse's motion between
// calls.
//
static int M_EventToKey(event_t* ev)
{
    int             ch;
    static  int     joywait = 0;
    static  int     joybuttons = 0;	// last ev_joystick button mask
    static  int     mousewait = 0;
    static  int     mousey = 0;
    static  int     lasty = 0;
    static  int     mousex = 0;
    static  int     lastx = 0;
	
    ch = -1;
	
    if (ev->type == ev_joystick && joywait < I_GetTime())
    {
	if (ev->data3 == -1)
	{
	    ch = KEY_UPARROW;
	    joywait = I_GetTime() + 5;
	}
	else if (ev->data3 == 1)
	{
	    ch = KEY_DOWNARROW;
	    joywait = I_GetTime() + 5;
	}
		
	if (ev->data2 == -1)
	{
	    ch = KEY_LEFTARROW;
	    joywait = I_GetTime() + 2;
	}
	else if (ev->data2 == 1)
	{
	    ch = KEY_RIGHTARROW;
	    joywait = I_GetTime() + 2;
	}
		
    }
    // The pad posts its button state every tic, so a held button would repeat
    // every joywait. Select and back act once per press instead: a held A that
    // picked Quit Game used to repeat as Enter and answer the prompt's "yes"
    // (DOOM-0160 maps Enter to yes). Outside the joywait gate, so a press just
    // after a stick move is not lost.
    if (ev->type == ev_joystick)
    {
	int	pressed = ev->data1 & ~joybuttons;

	joybuttons = ev->data1;
	if (pressed&1)
	{
	    ch = KEY_ENTER;
	    joywait = I_GetTime() + 5;
	}
	if (pressed&2)
	{
	    ch = KEY_BACKSPACE;
	    joywait = I_GetTime() + 5;
	}
    }
    else
    {
	if (ev->type == ev_mouse)
	{
	    // Every ev_mouse carries the button state. Read outside the mousewait
	    // gate, so a press just after a step is not lost.
	    int	pressed = CTL_MousePresses (ev->data1);

	    if (mousewait < I_GetTime())
	    {
		// mousey/mousex sum the motion; lasty/lastx hold the sum the next step
		// is measured from. A step moves both on together, which drops any
		// motion past the step instead of counting it toward the next one.
		mousey += ev->data3;
		if (mousey < lasty-30)
		{
		    ch = KEY_DOWNARROW;
		    mousewait = I_GetTime() + 5;
		    mousey = lasty -= 30;
		}
		else if (mousey > lasty+30)
		{
		    ch = KEY_UPARROW;
		    mousewait = I_GetTime() + 5;
		    mousey = lasty += 30;
		}

		mousex += ev->data2;
		if (mousex < lastx-30)
		{
		    ch = KEY_LEFTARROW;
		    mousewait = I_GetTime() + 5;
		    mousex = lastx -= 30;
		}
		else if (mousex > lastx+30)
		{
		    ch = KEY_RIGHTARROW;
		    mousewait = I_GetTime() + 5;
		    mousex = lastx += 30;
		}
	    }

	    // A click also holds the steps back, so the hand's jerk does not move
	    // the cursor.
	    if (pressed&1)
	    {
		ch = KEY_ENTER;
		mousewait = I_GetTime() + 15;
	    }
	    if (pressed&2)
	    {
		ch = KEY_BACKSPACE;
		mousewait = I_GetTime() + 15;
	    }
	}
	else
	    if (ev->type == ev_keydown)
	    {
		ch = ev->data1;
	    }
    }

    return ch;
}

//
// A key while a menu is open: move the cursor, step a slider, choose a row,
// go back, or jump to a row by its key.
//
static boolean M_MenuKey(int ch)
{
    int             i;
    int             k;

    CTL_ClearNote ();	// the Controls menu's message stays until the next key

    // DOOM-0676: bring hidden rows up to date before a key moves the cursor. The
    // draw does this too, but a key can arrive first (`~` hides rows mid-frame).
    {
	const crispmenu_t* cd = M_FindCrispMenu(currentMenu);
	if (cd && cd->syncRows)
	    cd->syncRows();
    }

    // Keys usable within menu
    switch (ch)
    {
      case KEY_DOWNARROW:
	do
	{
	    if (itemOn+1 > currentMenu->numitems-1)
		itemOn = 0;
	    else itemOn++;
	    S_StartSound(NULL,sfx_pstop);
	} while(currentMenu->menuitems[itemOn].status==-1);
	return true;
		
      case KEY_UPARROW:
	do
	{
	    if (!itemOn)
		itemOn = currentMenu->numitems-1;
	    else itemOn--;
	    S_StartSound(NULL,sfx_pstop);
	} while(currentMenu->menuitems[itemOn].status==-1);
	return true;

      case KEY_LEFTARROW:
	if (currentMenu->menuitems[itemOn].routine &&
	    currentMenu->menuitems[itemOn].status == 2)
	{
	    S_StartSound(NULL,sfx_stnmov);
	    currentMenu->menuitems[itemOn].routine(0);
	}
	return true;
		
      case KEY_RIGHTARROW:
	if (currentMenu->menuitems[itemOn].routine &&
	    currentMenu->menuitems[itemOn].status == 2)
	{
	    S_StartSound(NULL,sfx_stnmov);
	    currentMenu->menuitems[itemOn].routine(1);
	}
	return true;

      case KEY_ENTER:
	if (currentMenu->menuitems[itemOn].routine &&
	    currentMenu->menuitems[itemOn].status)
	{
	    currentMenu->lastOn = itemOn;
	    if (currentMenu->menuitems[itemOn].status == 2)
	    {
		currentMenu->menuitems[itemOn].routine(1);      // right arrow
		S_StartSound(NULL,sfx_stnmov);
	    }
	    else
	    {
		currentMenu->menuitems[itemOn].routine(itemOn);
		S_StartSound(NULL,sfx_pistol);
	    }
	}
	return true;
		
      case KEY_ESCAPE:
	currentMenu->lastOn = itemOn;
	M_ClearMenus ();
	S_StartSound(NULL,sfx_swtchx);
	return true;
		
      case KEY_BACKSPACE:
	currentMenu->lastOn = itemOn;
	if (currentMenu->prevMenu)
	{
	    currentMenu = currentMenu->prevMenu;
	    itemOn = currentMenu->lastOn;
	    S_StartSound(NULL,sfx_swtchn);
	}
	else
	{
	    // No menu to go back to (top level): "back" closes the panel, so the
	    // controller Circle button works as back-then-close (DOOM-0056).
	    M_ClearMenus ();
	    S_StartSound(NULL,sfx_swtchx);
	}
	return true;
	
      default:
	// Jump to the next row with this key: from the row below the cursor,
	// round to the cursor's own. A hidden row or a spacer (status -1) is
	// never a target.
	for (k = 1;k <= currentMenu->numitems;k++)
	{
	    i = (itemOn + k) % currentMenu->numitems;
	    if (currentMenu->menuitems[i].status != -1
		&& currentMenu->menuitems[i].alphaKey == ch)
	    {
		itemOn = i;
		S_StartSound(NULL,sfx_pstop);
		return true;
	    }
	}
	break;
	
    }

    return false;
}


//
// M_Responder
//
boolean M_Responder (event_t* ev)
{
    int             ch;

    // DOOM-0803: a key that answers the Controls menu's wait does nothing else, until
    // it is released. A pad button that does is held back in CTL_PadPoll.
    if (ev->type == ev_keyup)
	CTL_KeyRelease (ev->data1);
    else if (ev->type == ev_keydown && CTL_KeyPress (ev->data1))
	return true;
    if (ev->type == ev_mouse)
	ev->data1 = CTL_MouseButtons (ev->data1);

    ch = M_EventToKey(ev);
    // During the wait the mouse and the sticks move nothing. A mouse event still goes
    // on: G_Responder takes a button's release from it.
    if (CTL_WaitingFor () >= 0)
	return ev->type == ev_mousewheel;
    if (ch == -1)
	return false;

    if (saveStringEnter)
    {
	M_SaveStringKey(ch);
	return true;
    }

    // Take care of any messages that need input
    if (messageToPrint)
    {
	// DOOM-0160: Enter answers yes to every yes/no prompt (messageNeedsInput),
	// not only Quit's. The pad's select button arrives here as KEY_ENTER, so a
	// player with only a pad can confirm; the keyboard's Enter does the same.
	if (messageNeedsInput == true && ch == KEY_ENTER)
	    ch = 'y';

	if (messageNeedsInput == true &&
	    !(ch == ' ' || ch == 'n' || ch == 'y' || ch == KEY_ESCAPE))
	    return false;
		
	menuactive = messageLastMenuActive;
	messageToPrint = 0;
	if (messageRoutine)
	    messageRoutine(ch);
			
	menuactive = false;
	S_StartSound(NULL,sfx_swtchx);
	return true;
    }
	
    if (devparm && ch == KEY_F1)
    {
	G_ScreenShot ();
	return true;
    }
		
    
    // F-Keys
    if (!menuactive)
	switch(ch)
	{
	  case KEY_MINUS:         // Screen size down
	    if (automapactive || chat_on)
		return false;
	    M_SizeDisplay(0);
	    S_StartSound(NULL,sfx_stnmov);
	    return true;
				
	  case KEY_EQUALS:        // Screen size up
	    if (automapactive || chat_on)
		return false;
	    M_SizeDisplay(1);
	    S_StartSound(NULL,sfx_stnmov);
	    return true;
				
	  case KEY_F1:            // Help key
	    M_StartControlPanel ();

	    currentMenu = &ReadDef1;
	    
	    itemOn = 0;
	    S_StartSound(NULL,sfx_swtchn);
	    return true;
				
	  case KEY_F2:            // Save
	    M_StartControlPanel();
	    S_StartSound(NULL,sfx_swtchn);
	    M_SaveGame(0);
	    return true;
				
	  case KEY_F3:            // Load
	    M_StartControlPanel();
	    S_StartSound(NULL,sfx_swtchn);
	    M_LoadGame(0);
	    return true;
				
	  case KEY_F4:            // Sound Volume
	    M_StartControlPanel ();
	    currentMenu = &SoundDef;
	    itemOn = sfx_vol;
	    S_StartSound(NULL,sfx_swtchn);
	    return true;
				
	  case KEY_F5:            // Detail toggle
	    M_ChangeDetail(0);
	    S_StartSound(NULL,sfx_swtchn);
	    return true;
				
	  case KEY_F6:            // Quicksave
	    S_StartSound(NULL,sfx_swtchn);
	    M_QuickSave();
	    return true;
				
	  case KEY_F7:            // End game
	    S_StartSound(NULL,sfx_swtchn);
	    M_EndGame(0);
	    return true;
				
	  case KEY_F8:            // Toggle messages
	    M_ChangeMessages(0);
	    S_StartSound(NULL,sfx_swtchn);
	    return true;
				
	  case KEY_F9:            // Quickload
	    S_StartSound(NULL,sfx_swtchn);
	    M_QuickLoad();
	    return true;
				
	  case KEY_F10:           // Quit DOOM
	    S_StartSound(NULL,sfx_swtchn);
	    M_QuitDOOM(0);
	    return true;
				
	  case KEY_F11:           // gamma toggle
	    usegamma++;
	    if (usegamma > 4)
		usegamma = 0;
	    players[consoleplayer].message = gammamsg[usegamma];
	    I_SetPalette (W_CacheLumpName ("PLAYPAL",PU_CACHE));
	    return true;
				
	}

    
    // Pop-up menu?
    if (!menuactive)
    {
	if (ch == KEY_ESCAPE)
	{
	    M_StartControlPanel ();
	    S_StartSound(NULL,sfx_swtchn);
	    return true;
	}
	return false;
    }

    return M_MenuKey(ch);
}



//
// M_StartControlPanel
//
void M_StartControlPanel (void)
{
    // intro might call this repeatedly
    if (menuactive)
	return;
    
    menuactive = 1;
    currentMenu = &MainDef;         // JDC
    itemOn = currentMenu->lastOn;   // JDC
}




//
// M_MenuIsCrisp
// True when the active menu draws with the crisp display-pixel skin (which
// owns its own dim + rows + skull).
//
static int M_MenuIsCrisp(void)
{
    // DOOM-0206 (v2 §4.6): crisp for any REGISTERED row-list menu. The registry
    // (crispMenus[]) is the whitelist — bespoke fullscreen menus (the help screens
    // ReadDef1/2, the DOOM 1-vs-2 chooser GameSelectDef) and Load/Save with their
    // editable slots aren't in it, so they fall through to the classic bitmap path.
    // DOOM-0211: under Classic only once the SDL presenter baked the font (i_video.c);
    // without it Classic keeps the bitmap skin (DOOM-0206 INV-1, now the fallback).
    return M_FindCrispMenu(currentMenu) != NULL
	&& (rendermode != RB_CLASSIC || mt_font_ready());
}

//
// DOOM-0206 (L6): HUD-safe shift for the 320x200 classic menus (INV-2). Every
// classic menu element -- the generic patch rows, the M_Draw* routine's
// M_WriteText / M_DrawThermo output, and the skull -- derives its Y from
// currentMenu->y, so a single bias on that field slides the whole menu up as a
// unit (M_DrawClassicMenu applies it, then restores). This returns how far up to bias.
//
// A status==2 item draws its slider on the row BELOW its label (M_DrawThermo
// at LINEHEIGHT*(idx+1)), so it occupies two rows; the budget counts that
// extra row, or a slider could still land in the HUD band.
//
// The bound is ST_Y, the status bar's top, whenever the status bar is drawn
// (in a level: DOOM-0148 always draws it), else the full ORIGHEIGHT.
// Shift-to-fit is enough for every classic menu but the developer menu, which
// is too tall and places itself with its own scroll window (M_DrawDevMenu).
// This budgets the menuitem ROWS only: a header drawn ABOVE currentMenu->y
// would clip off the top once shifted, so the tall menus draw none (see
// M_DrawRendererMenu).
//
static int M_ClassicMenuShift(void)
{
    int i, maxRow = 0, bottom, bound, shift;

    // The help screens are fullscreen pictures drawn over the status bar, so
    // the band holds no bar to keep clear, and their skull stays where the
    // picture puts it.
    if (currentMenu == &ReadDef1 || currentMenu == &ReadDef2)
	return 0;

    for (i = 0 ; i < currentMenu->numitems ; i++)
    {
	int row = i;
	if (currentMenu->menuitems[i].status == 2)
	    row = i + 1;                 // thermo draws on the row below its label
	if (row > maxRow) maxRow = row;
    }
    bottom = currentMenu->y + (maxRow + 1) * LINEHEIGHT;   // 320x200 bottom edge
    bound  = (gamestate == GS_LEVEL) ? ST_Y : ORIGHEIGHT;
    shift  = bottom - bound;
    if (shift <= 0)
	return 0;
    return shift + 2;                    // a small margin below the exact bound
}

//
// The message box (M_StartMessage): each line centred in the HUD font.
//
static void M_DrawMessage(void)
{
    short		x;
    short		y;
    char		string[40];
    int			start;

    start = 0;
    y = 100 - M_StringHeight(messageString)/2;
    while(*(messageString+start))
    {
	// One line: up to the next '\n' or the end, cut to fit string[].
	size_t	len = strcspn(messageString+start, "\n");
	size_t	n = len < sizeof(string)-1 ? len : sizeof(string)-1;

	memcpy(string, messageString+start, n);
	string[n] = 0;
	start += len;
	if (messageString[start] == '\n')
	    start++;

	x = 160 - M_StringWidth(string)/2;
	M_WriteText(x,y,string);
	y += SHORT(hu_font[0]->height);
    }
}

//
// A classic bitmap menu, drawn straight into screens[0]: the menu's routine,
// then a lump for each row that names one, then the skull.
//
// No dim: a dim quad is queued into g.textVerts and flushed by FlushMenuText
// AFTER screens[0] is composited, so it would land on top of the menu, not
// behind it. Only crisp menus, which queue their dim before their text in the
// same batch, get one. The crisp gate stays 0 unless the Game Select skull
// arms it.
//
static void M_DrawClassicMenu(void)
{
    short		x;
    short		y;
    short		i;
    short		max;
    short		savedMenuY;	// DOOM-0206 (L6): restore .y after the HUD-safe bias
    int			hudShift;

    // DOOM-0206 (L6): slide the whole classic menu up so no element overruns the
    // status-bar band (INV-2). Bias currentMenu->y -- which every element (the
    // routine's M_WriteText/M_DrawThermo rows, the generic patch loop, and the
    // skull) reads -- for the duration of the draw, then restore it.
    hudShift   = M_ClassicMenuShift();
    savedMenuY = currentMenu->y;
    currentMenu->y -= hudShift;

    if (currentMenu->routine)
	currentMenu->routine();         // call Draw routine

    // DRAW MENU
    x = currentMenu->x;
    y = currentMenu->y;
    max = currentMenu->numitems;

    for (i=0;i<max;i++)
    {
	// A row without a lump name is drawn by the menu's routine.
	if (currentMenu->menuitems[i].name[0])
	    V_DrawPatchDirect (x,y,0,
			       W_CacheLumpName(currentMenu->menuitems[i].name ,PU_CACHE));
	y += LINEHEIGHT;
    }


    // DRAW SKULL
    // DOOM-0206 (v2): the Game Select screen is a carved-out classic-path menu, so its skull is
    // the paletted M_SKULL at plain palette brightness -- dull beside the crisp menus' brightened
    // skull. Wherever the crisp skull is ready (every tier since DOOM-0211), draw the brightened
    // crisp skull (the same M_SKULL1 lump, same size) in its place. Map the classic skull's
    // 320x200 virtual placement to display pixels, through the widescreen offset the
    // overlay draws it at (DOOM-0676); height comes from the patch so the size
    // matches the classic skull (user: brighten, keep the size).
    if (currentMenu == &GameSelectDef && rb_menu_cursor_ready())
    {
	patch_t* sk = (patch_t*)W_CacheLumpName(skullName[whichSkull],PU_CACHE);
	int dW = rb_display_width(), dH = rb_display_height();
	int vx = x + SKULLXOFF, vy = currentMenu->y - 5 + itemOn*LINEHEIGHT;
	rb_text_begin();
	rb_menu_text_active = 1;
	rb_menu_draw_cursor(UI_ToDisplayX(vx, WIDESCREENDELTA, SCREENWIDTH / HIRES, dW),
			    vy * dH / ORIGHEIGHT,
			    SHORT(sk->height) * dH / ORIGHEIGHT);
    }
    else
    {
	V_DrawPatchDirect(x + SKULLXOFF,currentMenu->y - 5 + itemOn*LINEHEIGHT, 0,
			  W_CacheLumpName(skullName[whichSkull],PU_CACHE));
    }

    currentMenu->y = savedMenuY;        // restore the un-shifted layout
}

//
// DOOM-0804: the weapon wheel's pictures, one sheet (weapon_wheel.h) built from the
// WAD's pickups; the fist has none, so its is the punch at full reach, the one first-person
// frame that shows the whole hand (DOOM-0862), and the pistol's is ours.
// Both presenters upload it. NULL when there is no memory for it.
const unsigned char* M_WheelSheetRGBA(int* out_w, int* out_h)
{
    static const char* const lumps[NUMWEAPONS] =
    {
	"PUNGD0", NULL, "SHOTA0", "MGUNA0", "LAUNA0",
	"PLASA0", "BFUGA0", "CSAWA0", "SGN2A0"
    };
    static unsigned char* sheet;

    if (!sheet)
    {
	sheet = (unsigned char*)calloc((size_t)WW_SHEET_W * WW_SHEET_H, 4);
	if (!sheet)
	    return NULL;
	for (int i = 0; i < NUMWEAPONS; i++)
	{
	    int			w = 0, h = 0;
	    unsigned char*	pic;

	    if (i == wp_pistol)
	    {
		WW_SheetAddPistol(sheet);
		continue;
	    }
	    pic = M_DecodePatchRGBA(lumps[i], 100, &w, &h);

	    WW_SheetAdd(sheet, i, pic, w, h);
	    free(pic);
	}
    }
    *out_w = WW_SHEET_W; *out_h = WW_SHEET_H;
    return sheet;
}


// DOOM-0804: queue the weapon wheel while it is open.
static void M_DrawWeaponWheel(void)
{
    ww_view_t	view;
    int		forced = 0;	// -devwheel's place + 1 (1: nothing pointed); 0: not asked for

#ifdef DOOM_DEV
    // -devwheel N draws it with place N pointed at (0: none), with no pad, for captures.
    const int	p = M_CheckParm("-devwheel");

    if (p && p < myargc - 1 && gamestate == GS_LEVEL)
    {
	forced = atoi(myargv[p + 1]) + 1;
	if (forced < 1 || forced > WW_PLACES + 1)
	    forced = 1;
    }
#endif
    if ((!WW_Open() && !forced) || !mt_font_ready())
	return;
    G_WheelView(&view);
    rb_text_begin();
    rb_menu_text_active = 1;
    if (forced)
	WW_DrawPointed(&view, forced - 2);
    else
	WW_Draw(&view);
}


// M_Drawer
// Called after the view has been rendered,
// but before it has been blitted.
//
void M_Drawer (void)
{
    inhelpscreens = false;

    // Default the gate off on every call. FlushMenuText resets it only after it
    // flushes a batch, and that flush is skipped when the present early-returns on
    // VK_ERROR_OUT_OF_DATE_KHR (resize or minimise), which could leave it armed
    // for a frame after the menu closed. Only a frame that queues crisp drawing
    // -- a crisp menu, or the Game Select skull -- re-arms it.
    rb_menu_text_active = 0;

    if (messageToPrint)
    {
	M_DrawMessage();
	return;
    }

    if (!menuactive)
    {
	M_DrawWeaponWheel();
	return;
    }

    // DOOM-0206 (v2 §4.6): a crisp menu (any tier; M_MenuIsCrisp) draws itself in display pixels --
    // dim, title, rows, values, sliders AND skull -- via M_DrawCrispMenu, which doesn't align
    // with the 320x200 classic path. We call M_DrawCrispMenu(currentMenu) directly, NOT
    // currentMenu->routine() -- routine is the CLASSIC bitmap draw (M_DrawOptions/M_DrawMainMenu/
    // ...) which would paint the red banners. rb_text_begin() MUST run first: it clears the
    // host quad vector so each frame starts empty (else it appends onto every prior frame's quads
    // forever -- FlushMenuText's GPU buffer has a fixed cap). rb_menu_text_active is cleared at the
    // top of this function, so the frame after the menu closes sees the gate off and skips the
    // draw -- the overlay disappears the instant the menu closes.
    if (M_MenuIsCrisp())
    {
	rb_text_begin();
	rb_menu_text_active = 1;
	M_DrawCrispMenu(currentMenu);   // dim + title + rows + values + skull, all display-pixel
	return;
    }

    M_DrawClassicMenu();
}


//
// M_ClearMenus
//
void M_ClearMenus (void)
{
    CTL_CancelWait ();
    menuactive = 0;
    // if (!netgame && usergame && paused)
    //       sendpause = true;
}




//
// M_SetupNextMenu
//
void M_SetupNextMenu(menu_t *menudef)
{
    currentMenu = menudef;
    itemOn = currentMenu->lastOn;
}


//
// M_Ticker
//
void M_Ticker (void)
{
    if (--skullAnimCounter <= 0)
    {
	whichSkull ^= 1;
	skullAnimCounter = 8;
    }
}


//
// M_Init
//
static void M_FitMenusToGame(void);
static void M_AddGameSelectRow(void);

void M_Init (void)
{
    currentMenu = &MainDef;
    menuactive = 0;
    itemOn = currentMenu->lastOn;
    whichSkull = 0;
    skullAnimCounter = 10;
    // HUD stays on in-game (DOOM-0148): screenblocks 11 is the fullscreen view
    // that hides the status bar. The largest size we allow is 10 (full view
    // WITH HUD), so clamp a config that saved 11 from an earlier build.
    if (screenblocks > 10)
	screenblocks = 10;
    screenSize = screenblocks - 3;
    messageToPrint = 0;
    messageString = NULL;
    messageLastMenuActive = menuactive;
    quickSaveSlot = -1;

    M_FitMenusToGame();
    if (D_BothGamesPresent())
	M_AddGameSelectRow();

#ifdef DOOM_DEV
    // DOOM-0294: reach the "Developer" row at OptionsMenu[opt_dev]. The gate is
    // the build, not a runtime flag -- a released binary is compiled without any
    // of this (see the Makefile's developer-build block), so there is nothing
    // here for a player to switch on.
    OptionsDef.numitems = opt_end + 1;
#endif
}

//
// The menus as the loaded game has them: DOOM II has one help page and no
// episodes, and only the retail game has the fourth episode.
//
static void M_FitMenusToGame(void)
{
    int		i;

    switch ( gamemode )
    {
      case commercial:
	// This is used because DOOM 2 had only one HELP
        //  page. I use CREDIT as second page now, but
	//  kept this hack for educational purposes.
	// DOOM-0493: shift every row after Read This up one, so About and Quit
	// both survive. mainLabels moves with the items (DOOM-0206).
	for (i = readthis; i < quitdoom; i++)
	{
	    MainMenu[i]   = MainMenu[i + 1];
	    mainLabels[i] = mainLabels[i + 1];
	}
	MainDef.numitems--;
	MainDef.y += 8;
	NewDef.prevMenu = &MainDef;
	ReadDef1.routine = M_DrawReadThis1;
	ReadDef1.x = 330;
	ReadDef1.y = 165;
	ReadMenu1[0].routine = M_FinishReadThis;
	break;
      case shareware:
	// Episode 2 and 3 are handled,
	//  branching to an ad screen.
      case registered:
	// We need to remove the fourth episode.
	EpiDef.numitems--;
	break;
      case retail:
	// We are fine.
      default:
	break;
    }
}

//
// DOOM-0060: with both games installed, add "Game Select" to the main menu just
// BEFORE Quit, so Quit stays the last row (every other DOOM menu ends on the way
// out). Runs after M_FitMenusToGame, whose DOOM II reshuffle may have pulled Quit
// up a row. The item template lives at MainMenu[main_end]; take a COPY of it
// first, because pushing Quit down one writes over that very slot in the
// non-commercial case (numitems == main_end, so Quit lands on main_end).
//
static void M_AddGameSelectRow(void)
{
    menuitem_t  gsItem  = MainMenu[main_end];
    const char* gsLabel = mainLabels[main_end];
    int         q       = MainDef.numitems - 1;   // Quit: the last visible row

    MainMenu[q + 1]   = MainMenu[q];              // push Quit down one
    mainLabels[q + 1] = mainLabels[q];
    MainMenu[q]       = gsItem;                   // Game Select takes Quit's old slot
    mainLabels[q]     = gsLabel;
    MainDef.numitems++;
    MainDef.y -= 8;         // one more row -> recenter (mirrors the DOOM II +=8)
}

