<!-- ants-spec-format: 1 -->
# DOOM-0804 — A weapon wheel for the controller

**Status:** accepted (2026-12-23). No `review-contract` run: judged cheap to undo.
**Kind:** feature.
**Source:** ROADMAP DOOM-0804 (user request 2026-12-19; behaviour and look agreed 2026-12-23).
**Pairs with:** DOOM-0803 (the Controls menu, whose table gains one row).

**Layman:** Hold a controller button to bring up a ring of your weapons, point the right stick at
one, and let go to switch to it.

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

## 1. Goal

A controller player can pick any weapon at once, as a keyboard player can with the number keys. The
pick reaches the game as a number key's does, so demos and netgames stay in step.

## 2. Where this sits

- **`P_PlayerChangeWeapon` (p_user.c)** turns a number key's slot into a weapon. Slot 0 becomes the
  chainsaw if owned, unless the chainsaw is in hand with berserk. In DOOM 2, slot 2 becomes the super
  shotgun if owned and not in hand. It refuses a weapon not owned, and the plasma rifle and BFG in
  shareware.
- **`G_BuildTiccmd` (g_game.c)** sends a slot in the `BT_CHANGE` and `BT_WEAPONMASK` bits: first
  from a held weapon action, else one pending `weaponcycle` step. It runs in menus and during demos
  too.
- **controls.h** makes the menu rows, defaults and config keys from one table. While a menu is open,
  `CTL_PadPoll` lets no button drive an action, so a held button then reads as released.
- **`I_PollGamepad` (i_video.c)** reads the right stick's X only. It returns before reading the pad
  when `I_InputDisabled` is true.
- **menu_text.c** holds three lists of triangles: text and solid fills, the skull, the logo. They
  are drawn in that order by `I_FlushClassicMenuText` (Classic) and `FlushMenuText` (Solid, Ultra).
  Each point carries its own colour, but every shape queued today is an upright rectangle.

## 3. Scope decisions (agreed with the user)

All 2026-12-23.

- Hold the button (left shoulder by default), point the right stick, release to select. Release
  without pointing changes nothing. A "Weapon wheel (hold)" row in the Controls menu rebinds it.
- Seven places, one per number key 1 to 7, clockwise from the top, always in the same position.
- A place shows the weapon its number key would give right now. A weapon not owned shows a small
  dot and cannot be picked.
- The look: dark ring, amber wedge with a yellow rim for the pointed place, weapon name in the
  centre, large ammo numbers, and a red 0 with a dimmed picture when out of ammo.
- The left stick keeps walking, turning stops while the wheel is open, and the game does not pause.

Every other choice below is this spec's own, not the user's words.

## 4. Design

### 4.1 One rule for "what does this number key give"

`weapon_slot.h` gains `WeaponForSlot`. From the owned weapons, the weapon in hand, whether berserk is
active, the game mode and a slot, it returns the weapon, or `wp_nochange` if the slot gives none.
`P_PlayerChangeWeapon` calls it in place of its own tests and keeps one: it changes nothing when the
answer is already in hand. So there is one rule and nothing to keep in step. Slot 7 (key 8, the
chainsaw) still works.

Demo behaviour does not change. A probe on 2026-12-23 compared this form with today's code over every
owned set, weapon in hand, berserk state, game mode and slot, with no difference. INV-1 keeps that check.

The wheel adds one case. With the super shotgun in hand and no plain shotgun, key 3 gives nothing.
The place then shows the weapon in hand, not a dot. This applies to any slot that gives nothing while
its own weapon is in hand.

### 4.2 Opening, pointing, releasing

A new file pair, `weapon_wheel.h` and `weapon_wheel.c`, holds the wheel's state, its rules and its
drawing. It names no SDL type. `I_PollGamepad` hands it the right stick's X and Y, whether a pad is
present, and the right face button. `G_BuildTiccmd` steps it once per tic command.

- **Open** on a new press of the wheel's button. A button already down when the wheel becomes
  allowed (level start, menu closing, pad plugged in) does nothing until it is released and pressed
  again. `G_DoLoadLevel` resets the wheel, so this holds from one level to the next.
- **Point** by pushing the stick at least 16000 of 32767 from centre, measured in any direction. That
  is twice the turning dead zone, so a stick springing back does not brush another place. The nearest
  place is pointed at.
- **A stick already pushed when the wheel opens** (past the turning dead zone) points at nothing
  until it reaches a different place or comes back inside that dead zone. Otherwise a tap of the button while turning would switch weapon.
