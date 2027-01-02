# Changelog

All notable changes to DOOM_Ants are documented here. The format follows
[Keep a Changelog](https://keepachangelog.com/en/1.1.0/). Completed
`ROADMAP.md` items graduate into this file under the release they ship in.

## [Unreleased]

### Added

- **Lamps and light walls glow with ray tracing off** (DOOM-0867)
  Ceiling lamps, lit panels and glowing walls have a soft halo in Solid and Ultra, as they have with
  ray tracing on.

- **Mist hangs over slime, lava and water with ray tracing on** (DOOM-0316)
  Slime and lava have a mist tinted their own colour, and water has plain mist. It lies low on the
  pool, thins out past its edge, and shows from wherever you stand. The fog setting makes it thicker
  or thinner, and Off removes it.

### Changed

- **Ledges, steps and window sills block lamp light with ray tracing off** (DOOM-0869)
  A lamp no longer lights the far side of a ledge, or the wall above an alcove it hangs in. The
  shadows follow doors and lifts as they move. Solid runs at the same speed on average; Ultra
  takes up to a millisecond more a frame at 4K.

- **Lamps colour the room with ray tracing off** (DOOM-0868)
  Red lamps turn the floor red, and a big light reaches further than a small one. Gunfire lights the
  room a little better too. The speed is about the same.

- **Far-off lights bloom less with ray tracing on**
  The strips of a distant light panel can be told apart; they used to merge into one white block.
  Lights close by look the same. (DOOM-0867)

- **Ray tracing runs a little faster** (DOOM-0279)
  Cleaning up the noise in the picture and putting it on the screen take less work, so each
  frame with ray tracing on is drawn about 5% sooner. The picture looks the same.

- **Fog costs less with ray tracing on** (DOOM-0316)
  The game draws the same fog with less work, so frames with fog take a little less time.

### Fixed

- **The Video menu hides settings that only work with ray tracing on** (DOOM-0871)
  Upscaler, Brightness, Sharpness and Volumetric Fog did nothing with ray tracing off. They now show
  only while the ray-traced view is on; what you set is kept.

- **Grates no longer have a see-through line round their openings** (DOOM-0872)
  The black outline the original art draws round each opening was left out, so a thin strip of the room
  behind showed inside the edge. It is drawn now, with ray tracing on or off.

- **Soft bounced light reaches more corners** (DOOM-0865)
  On many maps, patches of wall and floor got no light reflected from the surfaces around them,
  because the game misread open space in line with a wall as solid. About two thirds of that area is
  lit now. With ray tracing on, fog in some open courtyards looks a little brighter and thicker.

- **Glowing walls light the fog in front of them** (DOOM-0866)
  With ray tracing on, some glowing walls on 19 maps, and a glowing crusher on E2M4, sent their light
  the wrong way and left the fog in front of them dark. MAP21 shows the change best.

- **Very dark rooms keep their soft bounced light with ray tracing off** (DOOM-0474)
  Light reflected off walls and floors was mixed in too faintly where a room was nearly black. It now
  shows there as a dim glow on the walls, closer to the ray-traced view. Lit rooms look the same.

- **Soft bounced light no longer stops in a hard line** (DOOM-0476)
  In a few places the light reflected off floors and walls ended in a straight edge across a flat
  wall. It fades out now.

- **Lamps and glowing panels light the fog around them** (DOOM-0478)
  With ray tracing on, many wall lamps and panels never lit the fog beside them, and on a few maps
  none did. Now they do, so lit rooms look a little hazier. A lamp no longer shares its fog glow
  with a lamp on the other side of a wall.

- **Walls meet the sky cleanly in fog with ray tracing on** (DOOM-0864)
  A faint smeared line ran along every edge against the sky when fog was on. It is gone.

## [0.9.0] - 2026-12-31

### Added

- **Switching ray tracing with its key says so on screen** (DOOM-0275)
  The message shows the new setting, such as "Ray tracing: Full". The de-tile, dirt and wet liquid keys report the same way.

- **The flesh of the hell levels glows softly from within** (DOOM-0851)
  A dim red light shows through the thin parts of the skin on walls and floors, in patches that run on from one surface to the next. It is in Solid and Ultra, with ray tracing on or off. It swells and fades slowly, as if the walls were breathing. It lights nothing around it.

- **Slime and lava glow with ray tracing off, and slime looks wet**
  (DOOM-0538)
  With ray tracing off, slime and lava used to go as dark as the room. Now
  they glow, and slime ripples and catches the light of nearby lamps. With ray
  tracing on, slime and goo puddles catch lamp light too: the shine they had
  could never be seen.

- **Slime and lava pools no longer look like plain colour or repeating tiles**
  (DOOM-0860)
  With ray tracing on, a pool was one flat green or orange. It now shows its
  swirls and cracks, as it does with ray tracing off. In both views the picture
  no longer repeats in a visible grid.

- **Fog and outdoor light take the colour of the sky** (DOOM-0509)
  Under a red hell sky the fog and the ground are red, and the first DOOM II
  levels have a warm dusk haze. Grey skies keep the white fog. The coloured
  light shows in both views, on a graphics card that can ray trace. The fog
  shows only with ray tracing on.

- **Ultra's second level has no plain surfaces left** (DOOM-0856)
  E1M2's pipe walls, slime racks, warning signs, drains, switches, light
  strips, steps, consoles and floors now match the worn metal of the first
  level.

- **Ultra's first level has no plain surfaces left** (DOOM-0621)
  E1M1's slime, planet screens, light strips, grate, steps, exit sign,
  switches, carpet and last floors now have the same worn-metal detail as the
  rest of the level.

- **Ultra's flesh walls look like real flesh** (DOOM-0851)
  The two walls of guts match the new flesh floors, and the skin walls are
  wet hide with veins, folds and sores. Two more walls show raw muscle, one of
  them through tears in the skin, and the two spine walls have real bones and
  ribs. The framed skins are stretched in rusty riveted iron, flesh switches
  match them, and the walls of faces, skulls and gore are new too: the faces
  press out from behind the skin. The picture
  now flows round the bends of a curved wall instead of being cut at each one.

- **Ultra's flesh floors look like real guts** (DOOM-0851)
  The hell levels' flesh floors are now wet, folded coils with veins, pale
  spots and dark blood in the gaps. The pattern repeats every 256 units
  instead of every 64, so it no longer reads as tiles.

- **Chat works with every keyboard layout** (DOOM-0828)
  It types what your keys say, on a French or German keyboard too.
  Accented letters appear as plain ones.

- **A weapon wheel for the controller** (DOOM-0804)
  Hold the left shoulder button to see your weapons in a ring, with their
  ammo. Point the right stick at one and let go to switch to it. The game
  does not pause. The Controls menu can move it to another button.

- **A Controls menu lets you choose your own keys and buttons** (DOOM-0803)
  Open Options, then Controls. Pick an action and press a key or a
  controller button. Each action keeps its newest two of each, and the
  menu draws the buttons as they look on a PlayStation, Xbox or Nintendo
  controller. A row at the end puts every default back.

- **The ray-traced view has a new Sharpness slider** (DOOM-0599)
  It sits under Brightness in the Video menu and is off by default.
  Sharper settings also shimmer more.

- **The ray-traced view runs at an even pace** (DOOM-0277)
  Each frame stays on screen for the same number of refreshes: every
  second one on a 60 Hz display, every fourth at 120 Hz. So 30 FPS
  looks smooth rather than juddery. The Video menu's new Traced Frame
  Pacing row turns it off.

- **Lamps and candles add soft bounced light** (DOOM-0475)
  A room's baked bounce light now counts its lamps and other light
  Things that never move, so their warm light spreads a little onto
  nearby walls and pillars. Candles add almost nothing.

- **Teleporter pentagrams glow** (DOOM-0660)
  The star and circle on a teleporter pad glow red in Solid and Ultra,
  in the rasterised and the ray-traced view alike.

- **The coloured strips beside a key door are lights** (DOOM-0646)
  The blue, yellow and red strips, and their skull-key forms, now
  tint the wall and floor near them in their own colour, in Solid
  and Ultra and in both views.

- **The bubbles in Ultra's health-bonus flask rise** (DOOM-0619)
  Small pale bubbles drift up through the blue liquid, in the
  rasterised and the ray-traced view alike. They used to be painted
  on and sat still.

- **The game now adjusts its own resolution to hold the frame rate** (DOOM-0596)
  Render Scale has a new choice, Dynamic, and it is the default. In a
  heavy scene the game draws a little smaller, and larger again when
  there is room: it aims for 60 FPS in the rasterised view and 30 in
  the ray-traced one, between a third of the screen's size and all of
  it. Pick a fixed size to turn it off.

- **Render Scale lists real sizes, not only percentages** (DOOM-0622)
  The row now reads "1920x1080 (50%)". The sizes are standard ones
  that fit your screen and its shape, so 83% of a 4K screen is exactly
  3200x1800. Dynamic shows the size it is drawing at.

- **Ultra's grey hex-plate wall (METAL1) is worn steel with rust runs** (DOOM-0606)
  Its hexes keep DOOM's layout over a rusted backing. Their depth is
  still the painted kind: real geometry cannot cut hexes yet (DOOM-0616).

- **Ultra's panel walls, goo-room walls and computer walls are rebuilt to match the doors** (DOOM-0606)
  The tan, green and brown walls were tinted photographs that read as
  wood. They are now pressed steel panels and riveted steel sheet in
  DOOM's own layout, with rust runs and dents. The computer walls are
  grimy off-white bulkheads with one-colour screens and mostly unlit
  lamps. New: pitted brown plate, slime-crusted sheet at the goo's edge,
  red hell blocks and rough ground floors.

- **Ultra's wood doors, stone and marble walls, and seven ceilings have new art** (DOOM-0606)
  The three hell doors are old dark planks under black iron, with ring
  bolts, a knocker and a horned bronze boss. Stone walls are separate
  chiselled blocks with moss in the joints; the green marble is veined.
  The ceilings are black iron panels, pitted rusted plate, cast concrete,
  concrete slabs, brushed steel and a panel of red lamps.

- **Ultra's doors and lifts have new art: worn steel with rust, grime, old blood and lit warning lamps** (DOOM-0606)
  The big blast doors, the service door, the braced door, the placard
  door, the exit door, the door tracks, the key-colour lamp strips, the
  lift side and the dark riveted plate are each built as a model and
  baked to a surface with real depth. They are metal where the original
  was metal, so they catch the light as steel does. Each keeps the
  layout of DOOM's own texture.

- **Ultra's hex floors (FLOOR4_8, FLOOR5_1, FLOOR5_2) are real bevelled tiles that each catch the light differently, with grime in the gaps.** (DOOM-0543)
  Floor tiles look like separate worn slabs that catch the light one by one, as in the reference video.

- **Developer builds only: a bot that plays the game and records demo runs that look like real play.** (DOOM-0529)

- **In Ultra, the blue processor wall (COMPTILE) has real depth, so it holds up from every angle.** (DOOM-0541)
  Its recesses, niches and bars used to be painted-on depth that smeared when seen from the side. They are now built as real geometry, set into the wall. Walls on moving sectors stay flat.

### Changed

- **Bright lamps keep their slats in the ray-traced view** (DOOM-0861)
  The glow round a lamp was strong enough to hide the lamp. With ray tracing on, Bloom now starts at Low. Each view keeps its own Bloom setting, and the menu row changes the one you are looking at. If you had Bloom off, it stays off.

- **Ray tracing is a little faster on many maps** (DOOM-0847)
  The game no longer checks shadows from glowing walls, floors and ceilings that
  the map says cannot be seen from the spot being lit. The picture is the same.

- **Ultra draws a little faster with ray tracing off** (DOOM-0718)
  Solid walls and floors no longer pay for checks that only gratings need.
  At full resolution on E1M1 a frame takes the graphics card about 7 percent
  less time; other maps and Solid gain 1 to 2 percent. Pictures look the
  same.

- **The ray-traced views run a little faster** (DOOM-0279)
  Smoothing the grain out of the picture takes about a tenth less time, and
  the picture looks the same.

- **Solid and Ultra need about a third less memory** (DOOM-0813)
  The game kept two complete spare copies of the level in memory. It now
  keeps only the few details that can change. On E1M1 in Ultra that takes
  the game's own memory from 190 to 123 MB.

- **The ray-traced view prepares the next frame while the graphics card works** (DOOM-0812)
  Monsters, pickups and moving lights are now readied for the next frame
  while the current one is still being drawn. Busy levels gain the most.

- **Ray tracing is a little faster on most maps** (DOOM-0808)
  Doors and lifts are now kept apart from the walls and floors that never
  move. The ray-tracing step is 5 to 9 percent quicker on most maps tested,
  and a frame in which a door moves no longer reworks the whole level.
  One large map, MAP24, is about 4 percent slower in that step.

- **Ultra's HD art no longer stops the game while the drive is read** (DOOM-0810)
  The art file is read quietly in the background when the game starts.
  Switching from Solid to Ultra for the first time took 2 seconds or more
  from a hard drive; it now usually takes about a third of a second.
  Starting a level in Ultra gains too.

- **Solid and Ultra run faster with ray tracing off** (DOOM-0811)
  The graphics card spends about a fifth to a third less time on each
  frame, and the picture is the same.

- **Ray tracing runs a little faster in Solid and Ultra** (DOOM-0090, DOOM-0295)
  The graphics card's ray-tracing step takes about a tenth less time on each
  frame, and torchlight in the fog costs about a third less. The picture looks
  the same.

- **The left shoulder button no longer runs** (DOOM-0803)
  It now opens the weapon wheel (DOOM-0804). The old `joyb_*` settings are
  gone.

- **Glowing pickups and objects cost far less speed in the ray-traced view** (DOOM-0722)
  A light far away no longer adds work to every pixel. On E1M1 the
  ray-tracing step was measured nearly twice as fast.

- **Solid and Ultra draw faster in several places** (DOOM-0768)
  Walls seen from behind are dropped earlier, the torch shadow and the
  ray-traced view's noise clean-up do less work, and pictures look the
  same.

- **Opening doors causes less of a stall, and Solid and Ultra do less work** (DOOM-0769)
  The fog update after a door moves was measured at 0.9 ms instead of
  5.7 ms on MAP24. The game also skips drawing work it did not need.

- **The game logic runs a little faster, most with large crowds** (DOOM-0770)
  A test with a very large crowd used about a tenth less processor time.

- **Classic draws walls faster, and crowded maps spend less time on teleports and lost souls.** (DOOM-0682)
  Wall columns whose texture height is a power of two take a cheaper
  path, and the finished frame is copied to the screen in about 70 µs
  instead of 120. In Classic, drawing the view takes about 10-14% less
  time (E1M1: 741 to 665 ms over a 2,100-frame demo, measured
  2026-12-07). Tagged actions, teleports and pain elementals no longer
  search the whole map or every thing in it: each tag keeps its own list
  of sectors, teleporters keep a list of their destinations, and the game
  keeps a running count of lost souls. The picture and gameplay are
  unchanged; demos play back the same.

- **Ultra's HD art loads with a quarter of the staging memory, and launch and sound loads do less work.** (DOOM-0681)
  The HD art now uploads through two small staging buffers that take
  turns, so reading the next pictures overlaps the copy of the last
  (staging memory at E1M1: 115 to 32 MB). The surface maps made at
  launch are derived on up to four threads (about 66 to 35 ms). Sound
  lumps no longer stay pinned in the game's 6 MB memory zone (up to
  1.2 MB freed), and a sound's first play at a new pitch skips one copy.
  Which sectors can move is worked out in one pass per mover, which
  matters on very large maps. The HD pack baker compresses on its worker
  threads (a re-pack: 12 to 4 s). The picture is unchanged.

- **The rasterised views redo less work each frame, most with specular highlights off.** (DOOM-0680)
  Things are built once a frame instead of twice (Ultra E1M1: 0.4 to
  0.1 ms). The status bar's background art is drawn once a level, not
  every frame (0.08 to 0.045 ms), and the automap's line marking is
  skipped on a frame where the view has not moved. With highlights off,
  the world draws with a shader that has them compiled out (Ultra: about
  0.07 ms less GPU time a frame). The picture is unchanged.

- **Solid's rasterised view does less work each frame on maps with animated lights.** (DOOM-0679)
  An animated wall or floor used to make Solid re-read the whole level
  (about 1.6 ms, every few tics on E1M1). Now it looks only at the
  faces that changed. Moving lights' wall maps and lists are kept
  between frames when nothing moved. The picture is unchanged.

- **The ray-traced view's denoiser is faster, most with specular highlights off.** (DOOM-0678)
  The denoiser's spatial pass skips the highlight channel when highlights
  are off (0.93 to 0.59 ms at render scale 50, 1920x1080 traced) and reads
  its two finest steps from shared memory. The path tracer skips lighting
  work the denoiser threw away. The picture is unchanged.

- **Ultra's 3D pickups and props fade into their flat sprites with distance instead of popping** (DOOM-0631)
  A pickup or prop far from you draws as its original sprite, and near
  you as its 3D model. The change between the two used to happen in one
  frame. Over the last stretch before the swap distance both are now
  drawn, and a fine dot pattern shares the pixels between them, in the
  rasterised and the ray-traced view.

- **Ultra's HD art ships as one packed file, so levels load far faster and the art takes about a fifth of the video memory** (DOOM-0632)
  The pictures are stored in the form the graphics card uses, so
  nothing is unpacked at load. Measured 2026-11-20 on a shared machine,
  E2M2's HD art loaded in 0.14 to 0.29 s once cached, against 4.3 to
  15.7 s from PNGs, and took 156.4 MB of video memory against 814.4 MB.
  Both downloads are now about 425 MB, because this release adds so much
  new art. The PNGs stay in the source tree as the originals, and the game falls back to them when the
  packed file is missing. The downloads carry LZ4's licence notice.

- **Solid and Ultra are darker and moodier: dim rooms are dark until a lamp or your torch lights them** (DOOM-0630)
  A room's light now follows a horror curve in both 3D views. Rooms at
  light 64 or below are black, mid-lit rooms sit a little below
  Classic, and full-bright areas are unchanged. Faint glows such as
  nukage no longer act as full-strength lamps, so rooms keep their own
  colours instead of turning green, and lamps light pools rather than
  whole rooms.

- **Ultra loads only the 3D props a level can show, and allows 1 GB of HD art per level** (DOOM-0626)
  A level loads the models of the things it holds and of what its
  monsters drop, so unused props cost no video memory. The per-level
  limit rose from 768 MB to 1 GB, so the next pickup batch fits the
  fullest levels instead of falling back to flat sprites.

- **Ray tracing is one setting, the same in Solid and Ultra: Off, Effects or Full** (DOOM-0617)
  The Video menu's Ray Tracing row and the `~` key set it. Full is the
  ray-traced view as before. Effects draws like Off until its traced
  shadows and corner shading land. A new Preset row (Low, Medium, High,
  Ultra) sets it together with the render scale. Ultra no longer turns
  ray tracing on by itself: choose Full, or press `~`.

- **Ultra's panelled, metal, concrete, stone-block and wooden walls have real depth instead of faked depth** (DOOM-0610)
  The seams, panels, joints, blocks and planks of STARTAN3, STARG3,
  STARTAN1, STARGR1, BROWN1, BROWN96, BROWNGRN, BROWN144, METAL2,
  NUKEDGE1, GRAY1, GRAY4, GRAY5, GRAY7, GRAYTALL, STONE, STONE2, STONE3,
  GSTONE1, SP_HOT1, WOOD1 and WOOD5 are now built as geometry, as the blue
  processor wall is, so they hold their shape seen from the side. The
  other walls still use the fake.

