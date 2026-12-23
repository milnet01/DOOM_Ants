//-----------------------------------------------------------------------------
//
// DESCRIPTION:
//	What the menu's source files share (DOOM-0448). m_menu.c is the
//	framework -- input, drawing, the crisp renderer and its registry -- and
//	the main, options, sound and help menus. The other menus reach it only
//	through this header: m_menu_game.c (new game, episode, skill, end, quit,
//	about, game select), m_menu_save.c (load and save), m_menu_video.c (the
//	Video menus and their settings), m_menu_controls.c (the Controls menu)
//	and m_menu_dev.c (the developer menu,
//	built by make DEV=1 only).
//
//-----------------------------------------------------------------------------

#ifndef __M_MENU_LOCAL__
#define __M_MENU_LOCAL__

#include "doomtype.h"

#define LINEHEIGHT		16

// An array's element count, signed so arithmetic with a row or setting index stays signed.
#define MENU_ROWS(a)		((int)(sizeof(a) / sizeof((a)[0])))

//
// MENU TYPEDEFS
//
typedef struct
{
    // 0 = no cursor here, 1 = ok, 2 = arrows ok
    short	status;
    
    char	name[10];
    
    // choice = menu item #.
    // if status = 2,
    //   choice=0:leftarrow,1:rightarrow
    // A routine that has no use for choice ignores it.
    void	(*routine)(int choice);
    
    // hotkey in menu
    char	alphaKey;			
} menuitem_t;



typedef struct menu_s
{
    short		numitems;	// # of menu items
    struct menu_s*	prevMenu;	// previous menu
    menuitem_t*		menuitems;	// menu items
    void		(*routine)();	// bitmap draw routine, or NULL for none
    short		x;
    short		y;		// x,y of menu
    short		lastOn;		// last item user was on in menu
} menu_t;


// DOOM-0206 (v2 §4.6): the crisp renderer is generic (M_DrawCrispMenu) and drives
// every row-list menu in the 3D tiers from a registry. Each row's VALUE (right-
// aligned string, a slider fraction, or "centre this label, no value") comes from
// a per-menu value provider; a NULL provider means a label-only menu (main /
// episode / skill) whose rows are plain left-aligned labels.
typedef struct
{
    const char* str;       // right-aligned value string ("" => none)
    int         slider;    // nonzero => draw a fill bar instead of a value string
    int         num, den;  // slider fill fraction num/den (den>=1)
    int         centered;  // nonzero => draw the label centred, no value (e.g. "Back")
    unsigned    valcol;    // 0 => default value colour; else an RGBA override (greyed RT)
} crispval_t;

typedef void (*crispValFn)(int i, crispval_t* cv);

// The crisp menu's one glyph size (INV-7: headings get CAPS and colour, never a
// bigger size) and its colours. M_DrawCrispMenu sets the size for the menu it draws.
extern float		crispScale;
static const unsigned	crispLabelCol = 0xE0E0E0FFu;
static const unsigned	crispValCol   = 0xB0B0B0FFu;
static const unsigned	crispSelCol   = 0xFFF060FFu;   // the cursor's row, alongside the skull
static const unsigned	crispHeadCol  = 0xE0A040FFu;   // section headings and scroll arrows

// Where a crisp menu's rows go, in display pixels.
typedef struct
{
    int		dispW, dispH;
    int		bottom;		// nothing draws below this (the HUD-safe bound)
    int		rowH;		// one row of glyphs
    int		rowStride;	// from one row's top to the next
    int		rowsTopY;	// the first row drawn
    int		colX;		// the label column
    int		valRightX;	// right edge of the value column
    int		keyX, padX;	// the Controls menu's other two columns
} crisplayout_t;

// The most rows a crisp menu can list. The Video menu is the longest. The
// draw lists no row past the cap, so the build refuses a menu longer than it:
// each menu's file asserts its own length against this.
#define MAXCRISPROWS	64