- **Back to centre before release:** the last pointed place stays picked.
- **Pointing at a dot** clears the pick, and no wedge is lit.
- **Release** selects the pointed place.
- **Cancel:** press the right face button (circle or B), which is "back" in the menus. The wheel
  closes with no pick. Any action bound to that button still happens. Its default, the sidestep
  modifier, moves nothing by itself, but a quick double press is a use, as it is today. If the player has bound the wheel itself to that button, it does not
  cancel. Only a new press cancels: a button already down when the wheel opens does not.

**Closed with no pick**, and not allowed to open, whenever any of these holds. They are tested before
the release, because a menu opening or a pad unplugged also makes the button read as released.

| Condition | Why |
|---|---|
| Not in a level, or the level is being loaded | Nothing to pick |
| A menu or message is open (`menuactive`) | The menu owns the pad |
| Paused, or the player is dead | A pick would be ignored |
| A demo is playing (`demoplayback`) | The weapons on show are not the player's |
| The automap is open, or chat is being typed | The wheel would cover what is being read |
| No pad is present | Nothing can point |
| The menu font is not ready | The wheel could not be seen |

A key may be bound to the row, as to any row. It opens the wheel only with a pad present.

### 4.3 Turning

While the wheel is open the right stick does not turn or sidestep the player. After it closes, for any
reason, the stick stays ignored until it has been back inside the turning dead zone once. Otherwise
the view would jerk toward the place just picked. Keys and the mouse still turn: they do not point.

### 4.4 Sending the pick

On release, `G_BuildTiccmd` puts the place's slot in the same bits as a number key, for one tic
command. That is how a `weaponcycle` step is sent today. In one tic:

1. A weapon key or button wins, and the wheel's pick is dropped.
2. Else the wheel's pick is sent, and pending `weaponcycle` steps are cleared so they do not step off
   the weapon just picked.
3. Else a `weaponcycle` step is sent, as today.

The D-pad and number keys work while the wheel is open.

### 4.5 Drawing

`M_Drawer` queues the wheel when no menu or message is up, so all three tiers draw it with the code
they have. Two additions to `menu_text.c` are enough:

- **A four-cornered solid shape** (`rb_menu_fill4`): four free corners, a colour at each, in the
  existing text list. The ring, wedge, lines and dots are strips of these. Each outer edge ends in a
  strip about one pixel wide that fades to clear, so curves are smooth. No shader changes.
- **A fourth list for weapon pictures**, drawn last, from one sheet texture made the way the logo's
  is. It reuses the skull's pipeline in Vulkan.

A probe on 2026-12-23 (SDL 2.32.76, software and OpenGL renderers) confirmed that
`SDL_RenderGeometry` blends a corner-to-corner fade over a textured triangle. The Vulkan path already
passes colour per vertex (text.vert).

**Sizes**, in units of 1/1080 of the display height, from the agreed mockup. On a display too narrow
for the ring, the unit shrinks to fit.

| Part | Size | Colour (RGBA) |
|---|---|---|
| Ring | radius 350, centred across, 42% down the display | 12, 13, 17, 215 |
| Pointed wedge; rim | rim 5 wide | 150, 95, 25, 215; 255, 235, 90, 255 |
| Hub | radius 125 | 12, 13, 17, 235 |
| Lines | 2 wide | 120, 125, 140, 130 to 160 |
| Picture | fits 150 x 93, pointed one 15% larger | its own; tinted to 65% when out of ammo |
| Ammo number | 36 high, centred 34 below the place's centre | 225, 225, 225; a zero 230, 70, 60 |
| Weapon name | 38 high, over two lines when longer than 9 letters | 255, 235, 90 |
| Dot | radius 5 | 110, 112, 120, 120 |

- A place's centre is 241.5 from the ring's centre. The picture is raised 18 when a number is below.
- Pictures draw over text, so a tall one is shrunk to end above its number.
- The number is the ammo the weapon uses, from `weaponinfo`. The fist and chainsaw show none.
- The super shotgun shows red only at 0, though it needs two shells. The number is what the player has.
- With nothing pointed at, the hub is empty.
- The ring ends above `rb_menu_safe_bottom`: 74.4% down, against the status bar's top at 84%.

### 4.6 Weapon pictures

They are read from the player's own WAD when the presenter starts, all but the pistol's.

