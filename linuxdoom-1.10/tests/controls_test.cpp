// controls_test.cpp -- DOOM-0803: which key and pad button drives which action, and
// the rules for changing it. The INV numbers are docs/specs/DOOM-0803-controls-menu.md
// § 8's.
//
// controls.c calls no other engine file, so this includes it whole. The config rows
// are m_misc.c's own (CONTROLS_DEFAULTS), applied by the function that applies them
// there (ConfigSetDefault).
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <set>
#include <string>
#include <vector>

#include "../config_bounds.h"
#include "../controls.c"
#include "check_util.h"

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wwrite-strings"	// default_t's name is a char*
static default_t defaults[] = { CONTROLS_DEFAULTS };
#pragma GCC diagnostic pop
static const int kRows = (int)(sizeof(defaults) / sizeof(defaults[0]));

// What M_LoadDefaults does with these rows: the defaults, then the file, then the check.
typedef std::vector<std::pair<std::string, std::string>> file_t;
static void load(const file_t& lines)
{
    for (default_t& d : defaults) *d.location = (int)d.defaultvalue;
    for (const auto& l : lines)
    {
        char value[100];
        std::snprintf(value, sizeof value, "%s", l.second.c_str());
        ConfigSetDefault(defaults, kRows, l.first.c_str(), value);
    }
    CTL_CheckLoaded();
}

static file_t save()
{
    file_t f;
    for (const default_t& d : defaults) f.push_back({ d.name, std::to_string(*d.location) });
    return f;
}

static bool places(const int (*table)[2], int action, int oldest, int newest)
{
    return table[action][0] == oldest && table[action][1] == newest;
}

// Nothing held twice, no gap below a binding, every number in range.
static bool well_formed()
{
    std::set<int> keys, pads;
    for (int a = 0; a < NUMCONTROLS; a++)
    {
        for (int p = 0; p < 2; p++)
        {
            const int k = ctl_key[a][p], b = ctl_pad[a][p];
            if (k < 0 || k >= NUMKEYS || b < 0 || b >= NUMPADINPUTS) return false;
            if (k && !keys.insert(k).second) return false;
            if (b && !pads.insert(b).second) return false;
            if (b && (CTL_PadReserved(b) || CTL_ButtonsFixed(a))) return false;
        }
        if ((!ctl_key[a][0] && ctl_key[a][1]) || (!ctl_pad[a][0] && ctl_pad[a][1])) return false;
    }
    return true;
}

