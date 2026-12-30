#!/usr/bin/env python3
"""Play DOOM_Ants from a written script, and take pictures and readings on the way.

The script becomes an ordinary demo, which the engine plays back one tic a picture, so
the same script gives the same run every time and in every view (DOOM-0425). It needs a
developer build: make DEV=1 O=linux-dev.

Usage:  play_script.py <script> <outdir> [options] [-- extra engine arguments]
        play_script.py <script> --demo <out.wad>      write the demo, run nothing

  --exe FILE     the engine (default linuxdoom-1.10/linux-dev/linuxxdoom)
  --tier NAME    classic (default), solid or ultra, optionally with +rt: ultra+rt
  --iwad FILE    the game data (default wads/doom.wad)
  --size WxH     the private display's size for solid and ultra (default 1920x1080)

One command a line; # starts a comment. A tic is 1/35 of a second.

  map E1M1            or MAP07. First, before any other command. skill 1-5 likewise.
  forward N           run forward for N tics. Also back, left and right (sidestep).
  walk forward N      the same at walking speed; walk takes all four.
  turn left DEG       turn on the spot, in one tic. Whole steps of 360/256 degrees.
  use                 press use: a door, a switch.
  fire N              hold fire for N tics.
  weapon N            change to weapon N, as the number key does.
  wait N              do nothing for N tics.
  shot NAME           keep a picture of this moment as <outdir>/NAME.png.
  expect FIELD OP V   stop with an error unless it holds here. OP: == != < <= > >=
                      FIELD: a column of <outdir>/state.csv, such as health, sector,
                      floor, ceiling, keys (a sum: blue card 1, yellow card 2, red
                      card 4, blue skull 8, yellow skull 16, red skull 32), kills.

-warpto X Y ANGLE as an extra argument starts the script somewhere else on the map.
Exit status: 0 all held, 1 an expect failed or a picture is missing, 2 a bad script.
"""

import argparse
import csv
import operator
import os
import re
import subprocess
import sys

from make_demo_fixture import BT_ATTACK, BT_USE, DEMO_VERSION, DEMOMARKER
from wad import write_pwad

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BT_CHANGE = 4           # d_event.h
BT_WEAPONSHIFT = 3      # d_event.h
# g_game.c's forwardmove[] and sidemove[]: walking, running.
MOVES = {"forward": (25, 50, 0), "back": (-25, -50, 0),
         "right": (24, 40, 1), "left": (-24, -40, 1)}
OPS = {"==": operator.eq, "!=": operator.ne, "<": operator.lt, "<=": operator.le,
       ">": operator.gt, ">=": operator.ge}
FIELDS = {"tic", "state", "episode", "map", "x", "y", "z", "angle", "sector", "floor", "ceiling",
          "health", "armour", "weapon", "ammo", "keys", "kills", "items", "secrets", "monsters"}
MAX_TICS = 35 * 60 * 10
MAX_SECONDS = 1200      # to play one script on a private display
FIRST_SHOT = 2          # tic 1's picture is the screen melting in
TAIL_TICS = 3           # after the last command, so a picture asked for there is presented


class ScriptError(Exception):
    pass


def number(word, low, high):
    """word as a whole number from low to high."""
    if not re.fullmatch(r"-?\d+", word) or not low <= int(word) <= high:
        raise ScriptError("'%s' is not a whole number from %d to %d" % (word, low, high))
    return int(word)


