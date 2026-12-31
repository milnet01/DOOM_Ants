# What "done" means for DOOM_Ants

Genre: prose

**Draft, 2026-12-31. It binds nothing until the user approves it (DOOM-0352).**

DOOM_Ants is done when a stranger can download it, play DOOM in it, and find that it still
feels like DOOM, looks as its three tiers promise, and runs smoothly. That release is 1.0.0.

Each sign below says what must be true and how to check it. A person judges looks and feel;
a tool judges the rest.

| # | Sign | How to check it |
|---|---|---|
| 1 | **It plays like DOOM.** Moving, shooting and monsters feel as they do in the original. | The user plays E1M1 to E1M8 in Classic and again in Solid, and names nothing that feels wrong. |
| 2 | **Classic looks like the 1990s game.** | The user compares Classic with the original game at the same five spots. `scripts/look_check.py` then guards the approved pictures. |
| 3 | **Solid still looks like DOOM; Ultra looks like a new game in the same places.** | The user sees the same five spots in Classic, Solid and Ultra side by side, with ray tracing off and on, and approves each. |
| 4 | **Light is alive.** A shot lights up the room, and a flickering lamp makes its surroundings flicker. | In a dark room, take a picture during a shot and one just before, in Solid and Ultra, ray tracing off and on. Walls away from the gun are brighter in the first. Do the same beside a flickering lamp. |
| 5 | **It runs smoothly.** Classic holds 35 frames a second, the rasterised views 60, the ray-traced views a steady 30. | On the RX 6600, on a 3840x2160 screen at render scale 50: one minute of play on each of E1M1, E3M1, MAP01 and MAP15. The middle frame meets the floor, and no more than 1 frame in 100 takes over twice its time. |
| 6 | **The whole game can be played.** | Every map of DOOM and DOOM II loads in all three tiers. One full episode is played from start to finish, saving and loading on the way. |
| 7 | **Strangers can run it.** | One person on Windows and one on Linux, neither a developer of it, use only the README to download it, add a `.wad`, play a level with sound and music, save, quit, and load that save. |
| 8 | **Nothing known is broken.** | No open fix or security item is left on the roadmap for 1.0.0 or earlier. The tests and the push gate pass. |

## Not needed for done

- Ray tracing at 60 frames a second. It stays a goal (DOOM-0279).
- HD art on every surface. Where Ultra has none, it shows DOOM's own.
- Any roadmap item planned for after 1.0.0.

## Where the details live

The frame-rate floors belong to [the performance standard](standards/performance.md), and
what each tier promises to [`CLAUDE.md`](../CLAUDE.md). If one of them changes, change this page with it.