// --- INV-1: the layout before this item, written out from the code it replaced, plus
// the weapon wheel on the left shoulder (DOOM-0804) -----
static void inv1()
{
    const struct { int key, action; } oldkeys[] = {
        { KEY_UPARROW, ctl_up }, { 'w', ctl_up }, { KEY_DOWNARROW, ctl_down }, { 's', ctl_down },
        { ',', ctl_strafeleft }, { 'a', ctl_strafeleft }, { '.', ctl_straferight }, { 'd', ctl_straferight },
        { KEY_LEFTARROW, ctl_left }, { KEY_RIGHTARROW, ctl_right },
        { KEY_RSHIFT, ctl_speed }, { KEY_RALT, ctl_strafe }, { KEY_RCTRL, ctl_fire }, { ' ', ctl_use },
        { 'f', ctl_flashlight }, { KEY_TAB, ctl_automap }, { 96, ctl_raytracing },
        { '1', ctl_weapon1 }, { '2', ctl_weapon2 }, { '3', ctl_weapon3 }, { '4', ctl_weapon4 },
        { '5', ctl_weapon5 }, { '6', ctl_weapon6 }, { '7', ctl_weapon7 }, { '8', ctl_weapon8 },
    };
    const struct { int input, action; } oldpads[] = {
        { 1, ctl_fire }, { 8, ctl_fire },	// A and the right trigger
        { 2, ctl_strafe }, { 3, ctl_use }, { 4, ctl_automap },
        { 6, ctl_speed }, { 7, ctl_speed },	// R1 and the left trigger
        { 5, ctl_weaponwheel },
        { 11, ctl_flashlight }, { 14, ctl_nextweapon }, { 13, ctl_prevweapon },
        { 18, ctl_raytracing },
    };

    load({});
    for (int key = 0; key < NUMKEYS; key++)
    {
        int want = -1;
        for (const auto& o : oldkeys) if (o.key == key) want = o.action;
        check_eq_int(CTL_KeyOwner(key), want, ("INV-1: the action of key " + std::to_string(key)).c_str());
        boolean down[NUMKEYS] = {};
        down[key] = true;
        for (int a = 0; a < NUMCONTROLS; a++)
            check(CTL_Down(a, down) == (a == want), "INV-1: a key held drives its action and no other");
    }
    CTL_PadPoll(0, false);
    for (int input = 1; input < NUMPADINPUTS; input++)
    {
        const boolean none[NUMKEYS] = {};
        int want = -1;
        for (const auto& o : oldpads) if (o.input == input) want = o.action;
        CTL_PadPoll(CTL_PAD(input), false);
        for (int a = 0; a < NUMCONTROLS; a++)
        {
            const std::string what = "INV-1: pad input " + std::to_string(input) + " and " + CTL_Label(a);
            check(CTL_Down(a, none) == (a == want), what.c_str());
            check(CTL_PadPressed(a) == (a == want), (what + ", as a press").c_str());
        }
        CTL_PadPoll(CTL_PAD(input), false);
        for (int a = 0; a < NUMCONTROLS; a++)
            check(!CTL_PadPressed(a), "a held button is one press");
        CTL_PadPoll(CTL_PAD(input), true);
        for (int a = 0; a < NUMCONTROLS; a++)
            check(!CTL_PadDown(a), "a button drives no action while a menu is open");
        CTL_PadPoll(0, false);
    }

    // The menu shows the newest first, in the spec's § 4.1 order.
    check(places(ctl_key, ctl_up, KEY_UPARROW, 'w'), "W is Forward's newest key");
    check(places(ctl_pad, ctl_fire, pad_trigger_right, pad_face_bottom), "the bottom face button is Fire's newest");
    check(places(ctl_pad, ctl_speed, pad_trigger_left, pad_shoulder_right), "the right shoulder is Run's newest");
}

// --- the bind rule, § 4.2 -----------------------------------------------------------
static void bind_rule()
{
    int from;

    load({});
    check(CTL_BindKey(ctl_up, 'x', &from) == bind_done && from == -1 && places(ctl_key, ctl_up, 'w', 'x'),
          "a third key drops the oldest");
    CTL_BindKey(ctl_up, 'w', &from);
    check(from == -1 && places(ctl_key, ctl_up, 'x', 'w'), "a key already on the action becomes its newest");
    CTL_BindKey(ctl_fire, 'x', &from);
    check(from == ctl_up && places(ctl_key, ctl_up, 'w', 0) && places(ctl_key, ctl_fire, KEY_RCTRL, 'x'),
          "a key taken from another action is named, and the one left moves down");
    CTL_BindKey(ctl_nextweapon, 'n', &from);
    check(from == -1 && places(ctl_key, ctl_nextweapon, 'n', 0), "a first key takes the oldest place");
    check(CTL_BindPad(ctl_up, pad_face_top, &from) == bind_fixed && CTL_PadLook(padstyle_ps4, pad_face_top).kind == look_triangle
              && places(ctl_pad, ctl_automap, pad_face_top, 0),
          "a row the stick drives takes no button");
    CTL_BindPad(ctl_use, pad_face_bottom, &from);
    check(from == ctl_fire && places(ctl_pad, ctl_use, pad_face_left, pad_face_bottom)
              && places(ctl_pad, ctl_fire, pad_trigger_right, 0),
          "a button follows the same rule");
    CTL_Reset();
    const file_t reset = save();
    load({});
    check(reset == save(), "Reset restores the config file's own defaults");
}