- **Ultra's new walls sit on their own wall plane, so their bands meet at corners; the goo room is darker; grey concrete and rough stone walls are new.** (DOOM-0606)

- **Ultra loads only the HD surfaces the current level shows** (DOOM-0606)
  Every HD surface used to be loaded on every level, used or not, and
  the memory limit was reached. Measured 2026-11-13 on E1M1: 766 MB
  before, 538 MB after, with the same picture.

- **The pre-push check takes about half as long, and reads its Ubuntu version from the GitHub workflow so the two cannot drift** (DOOM-0567)
  `packaging/ci-local.sh` runs its Linux and Windows jobs at the same time, as
  GitHub does, at background priority. It refreshes its Ubuntu image before
  each run, and `--native` now fails when the engine crashes at exit.
  Measured 2026-11-09: 154 s before, 84 s after.

- **Solid and Ultra spend less processor time per frame in levels with many objects** (DOOM-0569)
  Each frame, the engine looks through every object for ones that give off
  light. It was reading them back from graphics memory, which is slow. It
  now reads a copy in ordinary memory. Measured 2026-11-12 on E1M6, Solid's
  rasterised view at render scale 50: lighting preparation 1.16 ms before,
  0.39 ms after.
  The check for moved doors, lifts and changed textures now runs once per
  game tic and not once per frame. Measured the same day and place: 0.23 ms
  before, 0.06 ms after.

### Fixed

- **The ray-traced view bubbles far less while you move** (DOOM-0565)
  Blotches of grain used to crawl over lit walls and ceilings, worst where a
  turn had just brought them into view. Lit surfaces now hold much steadier.
  Turning costs a little more of each frame than standing still.

- **Fog drifts evenly through wide openings** (DOOM-0555)
  Fog that leaks indoors was measured from the middle of each opening, so beside a wide one it could be far too thin or stop short in steps. It now thins evenly with the distance from the opening.

- **Pressed switches and moving slime keep their HD picture in Ultra** (DOOM-0854)
  Pressing a switch, or two of the slime's three frames, showed the 1993
  picture.

- **The rusty grate has clean, straight holes in Ultra** (DOOM-0855)
  Its holes were cut in stair steps from the 1993 picture.

- **The warning stripes and pole lamp look smooth up close in Ultra** (DOOM-0857)

- **Saving no longer freezes the game** (DOOM-0719)
  On a hard drive each save stopped the game for about a fifth of a second.
  It is now written in the background, and "game saved." shows once the file
  is really on the disk.

- **The ray-tracing self-test no longer passes on a nearly dark view, and says when a failure may only be noise** (DOOM-0419, DOOM-0566)
  It also gives the right answer on DOOM II's first level again.

- **Ribbed metal supports line up from top to bottom in Ultra** (DOOM-0534, DOOM-0487)
  Their ribs stepped sideways partway up and their rivets were scattered.

- **The lamps beside key doors look lit from every side in Ultra** (DOOM-0859)
  Ray traced, they lit the room but looked switched off themselves. So did
  the lamps and window of the exit door.

- **Fog no longer whites out rooms with lava or glowing floors** (DOOM-0321)
  In the ray-traced view the mist over lava could hide the whole room, and
  monsters in it. You can now see through it, and the mist in the hell
  levels is red, up to the skyline.

- **Fleshy ground in the hell levels no longer shines like a floodlight** (DOOM-0850)
  Those levels are darker now, lit by their sky and their real lights.

- **The Linux download runs on older systems** (DOOM-0823)
  It now needs only a system as new as Ubuntu 22.04.

- **Bumps on Ultra's hand-picked art are no longer lit upside down** (DOOM-0833)

- **Shiny surfaces no longer show a broken dot in the ray-traced view** (DOOM-0846)
  It could appear where a light lined up exactly with where you look.

- **Lava, blood and other liquids stay clean in Ultra** (DOOM-0832)
  Dirt and puddles were painted on top of them.

- **The window never opens larger than a small screen** (DOOM-0831)

- **Glowing ceilings and floors light the far parts of a room in the ray-traced view** (DOOM-0836)
  Those parts used to miss some of their light, because the glowing
  surface blocked itself at a slant.

- **A downloaded map or save file can no longer harm your game** (DOOM-0837)
  A demo inside a map could overwrite one of your saves from the title
  screen, and a tampered save could crash the game. Quickload after a
  failed quicksave no longer quits, and a refused save now says so.

- **Very large community maps load and play properly** (DOOM-0838, DOOM-0820)
  Maps past the 1997 limits could be refused, lose solid walls, have
  silent doors, or stop the game at start.

- **Doors, lifts and monsters misbehave less often** (DOOM-0843)
  A crash with arch-viles is gone, a monster no longer respawns inside
  you on Nightmare, and a busy map no longer uses up a switch without
  moving anything. Every scrolling wall now scrolls. Recorded demos keep
  the 1997 rules.

- **A quick click or key tap is never missed** (DOOM-0835)
  A press and release within one frame used to do nothing.

- **A held mouse button no longer answers the Quit prompt** (DOOM-0822)
  Menus now act once for each click. The rabbit ending also fills a wide
  screen, and the frame counter leaves no digits behind in Classic.

- **Net games stay in step when one player records a demo** (DOOM-0834)
  Player 1's recording now sets the rules for everyone. Another player's
  -record is refused with a message.

- **Net games shrug off stray packets, and odd start options work** (DOOM-0839)
  Junk traffic could stall a net game's start. -dup 2 no longer freezes a
  single-player game, and -turbo followed by another option no longer
  makes you crawl.

- **Co-op players respawn only where the current map has a start** (DOOM-0802)

- **A damaged settings file no longer hangs the game or loses your settings** (DOOM-0840)
  Only the bad line is dropped. On Windows, folders with accented letters
  now work, so Ultra finds its art there.

- **Switching looks no longer loses lights** (DOOM-0842)
  Going to Classic and back could drop moving lights. A map's bounced
  light is now always the same, whatever you played before it.

- **A card that cannot run the ray-traced view falls back cleanly** (DOOM-0841)
  Ultra also starts sooner, as it no longer loads its art twice.

- **The Render Scale row shows the size really drawn** (DOOM-0844)

- **The glow in fog keeps up on a slow machine** (DOOM-0845)
  It could stop changing while a crusher or lift moved.

- **Cheats with an F in them can be typed, and F works on the map** (DOOM-0803)
  The flashlight key swallowed every F, so IDKFA and IDFA never worked and
  the automap's follow switch did nothing. With the map open, F now
  switches follow and leaves the flashlight alone.

- **Nintendo controllers are told the right button to press** (DOOM-0803)
  Messages such as the Quit question named B; it is A.

- **Chat in the French DOOM II types the letters you press** (DOOM-0796)
  In a multiplayer game, A and Q, and W and Z, came out swapped.

- **Coming back to life in multiplayer no longer risks a crash** (DOOM-0825)
  At a start point facing west or south, the game looked up the
  teleport flash's place far outside its table. The flash now
  appears in front of the player at every start point.

- **F1 shows the controls in The Ultimate DOOM** (DOOM-0826)
  It opened the credits page instead. The credits still follow it.

- **Things far away are drawn in Classic** (DOOM-0796)
  A monster or item more than 8192 map units ahead was left out,
  which showed on very large maps.

- **Very large -turbo and -timer values work** (DOOM-0796)
  A -turbo above 255 made the player run backwards, and a huge
  -timer never ended the level. The -timer message now gives the
  limit the level will use.

- **A WAD with too many textures, flats or sprites is refused with a message** (DOOM-0796)
  Above 32768 of any one kind, the game used to read outside its
  own tables.

- **On crowded maps, the nearest monsters keep their soft shadows** (DOOM-0557)
  When there were more shadows than the game could draw, a nearby one
  could be left out while distant ones stayed.

- **Dark corners are much less grainy in the ray-traced view** (DOOM-0653)
  The game now spends its light samples mostly on lights that actually
  reach each spot.

- **Fast things moving west or south no longer slip through thin walls** (DOOM-0726)
  A 1997 bug checked very fast moves only going east or north. Demos
  keep the old movement, so they still play back correctly.

- **Classic with Low detail no longer crashes during play** (DOOM-0727)
  A sprite or see-through wall could be drawn past the edge of the
  picture and bring the game down.

- **A wall texture stacked from very many pieces no longer shows only its last one** (DOOM-0729)
  Only unusual custom maps could reach this.

- **The exit switch now plays its own switch sound** (DOOM-0730)
  It clicked like any other switch, a mistake from the 1997 code.

- **DOOM II maps played with DOOM 1 no longer lose everything after a DOOM II monster** (DOOM-0738)
  The monsters, items and player starts listed after the first DOOM
  II-only monster are now loaded.

- **Changing the renderer no longer flashes a wrong ammo count for the fist or chainsaw** (DOOM-0741)
  For one frame the status bar could show a nonsense number.

- **Classic no longer draws stray pixels from bad memory on some sprites and grates** (DOOM-0742)
  A few frames could differ from one run to the next.

- **Building the game after a shader compiler update now rebuilds the shaders** (DOOM-0750)
  A normal build used to keep the shaders made by the old compiler.

- **Outdoor light no longer leaks over sky walls in the ray-traced view** (DOOM-0751)
  Light from one courtyard could shine into the next, which the original
  game never shows.

- **A graphics card that cannot run Solid or Ultra now gets Classic instead** (DOOM-0760)
  Other renderer fixes: the game checks the window size after a resize,
  turns surface detail off if it runs out of memory, and accepts HD pack
  list files with Windows line ends.

- **Effects stay smooth in long sessions, with other small lighting fixes** (DOOM-0761)
  Animated effects no longer lose smoothness the longer the game runs.
  Some small shading faults in both views are corrected.

- **Very busy scenes no longer make Classic quit, plus Low detail fixes** (DOOM-0762)
  Too many floor and ceiling areas now leaves some undrawn instead of
  closing the game. Low detail floors draw at the right width, and very
  crowded views still mark seen walls on the automap.

- **Many gameplay bugs are fixed, several of them from the 1997 game** (DOOM-0763)
  For example, pain elementals no longer spit lost souls through walls,
  crushed corpses are raised at full size, and running out of switch
  timers no longer quits the game. Demos keep the old behaviour where a
  fix would upset them.

- **Start-up, network game and recording problems are fixed** (DOOM-0764)
  Episode 4 network games start on episode 4, waiting for a network game
  can be quit, and switching games on Windows keeps paths with spaces.

- **A failed save now says so, and flickering fire lights survive loading** (DOOM-0765)
  Also: a missing sound no longer stops the game, the Widescreen choice
  is kept on a 4:3 display, and fast mouse movement is no longer lost.

- **Menu, automap and deathmatch score screen problems are fixed** (DOOM-0766)
  The automap stops panning when you let go of the key, odd values in
  the settings file are brought into range, and a score over 99 frags no
  longer stalls the tally.

- **Two startup and error messages tell the truth** (DOOM-0778)
  The log no longer says the sound module is ready when no sound
  device could be opened, and an out-of-memory error names the size
  that was really asked for.

- **Loading a game with -fast no longer freezes it** (DOOM-0756)
  With -fast, every load sped the Demons up again, until their walk
  took no time at all and the game locked up. Nightmare saves now load
  with fast monsters, and a game after a fast demo is back to normal speed.

- **Network games run on Windows** (DOOM-0756)
  On Windows a network game quit with an error the first time no
  packet was waiting. A too-large packet from any computer, or a player
  not yet listening, no longer ends the game either.

- **The armour bonus's green eyes light the floor around it** (DOOM-0323, DOOM-0114)
  In Solid's ray-traced and rasterised views, each armour bonus now
  casts a small green pool while its eyes pulse bright, and none while
  they are dim. Its glow was too faint to count as a light. Ultra's
  model already did this.

- **Slime and lava shimmer and glow in Solid's ray-traced view** (DOOM-0661)
  Nukage and lava pools in Solid's ray-traced view now ripple, shine and
  glow evenly, as they already did in Ultra. Before, they showed as dark,
  patchy green.

- **Build, release and art tools stop failing quietly** (DOOM-0677)
  The tool that builds Ultra's generated material maps now reports how many it
  made and fails if it skipped any, where before a wrong game file skipped them
  all and still said it had worked. It also refuses broken or oversized texture
  data instead of reading the wrong art or running for hours, and its glow maps
  now follow the same rule the game uses to decide what is a light. The release
  script refuses to publish when it cannot reach GitHub, rather than treating an
  error as "no release yet", and works with every kind of GitHub address. The
  screenshot-compare tools accept relative folders and report a bad region
  instead of printing nan.

- **Safer cheat codes, multiplayer chat and level-end map** (DOOM-0676)
  Reading a cheat code's typed number now stays inside its buffer. A chat
  byte from another player can no longer be mistaken for who the message is
  for. The level-end map no longer reads past its one "splat" picture when the
  picture does not fit.

- **Menus, the map screen and the level-end screen behave on widescreen and in odd cases** (DOOM-0676)
  On a widescreen display, the skull cursor on the Game Select screen and the
  fallback skull in the crisp menus sit beside their rows again, and the
  numbered marks you place on the automap draw where you placed them (marks on
  the right side of the map were not drawn at all). The quit prompt no longer
  shows two messages run together, or "THIS IS NO MESSAGE! Page intentionally
  left blank". A letter key in the Video menu no longer jumps to a row that is
  hidden. Starting a new game during the level-end screen no longer leaves that
  screen's pictures stuck in memory.

- **Saved games keep stopped lifts, and say clearly when they cannot load** (DOOM-0675)
  A lift stopped part-way by a switch was left out of saved games; it is
  now saved. A save file too short to hold its header now shows "load
  failed" instead of closing the game. Saves made by earlier builds of
  DOOM_Ants no longer load and show that message, because the check that
  tells builds apart now measures the right parts of the save.

- **Sound and music problems no longer close the game** (DOOM-0675)
  If the computer's sound system cannot start, the game now runs silent
  instead of quitting. A mod that lacks a level's music, or a level past
  MAP32, plays on without music instead of stopping with an error. Music
  that cannot play is no longer retried and logged on every level change.

- **Smaller fixes to settings, screenshots and mod files** (DOOM-0675)
  A text setting in the config file missing its closing quote keeps its
  last letter. A screenshot that cannot be written now says "screen shot
  failed". Adding a non-WAD file with -file ~name no longer crashes the
  next level load; it is added as an ordinary file. The quit sound is no
  longer cut short on systems that refuse a pause of a second or more.
  Saving a game creates its temporary file safely.

- **The demos that come with the game play from the command line** (DOOM-0503, DOOM-0674)
  `-playdemo demo1` and `-timedemo demo1` refused the demos in doom.wad and
  doom2.wad, because they were recorded by DOOM 1.9. They now play, so the
  timing benchmark works without a home-made demo. The title screen still
  skips them, because this fork's gameplay fixes can send an old recording
  off course.

- **Start-up and multiplayer options are checked** (DOOM-0674)
  A response file (`@file`) no longer cuts a path in two at `~ { | }` or at
  an accented letter. `-bootsmoke 0`, a `-port` outside 1 to 65535, an
  unreadable `-net` address and a negative `-frameledger-frames` now stop
  with a message instead of doing something else. `-dup 10` now means 9,
  the most it allows, not 1. Switching games from the menu in a
  multiplayer game now tells the other players it left, and the new game can
  use the network port.

- **Typing a save name or a chat line no longer toggles debug features** (DOOM-0673)
  The keys ~ \\ [ ] ' ; / and F switched ray tracing, the profiler, fog,
  the flashlight and other test options even while you typed a save name
  or a chat message. They now type normally there.

- **Walls from very large mod WADs draw correctly** (DOOM-0673)
  In the Classic view, a wall made from a patch past the 32,767th
  entry in the loaded files read and wrote the wrong memory, so it
  could draw garbage or crash. It now draws from its patch.

- **Mistakes in id Software's original 1997 game code are fixed** (DOOM-0672)
  An Arch-vile's flame no longer starts at the wrong spot. A monster's
  sight check no longer misjudges a spot lying exactly on an east-west
  line the map is divided along. A pain elemental stops at
  20 lost souls, not 21. The Icon of Sin's death explosions start at the
  right height. A light switch that brightens several areas gives each
  its own level, where the first area's level used to spread to all of
  them. **Old demo recordings may stop playing back correctly:** the
  fixes change how the game plays wherever the original went wrong.

- **A shot through a very crowded area no longer passes through a monster it should hit** (DOOM-0522)
  The list of things a shot can hit had a fixed size and dropped
  monsters once it filled. It now grows. Old demo recordings of
  crowded fights may stop playing back correctly.

- **Smaller gameplay fixes** (DOOM-0672)
  A switch's click is heard from the switch itself. The Ultimate DOOM's
  episode 2 switches now animate. A ceiling switch that cannot start
  its ceiling no longer flips with nothing happening. A door that
  closes after 30 seconds reopens to its full height. Starting with
  `-timer` and no number no longer reads past the command line. A
  specially made map with a very long chain of areas can no longer
  crash the game when a monster hears a shot. A map line marked
  two-sided with nothing behind it is treated as a plain wall when the
  map or a save loads. In developer builds, the test bot handles maps
  with more than 32767 lines.

- **A Spectre no longer makes a lamp's glow appear in the wrong place in Solid's and Ultra's rasterised view** (DOOM-0550)
  The glow is now worked out from the same bent, darkened picture the
  screen shows through a Spectre. The sky behind a Spectre also stays
  un-inverted under invulnerability, and the Spectre's shimmer no
  longer flickers at lower render scales.

- **The sky's fog in the ray-traced view matches the walls in front of it whichever way the player faces** (DOOM-0671)
  The sky haze ignored the sun's direction, so the seam between the
  sky and the walls showed brighter or darker as the player turned.
  The sky now hazes brighter towards the sun, like the walls.

- **Shadows stay correct at the far corners of very large maps in the ray-traced view** (DOOM-0663)
  The small offset a shadow ray starts from could round away far from
  the map's centre, so a surface could shadow itself. The ray tracer's
  random numbers also never reach 1.0 now, and its per-pixel noise no
  longer repeats between frames.

- **Ultra's HD surface relief no longer slides by a whole tile at grazing views** (DOOM-0671)
  Looking along a wall with HD relief art, the pattern could slide
  across the wall. It now shifts at most a little, as Solid's surface
  detail already does. Walls with real depth keep their full slant.

- **Smaller fixes to Solid's and Ultra's 3D views** (DOOM-0671)
  A model fading into its sprite no longer risks speckled texture
  edges in the rasterised view. The ray-traced view's fog no longer
  reads a stray pixel at the right and bottom edges at lower render
  scales. Its sky-only look no longer shows HD art's glow. The
  denoiser keeps its estimate steady where a pixel had no new sample.

- **The gun no longer vanishes in a very crowded room in Solid's and Ultra's rasterised view** (DOOM-0573)
  The monsters and items used to fill the sprite buffer first and leave
  the weapon no room. The weapon's room is now kept for it.

- **A step wall that appears when a floor or ceiling moves shows its texture at the right height** (DOOM-0670)
  In Solid and Ultra, a step that was hidden when the level loaded
  had its texture shifted by the height difference once a lift or the
  E1M8 star moved and it came into view. It now lines up as in Classic.

- **Ultra's deep walls above doors move with the door** (DOOM-0544)
  Doors opened by hand on a tagged line, the doors that close by
  themselves after 30 seconds or open after 5 minutes, and sectors a
  tag-0 switch moves were built as fixed walls with real depth, left
  hanging when the door opened. They are now drawn flat and follow it.

