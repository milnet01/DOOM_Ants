// review_wiring_test.cpp — the full-review fixes DOOM-0672 to DOOM-0676 (batches
// 9 to 13). Each fix sits inline in code no test can link (the playsim, the
// renderer, the menus), so each clause reads the fixed source and requires the
// corrected text, whitespace ignored. Method as bounds_wiring_test.cpp.
//
// Build/run: `make test` (from linuxdoom-1.10/). No WAD, no GPU.
#include "wiring_util.h"

#include <string>

// DOOM-0672 (full-review batch 9): gameplay fixes, id's 1997 slips among
// them. Each names the text that was wrong; the playsim needs a whole level
// to run, so these read the fixed source.
static void doom_0672()
{
    body_has("p_sight.c", "P_DivlineSide", "if(y==node->y)return2;",
             "DOOM-0672: P_DivlineSide's horizontal case compares y, not x, with node->y");
    body_has("p_enemy.c", "A_VileTarget",
             "P_SpawnMobj(actor->target->x,actor->target->y,",
             "DOOM-0672: A_VileTarget spawns the fire at the target's y");
    body_has("p_enemy.c", "A_BrainExplode", "z=128*FRACUNIT+",
             "DOOM-0672: A_BrainExplode's base height is 128 map units, not 128/65536");
    body_has("p_enemy.c", "A_KeenDie", "line_tjunk={0};",
             "DOOM-0672: A_KeenDie's line is zeroed");
    body_has("p_enemy.c", "P_BossDeathSpecial", "line_tjunk={0};",
             "DOOM-0672: the boss-death line (P_BossDeathSpecial) is zeroed");
    body_lacks("p_enemy.c", "P_RecursiveSound", "P_RecursiveSound(",
               "DOOM-0672: the sound flood does not recurse (stack depth on a crafted map)");
    for (const char* f : { "p_enemy.c", "p_mobj.c", "p_map.c", "p_pspr.c" })
        check(nows(scrape_strip_code(slurp(f))).find("P_Random()-P_Random()") == std::string::npos,
              (std::string("DOOM-0672: ") + f + " draws P_Random pairs through P_SubRandom").c_str());
    body_has("m_random.c", "P_SubRandom", "intr=P_Random();returnr-P_Random();",
             "DOOM-0672: P_SubRandom takes the left draw first");
    body_has("p_spec.c", "P_SpawnSpecials", "i<myargc-1",
             "DOOM-0672: -timer reads its operand only when one follows");
    body_lacks("p_switch.c", "P_ChangeSwitchTexture", "buttonlist->soundorg",
               "DOOM-0672: a switch sound plays from its own line, not buttonlist[0]");
    body_has("p_switch.c", "P_ChangeSwitchTexture", "soundorg=(mobj_t*)&line->frontsector->soundorg;",
             "DOOM-0672: the switch sound origin is the line's own front sector");
    body_has("p_switch.c", "P_InitSwitchList", "gamemode==retail",
             "DOOM-0672: The Ultimate DOOM loads the episode 2 switches");
    body_has("p_lights.c", "EV_LightTurnOn", "if(!level)",
             "DOOM-0672: each tagged sector searches its own light level");
    body_has("p_doors.c", "P_SpawnDoorCloseIn30", "door->topheight=sec->ceilingheight;",
             "DOOM-0672: the 30-second door knows its open height");
    body_has("p_floor.c", "EV_DoFloor", "default:sec->specialdata=NULL;P_RemoveThinker",
             "DOOM-0672: EV_DoFloor undoes the spawn for a type it has no case for");
    body_has("p_setup.c", "P_LoadThings", "switch(SHORT(mt->type))",
             "DOOM-0672: P_LoadThings swaps the thing type before filtering it");
    body_has("p_setup.c", "P_LoadLineDefs", "ld->flags&=~ML_TWOSIDED;",
             "DOOM-0523: a line with no back sidedef loses ML_TWOSIDED");
    body_has("p_saveg.c", "P_UnArchiveWorld",
             "if(li->sidenum[1]==-1)li->flags&=~ML_TWOSIDED;",
             "DOOM-0523: a loaded save cannot put ML_TWOSIDED back on such a line");
    check(nows(scrape_strip_code(slurp("bot_play.c"))).find("staticintentry_line[") != std::string::npos,
          "DOOM-0672: the bot's entry_line holds line indices above 32767");
    const std::string mu = nows(scrape_strip_code(slurp("p_maputl.c")));
    check(mu.find("intercepts[FIRSTINTERCEPTS]") == std::string::npos,
          "DOOM-0522: the intercept list is not a fixed array");
    body_has("p_maputl.c", "P_NewIntercept", "if(!P_InterceptRoom())returnNULL;",
             "DOOM-0522: a new intercept grows the list");
    body_has("p_maputl.c", "PIT_AddLineIntercepts", "in=P_NewIntercept(",
             "DOOM-0522: line intercepts go through P_NewIntercept");
    body_has("p_maputl.c", "PIT_AddThingIntercepts", "in=P_NewIntercept(",
             "DOOM-0522: thing intercepts go through P_NewIntercept");
}