// --- INV-2: no input held twice, whatever is bound or loaded ------------------------
static void inv2()
{
    std::mt19937 rng(803);
    auto pick = [&](int lo, int hi) { return std::uniform_int_distribution<int>(lo, hi)(rng); };
    bool ok = true;

    load({});
    for (int step = 0; step < 200000 && ok; step++)
    {
        int from;
        const int what = pick(0, 99);
        if (what < 55)
        {
            // a narrow range of keys, so that they clash often
            const int a = pick(0, NUMCONTROLS - 1), key = pick('a', 'z');
            if (CTL_BindKey(a, key, &from) == bind_done)
                ok = CTL_KeyOwner(key) == a && from != a;
        }
        else if (what < 97)
            CTL_BindPad(pick(0, NUMCONTROLS - 1), pick(0, NUMPADINPUTS), &from);
        else if (what == 97)
            CTL_Reset();
        else
        {
            file_t f;
            for (int i = pick(0, 20); i > 0; i--)
                f.push_back({ defaults[pick(0, kRows - 1)].name, std::to_string(pick(0, 1) ? pick(0, 20) : pick('a', 'z')) });
            load(f);
        }
        ok = ok && well_formed();
    }
    check(ok, "INV-2: after any run of binds, resets and loads, no input is held twice");
}

// --- INV-3: a reserved input is never bound -----------------------------------------
static void inv3()
{
    std::vector<int> keys = { 27, 13, 127, 0xff, '-', '=', '\\', '[', ']', '\'', ';' };
    for (int f = 1; f <= 10; f++) keys.push_back(0x80 + 0x3b + f - 1);
    keys.push_back(0x80 + 0x57); keys.push_back(0x80 + 0x58);	// F11, F12
    int from;

    load({});
    const file_t before = save();
    for (int a = 0; a < NUMCONTROLS; a++)
    {
        for (int k : keys)
            check(CTL_BindKey(a, k, &from) == bind_reserved, "INV-3: a reserved key is refused");
        for (int p : { 16, 17 })		// Start, Guide
            check(CTL_BindPad(a, p, &from) == bind_reserved, "INV-3: a reserved button is refused");
    }
    check(before == save(), "INV-3: a refusal changes nothing");
    int reserved = 0;
    for (int k = 0; k < NUMKEYS; k++) reserved += CTL_KeyReserved(k) ? 1 : 0;
    check_eq_int(reserved, (long)keys.size(), "no other key is reserved");

    // In a wait: refused with a note, and the wait goes on.
    CTL_StartWait(ctl_fire);
    check(CTL_KeyPress(KEY_F5) && CTL_Note().kind == note_reserved && CTL_WaitingFor() == ctl_fire,
          "a reserved key says so and the wait goes on");
    CTL_StartWait(ctl_fire);
    check(CTL_KeyPress(KEY_ENTER) && CTL_Note().kind == note_none && CTL_WaitingFor() == ctl_fire,
          "Enter is ignored without a message");
    CTL_StartWait(ctl_up);
    CTL_PadPoll(0, true);
    CTL_PadPoll(CTL_PAD(pad_face_left), true);
    check(CTL_Note().kind == note_fixed && CTL_WaitingFor() == ctl_up, "a stick row's button press says so");
    CTL_PadPoll(CTL_PAD(pad_guide), true);
    check(CTL_Note().kind == note_reserved && CTL_WaitingFor() == ctl_up, "Guide is refused with a note");
    CTL_PadPoll(CTL_PAD(pad_start), true);
    check(CTL_WaitingFor() == -1, "Start cancels");
    CTL_StartWait(ctl_up);
    CTL_KeyPress(KEY_ESCAPE);
    check(CTL_WaitingFor() == -1, "Esc cancels");
    for (int k : { KEY_F5, KEY_ENTER, KEY_ESCAPE }) CTL_KeyRelease(k);
    CTL_PadPoll(0, true);
    check(before == save(), "nothing changed");
}