- **Ultra's deep walls no longer poke through into the next room** (DOOM-0545)
  A wall thinner than its art is deep is now drawn flat. Measured
  2026-11-29: E1M1 and MAP29 each had two such walls.

- **Resizing the window rebuilds the 3D picture at the new size** (DOOM-0670)
  The 3D view used to wait for the graphics driver to report the
  resize, which not every window system does. It now rebuilds on the
  window's own resize event.

- **The ray tracer no longer drops lights in very busy spots** (DOOM-0670)
  A cell with more lights than its raster list holds read the cut list
  when picking which lights to sample, and lost the ones past the cut.

- **The profiler's first reading after `\` or a ray-tracing switch is of that view alone** (DOOM-0505)
  It used to mix in old or rasterised-view frames.

- **A graphics card missing a feature the 3D views need is no longer offered Solid or Ultra, only to stop the game when you pick one** (DOOM-0669)
  The menu's start-up check now asks the same questions as the 3D
  renderer does when it starts. Ray Tracing is offered only on a card
  where it will really turn on.

- **A hand-edited HD table whose last line is exactly the longest a line may be is read, not refused** (DOOM-0524)
  An over-long line in materials.csv or models.csv is now skipped once.
  Before, its leftover end came back as a broken row of its own.

- **An HD art folder path too long to use now says so, instead of reporting that materials.csv is missing** (DOOM-0669)

- **The HD packer reads hdpack_overrides.csv saved with Windows line ends, and names any row it does not understand** (DOOM-0669)
  Before, every row of such a file was silently ignored, so a picture
  meant to be stored uncompressed was still compressed.

- **Two games running at once no longer save their F12 screenshots over each other** (DOOM-0669)

- **The HD load's video-memory total counts each picture's real bytes** (DOOM-0669)

- **In the ray-traced view, the sky seen through a Spectre gets the same fog as the walls seen through it** (DOOM-0574)

- **HD art spanning several tiles no longer risks a seam where one wall is split in two** (DOOM-0553)

- **A wall of dim screens no longer darkens a bright lamp beside it** (DOOM-0649)
  In the rasterised view each spot of floor took light from only its
  16 nearest light pieces, so many dim ones could push a bright one
  out. Now every light that reaches a spot lights it, and each light
  fades smoothly to nothing at the edge of its reach. The straight
  light/dark line this drew across E1M1's courtyard floor is gone;
  walls far from any light are a little darker than before.

- **Floor lamps, torches and candles throw a pool of light in the rasterised view** (DOOM-0645)
  A lamp used to brighten its whole room evenly, so nothing showed
  the light was the lamp's. The floor and walls close to it are now
  clearly brighter, in the lamp's own colour, in Solid and Ultra.
  Ultra's floor lamp is steel grey like the 1993 game's, where it
  was black.

- **Floor and ceiling pictures face the same way in Solid and Ultra as in Classic** (DOOM-0634)
  The 3D views drew every floor and ceiling picture mirrored north to
  south, so skulls, arrows and consoles pointed the wrong way. They
  now match the original game, HD art included.

- **Outdoor steps and their switches sit at the right height in Solid and Ultra** (DOOM-0635)
  On a step between two open-sky areas of different heights, the wall
  picture was drawn too low or too high. A switch on such a step, as
  in E3M6, could end up down at the floor. It now sits where the
  original game draws it.

- **Flickering, strobing and glowing lights work in Solid and Ultra, and so do light switches** (DOOM-0629)
  Walls and floors kept the brightness they had when the level loaded,
  so only monsters and items flickered. They now follow their room's
  light every tic, in the rasterised and ray-traced views.

- **Walls with real depth no longer slow Ultra's rasterised view** (DOOM-0611)
  The level's triangles were kept in the computer's main memory, so the
  graphics card fetched every one across the bus each frame. They now
  live in the card's own memory where it offers that. Measured
  2026-11-13 on an RX 6600: E1M1 with STARTAN3's real depth draws its
  scene in 0.9 ms instead of 3.6 ms at half scale.

- **Walls with real depth no longer cost processor time every tic** (DOOM-0612)
  The check for changed textures visited every corner of every face, and
  a wall with real depth has many. A wall that cannot move now has its
  texture checked once for the whole wall. Measured 2026-11-14 on E1M3,
  Ultra, rasterised view at half scale: 0.75 to 1.74 ms a frame before,
  0.03 ms after.

- **A timed demo or boot check can no longer be taken over by a gamepad** (DOOM-0613)
  The game reads a plugged-in gamepad even when its window is hidden, so
  a button pressed for something else opened the menu during a
  `-timedemo` run and could start a new game that never finished.
  `-timedemo` and `-bootsmoke` now ignore the keyboard, mouse and pad,
  as `-shotverify` already did.

- **Ultra's ray-traced view no longer leaves bits of wall hanging in the sky beside a window** (DOOM-0609)
  After a turn, patches of the wall stayed over the sky inside each
  window. The step that sharpens the half-size picture treated sky as
  something that had not moved, and kept what was at that spot before.
  Sky is now read fresh each frame.

- **The blue circuit wall in E1M1's computer room can no longer be seen through in Ultra.** (DOOM-0607)
  Where the map cut that wall in two exactly on a step in its carved
  surface, the small face at the step was never built, and the room
  behind showed through the gap.

- **Shiny floors, walls and ceilings far away no longer sparkle from frame to frame in the ray-traced view.** (DOOM-0597)
  Each pixel now works out its own shine. One result used to be shared
  by a block of four, which made distant highlights shimmer while
  standing still.

- **A wall beside a shiny surface no longer pulses in blocky steps in the ray-traced view.** (DOOM-0597)
  The shine from one material leaked onto its neighbour, by an amount
  that changed from frame to frame. It now stays on its own material.

- **Floors keep their tile detail where a light shines on them in the ray-traced view.** (DOOM-0603)
  The shine used to smear the pattern into a pale haze, far away and up
  close. The smoothing step now stops at the bumps in the surface.

- **Patterned Ultra floors line up from tile to tile.** (DOOM-0604)
  Hex, diamond and square floor tiles no longer break their pattern
  at every 64-unit cell. The anti-repeat shuffle now skips them.

- **The FPS counter no longer reads 60/58 on a steady 60 frames a second** (DOOM-0507)
  It timed frames in whole milliseconds and rounded down, so a perfectly
  steady 60 showed a low of 58. It now times in microseconds and rounds
  to nearest. After a pause such as a level load, the next average also
  no longer counts one frame too many.

- **The -frameledger recorder no longer causes the hitches it records** (DOOM-0568)
  It used to save rows up into one multi-megabyte write, which landed
  inside a recorded frame, and it hashed every WAD between two frames of
  live play. It now writes each frame's rows as the next frame begins,
  and hashes the WADs during load.

- **Solid's pickups cast a visible pool of light on the floor, as Ultra's do** (DOOM-0551)

- **Fog now fills the air under a roof opening instead of stopping in a straight wall at its edge.** (DOOM-0536)

- **Fake relief on walls without HD art now shades the right way round and is half as deep, so busy art swims less in the rasterised views.** (DOOM-0535)

- **The gamma setting now works in Solid and Ultra as well as Classic.** (DOOM-0491)

- **The sky's far mountains no longer widen and squash as they cross the screen when you turn.** (DOOM-0164)

- **The Spectre is a see-through shimmer that bends what is behind it in Solid and Ultra, not a solid Pinky.** (DOOM-0508)

- **Bloom works again in the ray-traced view** (DOOM-0666)
  Since bright light panels were changed to show their own texture
  (DOOM-0511), no light surface was bright enough to bloom, so the
  setting did nothing there. Light panels glow again; plain walls still
  do not.

- **Bloom no longer glows over your weapon in the rasterised view** (DOOM-0666)
  A lamp's halo behind the gun used to spread across it. It now stops
  at the gun's outline.

- **The "secret revealed" message is bright yellow, as promised, not brown** (DOOM-0666)

- **The FPS counter's Top-Right setting uses the real screen corner on a widescreen display** (DOOM-0666)
  It used to sit well in from the right edge, at the edge of the
  4:3 area. The setting is Video > FPS Counter.

- **Holding the pad's A button after choosing Quit Game no longer quits without asking** (DOOM-0666)
  A held A used to repeat and answer the prompt's "yes". The pad's
  select and back buttons now act once per press.

- **Ultra's walls with real depth have it on the first level, wherever the game is started from** (DOOM-0666)

- **The automap no longer sends a stray key press to the cheat-code reader when it closes** (DOOM-0666)
  A slip in the 1997 code.

- **TEKWALL1, the computer wall 0.8.0 left out of the download, now has its HD art in the Windows zip and the AppImage** (DOOM-0537)

### Security

- **More damaged or hostile files are refused instead of crashing the game** (DOOM-0755)
  Holes in the handling of maps, saves, HD art packs and netgame packets
  are closed. Screenshots are now only ever written to new files.

- **A specially made HD art pack or picture can no longer make the game use far more memory than its art needs** (DOOM-0669)

- **Another player in a network game can no longer end the game for everyone** (DOOM-0707)
  A packet carrying the old network driver's kill flag is now ignored.
- **A specially made map, demo, save or netgame packet can no longer crash the game or make it read memory it should not** (DOOM-0665)
  Fifteen holes found by the 2026-11-28 full review are closed, in
  map loading, flats, sprites, demos, saved games, doors, lifts, the
  HUD's level name and netgames. Things a player may notice:
  - A flat in a PWAD too short to be one is drawn blank, and named
    once at start-up.
  - A PWAD that replaces a sprite without sprite markers keeps the
    original sprite.
  - In a netgame, each computer may speak only for its own player.
  - After loading a save, a boss cube in flight vanishes when it
    lands, and a BFG ball still in the air explodes without its
    spray.
  - A door that stays open ignores a second use while it is still
    opening, and any door ignores use while a lift or crusher moves
    its sector. The original game started a second mover there.

  The last change, and one to the "lower floor and change texture"
  lines, alter how the 1993 game plays, so a demo recorded in the
  original game that relies on either may stop matching.
- **On Windows, a specially made WAD can no longer slip a bad lump directory past the start-up check** (DOOM-0668)
  The check added two numbers from the file, and on Windows the sum
  could wrap round and pass.

## [0.8.0] - 2026-10-30

### Added

- **The downloads now include Ultra's HD art** (DOOM-0498)
  Ultra used to fall back to the original art in a downloaded copy. Both the Windows zip and the Linux AppImage now carry the art and its licence list, which makes each about 50 MB larger. One material, TEKWALL1, is generated from the player's own WAD, so it may not be shipped and shows the original art in a download.

- **Ultra's HD art now shows in its rasterised view too** (DOOM-0182)
  Switching ray tracing off in Ultra used to drop the walls and floors back to the original art. It now keeps the HD art, with its de-tiling, its filth and a cheap version of its depth. Classic and Solid draw exactly what they drew before.

- **`-frameledger FILE` records every frame's timings in the shared frameledger format** (DOOM-0502)
  Each frame's wall time, CPU work, waits and GPU passes go into a run file that frameledger's `check`, `report` and `floor` read, so the road to 60 FPS can be measured frame by frame in every tier.

- **Solid tier surface detail: DOOM's own textures get bumps and depth derived from their pixels** (DOOM-0273)
  Video menu row "Surface Detail" (on by default). Lights, liquids, the sky and see-through textures stay flat.

- **An About notice: no piracy, no DOOM data included, and the trademark credit** (DOOM-0493)
  The main menu has a new **About** row, just above Quit. It says DOOM Ants ships no DOOM game data, that you need Freedoom or your own copy of DOOM, and that DOOM Ants is not made or endorsed by id Software, ZeniMax or Bethesda. The README and the Windows download's README.txt say the same.

- **Developer screenshots say where they were taken** (DOOM-0501)
  In a developer build, each `dev-shots/shot-NNNN.png` now gets a `shot-NNNN.txt` beside it. It names the map, skill, position, facing, renderer and every setting. Its `repeat:` line holds the `-warp` and `-warpto` arguments that stand the player there again. Classic's F12 still saves DOOM's own `.pcx`, with no note.

### Fixed

- **Ultra's filth stains no longer hide the art they land on** (DOOM-0528)
  Stains used to replace most of a wall's colour, which made flat orange patches on walls and bright green patches on floors. They are now half as opaque and green goo is rarer, so the art shows through. A faint tint remains where a stain lands. The user chose this look over the earlier goo puddles on 2026-10-30.

- **The Brightness slider now brightens when moved right** (DOOM-0532)
  It ran backwards in the ray-traced view. The default picture is unchanged, but a saved value other than the default now looks different.

- **Metal door frames in Ultra's ray-traced view are grey, not dark red** (DOOM-0533)
  The HD art for that metal had the wrong colour.

- **Surface detail no longer makes floors, walls and ceiling lights slide or tear as you walk** (DOOM-0527)

- **A whole-codebase review: crashes from bad files fixed, Classic stops using a full CPU core**
  A review of the engine, the Vulkan renderer and the shaders fixed many problems. Most were crashes a broken or hostile WAD, savegame, demo, config file or command line could cause:
  - a short COLORMAP lump, a bad `-net` player number, a demo or savegame missing its own player, a homing missile caught in a save, and a two-sided line with no back side;
  - a boss shooter with no targets, `idmus00`, a long `-file` list, and negative ray-tracing settings in `~/.doomrc`.
  `idclev` now works in DOOM II and is ignored in network games, where it used to desync players. A shot or use through a very dense area no longer does nothing at all. On 64-bit, the memory allocator now returns properly aligned blocks. Classic, network games and demos no longer hold one CPU core at 100% while waiting for the next tic. In the renderer, missing GPU memory barriers were added. The upscaler's history is now read from the right place, which should make Ultra and Solid's ray-traced view sharper below 100% render scale. That last change still needs a check on real hardware.

- **Glowing walls keep their colour with ray tracing on** (DOOM-0511)
  With ray tracing on, in Solid and Ultra, a bright light wall used to wash out to near white with only a coloured rim. E2M1's red cross was the worst case. Light walls now show their own picture, in their own colour, however bright they are. The red cross also lights the room around it more softly than it glows, so the room stays dark and red rather than evenly lit.

- **Invulnerability and the light-amp visor work in Solid and Ultra** (DOOM-0455)
  Picking up either one used to change nothing on screen outside Classic. Now, in Solid and Ultra, with ray tracing on or off, invulnerability turns the world and your weapon into a grey negative, as in the original game, and the sky stays as it is. The visor works like a lamp at your eyes: a dark room shows its walls and floor, the far end stays dim, and a room that is already lit changes little. Both blink as they run out, as in Classic.

- **No more holes in E1M8's walls after the Barons die** (DOOM-0500)
  When the two Barons die, the walls around them sink into the floor. Solid then showed a red band and open sky where the step down should be. Solid used to build each step wall only where it existed when the level loaded. It now builds it on both sides and sizes it as floors and ceilings move. A floor or ceiling moving past its neighbour's height elsewhere is fixed the same way.

- **Solid's flashlight no longer casts shadows from nowhere** (DOOM-0499)
  The flashlight used to shine from a point well out to the player's right, past the edge of the body. A wall beside you could then block part of the beam, so a far wall went dark in a hard straight line with nothing visible in the way. The light now comes from a right chest pocket, inside the body, and still casts shadows you can see.

- **Lamps in Solid no longer light rooms that cannot see them** (DOOM-0497)
  A light panel or glowing floor lit every nearby room by distance alone, even through a solid wall. At the start of E1M9, the green nukage glow showed through the corridor walls. Solid now asks DOOM's own visibility table whether a room can see a lamp before lighting it, as it already did for torches, standing lamps and pickups.

- **Walls with a pinhole in their art draw correctly in Classic** (DOOM-0496)
  A few wall pictures have a one-pixel see-through hole. Classic used to read straight through it, so that strip of the picture showed a few junk pixels and the rest of the strip slid down. It now draws the strip in place, with the hole black. In the stock games this touches one strip each of four pictures, one of them the Doom II city sky. A broken custom WAD can no longer make Classic read past the end of a picture's data this way.

- **Switching from Solid to Ultra is quicker, and safer in a network game** (DOOM-0456)
  Picking Ultra while in Solid used to shut the whole graphics system down and start it again. It now keeps it running and only loads the HD art. A renderer change now waits for the current frame to finish, so it can no longer pull the graphics system out from under a frame. Solid and Ultra now check for network messages during each frame, as Classic always has.

- **Very large custom levels can be saved** (DOOM-0421)
  A save used to have a fixed amount of room. On a huge custom level with thousands of monsters, saving stopped with a "savegame buffer is short" message. The room now grows as needed, so any level saves and loads. Saves from earlier builds still load.

- **Ultra says when its HD art is missing** (DOOM-0283)
  Without the HD art, Ultra draws the original art, so it looks like Solid. Nothing used to say so. The Renderer row now reads **Ultra (no HD art)**. Each level started in Ultra also shows "Ultra: HD art not found" at the top of the screen. The downloads do not include the HD art yet, so a downloaded copy shows both.

- **The frame around a shrunk view is drawn at the right size** (DOOM-0492)
  When you shrink the game view, the stone or rock pattern around it repeated twice as often as it should, so it looked too small next to the status bar. It is now drawn at its proper size, as in the original game.

- **Automated test runs no longer change which game opens next** (DOOM-0483)
  DOOM Ants opens the game you last played. A test or benchmark run of the engine used to count as "last played", so after one, the next plain launch could open the wrong game. Test runs now leave that choice alone. Choosing a game with `-iwad` still counts.

- **Pickups no longer tint the walls around them in Solid** (DOOM-0482)
  A glowing pickup such as the Soulsphere lit nearby walls as strongly as a ceiling lamp, so E1M2's brown buildings turned pink and purple. A pickup now lights only what is close around it. Lamps, torches and light panels are unchanged. Ultra's raster view had the same fault and is fixed too.

- **Classic no longer reads past the end of short wall textures** (DOOM-0481)
  A wall texture shorter than 128 rows now repeats at its own height, as it already did in Solid and Ultra. Before, the classic drawer filled the missing rows from whatever lay next in memory. On the stock maps' start views this changes a few stray pixels at most.

- **WADs named in capitals load as the right game** (DOOM-0495)
  `DOOM2.WAD` given with `-iwad` loaded as DOOM 1, and on Linux a `DOOM2.WAD` next to the program was not found at all. Both now work, for every supported WAD name in lower or upper case.

- **Final DOOM shows its own level names and story** (DOOM-0463)
  Plutonia (`plutonia.wad`) and TNT (`tnt.wad`) showed DOOM 2's level names on the automap and DOOM 2's story between chapters. Each now shows its own, and the start-up title names the right game.

- **Freedoom plays in full and is found next to the program** (DOOM-0494)
  Freedoom Phase 1 (`freedoom1.wad`) used to start as the one-episode shareware demo and refuse add-on WADs. It now plays all four episodes. A `freedoom1.wad` or `freedoom2.wad` next to the program is now found without `-iwad`, and the game-select menu offers it. When id's own WADs are also there, they win.

- **Solid and Ultra now show the damage flash, pickup flash, radiation-suit tint and the screen melt** (DOOM-0379)
  The screen turns red when you are hurt, flashes gold on a pickup and
  goes green in a radiation suit, in the same colours and timing as
  Classic. Between levels the whole picture now melts away as in
  Classic; before, the 3D view stayed still while only the status bar
  melted over it.
- **Dirty lamps in the ray-traced view glow evenly again** (DOOM-0389)
  With dirt on, a wall lamp under a dark patch or a dirt stain lost its
  glow in grey blotches. The dirt still darkens the surface, but no
  longer switches off its light.