// DOOM-0802: the flags respawn_start_test clears by hand are cleared for real
// before each map's things load.
static void doom_0802()
{
    body_has("p_setup.c", "P_SetupLevel", "memset(playerstartplaced,0,sizeofplayerstartplaced);P_LoadThings(",
             "DOOM-0802: a new map forgets which player starts were placed");
}

// DOOM-0673 (full-review batch 10): software-renderer and video-output fixes.
static void doom_0673()
{
    const std::string rd = nows(scrape_strip_code(slurp("r_data.c")));
    check(rd.find("int**texturecolumnlump;") != std::string::npos
          && rd.find("short*collump") == std::string::npos,
          "DOOM-0673: texture column lump numbers are int, so lumps past 32767 stay positive");
    body_has("r_data.c", "R_InitTextures", "texture->width*sizeof(**texturecolumnlump)",
             "DOOM-0673: the column lump table is sized by its element");
    body_lacks("v_video.c", "V_CopyRect", "ORIGHEIGHT",
               "DOOM-0673: V_CopyRect bounds rows by each buffer's own height");
    body_has("v_video.c", "V_CopyRect", "slh=bufferheight[srcscrn]/sf;dlh=bufferheight[destscrn]/df;",
             "DOOM-0673: V_CopyRect reads both buffers' heights");
    for (const char* fn : { "R_DrawSpan", "R_DrawSpanLow" })
        body_has("r_draw.c", fn, "(unsigned)ds_y>=SCREENHEIGHT",
                 (std::string("DOOM-0673: ") + fn + " refuses the row past the bottom").c_str());
    check(nows(scrape_strip_code(slurp("i_video.c"))).find("!key->repeat&&!menuactive&&!chat_on") != std::string::npos,
          "DOOM-0673: debug keys are dead while the menu or chat takes keys");
    // One gate covers every key below it.
    auto in_order_after_gate = [&](const std::string& want, const std::string& what) {
        std::string n;
        if (!body_nows("i_video.c", "I_HandleDebugKey", &n)) return;
        const size_t gate = n.find("if(!I_HotkeyLive(&sdlevent->key))returnfalse;");
        const size_t at = n.find(want);
        check(gate != std::string::npos && at != std::string::npos && gate < at, what.c_str());
    };
    for (const char* a : { "flashlight", "raytracing" })	// the player's own keys (DOOM-0803)
        in_order_after_gate(std::string("CTL_KeyIs(ctl_") + a + ",key)",
                            std::string("DOOM-0673: the ") + a + " key asks I_HotkeyLive");
    for (const char* k : { "BACKSLASH", "RIGHTBRACKET", "LEFTBRACKET", "QUOTE", "SEMICOLON" })
        in_order_after_gate(std::string("sym==SDLK_") + k,
                            std::string("DOOM-0673: the SDLK_") + k + " debug key asks I_HotkeyLive");
    in_order_after_gate("if(lightlab)", "DOOM-0673: the light-lab number keys ask I_HotkeyLive");
    body_has("i_video.c", "I_GetEvent", "if(I_HandleDebugKey(sdlevent))break;",
             "DOOM-0673: a key press goes to the debug keys before the game");
}

