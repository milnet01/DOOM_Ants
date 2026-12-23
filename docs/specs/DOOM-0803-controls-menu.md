<!-- ants-spec-format: 1 -->
# DOOM-0803 — A Controls menu for the keyboard and the controller

**Status:** accepted (2026-12-23).
**Kind:** feature.
**Source:** ROADMAP DOOM-0803 (user request 2026-12-19; layout and button pictures agreed 2026-12-23).
**Pairs with:** DOOM-0804 (the weapon wheel, which takes the button this leaves free).

**Layman:** A Controls menu where the player picks which key or controller button does each
action. The choices are kept between games. Controller buttons are drawn as they look on the
controller in use: coloured shapes for PlayStation, coloured letters for Xbox.

## Contents

1. Goal
2. Where this sits
3. Scope decisions (agreed with the user)
4. Design
5. Data & resources
6. Performance budget
7. Build order
8. Invariants
9. Alternatives considered (and rejected)
10. Open questions
11. What checks this
12. Cross-doc impact
13. Cold-eyes loop log

## 1. Goal

Options has a Controls row. It opens a list of the game's actions, each with its keys and its
controller buttons. Choosing a row and pressing a key or button binds it. The bindings are saved
in the config file, and the game, the automap, the flashlight and the ray-tracing switch all
obey them. A player who changes nothing plays as before, but for the L1 button (§ 3).

## 2. Where this sits

Today the layout lives in four places.

- **`G_BuildTiccmd` (g_game.c)** reads `gamekeydown[]` through the ten `key_*` settings, and also
  the literals `'w'`, `'a'`, `'s'`, `'d'` and `'1'` to `'8'`. It reads the pad through
  `joybuttons[]` and the four `joyb_*` settings.
- **`I_PollGamepad` (i_video.c)** reads the pad once per tic and fixes which button does what. It
  folds buttons into the `ev_joystick` mask, posts the strafe keys, `KEY_TAB`, `KEY_ESCAPE` and
  `KEY_BACKSPACE` as key edges, and calls `I_PadViewToggles` for the flashlight, the weapon steps,
  the ray-tracing switch and the wireframe view.
- **`I_HandleDebugKey` (i_video.c)** takes F for the flashlight and the backquote for ray tracing
  before the game sees them.
- **`AM_Responder` (am_map.c)** opens and closes the map on `AM_STARTKEY`, which is `KEY_TAB`.

Only the `key_*`, `mouseb_*` and `joyb_*` settings reach the config file, through `defaults[]` in
m_misc.c. `M_ClampSetting` holds each in range.

The menu draws through `M_DrawCrispMenu` (m_menu.c) in every tier whose font baked. Its letters
come from one single-channel atlas made by `rb_text_bake` (rb_text.c). Each quad is tinted by its
own colour, so one picture in the atlas can be drawn in any colour.

SDL names the controller family through `SDL_GameControllerGetType`. For a pad it cannot place it
says `SDL_CONTROLLER_TYPE_UNKNOWN`, and it can then say only which buttons the pad has, not what is
printed on them.

**A fault this work meets.** `I_HandleDebugKey` swallows F, so the F in the IDKFA and IDFA cheats
never reaches `ST_Responder`. Read from the code, not yet reproduced; § 4.4 cures it.

## 3. Scope decisions (agreed with the user)

All 2026-12-23.

- The layout in § 4.1, and L1 left free for DOOM-0804's weapon wheel. Run keeps R1 and L2.
- Each action keeps its newest two keys and its newest two buttons.
- A key already in use moves to the new action, and a message names the action that lost it.
- Esc and Start always open the menu, the menu's own keys never change, and F1 to F12 keep their
  jobs.
- Mouse buttons are out of scope.
- Controller buttons are drawn to match the controller in use. PlayStation buttons are the shapes
  in their colours, and Xbox buttons are the letters in their colours. A generic pad is matched as
  far as SDL can tell.

Settled in this spec, not asked:

- Weapon 8 gets a row. Key 8 picks the chainsaw today, and dropping it would take a key away.
- The colours are used for every PlayStation pad, though a PS5 pad's own shapes are not coloured.
- F switches map-follow while the automap is open. INV-1's comparison is of play with no map open.

## 4. Design

### 4.1 The actions

A new file pair, `controls.h` and `controls.c`, owns the actions, their bindings and the rules for
changing them. It includes no SDL header and calls no other engine file, so a test can include it
as is.

| Section | Row | Setting | Default keys | Default buttons |
|---|---|---|---|---|
| MOVE | Forward | `up` | W, Up | left stick, fixed |
| | Back | `down` | S, Down | left stick, fixed |
| | Step left | `strafeleft` | A, comma | left stick, fixed |
| | Step right | `straferight` | D, full stop | left stick, fixed |
| | Turn left | `left` | Left | right stick, fixed |
| | Turn right | `right` | Right | right stick, fixed |
| | Run (hold) | `speed` | Shift | right shoulder, left trigger |
| | Turn keys sidestep (hold) | `strafe` | Alt | right face button |
| ACTION | Fire | `fire` | Ctrl | bottom face button, right trigger |
| | Use / open | `use` | Space | left face button |
| | Flashlight | `flashlight` | F | D-pad up |
| | Automap | `automap` | Tab | top face button |
| | Ray tracing on/off | `raytracing` | backquote | touchpad, right half |
| WEAPONS | Next weapon | `nextweapon` | none | D-pad right |
| | Previous weapon | `prevweapon` | none | D-pad left |
| | Weapon wheel (hold) (DOOM-0804) | `weaponwheel` | none | left shoulder |
| | Weapon 1 to Weapon 8, a row each, with the weapon's name | `weapon1` to `weapon8` | 1 to 8 | none |
| | Reset to defaults | | | |
| | Back | | | |

A cell with two defaults lists the newest first, as the menu does. A "fixed" cell is drawn grey and
takes no button. The face buttons are SDL's A, B, X and Y as SDL reports them.

### 4.2 Binding rules

An action holds up to two keys and up to two buttons, oldest first. The menu shows the newest
first.

- **Bind.** The new input is added as the newest. If that makes three, the oldest is dropped.
- **Already on this action.** It becomes the newest; nothing else changes.
- **On another action.** It is taken off that action first. If that empties one of two places, the
  one left moves down to the oldest place.
- **Reserved keys are refused** and the binding is unchanged: Esc, Enter, Backspace, Pause, F1 to
  F12, minus, equals, and the display keys backslash, both square brackets, apostrophe and
  semicolon. Each already does something the player could not otherwise reach.
- **Reserved buttons are refused:** Start and Guide.
- A key `xlatekey` gives no code for, such as a keypad digit, does nothing.
- **Reset** asks first, as End Game does, then restores every row of § 4.1.

### 4.3 The menu

`ControlsDef` is a new crisp menu in its own file, `m_menu_controls.c`, registered in
`crispMenus[]` and reached from a Controls row in Options, above Sound Volume. Its three columns
are the action, the keys and the buttons, under a heading row naming them. Rows that do not fit
scroll, as the Video menu's do. One hint line stays at the foot, above the HUD-safe bound.

Choosing a row waits for an input. Its two cells read "Press a key..." and "or a button...".

- A key press binds a key and a button press binds a button. The waiting then ends.
- Esc or Start cancels. The menu stays open and nothing changes.
- A reserved input shows "That one is reserved" in the hint line, and the wait goes on. Enter is
  ignored without a message, since the Enter that chose the row may still be repeating.
- Mouse and stick movement are ignored.
- On a row whose buttons are fixed, a button press shows "The stick does this one" and the wait
  goes on.
- After a binding is taken from another action the hint line says so: "E moved here from
  Use / open".

**The press that binds does nothing else.** `M_Responder` swallows that key until it is released,
repeats included. A pad button that was down during the wait, the D-pad included, gives no menu key
until it has been up. While waiting, `I_PollGamepad` posts no `KEY_BACKSPACE`. The wait state, and
what it swallows, live in controls.c, so a test can drive them.

