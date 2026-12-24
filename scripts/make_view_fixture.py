#!/usr/bin/env python3
"""Build a PWAD holding a small made-up MAP01, for testing viewpoints.py.

The other fixture makers bend one of id's maps; this map is drawn below, so its
test needs no IWAD and knows where every wall is. Each character is a 64-unit
square, the top row furthest north. The nodes split along the grid.

Usage: make_view_fixture.py <out.wad> [no-nodes|short-sectors]
The drawing is printed, one "row" line each.
"""
import struct
import sys

from wad import write_pwad

SIZE = 64
ROWS = ["############",
        "#aaaaaatsss#",
        "#aaaaaa#sss#",
        "#aa##bbasss#",
        "#aa##bbasss#",
        "#aaaaaa###s#",
        "#aaaaaadrrr#",
        "#ff#ll####r#",
        "############"]
# letter: (floor, ceiling, floor flat, ceiling flat, special, tag), in sector order.
SECTORS = {
    "a": (0, 128, "FLOOR4_8", "CEIL3_5", 0, 0),     # main room, with holes
    "b": (-16, 128, "NUKAGE1", "CEIL3_5", 7, 0),    # pool
    "s": (0, 192, "FLOOR4_8", "F_SKY1", 0, 0),      # open court, L-shaped
    "d": (0, 0, "FLOOR4_8", "CEIL3_5", 0, 0),       # shut door
    "r": (0, 128, "FLOOR4_8", "CEIL3_5", 0, 0),     # room behind the door
    "l": (64, 192, "FLOOR4_8", "CEIL3_5", 0, 5),    # raised lift
    "f": (0, 128, "FLOOR4_8", "CEIL3_5", 17, 0),    # fire flicker
    "t": (0, 40, "FLOOR4_8", "CEIL3_5", 0, 0),      # too low to enter
}
# (column, row, editor number): player 1, a teleport destination, a green pillar.
THINGS = [(2, 2, 1), (9, 6, 14), (9, 3, 30)]
# (letter, letter): (line special, tag) on the lines between those two sectors.
SPECIALS = {("a", "d"): (1, 0), ("a", "l"): (62, 5)}


def cell(col, row):
    if 0 <= row < len(ROWS) and 0 <= col < len(ROWS[0]):
        return ROWS[row][col]
    return "#"


def corner(col, row):
    """The map point at the north-west corner of a square."""
    return col * SIZE, (len(ROWS) - row) * SIZE


def edges(col, row):
    """The square's four sides: (start, end, square across), inside on the right."""
    nw, ne = corner(col, row), corner(col + 1, row)
    sw, se = corner(col, row + 1), corner(col + 1, row + 1)
    return [(nw, ne, cell(col, row - 1)), (ne, se, cell(col + 1, row)),
            (se, sw, cell(col, row + 1)), (sw, nw, cell(col - 1, row))]


def build():
    letters = list(SECTORS)
    verts, lines, sides, segs, subsectors, nodes = [], [], [], [], [], []
    lineno = {}                                 # (start, end) -> (linedef, side)

    def vertex(point):
        if point not in verts:
            verts.append(point)
        return verts.index(point)

    def side(letter):
        sides.append(struct.pack("<hh8s8s8sH", 0, 0, b"-", b"-", b"-",
                                 letters.index(letter)))
        return len(sides) - 1

    for row in range(len(ROWS)):
        for col in range(len(ROWS[0])):
            here = cell(col, row)
            for start, end, there in edges(col, row):
                if here == "#" or here == there or (start, end) in lineno:
                    continue
                front, back = here, there
                if (there, here) in SPECIALS:   # the special is used from "there"
                    front, back, start, end = there, here, end, start
                special, tag = SPECIALS.get((front, back), (0, 0))
                lineno[start, end] = (len(lines), 0)
                two = back != "#"
                if two:
                    lineno[end, start] = (len(lines), 1)
                lines.append(struct.pack("<7H", vertex(start), vertex(end),
                                         4 if two else 1, special, tag, side(front),
                                         side(back) if two else 0xFFFF))

    def leaf(c0, r0, c1, r1):
        first = len(segs)
        for row in range(r0, r1):
            for col in range(c0, c1):
                for start, end, _ in edges(col, row):
                    if (start, end) in lineno:
                        line, back = lineno[start, end]
                        segs.append(struct.pack("<6H", vertex(start), vertex(end),
                                                0, line, back, 0))
        assert len(segs) > first, "a subsector with no wall: redraw the map"
        subsectors.append(struct.pack("<HH", len(segs) - first, first))
        return 0x8000 | len(subsectors) - 1

    def split(c0, r0, c1, r1):
        """The BSP child covering those squares, or None if they are all void."""
        inside = {cell(c, r) for r in range(r0, r1) for c in range(c0, c1)}
        if len(inside) == 1:
            return None if inside == {"#"} else leaf(c0, r0, c1, r1)
        cuts = [("col", c) for c in range(c0 + 1, c1)
                if any(cell(c - 1, r) != cell(c, r) for r in range(r0, r1))]
        cuts += [("row", r) for r in range(r0 + 1, r1)
                 if any(cell(c, r - 1) != cell(c, r) for c in range(c0, c1))]
        axis, at = cuts[len(cuts) // 2]
        if axis == "col":       # heading north: the east half is in front
            front, back = split(at, r0, c1, r1), split(c0, r0, at, r1)
            x, y, dx, dy = corner(at, r1) + (0, SIZE)
        else:                   # heading east: the south half is in front
            front, back = split(c0, at, c1, r1), split(c0, r0, c1, at)
            x, y, dx, dy = corner(c0, at) + (SIZE, 0)
        if front is None or back is None:
            return back if front is None else front
        nodes.append(struct.pack("<4h8h2H", x, y, dx, dy, *[0] * 8, front, back))
        return len(nodes) - 1

    split(0, 0, len(ROWS[0]), len(ROWS))
    things = b"".join(struct.pack("<hhhhh", col * SIZE + SIZE // 2,
                                  (len(ROWS) - row) * SIZE - SIZE // 2, 0, kind, 7)
                      for col, row, kind in THINGS)
    sectors = b"".join(struct.pack("<hh8s8shhh", f, c, ff.encode(), cf.encode(),
                                   160, special, tag)
                       for f, c, ff, cf, special, tag in SECTORS.values())
    return [("MAP01", b""), ("THINGS", things), ("LINEDEFS", b"".join(lines)),
            ("SIDEDEFS", b"".join(sides)),
            ("VERTEXES", b"".join(struct.pack("<hh", *v) for v in verts)),
            ("SEGS", b"".join(segs)), ("SSECTORS", b"".join(subsectors)),
            ("NODES", b"".join(nodes)), ("SECTORS", sectors)]


def main(argv):
    mode = argv[2] if len(argv) == 3 else "valid"
    if len(argv) not in (2, 3) or mode not in ("valid", "no-nodes", "short-sectors"):
        raise SystemExit("usage: %s <out.wad> [no-nodes|short-sectors]" % argv[0])
    lumps = build()
    if mode == "no-nodes":
        lumps = [l for l in lumps if l[0] != "NODES"]
    if mode == "short-sectors":
        lumps = [(n, p[:-1] if n == "SECTORS" else p) for n, p in lumps]
    write_pwad(argv[1], lumps)
    for row in ROWS:
        print("row", row)


if __name__ == "__main__":
    main(sys.argv)