- **The release tool cannot rebuild an old version from newer code** (DOOM-0392)
  Rebuilding a released version now requires checking out that
  version's tag first, and `--rebuild` really starts clean. A build
  script no longer leaves a stamp naming the wrong commit beside a new
  download, and the Windows test no longer reports a pass when the game
  was never started.
- **A WAD listed after a reloadable one is read from its own file** (DOOM-0428)
  With the developer reload option (`-file ~a.wad b.wad`), the game read
  b.wad's graphics and sounds out of a.wad, and could stop at startup.
- **Add-on WADs no longer freeze the game at startup** (DOOM-0433)
  Loading a mod with `-file` showed id's "this game has been modified"
  notice and then waited for Enter in a terminal. Launched from an icon
  there was no terminal, so the game never started. It now shows the
  notice and carries on.
- **The story screen's background pattern is the right size** (DOOM-0457)
  The text screen between episodes drew its background pattern at half
  size, so it repeated twice as often as it should. It now matches the
  lettering drawn over it.
- **On a very crowded map, the nearest monsters are the ones drawn**
  (DOOM-0459) The 3D views have room for a fixed number of things. Past
  that, they left things out in map order, so a monster right in front of
  you could vanish while one far away was drawn. Now the farthest are the
  ones left out.

## [0.7.4] - 2026-10-08

### Changed

- **Classic's menus now look like Solid's and Ultra's** (DOOM-0211)
  Under Classic, the menus that Solid and Ultra draw with sharp text
  now use the same sharp text over a dimmed scene. The game picture
  itself is unchanged. If that font cannot load, Classic falls back to
  the original 1993 red menu.

### Removed

- **Classic's Video menu keeps only the settings Classic uses** (DOOM-0211)
  Under Classic, Video now lists Renderer, Widescreen, Fill Screen,
  FPS Counter and Back. Upscaler, Render Scale, Debug Views,
  Brightness and the Render Effects submenu are gone from it, because
  Classic ignores them. They are still in the Video menu under Solid
  and Ultra, and saved settings are kept.

### Fixed

- **Outdoor floors in Ultra no longer show a regular repeating grid.** (DOOM-0271)
  The anti-repetition patches were exactly one floor tile wide, so their
  seams lined up with the tile's own repeat. They are now 48 units wide.

- **The 3D views switch on a graphics-card feature their shaders need on cards without ray tracing** (DOOM-0486)
  On cards without ray tracing, the Solid view's shaders relied on a
  feature the game never enabled. It happened to work, but broke the
  Vulkan rules and could fail on another driver. The Vulkan validation
  layer now reports nothing on such a card.

- **Ultra's noise filter no longer blurs across real edges** (DOOM-0387)
  The ray-traced view's denoiser overestimated how noisy each pixel
  was, so its edge detection stayed switched off and it smoothed
  across real detail. It now follows the published method. The change
  is small in a still view and shows most while moving.

- **A sound-channel setting above 8 is honoured instead of silently dropping sounds** (DOOM-0385)
  The audio mixer always had 8 channels, so with snd_channels set
  higher the ninth sound at once was dropped, ignoring the game's own
  rule for which sound to cut. The mixer now has as many channels as
  the setting asks for. The default of 3 is unaffected.

- **Switching render tier no longer leaks the sky backdrop's graphics memory** (DOOM-0177)
  Leaving Solid or Ultra freed every graphics buffer except the
  level's sky backdrop mesh, so each switch left one buffer and its
  memory behind. The Vulkan validation layer now reports nothing on a
  tier switch.

- **Solid and Ultra no longer cut off a building standing past a low outdoor wall** (DOOM-0322)
  Where a lower outdoor area meets a taller one, the 3D views now show
  the taller area's walls above the lower ceiling, as Classic does (E3M1's
  opening courtyard). Every sky lid sits at the level's highest sky
  ceiling, and outdoor edges are sealed with sky so nothing floats.

- **In Solid and Ultra, the camera no longer rises through a low ceiling while you are in mid-air** (DOOM-0364)
  Classic keeps the original 1993 behaviour, as promised.

- **In Solid and Ultra, a wall step the map left blank is now solid instead of a hole you can see through** (DOOM-0142)
  It shows the floor or ceiling material of the area beside it, the way
  other true-3D DOOM ports do. Classic still shows these steps black, as
  the original does. 33 of the stock maps have at least one.

- **In Solid, the weapon no longer casts a contact shadow onto the scene behind it, and sprites no longer glow from plain room light** (DOOM-0378)
  The weapon in your hands was being treated as a wall an inch from your
  eye, which darkened the pixels around it, and ordinary monsters and the
  weapon could pick up the glow meant for real light sources in a fully
  lit room.

- **The ray-traced view no longer counts one wall light twice when a glowing object is in sight** (DOOM-0377)
  With a lamp, torch or barrel on screen, one glowing wall or floor patch
  was given extra brightness by a sum that could grow without limit. At
  the two spots measured the visible change is small.

- **Ultra keeps running on the original textures when the graphics card has no room for the HD set** (DOOM-0257)
  Before, a card that could not fit the HD textures ended the game at
  level load. Now the level loads with the original art and the log says
  why.

- **The game you last played is reopened wherever DOOM_Ants is started from** (DOOM-0280)
  The remembered game was saved as a location relative to the folder the
  game happened to be started in, so starting it from somewhere else
  could not find it and opened the other game instead.

- **A sound that has finished can no longer steer or cut off a different sound** (DOOM-0233)
  The game kept a number for each sound that the audio system reused the
  moment the sound ended, so a moving monster could re-aim, or a stopped
  door could silence, whatever sound had taken that number since.

- **On a widescreen display, Classic's floors and ceilings now darken with distance at the same rate as its walls** (DOOM-0227)
  At 4:3 nothing changes: the picture is identical, pixel for pixel.

- **On a computer with two graphics cards, the 3D views now open the one that can actually run them** (DOOM-0225)
  The game used to take the first card that could draw to the window and
  quit if that card lacked a feature the 3D views need, even when the
  other card had it.

- **A startup options file with no final line break no longer writes one byte past its memory** (DOOM-0232)
  Shown with a memory checker before and after. This is the `@file`
  way of passing options, which few players use.

- **A fog setting typed into the config file by hand is kept inside its 0 to 3 range** (DOOM-0338)
  The menu could never produce a bad value; a hand-edited file could,
  and the ray-traced view used it without checking.

- **Shrinking an extremely large texture image can no longer overflow its colour sums** (DOOM-0229)
  Only an image far larger than any real texture could reach it.

- **Minimising the window no longer exits the game in the 3D renderers.** (DOOM-0390)
  The renderer now waits while the window has no area and picks up
  again when it returns. Found by code review and not yet exercised on
  Windows, where a minimised window is the case that has no area.

- **Loading a map with nothing to draw no longer leaves the renderer reading the previous level's freed data.** (DOOM-0390)
  Also fixed: stale light data carried into a new level with no lit
  surfaces, and the weapon drawn in the ray-traced view with part of
  its shader input never written.

### Security

- **A map that stacks see-through things along one line of sight can no longer stall the ray-traced view** (DOOM-0479)
  Each ray now tests at most 256 see-through surfaces (sprites, grates)
  before it gives up and keeps the nearest solid thing it found. The stock
  maps never come near that: none met more than 16 at any map's start. A
  test map with 4000 trees on one spot went from 8 frames a second to 27,
  and the stock game draws the same picture at the same speed (measured
  on two maps). Without the limit a larger stack could hold one frame long
  enough for the graphics driver to reset, which ends the game.

- **A malformed picture in a game-data file is no longer followed off the end of its data** (DOOM-0432)
  Every picture (status bar, menu, sprite, wall patch) is now checked once,
  whole, before anything draws from it. One that points outside its own
  data is skipped and named in the log; the game carries on. Before, a
  crafted file could crash the game from the status bar, a weapon sprite
  or a wall. See-through walls also stop walking columns that have no
  picture data behind them, which was a second way to the same crash.

- **A map whose BSP tree loops back on itself, or that has no subsectors, is refused with a clear message.** (DOOM-0093)
  A crafted map could make the game hang at full CPU or crash while
  loading. The loader now checks the tree before anything walks it.

- **A texture or sprite that claims an enormous size can no longer overrun the 3D renderer's texture atlas.** (DOOM-0221)
  Oversized art from a crafted WAD is cropped to a size every graphics
  card accepts, a WAD needing an impossibly large atlas is refused by
  name, and a sprite lump too short to hold a header is treated as empty.

- **The ray tracer no longer reads past its light list when a level's glowing surfaces grow after load.** (DOOM-0093)
  A map whose lit surfaces multiplied after loading (an animated floor
  that starts dark) could send the fog bake and the shader's light
  search past the end of a buffer.

- **A long chat macro in the config file no longer writes past the HUD's message buffer.** (DOOM-0250)
  A chat macro longer than 80 characters, hand-edited into the settings
  file, overran a fixed buffer when sent in a network game. It is now
  cut to fit.

## [0.7.3] - 2026-09-28

### Changed

- **Every push is checked for leaked secrets, and the local test gate checks the commits being pushed.** (DOOM-0471)
  A push that changes only documentation skips the test run, but only
  when GitHub's last run on that branch passed.

- **Classic's software renderer does less redundant work per pixel, with an identical picture** (DOOM-0445)
  The original 1993 renderer's inner loops looked up the screen width in
  a way that stops the compiler keeping it in a register, cleared more
  memory than it uses for each new floor or ceiling, and did a
  multiplication per pixel of the spectre effect. Each is now done once.
  The picture is checked byte for byte against the old renderer.

- **Solid and Ultra spend far less time each frame updating moving floors, doors and animated textures** (DOOM-0443)
  Every frame the game checks each corner of the level for doors, lifts
  and animated textures that changed. It was reading the level back from
  graphics memory to do so, which is slow. It now keeps a copy in ordinary
  memory and sends only what changed. Measured standing still at the start
  of E1M1 on the development machine in Solid, the frame rate roughly
  tripled. The picture is unchanged.

- **Solid's full nearest-lights recalculation is faster** (DOOM-0461)
  When a level loads, or a lit surface moves, Solid recalculates which
  fixed lights are nearest each part of the level. It now reads the
  lights from ordinary memory instead of graphics memory. The result is
  unchanged.

- **Solid runs much faster in levels with many glowing objects** (DOOM-0437)
  Each frame, Solid works out which lights are nearest each part of the
  level. It was reading the glowing objects' details back from graphics
  memory over and over, which is slow. It now keeps a copy in ordinary
  memory. Measured standing still at the start of E1M3 on the development
  machine, the frame rate nearly tripled.
  The lighting is unchanged.

- **Animated nukage and lava no longer trigger a full lighting recalculation each time they change frame** (DOOM-0436)
  In Solid, an animated floor changing frame used to redo the whole
  nearest-lights calculation, a regular spike in frame time.
  A changing floor moves no light, so now only the light colours are
  refreshed. The lighting result is identical.

- **Levels resolve their wall textures by direct lookup instead of searching the texture list for every wall side** (DOOM-0446)
  Loading a level used to compare each wall side's texture names against
  the whole texture list. It now goes straight to the entry. Every wall
  resolves to the same texture as before, including when a mod repeats a
  texture name.

- **Finding a picture or sound in the game data is now a direct lookup instead of a search through the whole index** (DOOM-0435)
  The game used to search its whole data index from one end every time it
  needed a picture or sound, and the Load, Save and volume menus did that
  inside their drawing loops. It now goes straight to the entry, and a mod
  file still overrides the original data exactly as before.

- **Volumetric fog now defaults to Medium instead of Low**
  The user's pick. A saved rt_fog setting in ~/.doomrc still wins.
  Part of DOOM-0011, which is still in progress.

- **The game is now built with the compiler's optimiser switched on** (DOOM-0434)
  It was shipping with the optimiser off — the setting used for debugging — which looks inherited from the 1997 source rather than chosen. Measured at about 5% less processor time on the original renderer. The classic renderer draws pixel-for-pixel the same frames as before, and the recorded demo fixtures are unchanged, so nothing about how the game plays or looks has moved.

- **`-rtview` and `-rippletime` now say why a value was refused** (DOOM-0405)
  Both refused a bad value in silence and carried on with the default. Both flags exist for repeatable headless captures, so the run looked like it worked and the picture was filed as evidence for a setting it never used. Neither flag stops the game; the message is the whole change.

- **Saved games now record the memory layout they were written with, and are refused where it differs** (DOOM-0426)
  A saved game is a straight copy of the game's memory, so a different
  build can lay it out differently and read it as nonsense. It now says
  which layout it was written in and is politely refused if that does
  not match, instead of loading a broken game.
  Note: this makes saves from earlier versions unreadable. They were
  already being misread rather than refused.

### Removed

- **The config file no longer carries two serial-mouse settings nothing read.** (DOOM-0450)
  mousedev and mousetype were 1997 settings for a serial mouse; SDL
  handles the mouse now. Old config files still load, and the two lines
  drop out the next time the game saves.

- **Removed `-statcopy`, which wrote game data to an address given on the command line** (DOOM-0401)
  A 1997 hook for an external statistics program that no longer exists. Passing it crashed the game at the end of a level.

### Fixed

- **Opening a door or riding a lift in a ray-traced view no longer writes past the end of the world's ray-tracing structure.** (DOOM-0128)
  The structure was compacted to save about 90 KiB of video memory, and
  Vulkan cannot refresh a compacted structure in place. It now keeps its
  full size.

- **Co-op games no longer quit at the first level exit, and multiplayer chat types what you press.** (DOOM-0464)
  Three checks meant "is the game in French?" and always answered yes.
  Co-op asked for a French-only intermission graphic and quit when it was
  missing. Chat ran every key through the French keyboard layout.

- **A lost graphics device now stops the game with a message instead of freezing it** (DOOM-0412)
  If the graphics driver reset under the game, several checks threw the
  error away and the game carried on against a dead device. It now
  stops and says why. Also: on a screen that offers no ordinary 8-bit
  colour format the game says which one it fell back to.

- **The ray-traced view now says when a crowded map has more monsters than it can draw** (DOOM-0411)
  Past about 4,000 things it used to leave some out without a word.
  Also: a fog calculation at the far edge of a huge map no longer
  starts from a garbage position, and a debug message no longer
  floods the log during firefights.

- **Ultra finds its HD textures wherever the game is started from** (DOOM-0410)
  It used to look relative to the folder you launched from, and quietly
  fell back to the original artwork otherwise. It now looks beside the
  game itself and says which folder it used. The texture loader also
  reports every texture it shrinks or leaves out, and it no longer
  loads every texture into memory before deciding which ones fit.

- **Ray-traced ghosting protection no longer switches off for good on very bright pixels** (DOOM-0409)
  The denoiser stored a squared brightness in a format too small to
  hold it. Once it overflowed, that pixel could never reset its
  history again. Also: the bloom glow no longer smears thin lights at
  67% and 75% render scale, and a single bad lighting sample can no
  longer spoil a room's baked light for the whole level.

- **Solid's contact shadows no longer read the edge of a monster as a nearby wall** (DOOM-0408)
  The shadow pass blended depth values across object edges, and a
  blend of a monster's marker value with a wall's depth looked like
  a close occluder. It now reads exact values. Also: a bad pixel can
  no longer reach the screen through the tone mapper, and the torch's
  shadow is only computed where the beam actually lands.

- **The ray-traced view converts DOOM's colours with the exact sRGB curve** (DOOM-0407)
  It used a rough approximation that was up to 59% off in the darkest
  colours. The sky, the HD art and the glow maths already used the exact
  curve. On screen, dark rooms brighten by about 1/255.

- **Ray-tracer robustness fixes from the shader review** (DOOM-0407)
  Zero-area lights no longer enter the light list, where they could
  produce infinite values. A missing GI table is no longer read. The
  -rtverify self-test now fails on any non-finite pixel instead of
  passing or reporting nothing.

- **DOOM 1's animated intermission map now draws** (DOOM-0391)
  The between-levels map was static. A check meant to skip the animation for
  DOOM 2 tested a constant that is always true, so the drawing step gave up
  on its first line while the artwork was still being loaded and advanced
  every frame. DOOM 2 is unaffected -- it never had the animation.

- **The Windows build was missing a compiler safety flag the Linux build had by accident** (DOOM-0434)
  This code deliberately reads the same memory as two different types, which the optimiser is allowed to assume never happens. The flag that disables that assumption was arriving on Linux only as a side effect of an unrelated sound library, and the Windows build was getting none of it. Both are now set deliberately, so switching the optimiser on could not quietly change behaviour on Windows alone.

- **Fog now reaches rooms it was failing to light** (DOOM-0406)
  The search that works out how far outdoor air seeps through a level ran on a fixed-size worklist. Once that filled, it recorded a shorter route to a room but never went back to tell that room's neighbours, so parts of a map were treated as further from the open air than they are. The worklist now grows instead.

- **The lighting bake no longer scores cells outside the map** (DOOM-0406)
  Every cell in the border ring around a level reported itself as breathable air, so the fog-lighting pass tested lights against points beyond the map's edge. Those tests could never light anything. Removing them cuts the work done each time a door finishes moving, and not one lit cell changed.

- **A sprite could be freed while the texture atlas was still reading it** (DOOM-0406)
  Building the atlas looked up the palette partway through copying a sprite. That lookup can evict cached data to make room — including the sprite being copied — and the copy carried on reading it. The palette is now looked up before the sprite is held.

- **A crafted WAD can no longer push a sector's light level out of range** (DOOM-0406)
  Wall and floor brightness was taken straight from the map file with no bounds check, while every other surface type already clamped it. The ray-traced view used the raw value, so an out-of-range level reached the lighting maths. Clamped at the source, which covers both views.

- **An out-of-range `-rtview` value is no longer accepted on Windows** (DOOM-0405)
  `-rtview 9999999999` was refused on Linux and silently accepted as 2147483647 on Windows. The guard compared against the int limits but the type it compared is half as wide on Windows, so an overflowing value saturated to exactly the limit and passed. Measured on both toolchains before and after.

- **`-rippletime` no longer accepts a value that is not a finite number** (DOOM-0405)
  `inf`, `nan` and a number too large to represent were read as numbers and reached the renderer. No range check can catch one: `inf` compares as greater than zero, and every comparison against `nan` is false. A value that underflows is still accepted, because zero is its right answer.

- **Keypad and Home/End keys no longer trigger unrelated actions** (DOOM-0404)
  Keys the game has no name for were being folded onto letters that do have
  one. Tapping the keypad's full stop on the automap wiped your marks;
  keypad 9 acted as 'a', Caps Lock as '9', Home as 'J'. Those keys now do
  nothing, which is what they did in the original release.

- **An add-on level pack with a damaged colour table can no longer read past its own data** (DOOM-0404)
  The game read a fixed amount from the WAD's colour table without checking
  how much was actually there. A crafted or truncated file made it read
  past the end. The length is now checked once when the game loads, and a
  short table is refused with a clear message instead.

- **Very long pauses in a music track no longer mistime everything after them** (DOOM-0404)
  The MUS-to-MIDI converter could not write a gap longer than about 28 bits
  and produced a corrupt timestamp instead, throwing out the timing of
  every note that followed. Over-long gaps are now capped at the longest
  the format allows.

- **Network errors on Windows now say what actually went wrong** (DOOM-0404)
  Windows reports network failures separately from ordinary file errors, and
  the game was printing the wrong one -- a connection problem could appear
  as "No such file or directory", or as success.