| Weapon | Lump | Weapon | Lump |
|---|---|---|---|
| Fist | `PUNGD0` | Rocket launcher | `LAUNA0` |
| Chainsaw | `CSAWA0` | Plasma rifle | `PLASA0` |
| Pistol | none: `ww_pistol` | BFG 9000 | `BFUGA0` |
| Shotgun | `SHOTA0` | Super shotgun | `SGN2A0` |
| Chaingun | `MGUNA0` | | |

The fist and pistol have no pickup. The fist's is the punch at full reach: the
other first-person frames cut the hand off (DOOM-0862). The pistol's would show
the hand, so it is our own drawing in the code (weapon_wheel.c). `M_DecodePatchRGBA` (m_menu.c) decodes the rest, and already refuses a missing, damaged or oversized lump. Each picture is
scaled by nearest pixel, shape kept, into a 320 x 200 cell with a clear border. Nine cells make one
960 x 600 sheet. The fixed size keeps an odd WAD from making a huge texture, and the enlarging keeps
DOOM's pixels crisp under the smooth sampler both presenters use.

A weapon whose lump is refused or fully clear shows its name in small text instead. If the sheet
itself cannot be made, all of them do. Either way the place can still be picked.

### 4.7 Captures and developer aid

`-shotverify`, `-shotcompare`, `-timedemo`, `-bootsmoke` and `-noinput` runs never read the pad, so no
pad is present and the wheel cannot open or queue anything.

In a `DEV=1` build, `-devwheel N` draws the wheel, in a level, with place N pointed at (0 for none), so it can be
captured with no pad. It sends no pick. It does nothing unless passed.

## 5. Data & resources

**Config keys.** One row in `CONTROLS_WEAPON_ROWS`, named `weaponwheel`, after "Previous weapon". The
macro makes `pad_weaponwheel` (default `pad_shoulder_left`), `pad_weaponwheel2`, `key_weaponwheel` and
`key_weaponwheel2` (all empty). No name clashes: `rg -i "weaponwheel|weapon_wheel|devwheel"` over the
tree outside ROADMAP.md found nothing on 2026-12-23.

A config file saved by a development build since DOOM-0803 may already give the left shoulder to
another action. If it is that action's second button, the wheel takes it on load
(`CTL_CheckLoaded` keeps first places before second). DOOM-0803 is unreleased, so no released version
wrote such a file, and nothing is added for it.

**Files touched:** weapon_wheel.h and weapon_wheel.c (new), weapon_slot.h, p_user.c, g_game.c,
controls.h, controls.c, i_video.c, menu_text.c, menu_text.h, m_menu.c, r_vulkan.cpp, the Makefile,
README.md, the tests in § 11.

**Memory:** the sheet is about 2.3 MB of RGBA.

## 6. Performance budget

Nothing is queued while the wheel is closed. Open, it must fit the existing text list
(`MT_TEXT_CAP`), which no menu shares with it, because the wheel never shows with one.

## 7. Build order

1. `WeaponForSlot`, with `P_PlayerChangeWeapon` calling it. Check: INV-1's test, then the demo
   comparison.
2. The Controls row and the wheel's state, with its test. Check: INV-2 to INV-6.
3. `rb_menu_fill4`, the picture sheet and list in both presenters, the drawing and `-devwheel`.
   Check: INV-7 to INV-9, and captures in each tier beside the mockup.
4. README, and a try-out on the user's pad.

## 8. Invariants

- **INV-1** — A number key gives the same weapon as before this item. Breaks if `WeaponForSlot` drops
  one of the old tests, such as the shareware refusal.
  *Test:* `tests/weapon_slot_test.cpp` holds a written-out copy of the old rule and compares every
  owned set, weapon in hand, berserk state, game mode and slot. It also checks from source that
  `P_PlayerChangeWeapon` calls `WeaponForSlot`.
- **INV-2** — The wheel's place shows what `WeaponForSlot` gives, or the weapon in hand if that gives
  none and the weapon belongs to the slot, or else a dot. A dot is never picked. Breaks if the wheel
  tests ownership by slot number, which shows plasma in shareware.
  *Test:* `tests/weapon_wheel_test.cpp` covers the chainsaw with and without berserk, both shotguns,
  the super shotgun alone and in hand, and shareware with every weapon owned.
- **INV-3** — Only a release after pointing makes a pick. Breaks if a closing condition is tested
  after the release.
  *Test:* `tests/weapon_wheel_test.cpp` points at an owned weapon, then applies each condition of
  § 4.2 in the same step as the button reading released, and expects no pick then or later. It also
  covers release without pointing, cancel, a dot, and a stick already pushed at opening.
