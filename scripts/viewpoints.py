#!/usr/bin/env python3
"""List places in a map worth photographing, as -warpto arguments.

Reads the WAD alone. Every spot can be stood on, and faces the way it can see
furthest. Heights are the map's starting ones, so a lift or door is as the level
opens.

Usage: viewpoints.py <iwad> <map> [--class NAME] [--per-class N]
   eg: scripts/viewpoints.py wads/doom.wad E1M1 --class sky
Paste a line's "-warpto X Y ANGLE" after the -warp shown in the first line.
"""
import argparse
import math
import re
import struct
import sys

from wad import map_lumps, read_directory

CLASSES = ("start", "teleport", "sky", "liquid", "room", "sight", "door",
           "lift", "light")

# Sizes in map units. EYE is VIEWHEIGHT; RADIUS and HEIGHT are the player's.
EYE, RADIUS, HEIGHT = 41, 16, 56
ML_BLOCKING = 1
NF_SUBSECTOR = 0x8000
NO_SIDE = 0xFFFF
MTF_NOTSINGLE = 16
TELEPORT_MAN = 14
CELL = 256              # side of one square of the line lookup grid
FAR = 8192              # a sight ray stops here
ANGLE_STEP = 10
MAX_CANDIDATES = 40     # points tried per sector

LIQUID = re.compile(r"(NUKAGE[1-3]|FWATER[1-4]|SWATER[1-4]|LAVA[1-4]|BLOOD[1-3]"
                    r"|SLIME0[1-8])$")   # SLIME09 and up are dry rock
DAMAGING = {4, 5, 7, 11, 16}             # P_PlayerInSpecialSector
FLICKER = {1: "random flicker", 2: "fast strobe", 3: "slow strobe",
           4: "fast strobe", 8: "glow", 12: "slow strobe in step",
           13: "fast strobe in step", 17: "fire flicker"}   # P_SpawnSpecials
# Line specials. A manual door moves the sector behind its own line; the others
# move every sector with the line's tag.
MANUAL_DOORS = {1, 26, 27, 28, 31, 32, 33, 34, 117, 118}
TAGGED_DOORS = {2, 3, 4, 16, 29, 42, 46, 50, 61, 63, 75, 76, 86, 90, 99, 103,
                105, 106, 107, 108, 109, 110, 111, 112, 113, 114, 115, 116,
                133, 134, 135, 136, 137}
LIFTS = {10, 21, 53, 62, 87, 88, 120, 121, 122, 123}
# Radius of every solid thing in info.c, by editor number.
SOLID = {7: 128, 9: 20, 16: 40, 25: 16, 26: 16, 27: 16, 28: 16, 29: 16, 30: 16,
         31: 16, 32: 16, 33: 16, 35: 16, 36: 16, 37: 16, 41: 16, 42: 16,
         43: 16, 44: 16, 45: 16, 46: 16, 47: 16, 48: 16, 49: 16, 50: 16,
         51: 16, 52: 16, 53: 16, 54: 32, 55: 16, 56: 16, 57: 16, 58: 30,
         64: 20, 65: 20, 66: 20, 67: 48, 68: 64, 69: 24, 70: 16, 71: 31,
         72: 16, 73: 16, 74: 16, 75: 16, 76: 16, 77: 16, 78: 16, 84: 20,
         85: 16, 86: 16, 88: 16, 2028: 16, 2035: 10, 3001: 20, 3002: 30,
         3003: 24, 3004: 20, 3005: 31, 3006: 16}


class BadMap(Exception):
    pass


def records(lumps, name, fmt):
    if name not in lumps:
        raise BadMap("the map has no %s lump" % name)
    size = struct.calcsize(fmt)
    if len(lumps[name]) % size:
        raise BadMap("the %s lump is cut short" % name)
    return list(struct.iter_unpack(fmt, lumps[name]))


def need(index, table, what):
    if not 0 <= index < len(table):
        raise BadMap("%s %d does not exist" % (what, index))
    return table[index]


class Sector:
    def __init__(self, record):
        self.floor, self.ceil = record[0], record[1]
        self.floorpic = record[2].split(b"\0")[0].decode("latin-1").upper()
        self.ceilpic = record[3].split(b"\0")[0].decode("latin-1").upper()
        self.special, self.tag = record[5], record[6]
        self.lines = []


class Line:
    def __init__(self, v1, v2, flags, special, tag, front, back):
        self.x1, self.y1 = v1
        self.x2, self.y2 = v2
        self.flags, self.special, self.tag = flags, special, tag
        self.front, self.back = front, back     # sector numbers; back may be None