// --- INV-4: a save and a load, and an old file --------------------------------------
static void inv4()
{
    int from;

    load({});
    CTL_BindKey(ctl_use, 'e', &from);
    CTL_BindKey(ctl_fire, 'w', &from);
    CTL_BindKey(ctl_nextweapon, 'q', &from);
    CTL_BindPad(ctl_nextweapon, pad_shoulder_left, &from);
    CTL_BindPad(ctl_weapon3, pad_dpad_up, &from);	// leaves the flashlight none
    const file_t saved = save();
    load({});
    check(saved != save(), "the changed set differs from the defaults");
    load(saved);
    check(saved == save(), "INV-4: a changed set survives a save and a load");
    check(places(ctl_pad, ctl_flashlight, 0, 0), "INV-4: an emptied action stays empty");

    // An old file: its ten key_* settings, the retired joyb_* ones, nothing new.
    load({ { "key_up", "173" }, { "key_fire", "119" }, { "key_use", "32" },
           { "joyb_fire", "0" }, { "joyb_speed", "2" } });
    check(places(ctl_key, ctl_fire, 'w', 0), "INV-4: an old file's key_fire on W stays on Fire");
    check(places(ctl_key, ctl_up, KEY_UPARROW, 0), "INV-4: Forward's new default W gives way");
    check(places(ctl_key, ctl_down, KEY_DOWNARROW, 's') && places(ctl_key, ctl_weapon8, '8', 0)
              && places(ctl_pad, ctl_fire, pad_trigger_right, pad_face_bottom),
          "INV-4: the new defaults that do not clash are kept");

    // Two old settings on one key: the higher row wins.
    load({ { "key_fire", "101" }, { "key_use", "101" } });
    check(places(ctl_key, ctl_fire, 'e', 0) && places(ctl_key, ctl_use, 0, 0),
          "between two oldest places the higher row wins");

    // The names and numbers are in players' files, so they are written out here.
    const char* names[] = { "up", "down", "strafeleft", "straferight", "left", "right", "speed", "strafe",
        "fire", "use", "flashlight", "automap", "raytracing", "nextweapon", "prevweapon", "weaponwheel", "weapon1",
        "weapon2", "weapon3", "weapon4", "weapon5", "weapon6", "weapon7", "weapon8" };
    std::set<std::string> have, want;
    for (const default_t& d : defaults) have.insert(d.name);
    for (int i = 0; i < 24; i++)
    {
        const std::string n = names[i];
        want.insert("key_" + n); want.insert("key_" + n + "2");
        if (i >= 6) { want.insert("pad_" + n); want.insert("pad_" + n + "2"); }
    }
    check(have == want && (int)have.size() == kRows, "INV-4: the config rows are the spec's settings, each once");
    const int numbers[] = { pad_none, pad_face_bottom, pad_face_right, pad_face_left, pad_face_top,
        pad_shoulder_left, pad_shoulder_right, pad_trigger_left, pad_trigger_right, pad_stick_left,
        pad_stick_right, pad_dpad_up, pad_dpad_down, pad_dpad_left, pad_dpad_right, pad_back, pad_start,
        pad_guide, pad_touch_right };
    for (int i = 0; i < 19; i++) check_eq_int(numbers[i], i, "a pad_input_t number is permanent");
}

// --- INV-5: no config value indexes outside the tables ------------------------------
static void inv5()
{
    for (const char* v : { "-1", "-2147483648", "256", "19", "16", "17", "99999", "2147483647", "0x7fffffff" })
    {
        file_t all;
        for (const default_t& d : defaults) all.push_back({ d.name, v });
        load(all);
        check(well_formed(), (std::string("INV-5: every setting at ") + v + " loads to a legal set").c_str());
    }
    load({ { "key_fire", "300" }, { "pad_fire", "16" }, { "pad_use", "40" } });
    check(places(ctl_key, ctl_fire, KEY_RCTRL, 0) && places(ctl_pad, ctl_fire, pad_trigger_right, pad_face_bottom)
              && places(ctl_pad, ctl_use, pad_face_left, 0),
          "INV-5: a bad number goes back to that setting's default");
}

// --- INV-6: the press that binds does nothing else ----------------------------------
static int leaked;		// presses the menu would act on

static void key_down(int key) { if (!CTL_KeyPress(key)) leaked++; }
static void pad_poll(unsigned held) { if (CTL_PadPoll(held, true)) leaked++; }