- **A failed clock read can no longer feed garbage into the game's timing** (DOOM-0404)
  Two places read the system clock without checking whether the read worked,
  from a variable that starts with whatever was left in memory. The one that
  paces the game now stops with a clear error; the one behind the FPS counter
  reports zero and carries on.

- **Saved games with an unusual character in the name no longer show as empty on Windows** (DOOM-0403)
  The file was being opened in text mode, where Windows stops reading at
  certain bytes. A perfectly good save was then listed as an empty slot,
  with nothing said about why. Linux was never affected.

- **The FPS counter no longer opens on a nonsense figure** (DOOM-0403)
  It started by measuring across the level load, when nothing is being
  drawn, so the first reading was about 1 frame per second. It now waits
  for a period it was actually drawing in. This applies to every level
  change, not just the first.

- **The Renderer setting now says when your machine cannot run the 3D tiers** (DOOM-0403)
  With no suitable graphics device the setting would not change and gave
  no reason. It now reads "Classic (no 3D)".

- **The end-of-level frags column goes away again when nobody has fragged anyone** (DOOM-0403)
  Once any level in a network game had a frag, the column stayed for the
  rest of the session. Network games only.

- **Three smaller fixes in the menus, the end-of-game text and the settings file** (DOOM-0403)
  An unrecognised quoted setting leaked a small amount of memory each time
  the settings were read; an add-on ending a level the original game has no
  text for could crash instead of showing the first chapter's text; and the
  developer menu's scroll arrow overlapped the status bar.

- **The decorative border around the view is drawn again on a widescreen display** (DOOM-0402)
  At any Screen Size below full, the carved stone frame around the picture
  was measured against the old 4:3 canvas rather than the actual screen.
  The right-hand edge was dropped entirely and the other three were pushed
  into the picture, where nothing ever copies them to the screen -- so the
  border was simply missing. A 4:3 display was never affected.

- **The PAUSE graphic is centred on the picture again on a widescreen display** (DOOM-0402)
  It was drawn about three-quarters of its own width to the right of
  centre, at every Screen Size. Same cause as the missing border, found
  while fixing it. A 4:3 display was never affected.

- **A broken wall texture no longer leaves the rest of its columns pointing at nothing** (DOOM-0402)
  A texture with a gap in it stopped the engine part-way through preparing it, and every later column of that texture was left uninitialised.

- **The field of view is now correct at smaller screen sizes on a widescreen display** (DOOM-0402)
  Shrinking the view with Screen Size kept the wide field of view but not the extra width to draw it in, so the picture was squeezed horizontally. Only full-screen was right. Nothing changes on a 4:3 display.

- **Bounded four more command-line options against bad input** (DOOM-0401)
  `-wart` with a missing map crashed; `-maxdemo 0` recorded into a zero-sized buffer; `-warpto` with a huge coordinate silently put the player somewhere else and said it had worked; an empty or unreadable @response file was read as garbage arguments.

- **Ultimate Doom episode 4 no longer shows an invented par time** (DOOM-0401)
  The par-time table only holds episodes 1 to 3, and episode 4 was reading past the end of it. There is no par time in the 1997 data for those levels, so none is shown.

- **The byte-order swap helpers can be built, and are now tested** (DOOM-0401)
  They were declared for big-endian machines and compiled only for little-endian ones, so a big-endian build could not link at all, and the types would have swapped the wrong width.

- **A bad number in your settings file can no longer stop the game starting** (DOOM-0383)
  The volume settings were passed straight through to a check that
  shut the game down, and the menu you would have used to fix them is
  behind the game that will not start. Out-of-range settings now
  quietly go back to their normal value instead.

- **A misspelled value in the settings file is reported and skipped** (DOOM-0383)
  It used to be silently replaced by whatever the line above it said,
  or by leftover nonsense if it was the first line.

### Security

- **The Windows build checks a fingerprint of every library it downloads** (DOOM-0413)
  A swapped or tampered SDL or Vulkan download is now refused instead
  of built into the game. Also: the release script explains why it
  stopped instead of exiting silently, and the Windows packaging
  steps exist once instead of in two drifting copies.

- **Refuse a WAD whose texture lumps claim more than they hold** (DOOM-0402)
  A crafted WAD could make the engine read past the end of its texture list. It now says which lump is wrong and stops.

- **Refuse a WAD with no flats, no sprite lumps or no wall textures** (DOOM-0402)
  These counts come from the WAD and could go to zero or below, which the engine then used as an array size.

- **Refuse a network game with more players than DOOM can represent** (DOOM-0401)
  Joining with more than four hosts wrote past the end of the player list. The engine now says so and stops instead.

- **The Linux download is now built with packaging tools that are checked before they run** (DOOM-0259)
  The build used to fetch three helper programs from a moving link and
  run them unchecked. They are now pinned to fixed releases and verified
  against a recorded fingerprint on every build.

- **Network games now check that packets arrived intact** (DOOM-0256)
  The check existed but had been switched off since 1997, so it passed
  everything. It now catches a damaged packet, and a packet from a
  different build of the game, instead of playing them as movement.
  Note that this means a network game only works between two copies of
  this version or newer.

- **Two overflows inherited from the 1993 renderer can no longer be reached** (DOOM-0382)
  Both were in the original game and had been made larger by this
  project's widescreen and higher-resolution work, so a map could
  scribble over memory it did not own. One is now impossible by
  sizing; the other regained a guard the original already had a few
  lines away. A floor-drawing check that was one row too generous
  was corrected at the same time.

## [0.7.2] - 2026-09-07

### Changed

- **Levels load faster, noticeably so on large custom maps** (DOOM-0399)
  Building each room's wall list used to re-scan every wall in the map once
  per room. Verified to produce identical results on all 68 original maps.

### Fixed

- **Starting with a savegame the game cannot read now returns to the title screen instead of crashing** (DOOM-0429)
  It was left with no level loaded at all and crashed a moment later.

- **A power loss while saving settings can no longer leave them empty** (DOOM-0400)
  The new settings are now flushed to the disk before replacing the old
  ones.

- **A failed read from a WAD is reported instead of silently returning an untouched buffer** (DOOM-0400)

- **A WAD given on the command line with a very short name no longer reads past the start of it** (DOOM-0400)

- **Saving no longer destroys the previous save if the write is interrupted** (DOOM-0399)
  The new save is written alongside the old one and swapped in only once it
  is safely on disk.

- **Loading a save from a different build says so instead of doing nothing** (DOOM-0399)
  The menu simply closed, with no way to tell a refused load from one that
  worked.

- **Maps that the original game played but this build refused now load again** (DOOM-0399)
  A wall marked as having two sides but supplying only one is treated as
  one-sided rather than rejected.

- **A lift or floor that lowers and changes its surface no longer quits the game** (DOOM-0398)
  The floor copied a leftover value into the sector when no neighbouring
  floor sat at the height it was moving to, and standing in that sector
  ended the session.

- **A custom map's odd sector setting no longer quits the game** (DOOM-0398)
  One unrecognised number in a downloaded map used to end the session as
  soon as a player stood on that floor. It is now ignored, as in every
  modern DOOM port. No original map contains one.

- **A crushing lift caught on something no longer sinks to a random height or freezes** (DOOM-0398)

- **A room that runs out of ceiling slots is released instead of being left unusable for the rest of the level** (DOOM-0398)

- **A switch click is played from the switch rather than from an unrelated position** (DOOM-0398)

- **Switches keep working even if the internal switch table loses its end marker** (DOOM-0398)
  Previously that would have left every switch in the game silently doing
  nothing.

- **A map thing whose type is not positive no longer spawns a stray player or aborts the level load** (DOOM-0397)
  A THINGS record of type -1 matched MT_PLAYER's doomednum and spawned a
  player-shaped monster with no player behind it; type 0 quit the game
  during level load. Both are now ignored.

- **A map with no start position for a player is refused by name instead of crashing** (DOOM-0397)
  On the first level the game crashed on a null pointer; on a level change
  it read memory it had just released. It now says which player's start is
  missing and stops.

- **Telling monsters to forget you no longer crashes the game with a BFG shot in flight** (DOOM-0397)
  Developer builds only. A missile stores its owner in the same field a
  monster stores its prey, and clearing it left the BFG's spray with
  nothing to aim from.

- **Hostile sound data, network packets and a bare -net switch can no longer take the game down** (DOOM-0386)
  A sound in an add-on file could claim an absurd recording speed, which made
  the game try to reserve about eleven gigabytes and get itself killed by the
  system. Sounds outside a sensible range now fall back to the standard one,
  and an oversized conversion is refused. A game packet from the network could
  claim to hold more player input than it actually did, and the extra was read
  out of leftover memory and treated as movement and button presses; a packet
  is now checked against its real size. And starting the game with -net and
  nothing after it crashed instead of explaining what was missing.

- **A corrupted or hostile WAD or config file is now turned away instead of trusted** (DOOM-0384)
  The WAD reader checked that a file's table of contents fitted inside the
  file, then believed every entry in it. An add-on file could claim a piece
  was enormous, or sat at a negative position, and the reader would try. Each
  piece is now checked against the real file, and a file too short to hold a
  header is refused rather than read as leftover memory. Separately, the
  settings file could change a setting's type -- putting text where a number
  belongs, or the reverse -- which wrote past the setting or left the game
  following a bad address. Such a line is now ignored with a message and the
  built-in default kept.

- **Startup no longer reads past the end of the sprite-name table** (DOOM-0423)
  Sprite setup counted the game's sprite names by scanning for an end marker
  the table did not have, so every launch read a little past it. Nothing
  visible went wrong, because the value just past the table happened to be
  the marker it wanted. The table now carries the marker itself.

- **A malformed level no longer crashes the game as it loads** (DOOM-0422)
  A level whose wall data omitted a required side made the engine follow a
  pointer that was never set, killing the game the moment the level loaded.
  Such a level is now turned away with a message naming the offending wall.
  No level in either shipped game is affected.

- **Saving a game now checks it has room before each write, instead of reporting an overrun after it happened** (DOOM-0374)
  Saving wrote into a fixed half-megabyte buffer with nothing stopping it
  running past the end; the check that was meant to catch this only ran once
  every byte had been written. On a large custom level that is ordinary play,
  not an attack. A save that will not fit is now refused with a message
  naming what did not fit, before anything is overwritten.

- **A graphics card that can run Solid but not ray tracing now falls back to Solid** (DOOM-0380)
  If your settings asked for Ultra on such a card, the game dropped all the way
  to the original 1993 renderer, with the Solid view sitting unused. It now
  steps down one tier at a time and stops at the best one your machine can
  actually run. A setting that names no tier at all still gives you Classic.

- **The ray-tracing self-test no longer passes when it measured nothing** (DOOM-0376)
  This test is the gate the project requires before any ray-tracing change
  ships. Both of its scores started at zero and stayed there when there was
  nothing to measure, and zero counted as a pass — so a run that tested nothing
  reported success twice. It now reports how much it actually measured, says
  INCONCLUSIVE when that is nothing, and its exit code matches its verdict, so
  a script or a build step can rely on it instead of a human reading the output.

- **The pre-push check now says when it could not run a check** (DOOM-0375)
  Before every push, a script runs the same checks the build server runs. If it
  could not run one — no game file to test against, no Windows compiler
  installed — it skipped it silently and still reported both jobs green, and
  the push went through. It now names each check that did not run, reports the
  run as partial, and refuses the push, telling you apart from a real failure.

- **Asset and WAD tooling: a crash-on-typo path, a silent `rm -rf`, and dead code**
  `stage_hero.py` dereferenced the result of `importlib.util.spec_from_file_location` and its `.loader` without a null check, turning a wrong path into an opaque `AttributeError`; it shelled out to `rm -rf` through `subprocess` with no error check, now `shutil.rmtree`; and it carried an unused `LICENSES` constant. `wad_seg_probe.py` gains an explicit `strict=` on a deliberately ragged `zip()` and loses an ambiguous `l` identifier.

- **A failing `rb_materials` test read uninitialised memory instead of reporting**
  `tests/rb_materials_test.cpp` read `order[1]` unconditionally, but `rb_apply_budget` writes only `n_loaded` entries and none at all on its out-of-memory path. Since `check()` deliberately does not abort, the array was read uninitialised exactly when an earlier assertion had already failed — undefined behaviour in the test precisely when it was diagnosing a regression.

- **Dead code removed from the 1997 engine: eight defects, no behaviour change**
  A redundant null check in `p_doors.c` after an identical early return; a duplicated `viewactive = true` in `g_game.c`; dead `patch` assignments in `r_data.c` (x2) and dead `thinker` assignments in `p_enemy.c` and `p_telept.c`, each immediately overwritten by the following `for` initialiser; unused `numplaying` in `d_net.c` and `totalwidth` in `r_data.c`; and the `frac`/`fracstep` pair in `R_DrawFuzzColumn`, which the fuzz effect never reads because it samples the framebuffer rather than the source column. The engine now builds with zero compiler warnings.

- **`r_vulkan.cpp` no longer fails to compile under clang**
  A block-scope `extern int rb_profile;` conflicted with the file-scope `extern "C"` definition of the same symbol in the same translation unit. GCC accepts this and clang rejects it outright, so the file was uncompilable on any clang-based toolchain while the normal build stayed green.

- **A mistyped `-rtview` or `-rippletime` value no longer silently selects a different setting**
  Both flags parsed their argument with `atoi`/`atof`, which report no error: `-rtview hgh` became view 0 and `-rippletime fast` pinned the ripple clock at zero, in each case overriding the default with nothing printed. `r_backend.c`'s own comment already promised the opposite. A value that is not wholly a number is now refused and the default kept, per DOOM-0026 INV-3. New `rb_argparse.h` + `tests/rb_argparse_test.cpp` (28 assertions, proved red before the fix).

- **A release with nothing written down about it is refused instead of published.** (DOOM-0358)
  The release tool took its description straight from the changelog and
  never checked there was anything there, so cutting a release with an
  empty changelog section published it with a completely blank body. It
  now stops before tagging and says which section came back empty.

- **A release can no longer ship a build older than the code it is tagged
  against.** (DOOM-0356) The release tool used to treat any file with the right
  name as "already built", so it could publish a binary made before the fix the
  release was cut for -- which is how 0.7.1 first went out. Each build is now
  stamped with the commit it came from and only reused for that commit, and
  every published file is downloaded again afterwards and checked against what
  was built.

- **The version now moves everywhere at once when a release is cut.**
  (DOOM-0357) The changelog heading, its links and the README's "Latest release"
  line used to move only on one of the tool's two routes, so a changelog written
  by hand left the README advertising the previous version. All of them are now
  brought up to date on either route, the tool refuses to tag while any of them
  lags behind, and a preview build deliberately leaves the README pointing at
  the last full release.

### Security

- **Saving settings can no longer be tricked into overwriting another file** (DOOM-0400)
  The temporary file the game wrote alongside your settings had a
  predictable name and followed a symbolic link, so anything else on the
  machine could aim that write at a file of its choosing.

- **Reloading a WAD that has changed size is refused instead of corrupting memory** (DOOM-0400)
  Only reachable through the developer-only "-file ~name.wad" option. A
  crafted file could crash the game outright.

- **A crafted map or savegame can no longer trick the loader into an undersized allocation** (DOOM-0399)

- **A map naming something that is not a floor texture is now refused** (DOOM-0381)
  A map could name any piece of data in the WAD as its floor, and the original
  renderer turned that name into a position in a list without checking it was a
  floor at all — then wrote to that position. The 3D renderer already guarded
  this; the original one now does too. Every map in both official WADs was
  booted to confirm real maps are unaffected.

- **Loading a saved game now checks every number in it that picks an entry from a list** (DOOM-0373)
  Some of those numbers were checked and some were not, which is the confusing
  kind of bug: the guard exists, so it looks finished. Two of the unchecked ones
  let a save file you were handed write outside its list — your current weapon
  and your floor and wall textures among them. All of them now go through the
  same check the file already used elsewhere.

- **Doors, floors, switches and platforms no longer act on a wall that has no second side** (DOOM-0372)
  The map loader deliberately records "no side here" as a marker value, and
  eight places used that marker as a position in a list without checking. The
  worst was a door: pressing use on a one-sided wall with a door action on it
  produced a bad pointer that the engine then wrote through every frame while
  the door moved. All eight are closed.

- **The demo clips at the title screen can no longer pick a player slot that does not exist** (DOOM-0371)
  Those clips come from the WAD file, and one byte of a clip chose which of the
  four player slots the game wrote to, unchecked. Loading a hostile WAD was
  enough to trigger it — the title screen plays them on its own. Demo playback
  also had no end marker check, so a clip missing its terminator was read past
  the end of its own data, four bytes per frame, until it happened to stop.

- **Two parts of a map file are now checked against their real size** (DOOM-0370)
  Both were trusted for more than they contained, so a crafted map could make
  the game read far outside its own memory and, in one case, write to it. The
  second of the two is not even an attack: many ordinary map editors produce a
  short or empty one, and the game now fills in the missing part with the safe
  answer rather than reading whatever sat next to it.

- **Five fixed-size lists in the original game code are now bounded** (DOOM-0369)
  Each added to a list without ever checking it was full, so a map downloaded
  from the internet could overflow one and write over memory it did not own —
  which rarely crashes outright, it just corrupts whatever sat next to it. One
  of the five needed no hostile map at all: large community levels routinely
  have more scrolling walls than the list could hold.

- **CI workflow hardened: SHA-pinned action, least-privilege token, no persisted credentials**
  `actions/checkout` was pinned to the mutable `v7` tag, which can be repointed at any commit; it is now pinned to the commit `v7.0.1` resolves to, with the version in a trailing comment. The workflow had no `permissions:` block, so it inherited the repository default — it now declares `contents: read`, which is all either job needs. Both checkouts set `persist-credentials: false`, since neither job pushes. zizmor goes from 7 findings to 0.

## [0.7.1] - 2026-08-19

### Added

- **Bloom in the ray-traced views, so bright lights and glowing things read as bright.** (DOOM-0345)

- **Bloom in the rasterised views too, with a menu setting.** (DOOM-0331)

### Fixed

- **Windows no longer throws away your settings every time you quit** (DOOM-0353)
  Changing the volume, the resolution, the render tier or a key binding on
  Windows worked until you quit, and was then silently lost — so the game
  started with the same settings every time. The save writes to a temporary
  file and moves it over the real one, which replaces the old file on Linux
  but is refused by Windows once that file exists. Windows now uses its own
  replace-in-one-step move, so the settings stick. Measured on real Windows:
  the config file goes from unchanged to fully rewritten. Linux was never
  affected and is unchanged.

- **Windows launches no longer freeze on a black screen about one time in forty** (DOOM-0350)
  The game clock's sub-second maths overflowed on Windows, where a
  `long` is half the size it is on Linux, so the clock stepped
  backwards several times a second. When that landed during the
  screen-melt transition at startup, the melt was handed a negative
  number of steps and spun forever. Measured on real Windows: 350
  launches, no freezes, against a 2-3% rate before. Windows timing
  is steadier throughout as a result, not just at startup.

- **Vulkan validation: make the Ultra RT overlay pass render-pass-compatible with the framebuffers and pipelines it is used with (DOOM-0134, DOOM-0198)**
  The overlay pass that draws the weapon and HUD on top of the ray-traced
  image was set up with slightly different rules from the drawing surface it
  was actually used with, which made the graphics debug layer log 20 rule
  violations per run. The picture was always correct; the setup was not.
  Both passes now share one set of rules. A ray-traced run on an RX 6600 goes
  from 20 validation errors to none, with the lighting, geometry and HD
  textures unchanged.