// DOOM-0674 (full-review batch 11): game-loop, netgame and startup fixes.
static void doom_0674()
{
    body_has("d_net.c", "NetbufferSize", "offsetof(doomdata_t,cmds)",
             "DOOM-0674: NetbufferSize measures with offsetof");
    body_lacks("d_net.c", "NetbufferSize", "(doomdata_t*)0",
               "DOOM-0674: NetbufferSize takes no member address through a null pointer");
    in_order("d_net.c", "D_QuitNetGame", "HSendPacket(", "fclose(debugfile);debugfile=NULL;",
             "DOOM-0674: D_QuitNetGame closes the debug file after the packets it logs, and forgets it");

    body_has("g_game.c", "G_CheckDemoStatus", "written=M_WriteFile(",
             "DOOM-0674: a recorded demo's write result is kept");
    body_has("g_game.c", "G_CheckDemoStatus", "if(!written)",
             "DOOM-0674: a failed demo write is reported as a failure");
    body_has("g_game.c", "G_Ticker", "if(slot>=SAVEGAME_SLOTS)",
             "DOOM-0674: a net save request names one of the menu's slots");
    body_has("g_game.c", "G_DoPlayDemo", "DemoVersionAccepted(",
             "DOOM-0503: an asked-for demo may be id's version 109");

    in_order("d_iwad.c", "IdentifyVersion", "char*doomwaddir", "#ifdefNORMALUNIX",
             "DOOM-0674: doomwaddir is set on every build, since the no-IWAD message names it");
    // The source reads > ' '; removing whitespace joins the quotes.
    body_has("d_main.c", "FindResponseFile", "(unsignedchar)infile[k]>''",
             "DOOM-0674: a response-file token runs over every byte above a space", true);
    body_lacks("d_main.c", "FindResponseFile", "'z'",
               "DOOM-0674: a response file no longer splits on bytes past 'z'", true);
    check(nows(scrape_strip_code(slurp("d_main.c"))).find("setbuf(stdout,NULL)") == std::string::npos,
          "DOOM-0674: d_main.c keeps i_main's line-buffered stdout");
    body_has("d_main.c", "D_ParseStartParms", "bootsmoke_tics<=0)I_Error(",
             "DOOM-0674: -bootsmoke refuses a count it would replace with 105");
    body_has("d_main.c", "D_CheckModifiedGame", "\"e3m1\",\"e3m2\",\"e3m3\"",
             "DOOM-0674: the registered-IWAD check asks for e3m2", true);

    // DOOM-0449: the two startup ordering rules, held by the call order.
    in_order("d_main.c", "D_DoomMain", "D_ParseGameFlags(", "D_InitSubsystems(",
             "DOOM-0449: the flags are read before D_InitSubsystems");
    body_has("d_main.c", "D_ParseGameFlags", "M_CheckParm(\"-nosound\")",
             "DOOM-0449: -nosound is one of the flags read before init", true);
    body_has("d_main.c", "D_InitSubsystems", "I_Init()",
             "DOOM-0449: I_Init, which opens the audio device, is called from D_InitSubsystems");
    in_order("d_main.c", "D_LoadSettingsAndWads", "M_LoadDefaults(", "I_InitWidescreen(",
             "DOOM-0449: the settings load before I_InitWidescreen reads the widescreen choice");
    in_order("d_iwad.c", "D_RelaunchWithIwad", "D_LedgerFinish(", "execv(",
             "DOOM-0674: the Linux relaunch closes the frame ledger first");
    in_order("d_iwad.c", "D_RelaunchWithIwad", "D_QuitNetGame(", "execv(",
             "DOOM-0674: the Linux relaunch leaves the net game first");

    body_has("i_net.c", "UDPsocket", "SOCK_DGRAM|SOCK_CLOEXEC",
             "DOOM-0674: the sockets close across the relaunch's exec");
    body_has("i_net.c", "BindToLocalPort", "address.sin_port=htons(port)",
             "DOOM-0674: BindToLocalPort takes a port in host order");
    body_lacks("i_net.c", "PacketGet", "*(int*)&sw",
               "DOOM-0674: the first-packet print reads only bytes that arrived");
    body_has("i_net.c", "I_InitNetwork", "ticdup=atoi(myargv[i+1])",
             "DOOM-0674: -dup reads the whole number");
    body_has("i_net.c", "I_InitNetwork", "DOOMPORT<1||DOOMPORT>65535",
             "DOOM-0674: -port refuses a number no port has");
    body_has("i_net.c", "I_InitNetwork", "s_addr==INADDR_NONE",
             "DOOM-0674: a host address inet_addr cannot read is refused");
    body_lacks("i_net.c", "I_InitNetwork", "*(int*)hostentry",
               "DOOM-0674: a looked-up address is copied, not read through an int");
    body_has("i_net.c", "I_InitNetwork", "FIONBIO,&nonblock)!=0",
             "DOOM-0674: a socket that cannot be made non-blocking is an error");
    body_has("i_net.c", "I_InitNetwork", "BindToLocalPort(insocket,DOOMPORT)",
             "DOOM-0674: the caller passes the port in host order");

    body_has("d_ledger.c", "D_LedgerInit", "ledger_frames<0)I_Error(",
             "DOOM-0674: -frameledger-frames refuses a negative count");
    body_has("d_ledger.c", "D_LedgerOpen", "if(!utc||!strftime(",
             "DOOM-0608: the ledger checks gmtime and strftime before using the stamp");
    in_order("run_ledger.c", "RL_Finish", "fwrite(rl.header", "fled_close(",
             "DOOM-0662: the finished header is written before the close line");
}