static void inv6()
{
    const struct { int input; const char* what; } pads[] = {
        { pad_face_bottom, "the confirm button" }, { pad_face_right, "the back button" },
        { pad_dpad_down, "a D-pad direction" } };
    for (const auto& p : pads)
    {
        load({});
        CTL_PadPoll(CTL_PAD(pad_face_bottom), true);	// the confirm that chose the row
        CTL_StartWait(ctl_nextweapon);
        leaked = 0;
        for (int i = 0; i < 5; i++) pad_poll(CTL_PAD(pad_face_bottom));
        check(CTL_WaitingFor() == ctl_nextweapon, "the button that chose the row does not bind by being held");
        pad_poll(0);
        for (int i = 0; i < 5; i++) pad_poll(CTL_PAD(p.input));
        check(CTL_WaitingFor() == -1 && CTL_PadPoll(CTL_PAD(p.input), true) == 0
                  && (ctl_pad[ctl_nextweapon][0] == p.input || ctl_pad[ctl_nextweapon][1] == p.input),
              (std::string(p.what) + " binds, and the wait ends").c_str());
        CTL_PadPoll(CTL_PAD(p.input), false);		// even if the menu goes
        check(!CTL_PadDown(ctl_nextweapon), "a button that bound does no action until released");
        pad_poll(0);
        check_eq_int(leaked, 0, (std::string("INV-6: menu presses out of ") + p.what).c_str());
        check(CTL_PadPoll(CTL_PAD(p.input), true) == CTL_PAD(p.input), "pressed again, it works the menu");
        CTL_PadPoll(0, true);
    }
    for (int key : { (int)KEY_DOWNARROW, (int)'e', (int)KEY_ENTER, (int)KEY_ESCAPE, (int)KEY_F1 })
    {
        load({});
        CTL_StartWait(ctl_nextweapon);
        leaked = 0;
        for (int i = 0; i < 5; i++) key_down(key);
        CTL_CancelWait();
        for (int i = 0; i < 5; i++) key_down(key);
        check_eq_int(leaked, 0, ("INV-6: menu presses out of key " + std::to_string(key)).c_str());
        CTL_KeyRelease(key);
        check(!CTL_KeyPress(key), "released and pressed again, the key works the menu");
    }

    // The note after a binding moves.
    load({});
    CTL_StartWait(ctl_use);
    CTL_KeyPress('w');
    CTL_KeyRelease('w');
    const ctlnote_t n = CTL_Note();
    check(n.kind == note_moved && !n.pad && n.input == 'w' && n.from == ctl_up,
          "the note says which key moved and what lost it");
}

// --- a mouse button during the wait -----------------------------------------------------
static void mouse_wait()
{
    CTL_CancelWait();
    check_eq_int(CTL_MousePresses(1), 1, "a mouse button going down is a press");
    check_eq_int(CTL_MousePresses(1), 0, "held, it is not pressed again");
    check_eq_int(CTL_MousePresses(1 | 2), 2, "a second button is its own press");
    check_eq_int(CTL_MousePresses(0), 0, "a release is no press");
    check_eq_int(CTL_MousePresses(1), 1, "and down again is a press");
    CTL_MousePresses(0);

    CTL_MouseButtons(0);
    CTL_MouseButtons(1);				// held in play as the menu opens
    CTL_StartWait(ctl_fire);
    check_eq_int(CTL_MouseButtons(1), 1, "a button held since before the wait is still held");
    check_eq_int(CTL_MouseButtons(1 | 2), 1, "one pressed during the wait is held back");
    check_eq_int(CTL_MouseButtons(2), 0, "the first one's release gets through");
    CTL_CancelWait();
    check_eq_int(CTL_MouseButtons(2), 0, "after the wait it is held back until released");
    check_eq_int(CTL_MouseButtons(0), 0, "released");
    check_eq_int(CTL_MouseButtons(2), 2, "and pressed again it works");
    CTL_MouseButtons(0);
}

