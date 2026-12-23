// controls_wiring_test.cpp -- DOOM-0803: the engine asks controls.c for its bindings.
//
// controls_test.cpp holds the rules. This holds that the files which read a key or a
// pad button go through them: none of those can be linked into a test (they want SDL,
// the player or the WAD), so their source is searched.
#include <regex>
#include <string>

#include "wiring_util.h"

int main()
{
    // --- the config file (INV-4, INV-5) ---------------------------------------------
    const std::string misc = nows(scrape_strip_code(slurp("m_misc.c")));
    const size_t table = misc.find("default_tdefaults[]={");
    check(table != std::string::npos && misc.find("CONTROLS_DEFAULTS", table) < misc.find("};", table),
          "INV-4: defaults[] holds every setting of controls.h");
    in_order("m_misc.c", "M_LoadDefaults", "M_SetDefault(def,strparm)", "CTL_CheckLoaded();",
             "INV-5: the bindings are checked after the file is read");

    // --- the tic command ------------------------------------------------------------
    std::string b;
    if (body_nows("g_game.c", "G_BuildTiccmd", &b, true))
    {
        check(b.find("gamekeydown[") == std::string::npos, "G_BuildTiccmd names no key of its own");
        for (const char* a : { "up", "down", "strafeleft", "straferight", "left", "right", "speed",
                               "strafe", "fire", "use", "weapon1+i" })
            check(b.find(std::string("CTL_Down(ctl_") + a + ",gamekeydown)") != std::string::npos,
                  (std::string("G_BuildTiccmd asks for ctl_") + a).c_str());
        check(b.find("CTL_Down(ctl_straferight,gamekeydown)||CTL_StickSide()>0)") != std::string::npos
                  && b.find("CTL_Down(ctl_strafeleft,gamekeydown)||CTL_StickSide()<0)") != std::string::npos,
              "stick and key together count as one step");
        check(b.find("mousebuttons[mousebstrafe]||CTL_PadDown(ctl_strafe);if(G_DoubleClicked(bstrafe") != std::string::npos,
              "the strafe double-click counts the mouse and pad only");
    }
    body_has("g_game.c", "G_Responder", "ev->type==ev_keydown||ev->type==ev_action||",
             "a bound pad button opens the menu where any key does");
    body_has("g_game.c", "G_Responder", "if(!gamekeydown[ev->data1]&&gamestate==GS_LEVEL&&!menuactive)",
             "a held weapon-step key is one step, in a level with no menu");
    body_has("f_finale.c", "F_CastResponder", "ev->type!=ev_keydown&&ev->type!=ev_action",
             "a bound pad button kills the monster on show");

    body_has("g_game.c", "G_Responder",
             "HU_Responder(ev))returntrue;if(demorecording&&ev->type==ev_keydown&&ev->data1=='q')gamekeydown['q']=true;",
             "Q ends a recording, but not when it is typed in chat", true);
    in_order("g_game.c", "G_Responder", "if(demorecording&&", "AM_Responder(ev)",
             "Q ends a recording even as the Automap key");

    // --- the automap ----------------------------------------------------------------
    body_has("am_map.c", "AM_Responder", "CTL_KeyIs(ctl_automap,ev->data1)", "the bound keys open and close the map");
    body_has("am_map.c", "AM_Responder", "ev->type==ev_action&&ev->data1==ctl_automap", "and so do the bound buttons");
    body_has("am_map.c", "AM_Responder", "switch(AM_IsLetter(ev->data1)&&CTL_TakesMapLetter(ev->data1)?0:ev->data1)",
             "an action's key is not the map's letter");

    // --- the flashlight and ray-tracing keys ----------------------------------------
    body_has("i_video.c", "I_HandleDebugKey",
             "return!CTL_KeyPassesOn(key,gamestate==GS_LEVEL,demoplayback,automapactive,demorecording);",
             "the flashlight and ray-tracing keys go on to the game where CTL_KeyPassesOn says");
    body_has("i_video.c", "I_HandleDebugKey", "elseif(!automapactive)rb_flashlight=!rb_flashlight;",
             "the flashlight key leaves the torch alone while the map is open");
    in_order("i_video.c", "I_HandleDebugKey", "I_LightLabKey(digit);returntrue;", "CTL_KeyIs(ctl_flashlight,key)",
             "in the light lab a digit is the lab's, whatever holds it");
    body_has("i_video.c", "I_PadActions", "CTL_PadPressed(ctl_flashlight)&&!automapactive",
             "and so does its button");

    // --- the pad ----------------------------------------------------------------------
    const std::string vid = nows(scrape_strip_code(slurp("i_video.c")));
    const struct { const char* sdl; const char* pad; } want[] = {
        { "A", "face_bottom" }, { "B", "face_right" }, { "X", "face_left" }, { "Y", "face_top" },
        { "LEFTSHOULDER", "shoulder_left" }, { "RIGHTSHOULDER", "shoulder_right" },
        { "LEFTSTICK", "stick_left" }, { "RIGHTSTICK", "stick_right" },
        { "DPAD_UP", "dpad_up" }, { "DPAD_DOWN", "dpad_down" },
        { "DPAD_LEFT", "dpad_left" }, { "DPAD_RIGHT", "dpad_right" },
        { "BACK", "back" }, { "START", "start" }, { "GUIDE", "guide" } };
    for (const auto& w : want)
        check(vid.find(std::string("{SDL_CONTROLLER_BUTTON_") + w.sdl + ",pad_" + w.pad + "}") != std::string::npos,
              (std::string("SDL's ") + w.sdl + " is pad_" + w.pad).c_str());
    for (const char* t : { "SDL_CONTROLLER_AXIS_TRIGGERLEFT)>GP_TRIGGER_THRESH)held|=CTL_PAD(pad_trigger_left)",
                           "SDL_CONTROLLER_AXIS_TRIGGERRIGHT)>GP_TRIGGER_THRESH)held|=CTL_PAD(pad_trigger_right)",
                           "if(touch&&touchright)held|=CTL_PAD(pad_touch_right)" })
        body_has("i_video.c", "I_PadHeld", t, (std::string("I_PadHeld reads ") + t).c_str());
    body_has("i_video.c", "I_PollGamepad", "buttons=I_PadHeld();usable=CTL_PadPoll(buttons,menuactive);",
             "every read of the pad goes through CTL_PadPoll");

    // --- the menu (INV-6: the press that binds does nothing else) ----------------------
    in_order("m_menu.c", "M_Responder", "ev->type==ev_keydown&&CTL_KeyPress(ev->data1))returntrue;", "saveStringEnter",
             "a key that answers the wait stops there, before anything else reads it");
    body_has("m_menu.c", "M_Responder", "if(ev->type==ev_keyup)CTL_KeyRelease(ev->data1);",
             "a released key works the menu again");
    in_order("m_menu.c", "M_Responder", "if(ev->type==ev_mouse)ev->data1=CTL_MouseButtons(ev->data1);", "M_EventToKey(ev)",
             "a mouse button pressed during the wait is held back from the menu and the game");
    body_has("m_menu.c", "M_EventToKey", "intpressed=CTL_MousePresses(ev->data1);if(mousewait<I_GetTime())",
             "every mouse event is read for presses, outside the steps' delay");
    body_lacks("m_menu.c", "M_EventToKey", "ev->data1&1", "a held mouse button does not select again");
    in_order("m_menu.c", "M_Responder", "if(CTL_WaitingFor()>=0)returnev->type==ev_mousewheel;", "if(ch==-1)",
             "during the wait the mouse and sticks move nothing, and a mouse button's release goes on");
    body_has("g_game.c", "G_Responder",
             "if(CTL_WaitingFor()>=0){if(!(ev->data1&1))mousebuttons[0]=false;if(!(ev->data1&2))mousebuttons[1]=false;"
             "if(!(ev->data1&4))mousebuttons[2]=false;returntrue;}",
             "and the game takes only releases from it");
    body_has("m_menu.c", "M_ClearMenus", "CTL_CancelWait();", "a menu that closes ends the wait");
    const std::string menu = nows(scrape_strip_code(slurp("m_menu.c")));
    check(menu.find("opt_controls,soundvol,opt_end") != std::string::npos,
          "Options' Controls row is above Sound Volume");
    body_has("m_menu.c", "M_OptionsSyncRows", "show=mt_font_ready()!=0;",
             "Options has the Controls row only when the crisp font baked");
    check(nows(scrape_strip_code(slurp("m_menu_controls.c"))).find("con_end<=MAXCRISPROWS") != std::string::npos,
          "the build refuses a Controls menu longer than the row cap");

    body_has("m_menu.c", "M_DrawCrispMenu",
             "if(d&&d->width&&d->width()>lay.dispW)crispScale=CRISP_SCALE*(float)lay.dispW/(float)d->width();",
             "a window too narrow for the three columns draws them smaller, not cut off");

    in_order("m_menu.c", "M_DrawCrispTitle", "if(titleY+lay->rowH>rb_menu_safe_bottom())return;", "rb_text_draw(d->title",
             "INV-11: a menu's title is not drawn on the status bar");

    // --- whose buttons are drawn (§ 4.5) ----------------------------------------------
    const struct { const char* sdl; const char* style; } makes[] = {
        { "PS3", "ps3" }, { "PS4", "ps4" }, { "PS5", "ps5" }, { "XBOX360", "xbox360" }, { "XBOXONE", "xboxone" },
        { "NINTENDO_SWITCH_PRO", "nintendo" }, { "NINTENDO_SWITCH_JOYCON_LEFT", "nintendo" },
        { "NINTENDO_SWITCH_JOYCON_RIGHT", "nintendo" }, { "NINTENDO_SWITCH_JOYCON_PAIR", "nintendo" } };
    if (body_nows("i_video.c", "I_PadStyle", &b))
        for (const auto& m : makes)
        {
            const size_t at = b.find(std::string("caseSDL_CONTROLLER_TYPE_") + m.sdl + ":");
            const size_t ret = at == std::string::npos ? at : b.find("return", at);
            check(ret != std::string::npos && b.compare(ret, std::string(m.style).size() + 16,
                                                        std::string("returnpadstyle_") + m.style + ";") == 0,
                  (std::string("SDL's ") + m.sdl + " draws as " + m.style).c_str());
        }
    body_has("i_video.c", "I_PadStyle", "default:returnpadstyle_neutral;", "any other pad draws as neutral");
    body_lacks("i_video.c", "I_ControllerConfirmLabel", "SWITCH_PRO",
               "a Nintendo pad confirms with the button SDL calls A, which is marked A");

    // --- the weapon wheel (DOOM-0804) ---------------------------------------------------
    body_has("g_game.c", "G_DoLoadLevel", "WW_Reset();", "DOOM-0804 INV-4: a level load resets the wheel");
    body_has("g_game.c", "G_BuildTiccmd",
             "WW_Tic(&view,CTL_Down(ctl_weaponwheel,gamekeydown),CTL_KeyDown(ctl_weaponwheel,gamekeydown)||CTL_PadHeld(ctl_weaponwheel));",
             "DOOM-0804 INV-4: the wheel is told whether its button is down, and whether it is held");
    in_order("g_game.c", "G_BuildTiccmd", "CTL_Down(ctl_weapon1+i,gamekeydown)",
             "if(wheelpick>=0&&!(cmd->buttons&BT_CHANGE))",
             "DOOM-0804 INV-5: a weapon key wins over the wheel's pick");
    in_order("g_game.c", "G_BuildTiccmd", "cmd->buttons|=wheelpick<<BT_WEAPONSHIFT;weaponcycle=0;",
             "if(weaponcycle&&!(cmd->buttons&BT_CHANGE))",
             "DOOM-0804 INV-5: the pick goes in before the cycle step, and clears the steps");
    check(scrape_strip_code(slurp("weapon_wheel.c")).find("pendingweapon") == std::string::npos,
          "DOOM-0804 INV-5: the wheel never sets the weapon itself");
    in_order("g_game.c", "G_BuildTiccmd", "constintturn=WW_OwnsStick()?0:joyxmove;", "turnheld+=ticdup",
             "DOOM-0804 INV-6: the wheel is asked before the stick turns");
    if (body_nows("g_game.c", "G_BuildTiccmd", &b))
        check(b.find("joyxmove") == b.rfind("joyxmove"),
              "DOOM-0804 INV-6: nothing else in the tic command reads the stick's turn");
    in_order("i_video.c", "I_PollGamepad", "if(I_InputDisabled())return;", "WW_SetPad(true,",
             "DOOM-0804 INV-9: a capture run reports no pad");
    body_has("i_video.c", "I_PollGamepad", "WW_SetPad(false,0,0,false);", "DOOM-0804: an unplugged pad is reported");

    in_order("m_menu.c", "M_DrawWeaponWheel", "if((!WW_Open()&&!forced)||!mt_font_ready())return;",
             "rb_menu_text_active=1;", "DOOM-0804 INV-9: a closed wheel arms no drawing");

    return check_summary("controls_wiring");
}