- **The Windows build no longer swallows its own diagnostic messages** (DOOM-0348)
  On Windows every message the engine writes to its error stream was held in
  a buffer that nothing ever emptied, so all of them were lost — including
  the ones that say why sound or music is unavailable. A player reporting
  silent audio had nothing to send back. Both output streams are now
  unflushed-buffer-free from startup, so those messages appear as they
  already did on Linux. Verified on real Windows hardware.

- **Publishing a release no longer waits on a duplicate pre-push check** (DOOM-0344)
  The pre-push check added in 0.7.0 ran on tag pushes as well as branch
  pushes, but it always builds the current code rather than whatever ref is
  being pushed — so tagging a release re-ran the entire four-minute check on
  code it had verified seconds earlier. It now skips a tag whose commit is
  already on the upstream branch, and still runs in full for a tag carrying a
  commit that has never been pushed.

## [0.7.0] - 2026-08-12

### Added

- **`-nosound` and `-nomusic` command-line switches** (DOOM-0327)
  Start the game with no audio at all (`-nosound`, which never opens the
  audio device) or with effects but no music (`-nomusic`). Both are the
  switches every other DOOM port has; until now they were silently
  ignored. `-nosound` implies `-nomusic`. The shared audio device is now
  also released on quit in the runs where music never started.

- **CI now compiles the whole tree against the Windows compiler on every push** (DOOM-0324)
  The Windows build used to be compiled only when a release was cut, so it
  could sit broken for months — and it did: two Windows-only compile errors
  accumulated silently across the 193 commits between 0.5.0 and 0.6.0. A
  second CI job now syntax-checks every source file with the Windows
  compiler on every push, in parallel with the Linux job, in about eight
  seconds. New `packaging/mingw-deps.sh` stages the upstream SDL2 /
  SDL2_mixer / Vulkan headers it needs and is now the one place those
  version numbers are written down.

### Fixed

- **The local CI gate now mirrors both CI jobs, and a transient download failure no longer reds the build** (DOOM-0343)
  `packaging/ci-local.sh` ran only the workflow's Linux job, so the Windows
  cross-compile job could go red on a tree the local gate called green — which
  is exactly what happened. It now runs both jobs, and skips instantly on a
  docs-only change just as the workflow's paths-ignore does. Separately, the
  Windows job's dependency downloads had no retry, so a single transient HTTP
  503 from GitHub's release CDN failed the build with nothing wrong in the
  tree; they now retry. A new `packaging/hooks/pre-push` runs the gate before
  every push (install with `git config core.hooksPath packaging/hooks`).

- **Sealed the thin bright diagonal seam on ceilings and ledges in the Solid and Ultra views** (DOOM-0180)
  DOOM stores map vertices as whole numbers, so where the level's own
  geometry data splits a DIAGONAL wall in two, the split point gets
  rounded — and the two sides of that wall round to different places.
  The 3D views built the wall from one side's numbers and the floor and
  ceiling around it from the other's, so the two stopped just short of
  each other and left a real hairline hole you could see the sky
  through. Every seg is now snapped back onto its wall's exact line, so
  both sides agree and the hole closes. Only diagonal walls were ever
  affected, which is why the seam was always a diagonal line.

- **Distant toxic pools now fade into the fog like every other surface** (DOOM-0330)
  A nukage pool used to hold one flat green all the way to its far edge
  while the walls and mountains behind it greyed out correctly. The fog
  was reaching it the whole time — it was fading into green fog rather
  than grey, at a shade too close to the goo's own to look like fading at
  all. Pools now haze over with distance at the same rate as the ground
  beside them. The green glow in the air above the goo is still to come.

### Security

- **A truncated or hand-edited savegame is now refused instead of read past the end of the file** (DOOM-0255)
  Loading a `.dsg` never knew how long the file was — the length was read
  and thrown away, and every part of the load walked forward on trust. A
  save that stopped early therefore kept reading whatever happened to sit
  after it in memory; an empty one crashed the game outright. Savegames get
  traded between players, so the engine now remembers where the file ends
  and checks every read against it, naming the part that came up short
  ("savegame ends 172 byte(s) before its players") instead of carrying on.
  Saves written by earlier builds still load exactly as before.

## [0.6.0] - 2026-08-05

### Added

- **A Render Effects screen that shows what every graphics toggle is set to** (DOOM-0205)
  Options -> Renderer -> Render Effects lists the flashlight, SSAO,
  de-tile, dirt/grime, wet liquid, volumetric fog and the profiler, each
  with its current setting beside it. The toggles were hidden behind
  hotkeys, so the only way to know what was on was to remember — which
  caused a false bug report when two effects were off in a saved config
  and the game looked wrong for no visible reason.

- **Menus can now be opened from the command line in developer builds, so they can be screenshotted** (DOOM-0318)
  `-devmenu <name>` opens a named settings screen as the level loads —
  main, options, renderer, effects, video, sound or developer. Automated
  screenshots could already reach any view of the world but never a menu,
  because opening one needs a keypress and the desktop will not let a
  script press keys inside the game. Two long-open menu items had been
  waiting on someone checking them by hand for that reason.

- **`-inspect` and `-freeze` command-line flags for the developer view** (DOOM-0294)
  The Inspect preset (monsters ignore you, nothing can hurt you) and the
  freeze-monsters switch were reachable only through the developer menu, so
  an automated capture run could not use them. A capture taken in a live
  level is not a measurement: an A/B of the wet-liquid layer reported 15% of
  pixels moved where the real signal was 13.8%, the rest being a monster
  walking through frame and the health counter ticking down.

- **Volumetric fog now takes its colour from the room: green over nukage, a red haze through Hell (DOOM-0011 L4)**
  Two area profiles feed the fog march. A nukage pool fogs green, and a Hell level (Inferno, or DOOM II from map 20) gains a thin red haze over everything. They stack — a goo room on a Hell level reads green through red. Torch shafts keep their own warm colour rather than taking the room's tint. Ultra's ray-traced view only; measured at under 0.02 ms.

- **Add a `make compile_commands.json` target for the static analysers**
  cppcheck and clang-tidy take a file's language from its extension, so a
  whole-tree sweep was parsing the 10k-line Vulkan back-end as C and
  analysing none of it. A compilation database gives each file the
  compiler, standard and include paths the real build used.

- **Drifting fog now rolls through a torch's glow and cuts it, instead of sliding behind a still patch of light** (DOOM-0300)
  Light reaching the fog is attenuated along its own path from the lamp, so
  billows passing in front of a torch actually dim it. Before this the glow was
  a fixed shape painted over moving fog; now the two move together.

- **Torches and lava now light the fog around them (ray-traced views)** (DOOM-0011)
  A lamp, a light panel or a pool of nukage now glows into the air near
  it instead of only lighting the walls. Which lights can reach which
  patch of air is worked out once when the level loads, using the game's
  own line-of-sight test, so a torch never shines through a wall and the
  effect costs no extra ray tracing while you play. Indoors, where there
  is no sky to light the mist, a nearby light is now the thing you see
  by.

- **Developer screenshot: F12 saves the frame you are looking at** (DOOM-0294)
  F12 (or Developer → Capture Screenshot) writes exactly what is on
  screen, HUD and all, to `dev-shots/shot-NNNN.png` — full display
  resolution, in any 3D view, raster or ray-traced. The Classic tier
  saves DOOM's own .pcx instead, since the software renderer never
  builds an image for the GPU to present. Developer builds only
  (`make DEV=1`).

- **Developer view: a testing menu for jumping to any level and looking at it** (DOOM-0294)
  An Options → Developer menu that jumps straight to any level in either
  game at any skill, switches the monsters' attention off (or freezes
  them) so a map can be walked and looked at rather than fought through,
  opens locked doors, picks a path-tracer diagnostic view by name, and
  prints where you are standing as the `-warpto` line that reproduces
  the spot. A Play/Inspect switch flips the whole set at once, so the
  same jump can also be used to test a level as a player meets it.
  Developer builds only (`make DEV=1`): a released binary is compiled
  without any of it.

- **Fog now billows: a near-white base with banks of visibly varying thickness drifting past (Ultra/Solid ray-traced view)** (DOOM-0011)
  The haze is no longer even. Two layers of slowly drifting 3-D noise thicken and thin the air, so mist pools in one part of a room and clears in another, and a bank passes in front of and behind a pillar as you turn. Costs about 6% of frame time on an RX 6600; the `;` key still dials it Off / Low / Medium / High.

- **Fog now drifts indoors through doorways and windows** (DOOM-0011)
  Indoor fog used to stop dead at a roofline. It now fades in near an
  opening onto the outdoors and thins as you walk deeper in, while a
  sealed room that merely shares a wall with the outside stays clear —
  the game works out the route through doorways, not the straight line
  through the wall.

- **Floor fog outdoors — mist that pools around your feet** (DOOM-0272)
  A second fog layer that fades with distance from the camera as well as
  with height, so the air at your feet can be genuinely misty without the
  far end of a courtyard turning white. Outdoors only for now; indoor
  rooms follow once the engine can tell a room with a window from a room
  buried three doors deep.

- **Test coverage for the mus2mid happy path, font metrics, asset-path resolution and degenerate emitter input**
  mus2mid_test asserted only rejection paths; it now checks three hand-built scores byte for byte, covering note on/off encoding, the track-length back-patch, percussion-channel mapping, the DMX 0x80 clamp quirk and the MIDI-channel allocator's skip of channel 9. Also new: rb_text vertical metrics and the atlas-doubling retry, rb_materials' rb_asset_root/rb_asset_path joining, and emissive_derive's null/zero-area guard.

- **Headless boot-smoke CI gate that actually runs the engine (DOOM-0203)**
  A new `-bootsmoke [N]` engine flag boots the game on the GPU-free software
  renderer, simulates N tics (default ~3 s) through the real game loop, and
  exits cleanly. CI now runs it after the build + unit tests (under SDL dummy
  drivers against a free Freedoom IWAD), so a boot or per-frame render
  regression is caught automatically instead of only on a manual play-test.

### Changed

- **Say how to fix it when the HD art is missing** (DOOM-0042)
  Ultra falling back to the 1997 art looks like a lighting regression in a
  screenshot rather than a missing asset directory, so the message now
  names DOOMASSETDIR as the thing to set.

- **Fog wisps churn at Silent Hill 2's rate, and each map gets its own drift heading** (DOOM-0300)
  The fog's glow read as a painted patch because the wisp pattern needed 24
  seconds to cross one noise cell, where Silent Hill 2's fog fully
  restructures in under 2.2. Both octaves now drift 15x faster and are
  exactly opposed, so the fog dissipates and reforms in place instead of
  blowing past -- measured at 0.4% of the change explained by translation,
  against SH2's own 0-1%. Each level also draws its own heading, seeded
  from the map so captures stay reproducible.

- **Bake the sun's fixed direction into a load-time clearance field and delete L2's per-sample ray.** (DOOM-0289)
  The volumetric fog's sun visibility is now baked into a load-time
  field instead of a shadow ray fired from every fog sample, so the fog
  costs 3.2% of a frame instead of 44% -- 28 fps back up to 42 on the
  test machine, with the picture unchanged.

- **The play area is never framed by a border -- a fresh install fills the screen** (DOOM-0285)
  The old default drew the 1993 decorative frame around a shrunken picture. The status bar stays; only the border goes.

- **Ultra's ray-traced view is about 17% faster — 41 to 48 FPS on the test machine** (DOOM-0197)
  The processor and the graphics card were taking turns instead of working
  at the same time: each frame spent 3.6ms preparing moving doors and lifts
  and only then started waiting on the card. That preparation now happens
  while the card is still drawing the previous frame, which is time the
  frame no longer spends. Nothing about the picture changes.

- **Indoor mist now reaches further in from an opening, and no longer halves at the threshold** (DOOM-0281)
  Fog standing in a doorway was capped at half the density of the air just
  outside it, so it visibly halved the moment it crossed the opening; and it
  faded out within about two door-widths, so anyone standing back in a room
  saw none of it. Mist now carries most of the outdoor strength at an
  opening and reaches roughly twice as far inside. A sealed room stays
  clear, which is guaranteed by how the two dials are defined rather than by
  the values chosen.

- **Ultra's ray-traced fog is ~7.5 ms/frame cheaper — 31 to 41 FPS with fog on** (DOOM-0276)
  The fog used to fire a test ray straight up from every one of its 24 samples per pixel, just to ask "is there sky above here?". DOOM is flat-mapped — one ceiling per spot on the floor — so that answer was already in the small per-level map the fog builds for its doorway seep. It now reads it from there instead. Measured on an RX 6600 in E1M1 at 50% render scale: fog costs +35% of frame time before and +4% after. The one visible cost is that the line between misty outdoor air and clear indoor air now follows that map's 64-unit grid, so it can sit up to half a cell from the wall.

- **nee_sampling_test's unbiasedness bound is derived from the sample count instead of a flat 0.5%**
  The old fixed tolerance sat only ~3.9 sigma from the estimator's true standard error on two of the five weight sets, well short of the 6 sigma the neighbouring frequency check uses. The bound is now computed from the exact estimator variance, so it scales with N and the weights; all five sets currently land within 1.6 sigma.

### Fixed

- **The Windows build no longer fails to compile**
  Two faults, both from the developer-capture work and both invisible on
  Linux. `-warpto` used a 64-bit whole number without asking for the
  header that defines one — Linux picked it up by accident from a
  neighbouring header, the Windows cross-compiler did not. The F12
  screenshot folder was then created with a two-argument call that
  Windows spells with one, the way `-cdrom` already does elsewhere in the
  engine. Every Windows build since those flags landed stopped with an
  error. Caught by the release build, which makes both versions before it
  publishes anything.

- **The lighting self-test now covers the glowing-sprite light path it was skipping** (DOOM-0122)
  `-rtverify` proves the renderer's lighting maths is unbiased by comparing
  two estimators that should agree. Both were being handed a light list that
  stopped short of the sprite lights — fireballs, glowing pickups — so the
  newer half of the lighting code was never actually checked. Both estimators
  now receive the real split, and the verify run reports how many lights of
  each kind it covered, so a future gap is visible rather than silent.

- **`-devshot N` now captures the Classic tier as well as Solid and Ultra** (DOOM-0294)
  Classic never builds a Vulkan swapchain image, so the flag was a silent
  no-op there -- and a harness that finds no new file will happily read a
  stale one. All three tiers now write dev-shots/shot-NNNN.png under one
  shared naming helper.

- **Bound the scaled patch blitter and the Classic menu's text rows** (DOOM-0230)
  The scaled patch draw added for the menu work never got the on-screen
  bounds check its two siblings have, and the menu text helper that
  calls it clipped sideways but not vertically. Off-screen text is now
  dropped with a one-off note instead of writing outside the frame.

- **Skip the frame when the video texture cannot be locked**
  A failed SDL_LockTexture leaves the pixel pointer untouched, and the
  Classic renderer wrote the whole frame through it anyway.

- **Ordinary walls no longer glow like lights, and DOOM's own light fixtures now do** (DOOM-0307)
  A curated list of light-source wall textures replaces the brightness test
  that decided this before. That test rated a texel by its strongest colour
  channel, and DOOM's palette ramps nearly all end at 255 in some channel,
  so the palest cement highlight scored exactly as pure fire did — 82 of
  DOOM II's 428 wall textures cast light, including all nine CEMENTs and
  every Wolfenstein wall. It was wrong in the other direction too: the
  game's own light panels (LITE3, LITE5, LITEBLU, COMPSTA) sat below the
  threshold and emitted nothing, so the lamps were dark while the walls
  glowed. Both are fixed; sprites, flats and liquids are unchanged.

- ****A torch revealed by a door that opens now lights the fog in front of it, instead of waiting for a level reload** (DOOM-0296)** (DOOM-0296)
  Which torches can light which patches of air was worked out once, when
  the level loaded — so a torch behind a shut door stayed unknown to the
  fog even after you opened the door. The answer is now recalculated
  whenever a door or lift finishes moving.

  Honest note on what you will see: on the stock maps, very little. This
  was measured rather than assumed — opening every door in DOOM 2's MAP01
  changes the picture by about a five-hundredth of the threshold the
  project uses to decide a look has changed at all. Vanilla DOOM rarely
  puts a torch behind a shut door and close enough to matter. It is a
  correctness fix that stops a wrong answer being possible, and any map or
  texture set that does place a bright light behind a door gets it for
  free.

- **The renderer's `-rtverify` self-test failed on DOOM 2 and passed on DOOM 1, on the same build** (DOOM-0297)
  The check was under-sampled, not the renderer wrong. DOOM 2's lights are
  fewer and more clustered, so the estimator needs more samples there to
  settle; the test now takes them (262144 vs 16384) and both games pass the
  same unchanged 0.50% bar. Raising the sample count can only make the test
  stricter, so nothing was loosened to get there.

- **A nukage pool glowed only in patches, because the per-texel emissive mask was applied to liquids too.** (DOOM-0302)
  Nukage pools looked like they had random glowing spots in them. Now the whole pool glows evenly.

- **The -shotverify capture is not tic-deterministic, so a cold-cache run blesses a different golden.** (DOOM-0287)
  Adds a `-noinput` flag so an automated test or profiling run ignores the
  keyboard, mouse and gamepad and leaves the pointer to whoever is using the
  desktop. The `-shotverify` / `-shotcompare` capture modes imply it, which
  also makes their golden-image comparison trustworthy: a stray mouse
  movement during a capture used to turn the camera and change the image.

- **Screenshot captures are no longer time-dependent, so the visual-regression gate compares like with like** (DOOM-0011)
  The drifting fog and the liquid ripples both ride a wall clock, which made every capture a slightly different image.

- **Fog now rolls into a room whose wall opens during play** (DOOM-0281)
  The seep field that decides how far fog reaches indoors was flooded once
  at level load from the doors' spawn state, so a wall that opened in play
  left the room behind it permanently clear. It is now re-flooded when an
  opening actually appears or vanishes, and the fog eases across to the new
  answer over about a second so the mist drifts in through the opening
  instead of popping into place. A door that shuts eases it back out.
  Ultra's ray-traced view; costs nothing on a map where nothing has moved.

- **Fog and seep no longer read the empty-space sentinel along a level's far edges** (DOOM-0276)
  The seep map's grid was sized with a rounding-down divide, which left its outer "nothing here" ring overlapping real air at the top and right edges of a level. E1M1's grid was one column short. Found by the review of the change above, and it had to be fixed for that change to be correct.

- **Fix the correctness and doc-drift findings from the 2026-07-26 audit + indie-review sweep.** (DOOM-0263)
  The baked global-illumination pass was reading the sky as if it were a wall; several smaller bugs and six stale documentation claims are fixed too.

- **game_select_test drives the real IWAD selection loop rather than a copy of it (DOOM-0244)** (DOOM-0244)
  The preference scan moved from D_DetectIwads into iwad_select_reps() in iwad_detect.h, parameterised by an "is it installed?" predicate — access() for the engine, an in-memory set for the test. Changing the real selection order now fails the test, which it could not do before.

- **rb_text_test bakes the bundled Oxanium instead of skipping itself when no system font is installed (DOOM-0243)** (DOOM-0243)
  It used to look for DejaVu at three distro paths and, finding none, print "skipped" and exit 0 — a green result that ran none of its assertions. It now bakes the embedded assets/Oxanium-SemiBold.ttf the engine itself ships, so a missing font is impossible; fonts-dejavu-core is no longer a CI dependency.

- **Test suite no longer passes vacuously — assert() retired for a check() helper (DOOM-0242)** (DOOM-0242)
  assert() is deleted by -DNDEBUG along with any call inside it, so the four tests that wrote assert(function_under_test(...) == x) would have printed "all passed" while running nothing. Reproduced, then fixed by moving the whole suite onto tests/check_util.h, whose check() is an ordinary function that also records a failure and keeps going instead of aborting and hiding every later case.