// DOOM-0675 (full-review batch 12): config, save, WAD and sound fixes.
static void doom_0675()
{
    body_has("config_bounds.h", "ConfigSetDefault", "ConfigUnquote(strparm)",
             "DOOM-0675: a string default strips a closing quote only when it has one");
    body_lacks("config_bounds.h", "ConfigSetDefault", "strparm[len-1]=0",
               "DOOM-0675: a string default no longer drops its last character blind");
    body_has("m_misc.c", "M_LoadDefaults", "ConfigLoadFile(defaultfile,M_SetDefault)",
             "DOOM-0675: each config line goes through M_SetDefault");
    body_has("m_misc.c", "M_CreateTemp", "O_EXCL",
             "DOOM-0675: the temp file is created, never opened through what is there");
    body_has("m_misc.c", "M_CreateTemp", "O_NOFOLLOW",
             "DOOM-0675: the temp file is not opened through a symlink");
    in_order("m_misc.c", "M_CreateTemp", "remove(tmpfile)", "open(tmpfile",
             "DOOM-0675: a leftover temp file is removed before the exclusive create");
    for (const char* fn : { "M_WriteFileAtomic", "M_SaveDefaults" })
        body_has("m_misc.c", fn, "M_CreateTemp(tmpfile)",
                 (std::string("DOOM-0675: ") + fn + " creates its temp file through M_CreateTemp").c_str());
    body_has("m_misc.c", "M_ReadFile", "fileinfo.st_size>INT_MAX",
             "DOOM-0675: M_ReadFile refuses a file whose size an int cannot hold");
    in_order("m_misc.c", "M_ScreenShot", "memcpy(palette,", "WritePCXfile(",
             "DOOM-0675: the screenshot copies PLAYPAL before WritePCXfile allocates");
    body_has("m_misc.c", "M_ScreenShot", "got=WritePCXfile(",
             "DOOM-0675: the screenshot message follows the write's result");
    body_has("m_misc.c", "WritePCXfile", "got=NewFileWriteNumbered(",
             "DOOM-0675: WritePCXfile keeps the write's result (new_file.h since DOOM-0840)");

    for (const char* t : { "mobj_t", "player_t", "ceiling_t", "vldoor_t", "floormove_t",
                           "plat_t", "lightflash_t", "strobe_t", "glow_t" })
        body_has("g_game.c", "G_SaveSignature", (std::string("sizeof(") + t + ")").c_str(),
                 (std::string("DOOM-0675: the save signature measures ") + t).c_str());
    body_lacks("g_game.c", "G_SaveSignature", "sizeof(sector_t)",
               "DOOM-0675: the save signature leaves out sector_t, which is archived field by field");
    body_has("g_game.c", "G_DoLoadGame", "G_SaveSignature(scheck)",
             "DOOM-0675: the load path asks the one signature function");
    body_has("g_game.c", "G_DoSaveGame", "G_SaveSignature((char*)save_p)",
             "DOOM-0675: the save path asks the one signature function");
    body_lacks("g_game.c", "G_DoLoadGame", "P_SaveNeed(SAVESTRINGSIZE",
               "DOOM-0675: a save too short for its header is refused, not I_Error'd");
    body_lacks("g_game.c", "G_DoLoadGame", "P_SaveNeed(3+MAXPLAYERS",
               "DOOM-0675: a save too short for its skill and player bytes is refused too");
    in_order("g_game.c", "G_DoLoadGame", "if(length<SAVE_HEADER_SIZE)", "strncmp(",
             "DOOM-0675: the header length is checked before the version is read");

    body_has("p_saveg.c", "P_ArchiveSpecials", "P_IsActivePlat(th)",
             "DOOM-0675: a platform in stasis is archived");
    body_has("p_saveg.c", "P_UnArchiveMobj", "mobj->sprite=mobj->state->sprite",
             "DOOM-0675: a loaded mobj's sprite comes from its checked state");
    body_has("p_saveg.c", "P_UnArchiveMobj", "mobj->frame=mobj->state->frame",
             "DOOM-0675: a loaded mobj's frame comes from its checked state");

    {
        const std::string w = scrape_strip_code(slurp("w_wad.c"));
        const std::string h = scrape_strip_code(slurp("w_wad.h"));
        check(whole_tok(w, "W_Profile") == std::string::npos
                  && whole_tok(h, "W_Profile") == std::string::npos,
              "DOOM-0675: the dead W_Profile, which read past its table, is gone");
    }
    in_order("w_wad.c", "W_AddFile", "read(handle,&header", "reloadname=filename",
             "DOOM-0675: only a WAD can register as the ~ reload file");

    body_lacks("i_sound.c", "I_InitSound", "I_Error(",
               "DOOM-0675: a failed SDL audio init leaves the game running silent");
    body_lacks("s_sound.c", "S_ChangeMusic", "I_Error(",
               "DOOM-0675: a music number with no song is not fatal");
    body_lacks("s_sound.c", "S_StartMusicInfo", "W_GetNumForName(",
               "DOOM-0675: a missing music lump is not fatal");
    body_has("s_sound.c", "S_StartMusicInfo", "if(!music->handle)",
             "DOOM-0675: a song that cannot be registered is not retried");
    body_has("s_sound.c", "S_StartSoundAtVolume", "if(!sfx->data&&!warned_uncached)",
             "DOOM-0675: the not-pre-cached warning is printed once");
    body_lacks("i_system.c", "I_WaitVBL", "usleep(",
               "DOOM-0675: I_WaitVBL does not hand usleep a second or more");
    body_lacks("i_system.c", "I_Sleep", "usleep(ms*1000)",
               "DOOM-0675: I_Sleep does not hand usleep a second or more");
    body_has("i_system.c", "I_Sleep", "if(ms>=1000)sleep(ms/1000);usleep((ms%1000)*1000);",
             "DOOM-0675: I_Sleep sleeps whole seconds and hands usleep only the rest");
}