class Map:
    def __init__(self, lumps):
        verts = records(lumps, "VERTEXES", "<hh")
        sides = records(lumps, "SIDEDEFS", "<hh8s8s8sH")
        self.sectors = [Sector(r) for r in records(lumps, "SECTORS", "<hh8s8shhh")]
        self.things = records(lumps, "THINGS", "<hhhhh")
        self.lines = []
        for v1, v2, flags, special, tag, s0, s1 in records(lumps, "LINEDEFS", "<7H"):
            pair = []
            for s in (s0, s1):
                sec = None if s == NO_SIDE else need(s, sides, "sidedef")[5]
                if sec is not None:
                    need(sec, self.sectors, "sector")
                pair.append(sec)
            if pair[0] is None:
                raise BadMap("a linedef has no front sidedef")
            line = Line(need(v1, verts, "vertex"), need(v2, verts, "vertex"),
                        flags, special, tag, *pair)
            self.lines.append(line)
            for sec in set(pair) - {None}:
                self.sectors[sec].lines.append(line)

        # The engine's subsector-to-sector rule (P_GroupLines): the first seg's side.
        segs = records(lumps, "SEGS", "<6H")
        self.subsectors = []
        for count, first in records(lumps, "SSECTORS", "<HH"):
            seg = need(first, segs, "seg")
            line = need(seg[3], self.lines, "linedef")
            sec = line.back if seg[4] else line.front
            if count < 1 or sec is None:
                raise BadMap("a subsector has no sector")
            self.subsectors.append(sec)
        self.nodes = records(lumps, "NODES", "<4h8h2H")
        if not self.subsectors:
            raise BadMap("the SSECTORS lump is empty")

        self.grid = {}
        for line in self.lines:
            for cx in range(min(line.x1, line.x2) // CELL, max(line.x1, line.x2) // CELL + 1):
                for cy in range(min(line.y1, line.y2) // CELL, max(line.y1, line.y2) // CELL + 1):
                    self.grid.setdefault((cx, cy), []).append(line)
        self.solids = [(t[0], t[1], SOLID[t[3]]) for t in self.things
                       if t[3] in SOLID and not t[4] & MTF_NOTSINGLE]
        self.spots = {}

    def sector_at(self, x, y):
        """R_PointInSubsector: walk the BSP with R_PointOnSide's rules."""
        if not self.nodes:
            return self.subsectors[0]
        num = len(self.nodes) - 1
        for _ in range(len(self.nodes) + 1):
            if num & NF_SUBSECTOR:
                return need(num & ~NF_SUBSECTOR, self.subsectors, "subsector")
            node = need(num, self.nodes, "node")
            nx, ny, ndx, ndy = node[:4]
            if not ndx:
                side = ndy > 0 if x <= nx else ndy < 0
            elif not ndy:
                side = ndx < 0 if y <= ny else ndx > 0
            else:
                side = (y - ny) * ndx >= ndy * (x - nx)
            num = node[12 + side]
        raise BadMap("the NODES lump loops")

    def inside_walls(self, x, y, sec):
        """Is the point within the sector's outline? The BSP alone names a sector
        for points out in the void too."""
        inside = False
        for line in self.sectors[sec].lines:
            if line.front != line.back and (line.y1 > y) != (line.y2 > y):
                cross = line.x1 + (y - line.y1) * (line.x2 - line.x1) / (line.y2 - line.y1)
                if cross > x:
                    inside = not inside
        return inside

    def clear(self, x, y, sec, radius):
        """Can a player stand at x,y in sector sec with radius units of room?"""
        floor = self.sectors[sec].floor
        high, low = floor, self.sectors[sec].ceil
        seen = set()
        for cx in range((x - radius) // CELL, (x + radius) // CELL + 1):
            for cy in range((y - radius) // CELL, (y + radius) // CELL + 1):
                for line in self.grid.get((cx, cy), ()):
                    if line in seen or not box_hits(line, x, y, radius):
                        continue
                    seen.add(line)
                    if line.back is None or line.flags & ML_BLOCKING:
                        return False
                    for other in (self.sectors[line.front], self.sectors[line.back]):
                        high, low = max(high, other.floor), min(low, other.ceil)
        # A higher floor under the box is where the player would stand instead.
        if high > floor or low - high < HEIGHT:
            return False
        return all(abs(x - tx) >= radius + r or abs(y - ty) >= radius + r
                   for tx, ty, r in self.solids)

    def standable(self, x, y, sec, radius=RADIUS):
        return (self.sector_at(x, y) == sec and self.inside_walls(x, y, sec)
                and self.clear(x, y, sec, radius))

    def blocks_sight(self, line, eye):
        if line.back is None:
            return True
        front, back = self.sectors[line.front], self.sectors[line.back]
        return not max(front.floor, back.floor) < eye < min(front.ceil, back.ceil)

    def depth(self, x, y, degrees, eye):
        """How far the eye sees from x,y in that direction."""
        dx, dy = math.cos(math.radians(degrees)), math.sin(math.radians(degrees))
        cell = [x // CELL, y // CELL]
        step = [1 if d > 0 else -1 for d in (dx, dy)]
        # Distance along the ray to the next grid line on each axis, and between two.
        ahead, between = [], []
        for pos, d, c in ((x, dx, cell[0]), (y, dy, cell[1])):
            if abs(d) < 1e-9:
                ahead.append(math.inf)
                between.append(math.inf)
            else:
                ahead.append(((c + (d > 0)) * CELL - pos) / d)
                between.append(CELL / abs(d))
        best = FAR
        while True:
            for line in self.grid.get(tuple(cell), ()):
                if self.blocks_sight(line, eye):
                    best = min(best, ray_hit(line, x, y, dx, dy))
            axis = 0 if ahead[0] < ahead[1] else 1
            if best <= ahead[axis] or ahead[axis] >= FAR:
                return best
            cell[axis] += step[axis]
            ahead[axis] += between[axis]

    def facing(self, x, y, sec):
        """(degrees, depth) of the deepest view whose neighbours are deep too."""
        eye = self.sectors[sec].floor + EYE
        depths = [self.depth(x, y, a, eye) for a in range(0, 360, ANGLE_STEP)]
        n = len(depths)
        best = max(range(n), key=lambda i: (min(depths[i - 1], depths[i], depths[(i + 1) % n]),
                                            depths[i]))
        return best * ANGLE_STEP, int(depths[best])

    def candidates(self, sec, step):
        xs = [v for line in self.sectors[sec].lines for v in (line.x1, line.x2)]
        ys = [v for line in self.sectors[sec].lines for v in (line.y1, line.y2)]
        step = max(step, (max(max(xs) - min(xs), max(ys) - min(ys)) // 24) & ~3)
        for x in range(min(xs) + step // 2, max(xs), step):
            for y in range(min(ys) + step // 2, max(ys), step):
                yield x, y

    def spot(self, sec):
        """(depth, x, y, degrees) of the best place to stand in a sector, or None."""
        if sec not in self.spots:
            self.spots[sec] = None
            s = self.sectors[sec]
            if s.lines and s.ceil - s.floor >= HEIGHT:
                # Away from the walls if there is room; a narrow sector is
                # searched again on a finer grid.
                for step, radius in ((16, 2 * RADIUS), (16, RADIUS), (4, RADIUS)):
                    found = [p for p in self.candidates(sec, step)
                             if self.standable(*p, sec, radius)]
                    if found:
                        found = found[::len(found) // MAX_CANDIDATES + 1]
                        views = [(self.facing(x, y, sec), x, y) for x, y in found]
                        (deg, depth), x, y = max(views, key=lambda v: v[0][1])
                        self.spots[sec] = (depth, x, y, deg)
                        break
        return self.spots[sec]

    def area(self, sec):
        """Floor area: the shoelace sum over the sector's lines, holes included."""
        total = 0
        for line in self.sectors[sec].lines:
            cross = line.x1 * line.y2 - line.x2 * line.y1
            total += (line.back == sec) * cross - (line.front == sec) * cross
        return abs(total) / 2

    def view_of_mover(self, mover):
        """(x, y, degrees, sector) standing beside a door or lift, facing it."""
        edges = sorted((l for l in self.sectors[mover].lines
                        if l.back is not None and l.front != l.back),
                       key=lambda l: -math.hypot(l.x2 - l.x1, l.y2 - l.y1))
        for line in edges:
            other = line.back if line.front == mover else line.front
            length = math.hypot(line.x2 - line.x1, line.y2 - line.y1)
            if not length:
                continue
            # The unit normal out of the front sector's side is to the right of v1->v2.
            turn = 1 if line.front == other else -1
            nx = turn * (line.y2 - line.y1) / length
            ny = turn * (line.x1 - line.x2) / length
            mx, my = (line.x1 + line.x2) / 2, (line.y1 + line.y2) / 2
            for away in (96, 128, 64, 48, 32, RADIUS + 1):
                x, y = round(mx + nx * away), round(my + ny * away)
                if self.standable(x, y, other):
                    deg = round(math.degrees(math.atan2(my - y, mx - x)) / ANGLE_STEP)
                    return x, y, deg * ANGLE_STEP % 360, other
        return None

    def movers(self, manual, tagged):
        """{mover sector: line special} for the given line specials."""
        out = {}
        for line in self.lines:
            if line.special in manual and line.back is not None:
                out.setdefault(line.back, line.special)
            elif line.special in tagged and line.tag:
                for i, sec in enumerate(self.sectors):
                    if sec.tag == line.tag:
                        out.setdefault(i, line.special)
        return out


def box_hits(line, x, y, radius):
    """Does the line touch the square of that radius round x,y?"""
    if (min(line.x1, line.x2) > x + radius or max(line.x1, line.x2) < x - radius or
            min(line.y1, line.y2) > y + radius or max(line.y1, line.y2) < y - radius):
        return False
    dx, dy = line.x2 - line.x1, line.y2 - line.y1
    # Touches unless all four corners are strictly on one side of the line.
    sides = [dx * (cy - line.y1) - dy * (cx - line.x1)
             for cx in (x - radius, x + radius) for cy in (y - radius, y + radius)]
    return min(sides) <= 0 <= max(sides)


def ray_hit(line, x, y, dx, dy):
    """Distance along the ray to the line, or FAR if it misses."""
    ex, ey = line.x2 - line.x1, line.y2 - line.y1
    den = dx * ey - dy * ex
    if abs(den) < 1e-9:
        return FAR
    wx, wy = line.x1 - x, line.y1 - y
    along = (wx * ey - wy * ex) / den
    across = (wx * dy - wy * dx) / den
    return along if along >= 0 and -1e-9 <= across <= 1 + 1e-9 else FAR


def thing_views(m, kinds, label):
    """Spots at the things of those editor numbers, facing the deepest view."""
    for x, y, _angle, kind, _options in m.things:
        if kind in kinds:
            sec = m.sector_at(x, y)
            if m.standable(x, y, sec):
                deg, depth = m.facing(x, y, sec)
                yield x, y, deg, "sector %d, %d units of view, %s" % (sec, depth, label(kind))


def sector_views(m, wanted, key, note=lambda sec: ""):
    """The best spot of each wanted sector, ordered by key(sector number)."""
    picked = [i for i, s in enumerate(m.sectors) if wanted(s) and m.spot(i)]
    for i in sorted(picked, key=key, reverse=True):
        depth, x, y, deg = m.spot(i)
        yield x, y, deg, "sector %d, %d units of view%s" % (i, depth, note(m.sectors[i]))


def mover_views(m, manual, tagged, what):
    for mover, special in sorted(m.movers(manual, tagged).items()):
        view = m.view_of_mover(mover)
        if view:
            x, y, deg, sec = view
            yield x, y, deg, "sector %d, faces %s sector %d (line special %d)" % (
                sec, what, mover, special)


def views(m, name):
    if name == "start":
        return thing_views(m, {1, 2, 3, 4}, lambda k: "player %d start" % k)
    if name == "teleport":
        return thing_views(m, {TELEPORT_MAN}, lambda k: "teleport destination")
    if name == "sky":
        return sector_views(m, lambda s: s.ceilpic == "F_SKY1",
                            lambda i: m.spot(i)[0])
    if name == "liquid":
        return sector_views(m, lambda s: LIQUID.match(s.floorpic), m.area,
                            lambda s: ", %s%s" % (s.floorpic,
                                                  ", damaging" if s.special in DAMAGING else ""))
    if name == "room":
        return sector_views(m, lambda s: True, m.area)
    if name == "sight":
        return sector_views(m, lambda s: True, lambda i: m.spot(i)[0])
    if name == "door":
        return mover_views(m, MANUAL_DOORS, TAGGED_DOORS, "door")
    if name == "lift":
        return mover_views(m, set(), LIFTS, "lift")
    return sector_views(m, lambda s: s.special in FLICKER, m.area,
                        lambda s: ", " + FLICKER[s.special])


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("iwad")
    parser.add_argument("map", help="E1M1 or MAP07")
    parser.add_argument("--class", dest="only", choices=CLASSES)
    parser.add_argument("--per-class", type=int, default=3)
    args = parser.parse_args()

    name = args.map.upper()
    match = re.match(r"E(\d)M(\d)$|MAP(\d\d)$", name)
    if not match:
        sys.exit("viewpoints: a map is named E1M1 or MAP07, not %s" % args.map)
    warp = "-warp %d" % int(match[3]) if match[3] else "-warp %s %s" % (match[1], match[2])
    try:
        lumps = map_lumps(*read_directory(args.iwad), name)
        if lumps is None:
            raise BadMap("there is no such map in this WAD")
        level = Map(lumps)
        out = ["# %s: paste after %s" % (name, warp)]
        for cls in [args.only] if args.only else CLASSES:
            for count, (x, y, deg, text) in enumerate(views(level, cls)):
                if count >= args.per_class:
                    break
                out.append("%-8s -warpto %d %d %d   %s" % (cls, x, y, deg, text))
    except (BadMap, ValueError, OSError) as err:
        sys.exit("viewpoints: %s %s: %s" % (args.iwad, name, err))
    print("\n".join(out))


if __name__ == "__main__":
    main()