// A crisp menu's item table and label table are both indexed by its row enum,
// so each must hold exactly `rows` entries: the enum's count, and for the main
// menu one more, for its Game Select row.
#define ASSERT_MENU_TABLES(items, labels, rows) \
    _Static_assert (MENU_ROWS(items) == (rows) && MENU_ROWS(labels) == (rows), \
		    #items " and " #labels " must each list " #rows " rows")

// The menus one file defines and another opens, lists or draws.
extern menu_t		MainDef;
extern menu_t		OptionsDef;
extern menu_t		SoundDef;
extern menu_t		ControlsDef;
extern menu_t		ReadDef1;
extern menu_t		EpiDef;
extern menu_t		NewDef;
extern menu_t		GameSelectDef;
extern menu_t		RendererDef;
extern menu_t		VideoDef;
#ifdef DOOM_DEV
extern menu_t		DeveloperDef;
#endif

extern menu_t*		currentMenu;
extern short		itemOn;			// menu item skull is on
extern int		fpsCorner;
extern int		quickSaveSlot;		// below 0 = none picked yet; see m_menu.c
extern int		saveStringEnter;	// a save description is being typed
extern boolean		message_forced;		// hu_stuff.c

//
// PROTOTYPES
//
void M_NewGame(int choice);
void M_Episode(int choice);
void M_ChooseSkill(int choice);
void M_LoadGame(int choice);
void M_SaveGame(int choice);
void M_Options(int choice);
void M_EndGame(int choice);
void M_ReadThis(int choice);
void M_ReadThis2(int choice);
void M_QuitDOOM(int choice);
void M_About(int choice);

void M_ChangeMessages(int choice);
void M_ChangeSensitivity(int choice);
void M_SfxVol(int choice);
void M_MusicVol(int choice);
void M_ChangeDetail(int choice);
void M_ChangeRenderer(int choice);
void M_RendererMenu(int choice);
void M_DrawRendererMenu(void);
void M_ChangeFPS(int choice);
void M_ChangeUpscaler(int choice);
void M_ChangeRenderScale(int choice);
void M_ChangeDebugViews(int choice);
void M_ChangeBrightness(int choice);
void M_ChangeSharpness(int choice);
void M_ChangeWidescreen(int choice);
void M_ChangeFillScreen(int choice);
void M_ChangePacing(int choice);
// DOOM-0205: the render toggles' menu handlers (VideoDef rows).
void M_ChangeFlashlight(int choice);
void M_ChangeSSAO(int choice);
void M_ChangeDetile(int choice);
void M_ChangeSurfaceDetail(int choice);
void M_ChangeSpecular(int choice);
void M_ChangeFog(int choice);
void M_ChangeBloom(int choice);
void M_ChangeFilth(int choice);
void M_ChangeWet(int choice);
void M_ChangeProfiler(int choice);
// DOOM-0206 (L3): consolidated crisp Video menu (3D tiers) + its new Ray Tracing row.
void M_ChangeRayTracing(int choice);
// DOOM-0617: the preset and the Effects mode's rows.
void M_ChangePreset(int choice);
void M_ChangeRtShadows(int choice);
void M_ChangeRtAo(int choice);
void M_ChangeRtQuality(int choice);
void M_VideoBack(int choice);
void M_SizeDisplay(int choice);
void M_StartGame(int choice);
void M_Sound(int choice);
void M_Controls(int choice);

void M_FinishReadThis(int choice);
void M_LoadSelect(int choice);
void M_SaveSelect(int choice);
void M_ReadSaveStrings(void);
void M_QuickSave(void);
void M_QuickLoad(void);

void M_DrawMainMenu(void);
void M_DrawReadThis1(void);
void M_DrawReadThis2(void);
void M_DrawNewGame(void);
void M_DrawEpisode(void);
void M_DrawOptions(void);
void M_DrawSound(void);
void M_DrawLoad(void);
void M_DrawSave(void);

void M_DrawSaveLoadBorder(int x,int y);
void M_SetupNextMenu(menu_t *menudef);
void M_DrawThermo(int x,int y,int thermWidth,int thermDot);
void M_WriteText(int x, int y, char *string);
void M_WriteTextScaled(int x, int y, char *string, int scale);
int  M_StringWidth(char *string);
int  M_StringHeight(char *string);
void M_StartControlPanel(void);
void M_StartMessage(char *string,void *routine,boolean input);
void M_ClearMenus (void);

// DOOM-0060 game-select chooser.
void M_DrawGameSelect(void);
void M_GameSelectChoose(int choice);
void M_ReturnToGameSelect(int choice);

#ifdef DOOM_DEV
// DOOM-0294 developer view.
void M_DevMenu(int choice);
void M_DrawDevMenu(void);
void M_DevMode(int choice);
void M_DevNoTarget(int choice);
void M_DevFreeze(int choice);
void M_DevNoClip(int choice);
void M_DevInvuln(int choice);
void M_DevGive(int choice);
void M_DevLevel(int choice);
void M_DevSkill(int choice);
void M_DevWarp(int choice);
void M_DevPrintPos(int choice);
void M_DevRtView(int choice);
void M_DevShot(int choice);
void M_DevVideo(int choice);
void M_DevBack(int choice);
#endif

// The crisp registry's rows, from the files that own each menu.
extern const char*	episodeLabels[];
extern const char*	skillLabels[];
extern const char*	videoLabels[];
extern const char*	rendererLabels[];
extern const char*	controlsLabels[];
void M_VideoCrispValue(int i, crispval_t* cv);
void M_VideoSyncRows(void);
int  M_VideoRowHidden(int i);
void M_RendererCrispValue(int i, crispval_t* cv);
void M_ControlsCrispValue(int i, crispval_t* cv);
int  M_ControlsWidth(void);
void M_ControlsFrame(crisplayout_t* lay);
void M_ControlsCells(int i, int sel, int y, const crisplayout_t* lay);
#ifdef DOOM_DEV
extern const char*	developerLabels[];
void M_DevCrispValue(int i, crispval_t* cv);
#endif

void M_DrawCrispMenu(menu_t* menu);
void M_ScrollWindow(int maxRows, int nRows, int selPos,
		    int* winRows, int* scrollTop, int* arrowRoom);
void M_SaveStringKey(int ch);

#endif