// DOOM-0676 (full-review batch 13): menu, HUD, automap and intermission fixes.
static void doom_0676()
{
    in_order("f_wipe.c", "wipe_initMelt", "meltcols=width/2", "Z_Malloc(meltcols*sizeof(int)",
             "DOOM-0676: the melt allocates one entry per moving column");
    body_lacks("f_wipe.c", "wipe_initMelt", "i<width;",
               "DOOM-0676: the melt fills only the columns it moves");

    body_has("m_menu.c", "M_DrawClassicMenu", "UI_ToDisplayX(vx",
             "DOOM-0676: the Game Select skull maps through the widescreen offset");
    body_lacks("m_menu.c", "M_DrawClassicMenu", "vx*dW/ORIGWIDTH",
               "DOOM-0676: the Game Select skull no longer scales 320 to the display blind");
    body_has("m_menu.c", "M_DrawCrispCursor", "UI_FromDisplayX(lay->colX",
             "DOOM-0676: the fallback skull maps back through the widescreen offset");
    body_has("am_map.c", "AM_drawMarks", "V_DrawPatchAbs(",
             "DOOM-0676: automap marks draw in the frame's own space");
    body_lacks("am_map.c", "AM_drawMarks", "V_DrawPatch(",
               "DOOM-0676: automap marks are not re-centred as 320-wide UI art");

    body_has("wi_stuff.c", "WI_loadData", "if(lnames)WI_unloadData();",
             "DOOM-0676: an intermission left without WI_End is unloaded before the next loads");
    body_has("wi_stuff.c", "WI_unloadData", "lnames=NULL",
             "DOOM-0676: WI_unloadData records that nothing is loaded");
    body_lacks("r_draw.c", "R_DrawColumnLow", "dc_x<<=1",
               "DOOM-0727: the low-detail drawer doubles a local x, not the shared dc_x");
    body_has("r_draw.c", "R_DrawColumnLow", "constintx=dc_x<<1;",
             "DOOM-0727: the low-detail drawer's x is a local copy of dc_x doubled");
    body_has("wi_stuff.c", "WI_Drawer", "if(!lnames)return;",
             "DOOM-0740: the intermission is not drawn after WI_End unloaded its pictures");
    body_has("r_backend.c", "RB_Init", "if(rendermode==RB_CLASSIC&&(M_CheckParm(",
             "DOOM-0747: the headless ray-traced checks stop at once under Classic");
    body_has("p_mobj.c", "P_XYMovement", "(bothSigns&&(xmove<-MAXMOVE/2||ymove<-MAXMOVE/2))",
             "DOOM-0726: play splits a fast move west or south too; demos keep the 1997 rule");
    std::string c;
    if (body_nows("p_switch.c", "P_ChangeSwitchTexture", &c))
    {
        const size_t exit11 = c.find("line->special==11?sfx_swtchx");
        const size_t clear = c.find("line->special=0;");
        check(exit11 != std::string::npos && clear != std::string::npos && exit11 < clear,
              "DOOM-0730: the exit switch is recognised before its special is cleared");
    }
    body_has("p_setup.c", "P_LoadThings", "if(spawn==false)continue;",
             "DOOM-0738: a DOOM II monster on a DOOM 1 game skips only itself");
    body_lacks("st_stuff.c", "ST_createWidgets", "ammo[weaponinfo[",
               "DOOM-0741: the ready-ammo widget starts on ST_readyAmmo, never past ammo[]");
    body_has("r_things.c", "R_DrawMaskedColumn", "if(frac0<0)dc_texturemid-=(fixed_t)frac0;",
             "DOOM-0742: a post's first row never starts above texel 0");
    body_has("r_data.c", "R_GenerateLookup", "if(patches_on_column[x]<2)patches_on_column[x]++;",
             "DOOM-0729: the per-column patch count stops at 2, so it cannot wrap");
    body_lacks("wi_stuff.c", "WI_unloadData", "wbs->epsd",
               "DOOM-0676: WI_unloadData frees the episode it loaded, not the current one");
    body_has("wi_stuff.c", "WI_drawShowNextLoc", "WI_drawOnLnode(i,&splat,1)",
             "DOOM-0676: the splat is passed as one picture, not two");
    body_has("wi_stuff.c", "WI_drawShowNextLoc", "WI_drawOnLnode(wbs->next,yah,2)",
             "DOOM-0676: the you-are-here pair is passed as two pictures");

    body_has("hu_stuff.c", "HU_ReceiveChat", "unsignedcharc;",
             "DOOM-0676: a chat byte at or above 0x80 is not read as a destination");

    in_order("m_menu.c", "M_MenuKey", "cd->syncRows()", "caseKEY_DOWNARROW:",
             "DOOM-0676: hidden rows are brought up to date before a key moves the cursor");
    {
        std::string n;
        if (body_nows("m_menu.c", "M_MenuKey", &n))
        {
            const std::string k = "menuitems[i].status!=-1&&currentMenu->menuitems[i].alphaKey==ch";
            check(n.find(k) != std::string::npos,
                  "DOOM-0676: the jump-key search skips hidden rows and spacers");
        }
    }
    {
        std::string m;
        for (const char* f : { "m_menu.c", "m_menu_game.c", "m_menu_video.c", "m_menu_dev.c" })
            m += nows(scrape_strip_code(slurp(f)));
        for (const char* e : { "main_end+1<=MAXCRISPROWS", "ep_end<=MAXCRISPROWS",
                               "newg_end<=MAXCRISPROWS", "opt_end+1<=MAXCRISPROWS",
                               "sound_end<=MAXCRISPROWS", "vid_end<=MAXCRISPROWS",
                               "rm_end<=MAXCRISPROWS" })
            check(m.find(e) != std::string::npos,
                  (std::string("DOOM-0676: the build refuses a crisp menu longer than its row cap: ") + e).c_str());
    }

    body_lacks("m_cheat.c", "cht_GetParam", "while(*(p++)!=1);",
               "DOOM-0676: the parameter-marker walk is bounded by the end marker");
    body_has("m_cheat.c", "cht_GetParam", "while(*p!=1&&*p!=0xff)p++;",
             "DOOM-0676: the marker walk stops at the 0xff end");
    body_has("m_cheat.c", "cht_GetParam", "while(*p!=0xff&&*p&&n<size-1)",
             "DOOM-0676: the parameter copy stops at the end marker and the buffer size");
    body_has("st_stuff.c", "ST_cheatMusic", "cht_GetParam(&cheat_mus,buf,sizeofbuf)",
             "DOOM-0676: idmus hands cht_GetParam its buffer size");
    body_has("st_stuff.c", "ST_cheatWarp", "cht_GetParam(&cheat_clev,buf,sizeofbuf)",
             "DOOM-0676: idclev hands cht_GetParam its buffer size");
}