- **Corrected `mold` from a required to an optional dependency in the README.**
  The README listed the `mold` linker among the required Linux dependencies. The Makefile detects it and falls back to the default linker when it's absent, so a first-time builder was being sent after a package they don't need.

- **The local CI mirror now runs the same boot smoke as GitHub Actions.**
  `packaging/ci-local.sh` announced itself as "exactly what GitHub Actions runs", but its container mode ran only build + unit tests and skipped the DOOM-0203 headless boot smoke. A boot regression could pass locally and still turn CI red. The container path now installs Freedoom and runs the smoke, as the workflow does.

- **`release.sh` now updates README's "Latest release" line (DOOM-0202 debt sweep).**
  The release standard says the version lives in three places in lockstep — the git tag, the CHANGELOG heading, and README's "Latest release" line — all moved by the release tool. The tool only ever moved two of them, so every release shipped with a stale README. It now rewrites the README line too, and fails loudly if it can't find it.

- **Golden-image gate no longer inherits your fog setting (DOOM-0202).**
  The `-shotverify` / `-shotcompare` capture pins a canonical render configuration so a screenshot comparison can't be poisoned by a play-test tweak left in `~/.doomrc`. Volumetric fog (`rt_fog`) shipped after that pin was written and was never added to it, so the fog level leaked back in — exactly the config-dependence the pin exists to prevent. It is now pinned with the rest.

- **Golden-image visual-regression gate is now config-independent (DOOM-0208).**
  The -shotverify / -shotcompare modes rendered the normal path, which
  inherited the live ~/.doomrc — so a play-test tweak (a brighter
  rt_brightness, a stuck-on flashlight, a flipped effect toggle) silently
  poisoned the golden and made the gate fail on an unchanged render. They
  now pin a canonical, config-independent RT configuration (the shipped
  defaults) whenever armed, so a capture is reproducible regardless of the
  user's live config. Re-blessed the E1M1 Ultra-RT golden under the
  canonical config (fresh compare is bit-exact, mae=0.000).

- **Fix three low-severity bounds nits: donut NULL-deref, sfx off-by-one, basedefault snprintf.** (DOOM-0220)
  Three small safety tidy-ups: a malformed WAD donut, a sound-index edge, and a long $HOME path can no longer misbehave.

- **Fix -warp E/M bounds so `-warp 3` on a non-commercial IWAD can't NULL-deref.** (DOOM-0219)
  Typing `doom -warp 3` on DOOM 1 crashed at startup; now it's handled gracefully.

- **Guard RB_BuildPSprites against a negative sprite lump index.** (DOOM-0218)
  A missing weapon-sprite frame could read out of bounds; now it's skipped, matching the world-sprite path.

- **Drain the GPU before RB_Vulkan_BuildLevel frees/recreates live buffers.** (DOOM-0217)
  Loading a new level could, in rare timing, free graphics memory the GPU was still using; now the GPU is drained first.

- **Clamp menu value-name indices (showMessages/fpsCorner) against a hand-edited config.** (DOOM-0216)
  Editing ~/.doomrc to an out-of-range value could crash the game when opening the menu; the value is now clamped.

### Security

- **Validate the REJECT lump against the map's sector count** (DOOM-0119)
  The light cull indexed the REJECT visibility table by sector pair without
  checking the lump was big enough to hold that many sectors, so a map
  shipping a short REJECT read past the end of it on both the CPU and the
  GPU. Too small now simply turns the cull off, and says so.

- **Bound the last unguarded WAD and savegame indices** (DOOM-0254)
  P_LoadLineDefs dereferenced its two vertex indices straight out of the
  PWAD while the nine sibling indices around it were already guarded, and
  savegame loading cast stored state, type and player indices back into
  array subscripts unchecked -- a saved player index of 0 read players[-1].
  Both now go through the same refuse-the-file guard the rest of the level
  loader uses.

- **Harden every untrusted-input boundary the 2026-07-26 audit + indie-review sweep found.** (DOOM-0254)
  A hostile or broken WAD, savegame, config file or command line can no longer make the game read or write memory it does not own.

- **Clamp netconsole (packet player field) to MAXPLAYERS in d_net GetPackets.** (DOOM-0215)
  A malformed network packet could write out of bounds using a bogus player number; now such packets are skipped.

- **Clamp netgame packet numtics against BACKUPTICS in i_net PacketGet.** (DOOM-0214)
  A malformed network packet could overflow an internal array before any validation; now oversized packets are dropped.

- **Bound mus2mid MUS->MIDI reads by the real lump length, not the header's own claim.** (DOOM-0213)
  A crafted in-WAD music track could make DOOM read up to ~64KB past the end of the lump; now reads are capped at the true lump size.

- **Harden W_AddFile/W_Reload: validate the WAD directory against the real file size.** (DOOM-0212)
  A hand-made/corrupt WAD could previously make DOOM read random memory while loading; now a bad directory is rejected cleanly.

## [0.5.0] - 2026-07-22

### Added

- **A cleaner, sharper in-game menu for the 3D modes, plus a consistent Classic main menu.** (DOOM-0206)
  In the Solid and Ultra 3D modes, every menu now uses a crisp modern font
  drawn at full display resolution over a dimmed backdrop, with a layout that
  no longer overlaps the bottom status bar. The menu cursor is the real DOOM
  skull and the main-menu title shows the real DOOM logo, both sharpened and
  brightened. In the original Classic (1997 software) mode, the main-menu
  items now all share one consistent size and font, instead of mixing large
  graphic words with a tiny "Game Select" row.

- **De-tiled, grimy surfaces in the Ultra ray-traced view (DOOM-0181, DOOM-0179)** (DOOM-0181)
  HD walls and floors no longer read as the same tile pasted over and over:
  each repeat is stochastically offset/mirrored and keyed to its world
  position (Inigo-Quilez 4-corner blend), breaking both within-surface and
  between-surface tiling. Toggle/quality via the `]` key (off / 2-tap / 4-tap).
  On top, a filth layer makes a monster-overrun base look filthy: distinct,
  hard-edged, multi-coloured dirt stains (sampling a real first-party CC0 dirt
  texture) with crevice pooling and green-goo puddles on floors — applied to
  every non-sprite world surface, never on sprites or on the flowing green
  liquid itself. Ultra RT view only; Classic and Solid are byte-identical.

### Changed

- **Solid (raster) 3D view now overlaps CPU frame-build with GPU rendering, roughly doubling its frame rate (DOOM-0074).**
  The per-frame CPU work (moving-sector re-height, point-light cull, sprite
  billboards) now runs ahead of the GPU fence in steady-state raster, so the
  CPU prepares the next frame while the graphics card finishes the current one
  instead of waiting for it. On the RX 6600 (E1M1) this took the Solid view
  from ~70 to ~161 fps. The ray-traced Ultra view is unchanged (it stays
  single-frame-in-flight; extending the overlap there is tracked separately).

### Fixed

- **Fixed a long-standing operator-precedence bug in the "donut" sector effect that could misbehave (or crash) on hand-crafted donut sectors (DOOM-0138).**

- **Ultimate Doom now shows the correct per-episode sky (SKY1-SKY4) instead of always the E1 sky (DOOM-0139).**
  The sky picker compared mission-pack values against the game-mode field;
  because they overlap numerically, retail (Ultimate Doom) was wrongly
  forced onto the Doom II map-range sky (always SKY1). Fixed to test the
  mission field, so E2/E3/E4 get SKY2/SKY3/SKY4 as intended.

- **Silenced the flood of "V_DrawPatch: bad patch (ignored)" warnings at startup and on 4K/widescreen HUD compositing (DOOM-0137, DOOM-0171).**
  The view-border bezel and widescreen status-bar fill legitimately draw
  UI art past the 320-wide low-res framebuffer; those patches were already
  ignored (the frame renders correctly), but each printed two warning lines
  — dozens at startup, hundreds at 4K. The diagnostic is now capped at the
  first few occurrences with a suppression note. Log-hygiene only.

## [0.4.0] - 2026-07-16

### Added

- **Activated switches/buttons emit a faint coloured glow (red buttons glow red).** (DOOM-0082)
  When you press a lit button or switch, it gives off a soft glow in its own colour — a red button casts a faint red light — instead of staying flat.

- **Armour pickups' green glowing eyes emit a faint green glow in the path tracer.** (DOOM-0157)
  The armour pickups have little green glowing eyes; those should cast a soft green glow when you are near them, instead of looking flat — they do not glow right now.

- **Game-select boot menu: choose DOOM 1 or DOOM 2, switch back without relaunching by hand.** (DOOM-0060)
  When both DOOM 1 and DOOM 2 are installed, a startup chooser lets you pick which to play, and you can switch games mid-session from the main menu without relaunching by hand. The app remembers the last game you played and defaults to it next launch. If only one game is installed it boots straight in.

- **Name the gamepad confirm button in the Quit prompt, per controller family.** (DOOM-0161)
  The "quit?" box now tells controller players which button to press to confirm, and shows the right name for their pad — "A" on an Xbox pad, "X" on a PlayStation pad.

- **Answer the Quit (and other yes/no) confirmation prompts with the gamepad.** (DOOM-0160)
  You can now confirm "Quit Game" with the controller instead of having to reach for the keyboard's Y key — the same button you use to pick the menu item confirms the prompt.

- **Announce a found secret with an on-screen message + a distinct sound (all renderers).** (DOOM-0158)
  Stepping into a secret area now shows "A secret is revealed!" centred on screen in bright yellow and plays a distinct chime, in all three renderers (Classic, Solid, Ultra) — previously secrets were only revealed in the end-of-level tally.

### Changed

- **Render tier drives the ray-tracing default so Solid is the fast raster original view.** (DOOM-0169)
  Picking the "Solid" graphics mode now gives the fast, classic-looking view instead of secretly running the heavy ray-traced renderer — so it's smooth. "Ultra" is the ray-traced one. You can still flip ray-tracing on/off within a mode with the ~ key.

- **3D renderer defensive-hardening bundle (indie-review deferred items).** (DOOM-0073)
  Defensive hardening of the 3D renderer against corrupt or pathological (non-stock) level data — cap-carve buffer-overflow guard, per-frame texture-index bounds, sprite-rotation int overflow fix at the far map edge, a mid-session overlay-resize guard, and checked results on the load-bearing Vulkan setup calls. No change to normal play.

- **3D renderer tiers are now gated on descriptor-indexing support at probe time (DOOM-0059)**
  On a GPU that lacks the Vulkan 1.2 descriptor-indexing features the bindless
  material path needs, the menu now stays on Classic instead of erroring out
  when a 3D mode is selected. The probe checks the same four features device
  creation requires, so an unsupported GPU is never offered Solid/Ultra.

### Fixed

- **Render the DOOM sky in the ray-traced view (no more see-through floating geometry).** (DOOM-0141)
  In the Ultra/Solid ray-traced view the sky was a hole, so distant buildings floated in mid-air and the sky showed as flat blue instead of the mountains you see in Classic. This makes the sky a solid backdrop again.

- **Alpha-test two-sided masked mid-walls (grates/fences) in the ray-traced view so you can see through them.** (DOOM-0163)
  In the ray-traced view, see-through grates and fences look like solid walls; make them see-through like they are in the classic and raster views.

- **Title-screen music sometimes silent on the very first launch, plays on the next.** (DOOM-0165)
  Sometimes when you first open the game there's no menu music, but if you quit and open it again the music plays fine. Track down why the first launch occasionally starts silent.

- **Fix the DOOM-0060 game-select Windows cross-build (windows.h `boolean` clash).** (DOOM-0166)
  The DOOM 1 / DOOM 2 chooser could not be compiled for Windows at all — this fixes that so it can be tested on Windows.

- **Draw the DOOM-0141 sky occluder in the raster view too, so distant geometry stops floating there.** (DOOM-0162)
  The raster 3D view (Solid tier / ~ toggle) now hides distant geometry behind the sky the same way the ray-traced view does, so far-off buildings no longer appear to float. The DOOM-0141 sky occluder mesh is drawn depth-tested in the raster pass via a new world-space sky-dome flag, and the DOOM-0143 below-horizon fog fade is mirrored into the raster sky shader.

- **Seam (black line + white sliver) where the RT sky cap meets a wall top.** (DOOM-0143)
  With the new ray-traced sky, a thin dark line and a small bright sliver can show right where a wall meets the sky.

## [0.3.0] - 2026-07-01

### Added

- **Restored the subtle pitch variation on repeated sound effects** (DOOM-0156)
  Repeated sounds (gunshots, etc.) again vary slightly in pitch like classic DOOM, instead of sounding identical every time. Built on demand so it costs little memory.

