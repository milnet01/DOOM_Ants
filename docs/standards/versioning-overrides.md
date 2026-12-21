# Versioning — DOOM_Ants's answers

Genre: standard

Which version number a release gets is the machine-wide versioning standard,
`~/.claude/standards/versioning.md`: its levels, its `0.x` shift and its
`-rc.N` pre-release spelling. That standard asks each project two questions it
will not answer itself. This file answers them for DOOM_Ants, and says how the
roadmap's planned release headings follow the numbers. Decided by the user
2026-09-28.

## Breaking surfaces

A change is breaking when a player who upgrades has something that used to work
stop working. In DOOM_Ants that is, most often, a change to one of these:

- **Saved games.** A save that loaded in the previous release is refused or
  misread. The signature in `save_signature.h` refuses a save whose archived
  structs changed size; a change that keeps every size is misread instead.
  Either way, any change to an archived struct is breaking. So is moving
  where saves are written — today a bare `doomsavN.dsg` in the folder the game
  was started from, or `c:\doomdata\` under `-cdrom` — because a player's
  existing saves would seem to vanish.
- **The settings file.** A `.doomrc` key is removed or renamed, or a value
  means something different, so a player's setting is lost or misread; or the
  file moves from where it is read today (`.doomrc` in `$HOME`, or
  `%USERPROFILE%` on Windows; `c:/doomdata/default.cfg` under `-cdrom` on Windows), so
  every setting seems lost.
- **Command-line options.** An option is removed or renamed, or its meaning
  changes. Out of scope: options that only a developer build (`make DEV=1`)
  accepts, and the self-tests (`-rtverify`, `-shotverify`, `-shotcompare`,
  `-bootsmoke`).
- **Recorded demos.** A demo recorded on the previous release plays back
  differently. Treat any change to the game simulation as this, unless one
  demo recorded on the previous release, exercising the changed code, plays
  back unchanged.
- **Game data.** A WAD or add-on that loaded before is refused.
- **Network play.** A way of starting or joining a network game stops working.
- **Default controls.** A key or gamepad button does something else by
  default.
- **What the game needs to run.** A machine that ran a render tier can no
  longer run it: a raised Vulkan or GPU-feature floor, or a raised operating
  system floor for the Linux or Windows download.

A surface missing from this list is still a surface (`versioning.md` § 3).

## What makes it 1.0

The release cut from the roadmap's `1.0.0` heading is `1.0.0`, whatever level
its changes would otherwise give. Until then every stable release is `0.x`.

## Planned release headings

The roadmap names its planned releases by version, but a release's number is
read from its changes when it is cut. So a planned heading's number is a queue
label, not a promise:

- Planned headings are cut in order: a release is cut from the earliest planned
  heading, and only once it holds no planned or in-progress item. That heading
  is renamed to the number its release got.
- A release cut between headings — a hotfix — gets a new heading of its own.
- At every cut, each item shipped since the last release moves under that
  release's heading.
- If a cut's number equals a later heading's label, that heading and every
  heading after it move up one MINOR. The `1.0.0` heading never moves: a `0.x`
  shift stops before it.