// DOOM-0869: a line between two open skies records no ceiling height, so a door there shows only
// as a flip, which must still redraw the lights.
static void doom_0869()
{
    body_has("r_vulkan.cpp", "RefreshRasterWalls",
             "if(flip||std::memcmp(&nowSides[i],&g.rasterSides[i],sizeofnowSides[i])!=0)",
             "DOOM-0869: a line that shut or opened counts as moved");
}

// DOOM-0871: the rows only the traced view reads are hidden in the rasterised one.
static void doom_0871()
{
    body_has("m_menu_video.c", "M_VideoRowHidden",
             "casevid_upscaler:casevid_brightness:casevid_sharpness:casevid_fog:return!M_TracedView();",
             "DOOM-0871: Upscaler, Brightness, Sharpness and Fog show only in the traced view");
    body_has("m_menu_video.c", "M_VideoSyncRows", "row==vid_brightness||row==vid_sharpness?2:1;",
             "DOOM-0871: a slider shown again is a slider, not a plain row");
}

// DOOM-0837: what a demo lump or a broken save may not do. G_Ticker and the load
// need a level, so these read the source; fireflicker_save_test runs the save checks.
static void doom_0837()
{
    in_order("g_game.c", "G_Ticker", "caseBTS_SAVEGAME:{if(demoplayback)break;", "gameaction=ga_savegame;",
             "DOOM-0837: a demo cannot write the player's save slots");
    in_order("g_game.c", "G_Ticker", "playing=demoplayback;", "G_ReadDemoTiccmd(cmd);",
             "DOOM-0837: the tic notes that a demo plays before it reads the demo");
    in_order("g_game.c", "G_Ticker", "if(playing&&!demoplayback)return;", "P_Ticker();",
             "DOOM-0837: the level does not run on once its demo has ended");
    body_has("s_sound.c", "S_UpdateSounds", "if(listener&&c->origin&&",
             "DOOM-0837: positional sounds need a listener's body");
    in_order("g_game.c", "G_DoLoadGame", "G_RefuseLoad(GGLOADMISSING);return;", "M_ReadFile(",
             "DOOM-0837: a save that cannot be read is refused before M_ReadFile quits on it");
    body_has("g_game.c", "G_RefuseLoad", "M_StartMessage(box,NULL,false);",
             "DOOM-0837: outside a level the refusal shows in a menu box");
    in_order("g_game.c", "G_DoLoadGame", "if(demoplayback){respawnparm=false;", "G_InitNew(",
             "DOOM-0837: a loaded save does not keep a title demo's rules");
    body_has("g_game.c", "G_BuildTiccmd", "WeaponSlot(p->pendingweapon==wp_nochange?p->readyweapon:p->pendingweapon)",
             "DOOM-0837: a second wheel notch steps on from the weapon being raised");
}