- **Switch weapons with the mouse wheel and the gamepad D-pad** (DOOM-0153)
  Scroll the mouse wheel up/down, or press the controller D-pad left/right, to cycle to the next/previous weapon you own. Works like tapping the number keys (so it's safe in demos and multiplayer).

- **Widescreen and Fill Screen display toggles in the Renderer menu (DOOM-0147 Part C)** (DOOM-0147)
  Two persisted options (Options -> Renderer): "Widescreen" turns the authentic Hor+ widescreen on or off (Off forces classic 4:3 even on a wide monitor; takes effect on restart), and "Fill Screen" stretches the picture to fill the whole monitor, removing the black bars on displays whose shape isn't 4:3 (applies instantly). Both are saved to ~/.doomrc. Defaults reproduce the prior behaviour exactly.

- **Authentic widescreen (Hor+) for the Classic software renderer (DOOM-0147 Part B)** (DOOM-0147)
  On a display wider than 4:3 the Classic renderer now shows MORE of the level
  to the left and right instead of stretching the 4:3 picture. The view width is
  chosen at startup from the real display aspect; the projection keeps DOOM's
  vanilla vertical proportions and per-column angle, so it still feels like the
  original. UI art and the status bar stay centred. Displays at 4:3 or narrower
  (e.g. 5:4 1280x1024) render authentic 4:3 unchanged — a provable no-op there.
  Internally SCREENWIDTH became a runtime value (view-width arrays now sized at
  the MAXWIDTH cap). Builds clean on Linux and Windows; awaiting visual
  confirmation on a 16:9 display. Part C (a 4:3<->Widescreen menu toggle) follows.

### Changed

- **Sound effects are much louder / the SFX slider now spans its full range** (DOOM-0047)
  Effects were far too quiet relative to music (the old mixer capped them at ~12%). The SFX volume slider now scales effects from silent to full, and centred sounds (including all menu blips) play at full volume, so effects balance the music properly. Adjust the two sliders to taste.

- **Mouse now turns only — it no longer moves the player forward/back** (DOOM-0154)
  Moving the mouse up/down no longer walks the player; the mouse only turns left/right. Use the arrow keys or WASD to move.

- **Gamepad remap: flashlight on D-pad Up, L1 is Run again** (DOOM-0153)
  The controller D-pad is now the weapon/flashlight pad in-game (left/right change weapons, up toggles the flashlight), and L1 goes back to being a Run button. The D-pad still navigates menus.

- **Widescreen now auto-detects the display and defaults off on non-widescreen screens** (DOOM-0147)
  On a 4:3 or 5:4 monitor (where widescreen has no effect), the Widescreen option now correctly reads Off instead of a misleading On. Displays wider than 4:3 keep the saved preference (on by default).

- **Widescreen intermission (level-end) screens fill the sides instead of showing stale pixels** (DOOM-0151)
  The "level finished" and "entering" map screens now extend their background to the edges on a widescreen display, matching the title and HUD. No change at 4:3.

- **Widescreen HUD sides now continue the grey status bar instead of black bars** (DOOM-0151)
  The strips either side of the centred status bar are filled by extending the bar's own edge, matching the title-screen treatment. No change at 4:3.

- **Widescreen title/menu screens fill the sides instead of showing black bars** (DOOM-0151)
  On a display wider than 4:3, the title, credits, help and menu-background screens now extend their own edges outward to fill the black side strips, so they look intentional rather than pillar-boxed. Uses only the game's own on-screen pixels (no added art). No change at 4:3. Intermission and finale screens still to follow.

- **The menu now shows the plain DOOM title behind it, not the attract-loop credits**
  Opening the menu while the credits/help screen was showing put red menu text over red credit text and was hard to read. The menu now always draws the plain TITLEPIC behind it and pauses the title/demo cycle until you close the menu.

- **Rebalanced audio so sound effects are no longer drowned out by music: the music volume ceiling is lowered (quieter at every slider position) and new installs default to full sound-effects volume.** (DOOM-0047)

### Fixed

- **Sound effects on Windows: play them through SDL2_mixer like the music** (DOOM-0047)
  Rewrote the effects engine to play each sound as an SDL2_mixer chunk on the same audio device as the music (the approach Chocolate Doom uses), replacing a hand-rolled mixer that was near-silent on Windows. Effects loudness is calibrated to match the previous Linux behaviour. No change expected on Linux.

- **Sound effects silent on Windows (take 2): mix effects into the music device** (DOOM-0047)
  The game opened two separate audio devices — one for effects, one for music — and on Windows the effects device barely produced output. Effects now play through the same (working) device as the music, so they're audible on Windows. Music and Linux behaviour are unchanged.

- **Sound effects nearly silent on Windows** (DOOM-0047)
  The effects mixer ran at 11025 Hz, which SDL's Windows (WASAPI) audio backend resamples badly to near-silence. The mixer now outputs at 44100 Hz (the common native rate, matching the music), so effects play at full volume on Windows. Pitch and Linux behaviour are unchanged.

- **Music played at full volume until the volume slider was touched (and drowned the SFX on Windows)** (DOOM-0047)
  The saved music volume wasn't re-applied when a track actually started, so SDL2_mixer's MIDI backend (on Windows) played it at maximum until you nudged the slider -- which also made the sound effects seem far too quiet. The volume is now applied every time music starts.

- **Grey squares covered parts of the HUD in widescreen** (DOOM-0147)
  Status-bar numbers/icons were drawn shifted for widescreen but their background was cleared at the old position, leaving grey rectangles over adjacent readouts (ammo, arms). The clear now follows the shifted position.

- **Floor and ceiling textures swam relative to walls in widescreen (Classic renderer)** (DOOM-0147)
  On a widescreen display the flat (floor/ceiling) texture scale didn't match the widened field of view, so floors appeared to slide as you moved. Now locked to the same 4:3 reference the rest of the view uses. No change at 4:3.

- **Crash ("Bad V_CopyRect") when starting a level in widescreen with the HUD on** (DOOM-0147)
  The status-bar draw copied to a shifted position on a widescreen screen, which tripped an over-strict internal bounds check and aborted the game the moment a level loaded. The check now measures against the real (wider) screen, so widescreen play works with the HUD visible. No effect at 4:3.

- **The Screen Size slider can no longer be raised high enough to hide the in-game HUD; the status bar now always stays on during play.** (DOOM-0148)

- **Classic renderer now presents at authentic 4:3 instead of a stretched 16:10, so the picture has correct proportions and fills a 4:3 monitor (title and menu screens too).** (DOOM-0147)

## [0.2.0] - 2026-06-30

### Added

- **Player flashlight (headlamp), toggled by F or gamepad L1 (DOOM-0044)**
  A camera-mounted spotlight aimed along the view, toggled with F or gamepad
  L1 and persisted in the config. In Ultra (path-traced) it casts real
  ray-traced shadows; in Solid (raster 3D) it lights a cone with distance
  falloff. Same session: the path tracer's dynamic lights gained a near-field
  softening so they no longer blow out at point-blank range, the SVGF temporal
  denoiser's anti-ghosting was fixed so a light switching off no longer
  lingers, and the muzzle flash was brightened to light the surrounding room.

- **Ultra ambient floor: path-traced rooms marked bright by the level designer no longer go pitch black (DOOM-0043)**
  The path tracer now adds a gentle ambient term scaled by each surface's DOOM
  sector lightlevel, so a sector the mapper lit brightly reads as lit even when it
  holds no emissive lamp texture, while dark sectors stay dark. Applied as a floor
  under the baked GI (max, not add) so already-lit rooms are unchanged. Ultra-only
  (Solid keeps its pitch-black rooms — the flashlight is its answer). Brightness is
  an inline tunable pending playtest.

- **User-adjustable brightness slider for the path-traced (Ultra/denoiser) view.** (DOOM-0096)
  The ray-traced view looked a little dark. Add a Brightness slider to the Renderer settings menu so you can dial it to taste; it now defaults a touch brighter.

- **Temporal upscaler (TAAU) for the Ultra path tracer — DOOM-0009 build step 6-d phase 1** (DOOM-0009)
  The denoised path-tracer view can now render below display resolution and reconstruct a full-resolution image by accumulating sub-pixel-jittered frames (a custom temporal anti-aliasing upsampler). Adds the jitter, motion-vector, and menu plumbing the later FSR 2 / FSR 3.1 backends will share. New Options -> Renderer sub-menu: Renderer, Upscaler (Off / TAAU), Render Scale (100/75/67/50%); defaults to Off, so the existing image is unchanged until enabled.

- **Add a 3D wireframe debug view, toggled by the gamepad Share button.** (DOOM-0077)
  Draws the world and sprites as wireframe over a filled sky in Solid/Ultra to show what the renderer builds; no effect in Classic. Start alone now opens the menu.

- **Reflect runtime wall/flat texture changes in the 3D mesh (switches, animated textures).** (DOOM-0066)
  In the 3D renderers a pressed switch doesn't light up and animated surfaces (screens, slime) don't animate, because the 3D world bakes each surface's picture in once.

- **Map the controller Triangle (Y) button to toggle the automap.** (DOOM-0063)
  Press Triangle on the PS4 pad to open the map; press it again to close it.

- **Let the controller Circle (B) button close an open menu.** (DOOM-0056)
  Circle on the controller now backs out / closes the menu, like Start does.

- **Convert the renderer to true 3D.** (DOOM-0008)
  Replace DOOM's fake-3D trick with a real 3D engine.

- **Optional on-screen FPS counter with selectable corner placement (DOOM-0046)**
  An Options "FPS:" item cycles Off / Top-Left / Top-Centre / Top-Right,
  persisted in the config. Drawn with the small HUD font into the 320x200
  screen buffer, so it appears under every renderer (Classic, Solid, Ultra).
  Measured as a half-second rolling average via a new wall-clock millisecond
  timer.

- **Add game controller (gamepad) support.** (DOOM-0038)
  Plug in a controller and play: left stick moves and strafes, right stick turns, the triggers and face buttons fire, open doors and run, and Start opens the menu. Reuses DOOM's original joystick handling so the menus and controls just work; controllers can be plugged in and out while playing.

- **Add a Windows build target.** (DOOM-0006)
  Produce a version that runs on Windows so friends can play it.

- **Keep the classic 2.5D renderer selectable alongside the 3D renderer.** (DOOM-0026)
  When the new 3D renderer arrives, you'll still be able to switch back to the original DOOM look from the main menu - both renderers ship in the same build.

- **Render the classic view at 640x400 (hi-res).** (DOOM-0027)
  The picture is now drawn at double the internal detail (640x400 instead of 320x200), so walls, floors and monsters look crisp instead of blocky when the window is enlarged - the classic DOOM look is unchanged, just sharper. Built from a design spec hardened through 6 cold-eyes review loops; the 320x200 UI art (status bar, menus, HUD, intermission, finale) is integer-doubled to match. (Code-complete and building clean; pending an in-game play-test.)

### Changed

- **Resample omnidirectional sprite lights with RIS so the path tracer casts one shadow ray instead of one per light.** (DOOM-0120)
  The Ultra path tracer's sprite-light loop now uses Resampled Importance Sampling (the cheap end of the ReSTIR family): it weighs every surviving candidate light, keeps one by weighted-reservoir, and casts a single shadow ray on the survivor — instead of a shadow ray per light. Frame time is now effectively independent of how many glowing props are on screen (measured ~flat from 22 to 40 sprites), and the worst-case is faster than before. No cross-frame reservoir is kept, so it stays light on AMD RDNA2 registers; the temporal upscaler and denoiser absorb the single ray's noise. The estimator is provably unbiased against the previous per-light sum, and the old dim-sprite cull (with its small one-sided bias) is removed.

- **REJECT-lump light culling for NEE (cheap-ladder step 1).** (DOOM-0119)
  Ultra path tracer skips glowing-sprite lights in rooms a surface
  can't see (via the WAD REJECT visibility lump), before casting their
  shadow rays. At 50% render scale in a light-heavy multi-room scene the
  megakernel now dips to ~9 ms (51 fps spikes) where cross-room lights
  are culled, up from the ~37-46 fps DOOM-0090 baseline.

- **Smooth camera between game tics in the 3D renderers — render rate is no longer capped at the 35 Hz game tick** (DOOM-0048)
  DOOM's world updates 35 times a second; the 3D view now interpolates the camera between those updates so walking and turning look smooth at any frame rate above 35 FPS, instead of stepping at 35. The simulation itself is untouched (so demos and multiplayer stay identical), and Classic mode still renders locked to the tick.

- **Ultra now boots playable by default (TAAU upscaler at 50% render scale) instead of at native resolution** (DOOM-0090)
  Fresh installs start Ultra the way it's actually playable (~35-42 FPS on a mid GPU) rather than ~8 FPS at native; existing saved settings are untouched and the scale is still adjustable in Options -> Renderer. Also trimmed the denoiser's coarsest filter pass (5->4) to shave its cost with minimal visual change.

- **Ultra path tracer runs markedly faster in light-heavy rooms (~20s → 35-42 FPS on an RX 6600 at the same 50% render scale)** (DOOM-0090)
  Skips shadow rays for sprite lights too far or dim to add visible light, instead of tracing one per glowing prop per pixel. The win grows with how many glowing props are in view. Plus a new on-screen per-pass GPU profiler (the \ key) used to find the hotspot.

- **Ultra now boots into the denoised path-traced view and remembers your view choice between sessions** (DOOM-0116)

- **Compact the static world BLAS to reclaim ray-tracing acceleration-structure memory** (DOOM-0091)
  The per-level world BLAS is now built with ALLOW_COMPACTION and copy-compacted into a right-sized acceleration structure at load, reclaiming the worst-case build padding (a 20-50% VRAM win that scales with large WADs). ALLOW_UPDATE is kept so moving doors/lifts still refit on the compacted structure.

- **Smooth (pixel-art-aware) upscaling of the 2D title/HUD/menu overlay in the 3D renderers.** (DOOM-0089)
  The menus and title screens now look smooth instead of blocky when shown over the 3D view.

- **Print clear WAD-placement guidance when no IWAD is found.** (DOOM-0040)
  If no game data file is found, the game now tells you exactly where to put a WAD instead of a cryptic error.

- **Launch in fullscreen by default, with -windowed to opt out.** (DOOM-0039)
  The game now opens fullscreen straight away; pass -windowed if you'd rather have a window.

- **Replace obsolete alloca() in r_data.c and w_wad.c with C99 VLAs (bounded buffers) and checked heap allocations (untrusted WAD-driven sizes), so a hostile lump count fails gracefully instead of overflowing the stack** (DOOM-0034)

- **Mark I_Error as _Noreturn.** (DOOM-0023)
  Tells the compiler that the fatal-error function never returns, so it can optimise better and reason correctly about the code that runs after a fatal-error guard.

### Fixed

- **M_QuickLoad sprintf can overflow tempstring[80] (-Wformat-overflow).** (DOOM-0097)
  A harmless-looking quick-load confirmation message could, with a long savegame name, write past the end of a fixed text buffer — a latent crash/corruption risk flagged by the compiler.

- **Draw the 2D presentation layer (HUD, menu, FPS, weapon) over the path-traced view.** (DOOM-0094)
  In the ray-traced view you currently see only the world — no menu, HUD, FPS counter or your gun. Bring those back so it's a real playable view, not a bare diagnostic.

- **3D renderer: use a per-swapchain-image present semaphore** (DOOM-0079)
  The Vulkan present-completion signal (renderFinished semaphore) was shared
  across frames, so a queue submit could re-signal it while a prior present
  still held it (a validation error caught once the Khronos validation layer
  was installed). Now one semaphore per swapchain image, indexed by the
  acquired image — no behaviour change on screen, but technically correct.

- **Fix the sky rendering a black band across distant outdoor views in the 3D back-ends.** (DOOM-0076)
  The sky shader squashed the panorama into the top half of the screen and clamped everything below centre to the texture's dark bottom row; it now maps the sky at DOOM's fixed scale with the horizon at screen centre and wraps instead of clamping, matching Classic.

- **Guard the Vulkan surface-format query against a zero count / dropped result.** (DOOM-0071)
  On an unusual graphics driver the renderer could read invalid memory while picking a display format at startup; now it checks properly and fails loudly instead.

- **Faithful 3D lighting — ceilings no longer render black in Solid/Ultra (DOOM-0069)**
  Removed a non-canonical directional key light from the mesh fragment shader. Classic DOOM shades by sector light + distance only, so floors and ceilings at the same light/distance now match; previously down-facing ceilings were darkened ~40% and went black in dim sectors (the courtyard-overhang band).

- **Stray distant floor/ceiling planes in the 3D outdoor view.** (DOOM-0065)
  In the 3D renderers a dark slab appears across the distance outdoors where Classic shows open sky.

- **Build flush lift/step shaft walls in the 3D mesh so they appear when the lift travels.** (DOOM-0068)
  In the 3D renderers a lift shaft wall was missing (you could see through it) until the lift moved; now it's there like Classic.

- **Stop door/lift textures stretching and squashing as they move in the 3D mesh.** (DOOM-0067)
  In the 3D renderers a moving door/lift stretched its texture open and squashed it closed; now the texture stays put as the surface slides, like Classic.

- **Automap renders blank/frozen in the 3D back-ends (Solid/Ultra).** (DOOM-0064)
  The in-game map is blank in the 3D renderers and only updates in Classic; needs a runtime probe to finish diagnosing.

- **Draw the upper wall above an outdoor doorway in the 3D mesh (sky-ceiling guard fix).** (DOOM-0062)
  In the 3D renderers the wall above DOOM's outdoor exit door was see-through; now the lintel renders like Classic.

- **Port DOOM wall texture pegging into the 3D mesh (fixes vertically-misaligned uppers and switches).** (DOOM-0061)
  In the 3D renderers a wall switch's button graphic was sliding out of view; now textures line up vertically like Classic.

- **Fix in-game menu text ghosting in the Classic renderer (hi-res).** (DOOM-0053)
  In Classic mode, menu pages smear over each other as you navigate.

- **Close black gaps in floor/wall geometry near doorways in the 3D view.** (DOOM-0052)
  Some doorways show black wedges where floor/wall should be.

- **Fix mid-game renderer switching (blank 3D world, Classic ghosting).** (DOOM-0051)
  Switching renderers during play broke the view; now rebuilt cleanly.

- **Animate moving sectors (doors, lifts, floors, crushers) in the 3D view.** (DOOM-0049)
  Doors and lifts don't visually move in 3D mode yet.

- **Classic hi-res floors no longer smear or crash (DOOM-0055)**
  At the sharper 640x400 resolution the floor and ceiling could smear during
  movement or close the game; the renderer's floor/ceiling row tracking is now
  widened to handle the taller picture (the classic 1997 limitation it warned
  about). Fixes the floor rendering and the windowed-mode crash.

- **Menu now shows when booting straight into a 3D renderer (DOOM-0045)**
  Launching directly into the Solid/Ultra 3D renderer previously showed a
  blank screen with no title or menu until a level loaded; the 2D menu now
  composites over the 3D view from the first frame.

- **Sound effects no longer drowned out by the music (DOOM-0047)**
  Music plays on a separate, louder audio device than the sound effects;
  its volume is now capped so effects stay audible underneath it.

- **Fix DOOM-0027 hi-res scaling regressions: small view window and mispositioned weapon sprite.** (DOOM-0041)
  In the new sharper (640x400) mode the 3D view was a small square in the middle of the screen and the gun drifted up to the centre; both now sit and scale correctly.

- **Initialise VulkanState::viewProj in the 3D renderer back-end.** (DOOM-0037)
  Make sure a camera matrix in the new 3D renderer always starts with a known value.

- **Fix the standalone sndserv build by adding the missing <string.h> include to soundsrv.c** (DOOM-0036)

- **Fix signed/unsigned printf/scanf format-specifier mismatches in the serial/IPX multiplayer drivers (flatadr, uart)** (DOOM-0035)

- **Pass a literal format string to printf for the dev/CD-ROM banners.** (DOOM-0033)
  Tidies up two startup messages so they print safely.

- **Guard unchecked heap allocations against out-of-memory null-deref.** (DOOM-0032)
  If the game can't get memory it now exits with a clear message instead of crashing.

- **Loading a savegame written by a different DOOM version no longer leaks the file buffer on the rejected-version path.** (DOOM-0031)

- **Playing back a demo recorded by a different DOOM version no longer crashes — it skips the demo and returns to the title screen (or exits cleanly for an explicit -playdemo/-timedemo).** (DOOM-0030)

- **Fix undefined order-of-evaluation in sndserv's strupr.** (DOOM-0029)
  Tidied a tiny string-uppercasing routine in the standalone sound server that relied on undefined C behaviour, so it now works reliably on any compiler.

- **Fix an off-by-one out-of-bounds read in the menu/finale font renderer.** (DOOM-0028)
  A stray character in on-screen text could make the game read one slot past the end of the font table; now it's skipped cleanly like any other non-font character.

- **Stop leaking the candidate IWAD path strings in IdentifyVersion.** (DOOM-0025)
  Tidies up the data-file search at startup so the small scratch strings it builds while hunting for your DOOM .wad are no longer left dangling in memory.

- **Harden the config-file parser against an over-long line.** (DOOM-0024)
  A corrupt or hand-edited config file with a very long line can no longer overflow an internal buffer and crash the game.

- **Print pointers with %p instead of %lx in s_sound debug output.** (DOOM-0022)
  A cosmetic fix to the debug logging so memory addresses print correctly on 64-bit builds.

- **Fix off-by-one ammo-type bounds check in P_GiveAmmo.** (DOOM-0021)
  Corrects a boundary test on ammo types so an edge value can't read past the end of the ammo array.

- **Add the missing mobjinfo bounds guard in P_RespawnSpecials.** (DOOM-0020)
  Hardens the item-respawn code against an out-of-bounds read if a queued item has an unrecognised type.

- **Fix level-load reset clearing pointer size instead of the mouse/joy button arrays.** (DOOM-0019)
  On each new level the game tried to wipe the mouse and joystick button state but only cleared a sliver of it, so a button could appear stuck for a moment after a level loads.

- **Fix undefined behaviour in the event-queue ring increment.** (DOOM-0018)
  Fixes a hidden flaw where the input-event counter was updated in a way modern compilers are allowed to mishandle - it could silently drop or scramble keypresses on a new compiler.

### Security

- **Clamp atlas tile width so a crafted-WAD wide texture can't overrun the atlas.** (DOOM-0072)
  A specially-crafted level file with an unusually wide texture could corrupt memory while building the 3D texture sheet; the width is now capped so it crops instead.

- **Bound the -record demo-name to prevent a buffer overflow (DOOM-0070)**
  A -record command-line name longer than 27 characters overflowed the fixed 32-byte demoname buffer (strcpy+strcat). G_RecordDemo now uses snprintf to bound and NUL-terminate the name.

## [0.1.0] - 2026-06-12

First playable release: id Software's 1997 DOOM engine building and running on
modern 64-bit Linux through SDL2, now with music, a fixed save system, and
quality-of-life input and windowing improvements. A Linux (x86-64) build is
attached; the Windows build and a fully self-contained package come later.

### Added
- **Play the in-WAD music as clean General MIDI.** (DOOM-0016)
  Turns on DOOM's soundtrack — title screen, every level, the intermission and end screens — rendered as smooth, modern General MIDI. Sound effects are untouched.

- **Add a -iwad switch and detect Ultimate Doom by content.** (DOOM-0015)
  Pick which game to run with -iwad <file>, so DOOM 1 and DOOM 2 can share one folder. A doom.wad that is Ultimate Doom now correctly offers all four episodes.

- **Make the game window larger, resizable, and fullscreen-capable.** (DOOM-0014)
  Opens at a bigger size, can be resized by dragging, and runs fullscreen with -fullscreen. (The picture is bigger; the internal detail is still the original 320x200 — true high-resolution rendering is a separate Phase 2 job.)

- **Add WASD movement keys alongside the arrow keys.** (DOOM-0013)
  Lets you move with the modern W/A/S/D keys — W/S walk, A/D step sideways — not just the arrow keys.

- Project documentation and standards tree (`CLAUDE.md`, `README.md`,
  `docs/standards/`).
- `ROADMAP.md` with the three-phase plan: Foundations, Build & Modernise,
  and The Spin (the 3D / ray-tracing renderer overhaul).

### Changed

- **Replace legacy X11 video & sound with SDL2.** (DOOM-0004)
  Swap the ancient display/sound code for a modern, cross-platform layer.

### Fixed

- **Fix savegame crash by giving saves a real heap buffer.** (DOOM-0017)
  Saving a game no longer corrupts memory or crashes — the save data now gets its own properly-sized space instead of being squeezed into the video screen memory.

- **Get linuxdoom-1.10 compiling on modern 64-bit Linux.** (DOOM-0003)
  Fix the 1997 code so today's compiler can build it.

[Unreleased]: https://github.com/milnet01/DOOM_Ants/compare/v0.9.0...HEAD
[0.9.0]: https://github.com/milnet01/DOOM_Ants/compare/v0.8.0...v0.9.0
[0.8.0]: https://github.com/milnet01/DOOM_Ants/compare/v0.7.4...v0.8.0
[0.7.4]: https://github.com/milnet01/DOOM_Ants/compare/v0.7.3...v0.7.4
[0.7.3]: https://github.com/milnet01/DOOM_Ants/compare/v0.7.2...v0.7.3
[0.7.2]: https://github.com/milnet01/DOOM_Ants/compare/v0.7.1...v0.7.2
[0.7.1]: https://github.com/milnet01/DOOM_Ants/compare/v0.7.0...v0.7.1
[0.7.0]: https://github.com/milnet01/DOOM_Ants/compare/v0.6.0...v0.7.0
[0.6.0]: https://github.com/milnet01/DOOM_Ants/compare/v0.5.0...v0.6.0
[0.5.0]: https://github.com/milnet01/DOOM_Ants/compare/v0.4.0...v0.5.0
[0.4.0]: https://github.com/milnet01/DOOM_Ants/compare/v0.3.0...v0.4.0
[0.3.0]: https://github.com/milnet01/DOOM_Ants/compare/v0.2.0...v0.3.0
[0.2.0]: https://github.com/milnet01/DOOM_Ants/compare/v0.1.0...v0.2.0
[0.1.0]: https://github.com/milnet01/DOOM_Ants/releases/tag/v0.1.0

---

DOOM_Ants is a GPL-v2 derivative of id Software's DOOM source code
(released 1997-12-23).