- **INV-4** — A button held since before the wheel was allowed never opens it. Breaks if opening
  tests "down" and not "newly pressed".
  *Test:* `tests/weapon_wheel_test.cpp` holds the button across a reset and across a menu closing, then
  releases and presses it. `tests/controls_wiring_test.cpp` checks that `G_DoLoadLevel` resets the
  wheel.
- **INV-5** — A pick leaves only through the tic command, after a weapon key and before
  `weaponcycle`, and clears the pending steps. Breaks if the wheel writes `pendingweapon`.
  *Test:* `tests/controls_wiring_test.cpp` checks the order in `G_BuildTiccmd` from source, and that
  weapon_wheel.c never names `pendingweapon`.
- **INV-6** — The right stick does not turn the player from the wheel's opening until the stick has
  been centred after it closes. Breaks if turning resumes on release.
  *Test:* `tests/weapon_wheel_test.cpp` holds the stick over through a release, then centres it.
  `tests/controls_wiring_test.cpp` checks that `G_BuildTiccmd` asks the wheel before using `joyxmove`.
- **INV-7** — Everything the wheel queues lies inside the display and above `rb_menu_safe_bottom`, and
  fits `MT_TEXT_CAP`. Breaks if sizes follow the width, or the curves use too many pieces.
  *Test:* `tests/weapon_wheel_test.cpp` draws a full wheel at 640x480, 1920x1080, 3440x1440 and
  3840x2160 and checks every point and the count.
- **INV-8** — A missing, damaged or clear weapon lump leaves its place readable and pickable. Breaks
  if a failed decode leaves an empty place.
  *Test:* `tests/weapon_wheel_test.cpp` marks one picture, then the whole sheet, not ready, and expects
  the name queued as text and the pick still made. The decoding itself is by hand, with a test WAD
  that blanks `SHOTA0`.
- **INV-9** — With the wheel closed, no frame changes. Breaks if `M_Drawer` arms
  `rb_menu_text_active` for a closed wheel, or `I_PollGamepad` reports a pad on a capture run.
  *Test:* `tests/weapon_wheel_test.cpp` draws a closed wheel and expects empty lists.
  `tests/controls_wiring_test.cpp` checks that `I_PollGamepad` reports a pad only after its
  `I_InputDisabled` return. The `-shotcompare` golden run covers the whole path.

## 9. Alternatives considered (and rejected)

- **The wheel works out the weapon itself.** Two copies of the rule, and the wheel lies when they
  differ.
- **Sending the weapon, not the slot.** The tic command has room for a slot only, and changing it
  breaks demos and netgames.
- **Drawing the ring into the glyph atlas, or as a picture.** A baked ring blurs at 4K or costs
  memory. Triangles are sharp at any size.
- **One texture per weapon.** Nine sets of Vulkan objects in place of one.
- **Centring the stick cancels.** Letting go of the stick just before the button is natural, and would
  lose the pick.
- **Ignoring a dot and keeping the last pick.** The wedge would light a place the stick is not on.

## 10. Open questions

None that block the build. The 16000 push and the cancel button are to be judged on the user's pad.

## 11. What checks this

| Claim | Caught by |
|---|---|
| INV-1 | `tests/weapon_slot_test.cpp`, and the per-tic demo comparison run by hand |
| INV-2, INV-3, INV-6, INV-7 | `tests/weapon_wheel_test.cpp` (new) |
| INV-4, INV-5, INV-6, INV-9 wiring | `tests/controls_wiring_test.cpp` |
| INV-4, INV-9 | `tests/weapon_wheel_test.cpp`; INV-9 also the `-shotcompare` golden run |
| INV-8 | Partial: `tests/weapon_wheel_test.cpp` for the fallback; the test WAD by hand |
| `pad_weaponwheel` defaults to the left shoulder and survives a save | `tests/controls_test.cpp` |
| The look matches the mockup in every tier | nothing automatic: `-devwheel` captures and the user's look |
| It feels right on a pad | nothing automatic: the user's try-out |

## 12. Cross-doc impact

- **DOOM-0803 INV-1** says the left shoulder drives no action. Building this makes it the wheel, so
  that clause, its § 4.1 table and the old-layout table in `tests/controls_test.cpp` change with step 2.
- **DOOM-0206 INV-2** (nothing over the status bar) holds, through INV-7.
- **README.md** says how to open, point and cancel. **CHANGELOG.md**'s unreleased note that the left
  shoulder is free is replaced.