// DOOM-0842: the renderer's caches live in VulkanState, which a shutdown resets.
static void doom_0842()
{
    body_has("r_vulkan.cpp", "BuildRasterPointLights", "g.rasterPrevGridGen==g.rasterGridGen",
             "DOOM-0842: the moving lights' cache key is reset with the lists it describes");
    body_lacks("r_vulkan.cpp", "BuildRasterPointLights", "staticstd::vector",
               "DOOM-0842: no moving-light cache outlives a renderer shutdown");
}

// DOOM-0839: stray packets. PacketGet needs a socket, so these read the source.
static void doom_0839()
{
    body_has("i_net.c", "PacketGet", "for(i=1;i<doomcom->numnodes;i++)",
             "DOOM-0839: a packet from 0.0.0.0 is not taken for this machine's own node");
}

// DOOM-0419: -rtverify's printed pass bar is the one it tests against.
static void doom_0419()
{
    body_has("r_vulkan.cpp", "RB_RtVerify", "(bar%.2f%%)", "DOOM-0419: the direct-light line prints a value", true);
    body_has("r_vulkan.cpp", "RB_RtVerify", "bar*100.0", "DOOM-0419: and the value is bar");
    body_lacks("r_vulkan.cpp", "RB_RtVerify", "(bar0.50%%)", "DOOM-0419: no literal bar is left", true);
    body_has("r_vulkan.cpp", "RB_RtVerify", "relMSE=relMse(nee,brute2,brute2,litPx);",
	     "DOOM-0419: the error is judged against the doubled reference");
    body_has("r_vulkan.cpp", "RB_RtVerify", "refShift=relMse(brute,brute2,brute2,refPx);",
	     "DOOM-0419: the reference's shift is its last doubling");
    body_has("r_vulkan.cpp", "RB_RtVerify", "neeShift=relMse(neeHalf,nee,brute2,neePx);",
	     "DOOM-0566: the light picking's shift is over its last half, by the reference's light");
    body_has("r_vulkan.cpp", "RB_RtVerify", "RtDirectVerdict(relMSE,neeShift+refShift,litPx,(int)pxCount,bar);",
	     "DOOM-0566: the verdict weighs the error against both shifts");
}

int main()
{
    doom_0672();
    doom_0802();
    doom_0673();
    doom_0674();
    doom_0675();
    doom_0676();
    doom_0869();
    doom_0871();
    doom_0837();
    doom_0839();
    doom_0842();
    doom_0419();

    return check_summary("review_wiring");
}