def compile_script(text):
    """(demo bytes, [(tic, name)] pictures, [(tic, line, field, op, value)] checks).

    A tic here is how many have been played, which is the engine's gametic when it draws.
    """
    episode, level, skill = 1, 1, 3
    tics, shots, checks = [], [], []

    def add(count, forward=0, side=0, turn=0, buttons=0):
        if buttons and not tics:
            add(1)      # a level starts with use and fire held down, so tic 1's press is lost
        if len(tics) + count > MAX_TICS:
            raise ScriptError("the script is longer than %d tics" % MAX_TICS)
        tics.extend([bytes([forward & 0xFF, side & 0xFF, turn & 0xFF, buttons])] * count)

    for at, raw in enumerate(text.splitlines(), 1):
        words = raw.split("#")[0].split()
        if not words:
            continue
        verb, args = words[0].lower(), words[1:]
        try:
            run = 1
            if verb == "walk" and args and args[0].lower() in MOVES:
                run, verb, args = 0, args[0].lower(), args[1:]
            if verb in ("map", "skill") and (tics or shots or checks):
                raise ScriptError("%s comes before every other command" % verb)
            if verb == "map" and len(args) == 1:
                m = re.fullmatch(r"E([1-4])M([1-9])|MAP(\d\d)", args[0].upper())
                if not m:
                    raise ScriptError("a map is E1M1 or MAP07")
                episode, level = (1, number(m[3], 1, 32)) if m[3] else (int(m[1]), int(m[2]))
            elif verb == "skill" and len(args) == 1:
                skill = number(args[0], 1, 5)
            elif verb in MOVES and len(args) == 1:
                speed, sideways = MOVES[verb][run], MOVES[verb][2]
                add(number(args[0], 1, MAX_TICS), 0 if sideways else speed, speed if sideways else 0)
            elif verb == "turn" and len(args) == 2 and args[0].lower() in ("left", "right"):
                step = round(number(args[1], 1, 360) * 256 / 360)
                add(1, turn=step if args[0].lower() == "left" else -step)
            elif verb == "use" and not args:
                add(1, buttons=BT_USE)      # it fires on the press, so let go again
                add(1)
            elif verb == "fire" and len(args) == 1:
                add(number(args[0], 1, MAX_TICS), buttons=BT_ATTACK)
            elif verb == "weapon" and len(args) == 1:
                add(1, buttons=BT_CHANGE | (number(args[0], 1, 8) - 1) << BT_WEAPONSHIFT)
            elif verb == "wait" and len(args) == 1:
                add(number(args[0], 1, MAX_TICS))
            elif verb == "shot" and len(args) == 1:
                if not re.fullmatch(r"[\w-]+", args[0]):
                    raise ScriptError("a picture's name is letters, digits, _ and -")
                if args[0] in [name for _, name in shots]:
                    raise ScriptError("two pictures are called %s" % args[0])
                if len(tics) < FIRST_SHOT:
                    add(FIRST_SHOT - len(tics))
                elif shots and shots[-1][0] == len(tics):
                    add(1)                  # one tic has one picture
                shots.append((len(tics), args[0]))
            elif verb == "expect" and len(args) == 3 and args[1] in OPS:
                if args[0] not in FIELDS:
                    raise ScriptError("no field is called %s" % args[0])
                if not tics:
                    add(1)
                checks.append((len(tics), at, args[0], args[1], number(args[2], -10**6, 10**6)))
            else:
                raise ScriptError("not a command: %s" % raw.strip())
        except ScriptError as e:
            raise ScriptError("line %d: %s" % (at, e)) from None
    if not tics:
        raise ScriptError("the script does nothing")
    add(TAIL_TICS)
    head = bytes([DEMO_VERSION, skill - 1, episode, level, 0, 0, 0, 0, 0, 1, 0, 0, 0])
    return head + b"".join(tics) + bytes([DEMOMARKER]), shots, checks


def play(args, shots, wad):
    """Run the engine on the demo; its output goes to <outdir>/engine.log."""
    tier, _, rt = args.tier.partition("+")
    config = os.path.join(args.outdir, "doomrc")
    with open(config, "w", encoding="ascii") as f:
        f.write("renderer\t\t%d\nrt_mode\t\t%d\nrender_scale\t\t100\nrender_scale_dynamic\t\t0\n"
                % (["classic", "ultra", "solid"].index(tier), 2 if rt else 0))     # rendermode_t's order
    command = [args.exe, "-iwad", args.iwad, "-file", wad, "-config", config, "-timedemo", "demo1",
               "-nosound", "-noinput", "-statelog", os.path.join(args.outdir, "state.csv")]
    if rt:
        command += ["-rtview", "6"]
    if shots:
        command += ["-dumptics", ",".join(str(tic) for tic, _ in shots)]
    command += args.extra
    env = dict(os.environ, SDL_AUDIODRIVER="dummy")
    env.setdefault("DOOMASSETDIR", os.path.join(REPO, "assets", "ultra") + "/")
    if tier == "classic":
        env["SDL_VIDEODRIVER"] = "dummy"
    else:
        # A private display with the real graphics card, as in ab_capture.sh.
        command = ["xwfb-run", "-c", "cage", "-s", "\\-geometry", "-s", args.size, "--",
                   "env", "WAYLAND_DISPLAY=doom-none", "SDL_VIDEODRIVER=x11",
                   "timeout", "-k", "5", str(MAX_SECONDS)] + command    # inside, or the engine outlives it
    with open(os.path.join(args.outdir, "engine.log"), "w", encoding="utf-8") as log:
        subprocess.run(command, cwd=args.outdir, env=env, stdin=subprocess.DEVNULL,
                       stdout=log, stderr=subprocess.STDOUT, check=False)