// --- INV-8, INV-9: the pictures -----------------------------------------------------
static double channel(unsigned c)
{
    const double v = (c & 0xFF) / 255.0;
    return v <= 0.04045 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4);
}
static double luminance(unsigned rgba)
{
    return 0.2126 * channel(rgba >> 24) + 0.7152 * channel(rgba >> 16) + 0.0722 * channel(rgba >> 8);
}

static void inv8_9()
{
    for (int s = 0; s < NUMPADSTYLES; s++)
    {
        std::set<std::string> seen;
        for (int input = 1; input < NUMPADINPUTS; input++)
        {
            if (CTL_PadReserved(input) || !CTL_PadStyleHas((padstyle_t)s, input)) continue;
            const padlook_t look = CTL_PadLook((padstyle_t)s, input);
            const std::string what = "style " + std::to_string(s) + " input " + std::to_string(input);
            const bool shape = look.kind != look_letter && look.kind != look_pill;
            check(look.text && (shape || look.text[0]), ("INV-8: a picture or a text for " + what).c_str());
            check(seen.insert(std::to_string(look.kind) + look.text).second, ("INV-8: no twin of " + what).c_str());
            if (input <= pad_face_top)
            {
                double a = luminance(look.colour), b = luminance(PAD_DISC_COLOUR);
                if (a < b) std::swap(a, b);
                check((a + 0.05) / (b + 0.05) >= 4.5, ("INV-9: contrast of 4.5 for " + what).c_str());
            }
        }
        const bool touch = s == padstyle_ps4 || s == padstyle_ps5;
        for (int input = 1; input < NUMPADINPUTS; input++)
            check(CTL_PadStyleHas((padstyle_t)s, input) == (input != pad_touch_right || touch),
                  "only the PS4 and PS5 pads have a touchpad; every pad has the rest");
        check(CTL_PadLook((padstyle_t)s, pad_start).text[0] != 0, "Start has a name in every style");
    }
    check(CTL_PadLook(padstyle_ps5, pad_face_bottom).kind == look_cross
              && CTL_PadLook(padstyle_ps5, pad_face_right).kind == look_circle
              && CTL_PadLook(padstyle_ps5, pad_face_left).kind == look_square
              && CTL_PadLook(padstyle_ps5, pad_face_top).kind == look_triangle,
          "PlayStation: cross at the bottom, circle right, square left, triangle on top");
    check(!std::strcmp(CTL_PadLook(padstyle_xboxone, pad_face_left).text, "X")
              && !std::strcmp(CTL_PadLook(padstyle_nintendo, pad_face_bottom).text, "A"),
          "Xbox and Nintendo: the letter SDL reports");
}

// --- § 4.4: the flashlight and ray-tracing keys, and the map's own letters ----------
static void passing_on()
{
    load({});
    check(CTL_KeyPassesOn('f', true, false, false, false), "in a level F goes on to the game, so IDKFA can be typed");
    check(CTL_KeyPassesOn('f', true, false, true, false), "with the map open F goes on, to switch map-follow");
    check(CTL_KeyPassesOn('f', true, true, true, false), "and so it does in a demo played by name");
    check(!CTL_KeyPassesOn('f', true, true, false, false), "a demo does not see it, or it would open the menu");
    check(!CTL_KeyPassesOn('f', false, false, false, false), "nor does the title screen");
    check(CTL_KeyPassesOn('q', false, false, false, true), "Q goes on while recording, level or not, to end it");
    check(!CTL_KeyPassesOn('f', false, false, false, true), "and no other key does for that");
    check(CTL_KeyPassesOn(KEY_ESCAPE, false, false, false, false), "Esc always goes on, whatever the config file says");

    int from;
    check(!CTL_TakesMapLetter('f') && !CTL_TakesMapLetter('g'), "the map keeps F and G by default");
    CTL_BindKey(ctl_use, 'g', &from);
    check(CTL_TakesMapLetter('g'), "a letter an action holds is the action's");
}

int main()
{
    inv1();
    bind_rule();
    passing_on();
    mouse_wait();
    inv2();
    inv3();
    inv4();
    inv5();
    inv6();
    inv8_9();
    return check_summary("controls");
}