Where the menu font did not bake, Options hides the Controls row (DOOM-0211 INV-5's fallback). The
config file still sets the bindings.

### 4.4 How the bindings reach the game

- **Buttons.** `I_PollGamepad` turns the pad into a set of `pad_input_t` codes held down and hands
  it to controls.c. Triggers count past `GP_TRIGGER_THRESH`. Buttons do no action while a menu is
  open.
- **Held actions.** `G_BuildTiccmd` asks controls.c whether an action is down, for its keys, its
  buttons or both, in place of every `key_*`, `joyb_*` and literal test. The strafe double-click
  still counts the mouse and pad only, for the reason its comment gives.
- **Sticks.** Left stick sideways becomes a value the tic command tests beside the Step left and
  Step right keys, so stick and key together step no faster than one, as today. It posted strafe key
  edges, which would stick if the key were rebound while held.
- **Press actions.** A press of the flashlight or ray-tracing key acts in `I_HandleDebugKey` as
  now, but on the bound key. In a level, unless a demo is playing back, either key is also passed
  on, so cheats can be typed. While the automap is open the flashlight's key and button do nothing:
  the torch cannot be seen there, and F is the map's follow key, which the flashlight has kept from
  it until now. The next and previous weapon keys add to `weaponcycle`.
- **The automap.** `AM_Responder` opens and closes the map on the bound keys. A bound button posts
  a new event type, `ev_action`, carrying the action, which `AM_Responder` also takes. `G_Responder`
  counts it as a key where any key opens the menu, and so does `F_CastResponder`, where any key
  kills the monster on show.
- **The map's own letters** (follow, grid, mark, clear marks, full view) work only while no action
  but the flashlight holds them. The bound action wins. The arrows still pan as today.
- **Chat and Q.** The chat keys in a netgame, and Q while a demo is being recorded, keep their jobs
  even when an action holds them, as today.
- **The light lab's digits** (`-lightlab`) win over an action bound to them.
- **The wireframe view** stays on the pad's Back button only while no action holds that button.
- **The menu.** `ev_joystick`'s button mask keeps today's fixed buttons, for the menu's confirm and
  for the demo screens, where any of them opens the menu. Back in a menu stays the `KEY_BACKSPACE`
  edge of the right face button. `G_BuildTiccmd` no longer reads the mask.

Every action reaches the simulation through the tic command, as today, so demos and netgames are
unaffected.

### 4.5 Button pictures

`I_PadStyle` maps SDL's type to a style, read each frame, so plugging in another pad changes the
pictures at once.

| Style | SDL types | Face buttons (bottom, right, left, top) | Shoulders, triggers | Sticks | Back, Start |
|---|---|---|---|---|---|
| PlayStation | PS3, PS4, PS5 | cross blue, circle red, square pink, triangle green | L1 R1, L2 R2 | L3 R3 | PS3: Select, Start. PS4: Share, Options. PS5: Create, Options |
| Xbox | Xbox 360, Xbox One | A green, B red, X blue, Y yellow | LB RB, LT RT | LS RS | 360: Back, Start. One: View, Menu |
| Nintendo | Switch Pro, Joy-Cons | the letter SDL reports, white | L R, ZL ZR | LS RS | -, + |
| Neutral | every other type, and no pad | A, B, X, Y, white | LB RB, LT RT | LS RS | Back, Start |

- A face button is a dark disc with its shape or letter in colour. A shoulder, trigger, stick or
  Back button is its name on a dark pill. The D-pad is a cross with the arm in question lit. The
  touchpad is the word, on the PS4 and PS5 styles alone: another style has no touchpad, so a binding to
  it stays saved and shows as an empty place.
- **SDL reports Nintendo buttons by label**, not by place, unless told otherwise
  (`SDL_HINT_GAMECONTROLLER_USE_BUTTON_LABELS`, default "1" in SDL_hints.h). The game does not set
  that hint, so SDL's A is the button marked A. `I_ControllerConfirmLabel` returns "B" for a Switch
  Pro pad, which contradicts this; it returns "A" there instead.
- Colour is never the only sign: every picture also differs in shape or letter.
- A pad that reports itself as another make, as a remapping tool may present one, is drawn as what
  it reports. SDL offers nothing better.

`rb_text_bake` draws the shapes into the free rows under the letters, computed in code at twice the
glyph height, and doubles the atlas if they do not fit. `menu_text.c` gains one call that queues a
picture in a given colour. No image file is added and no shader changes. The shapes are our own
drawings of plain geometry, not a maker's artwork.

### 4.6 Developer aids

In a `DEV=1` build `-devmenu controls` opens the menu, and `-padstyle ps3|ps4|ps5|xbox360|xboxone|nintendo|neutral`
forces a style, so each can be captured with no pad plugged in.

## 5. Data & resources

**Config keys.** Everything is a number in the existing file.

- The ten `key_*` settings keep their names and defaults, and are the oldest place of their action.
- `<action>` below is the Setting column of § 4.1.
- Every other key place is new: `key_<action>` where an action had none, and `key_<action>2` for the
  newest place. Zero means empty.
- `pad_<action>` and `pad_<action>2` hold a `pad_input_t`. An action with fixed buttons has neither.
- `joyb_fire`, `joyb_strafe`, `joyb_use` and `joyb_speed` are retired. An old file that has them
  still loads: `ConfigSetDefault` ignores a name it does not know.

**`pad_input_t` numbers are permanent**, because they are in players' files. 0 is none. From 1, in
this order: the bottom, right, left and top face buttons; left and right shoulder; left and right
trigger; left and right stick click; D-pad up, down, left and right; Back; Start; Guide; and the
right half of the touchpad. A new input takes the next free number. Any other pad input, such as a
paddle, does nothing. The numbers are the game's own, not SDL's.

**On load**, after the file is read:

1. A key outside 0 to `NUMKEYS`-1, or a button number that is not listed or is reserved, goes back
   to that setting's default.
2. An input held twice is kept once. The oldest place beats the newest, then the higher row wins.
   So an old file with `key_fire` set to W keeps W on Fire, and Forward's default W gives way.

**Files touched:** controls.h and controls.c (new), m_menu_controls.c (new), g_game.c, i_video.c,
i_video.h, d_event.h, am_map.c, f_finale.c, m_misc.c, m_menu.c, m_menu_local.h, m_menu_game.c,
m_menu_dev.c, rb_text.c, rb_text.h, menu_text.c, menu_text.h, the Makefile, README.md, CHANGELOG.md.

## 6. Performance budget

None needed. The tic command does a few dozen array reads per tic. The pictures are drawn only in
this menu. The atlas may double once, a one-byte-per-pixel image.

## 7. Build order

1. controls.c with its table, rules and load step, and its test. Nothing calls it yet.
2. The game reads it: `G_BuildTiccmd`, the pad, the automap, the config. The defaults behave as
   today, bar L1.
3. The button pictures in the atlas, and the style table.
4. The menu, the Options row and the developer aids.
5. README and CHANGELOG.

## 8. Invariants

- **INV-1** — With the default bindings, each key and each pad button drives the same action as
  before this item, except the left shoulder, which drives the weapon wheel (DOOM-0804). Breaks if a default is missed,
  such as the WASD keys or key 8.
  *Test:* `tests/controls_test.cpp` holds the old layout as a written-out table and compares every
  key code and every `pad_input_t` with it.
- **INV-2** — No input is ever held by two actions or twice by one, after any run of binds, resets
  and loads. Breaks if taking an input clears only one of the two places.
  *Test:* `tests/controls_test.cpp` applies a long seeded run of random binds and loads and checks
  after each step.
- **INV-3** — A reserved input is never bound through the menu, and Esc and Start always reach the
  menu. Breaks if the refusal is in the menu's drawing and not in the bind rule.
  *Test:* `tests/controls_test.cpp` tries to bind each reserved input to each action and checks
  nothing changed. By hand: with rows rebound, Esc and Start each still open and close the menu.
- **INV-4** — Bindings survive a save and a load, and an old config file with no new settings loads
  to its own `key_*` values plus the new defaults that do not clash. Breaks if a place is missing
  from `defaults[]`.
  *Test:* `tests/controls_test.cpp` round-trips a changed set through `ConfigSetDefault`, and loads
  one old file with `key_fire` on W. A source check finds each setting name in `defaults[]`.
- **INV-5** — No config value makes the game read outside `gamekeydown[]` or the pad table. Breaks
  if a new setting skips the range check.
  *Test:* `tests/controls_test.cpp` loads negative, huge and unlisted numbers into every setting.
- **INV-6** — The press that binds an input does nothing else. Breaks if a held button reads as a
  new press once the wait ends, which would open the wait again or leave the menu.
  *Test:* `tests/controls_test.cpp` feeds the wait state a press, repeats and a release, for the
  confirm button, the back button, a D-pad direction and an arrow key, and counts the menu
  keys that come out.
- **INV-7** — A demo plays back the same as before this item. Breaks if reading the bindings
  touches a tic command that came from a demo.
  *Test:* the per-tic comparison used for the review batches, over the demo set, base against built.
- **INV-8** — Each controller style names every `pad_input_t` that can be bound and that the style has, and no two inputs of a
  style share a picture and a text. Breaks if a style's row is left half filled.
  *Test:* `tests/controls_test.cpp` walks every style and input.
- **INV-9** — Every face-button colour stands out from its disc by a contrast of at least 4.5 to 1.
  Breaks if a colour is darkened to taste.
  *Test:* `tests/controls_test.cpp` computes the WCAG contrast ratio for each colour.
- **INV-10** — The menu's letters are unchanged by the pictures. Breaks if a picture overlaps a
  letter in the atlas.
  *Test:* `tests/rb_text_test.cpp` checks that every picture's box is clear of every letter's box
  and of the solid corner texel, and inside the atlas, at the smallest and a 4K glyph height.
- **INV-11** — Nothing in this menu is drawn on the status bar (DOOM-0206 INV-2). Breaks if the
  hint line is placed from the bottom of the screen.
  *Test:* capture `-devmenu controls` in each tier in a level, first and last row chosen, and look.

## 9. Alternatives considered (and rejected)

- **Pad buttons as extra key codes above 255.** One list of codes, but chat and the cheat reader cut
  a code to one byte, so a button would type a letter.
- **Storing SDL's own button numbers.** They would tie players' files to SDL's list.
- **A separate screen for the pad.** Two menus to keep in step, and the player compares the two
  columns less easily.
- **Image files for the buttons.** They need a second texture in two renderers and a licence each.
- **One key and one button per action.** It would drop W or the arrows, and A or the right trigger.

## 10. Open questions

None that block the build. A Nintendo pad's labels rest on SDL's documentation: no such pad has
been tried here.

## 11. What checks this

| Claim | Caught by |
|---|---|
| INV-1 to INV-6, INV-8, INV-9 | `tests/controls_test.cpp` |
| INV-3, Esc and Start reach the menu | a manual run with rows rebound |
| INV-7 | the demo comparison, run by hand before the merge |
| INV-10 | `tests/rb_text_test.cpp` |
| INV-11 | captures, by eye |
| `I_PollGamepad` maps each SDL button to the right `pad_input_t` | Partial: a source check that each code is mapped; the user's own pad for the rest |
| The pictures look like the real buttons | nothing automatic: the user's look call |
| IDKFA can be typed again | a manual run in a level |

## 12. Cross-doc impact

- **DOOM-0206 INV-7** (one text size per menu) holds: a letter in a disc is drawn at the row's size.
- **DOOM-0211 INV-5** holds through the hidden row in § 4.3.
- **README.md** says how to reach the menu. **CHANGELOG.md** says the `joyb_*` settings are gone and
  L1 no longer runs.

## 13. Cold-eyes loop log

[`docs/reviews/DOOM-0803-controls-menu-loop-log.md`](../reviews/DOOM-0803-controls-menu-loop-log.md).