def collect(outdir, shots, checks):
    """Name the pictures, test the checks; True when everything held."""
    good = True
    with open(os.path.join(outdir, "engine.log"), encoding="utf-8", errors="replace") as f:
        if not re.search(r"^Error: timed \d+ gametics", f.read(), re.M):
            print("FAIL the engine did not play the script to its end; see engine.log")
            good = False
    for i, (tic, name) in enumerate(shots, 1):
        made = os.path.join(outdir, "dev-shots", "shot-%04d" % i)
        if not os.path.exists(made + ".png"):
            print("FAIL no picture %s (tic %d)" % (name, tic))
            good = False
            continue
        for ext in (".png", ".txt"):
            if os.path.exists(made + ext):
                os.replace(made + ext, os.path.join(outdir, name + ext))
        print("shot %s (tic %d)" % (name, tic))
    rows = {}
    log = os.path.join(outdir, "state.csv")
    if os.path.exists(log):
        with open(log, encoding="ascii", newline="") as f:
            rows = {int(row["tic"]): row for row in csv.DictReader(f)}
    for tic, line, field, op, value in checks:
        if tic not in rows:
            print("FAIL line %d: no reading at tic %d" % (line, tic))
            good = False
            continue
        got = int(rows[tic][field])
        held = OPS[op](got, value)
        print("%s line %d: %s %s %d (it is %d)" % ("ok  " if held else "FAIL", line, field, op, value, got))
        good = good and held
    return good


def main(argv):
    extra = []
    if "--" in argv:
        cut = argv.index("--")
        argv, extra = argv[:cut], argv[cut + 1:]
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("script")
    p.add_argument("outdir", nargs="?")
    p.add_argument("--demo")
    p.add_argument("--exe", default=os.path.join(REPO, "linuxdoom-1.10", "linux-dev", "linuxxdoom"))
    p.add_argument("--tier", default="classic", choices=["classic", "solid", "ultra", "solid+rt", "ultra+rt"])
    p.add_argument("--iwad", default=os.path.join(REPO, "wads", "doom.wad"))
    p.add_argument("--size", default="1920x1080")
    args = p.parse_args(argv)
    args.extra = extra
    if not args.outdir and not args.demo:
        p.error("name an outdir, or --demo")
    try:
        with open(args.script, encoding="utf-8") as f:
            demo, shots, checks = compile_script(f.read())
    except ScriptError as e:
        sys.stderr.write("%s: %s\n" % (args.script, e))
        return 2
    if args.demo:
        write_pwad(args.demo, [("DEMO1", demo)])
        return 0
    args.outdir, args.exe, args.iwad = map(os.path.abspath, (args.outdir, args.exe, args.iwad))
    # The engine numbers its pictures on from the last, so old ones would be misnamed.
    if os.path.exists(os.path.join(args.outdir, "dev-shots")):
        p.error("%s holds an earlier run's dev-shots; use a new folder" % args.outdir)
    os.makedirs(args.outdir, exist_ok=True)
    wad = os.path.join(args.outdir, "script.wad")
    write_pwad(wad, [("DEMO1", demo)])
    play(args, shots, wad)
    return 0 if collect(args.outdir, shots, checks) else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
