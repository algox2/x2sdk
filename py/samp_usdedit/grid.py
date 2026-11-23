# Copyright (C) 2026 AlgoX2 Corp
#
# License: Apache
# Licensed under the Apache License, Version 2.0 (the "License");
# you may not use this file except in compliance with the License.
# You may obtain a copy of the License at
#
#     http://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS,
# WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
# See the License for the specific language governing permissions and
# limitations under the License.
#
# Target: samp_usdedit (custom) -- The samp_usdedit sample: carts and visitors edit one USD warehouse through X2
# Source: py/samp_usdedit/grid.py
#

"""The floor of the warehouse as a grid of cells where a cart may stand, and the
shortest way a cart drives from one point to another.

A cell is CELL meters square.  A cell is blocked when a fixed part of the
factory that a cart, or the box on its deck, would touch stands within RADIUS of
any point of the cell.  RADIUS is how far a cart's corner reaches as it turns on
the spot, so a cart turns anywhere in a free cell.  The floor's edge blocks the
same way.

The distance from every cell to a goal is a field, which the grid works out
once per goal and keeps.  A path follows the field downhill from the start to
the goal, and then cuts every corner it can see past, so a cart drives a few
straight legs.  env.py picks the cart nearest a box by the same fields.

A cart plans around the parts that move, too: Grid.around gives the grid with
obstacles added, a circle for a parked cart and a rectangle for the ground
under a box on the floor (footprint).

A box that lies on the floor gets slots of its own (Grid.slots): a cart docks
facing the box from one of sixteen directions, its line beside the box's middle
or through it, and up to 0.8 m clear of it, as the box slides across the gap.
The cart's body keeps clear of the fixed parts and of the other boxes on the
floor all along the straight line it drives in on, and its approach is the first
point back along that line where the cart may turn, so it drives into a narrow
gap that it may not turn in.

  grid.py -out:temp/samp_usdedit/web
writes <out>/nav.json, the map of the cells where a cart's middle may stand,
with the footprints of a cart and of each box, which the page draws on the
floor as a graph whose edges turn red under a cart or a box.
"""

import argparse
import heapq
import json
import math
import os
import sys

import numpy

import factory

# the side of a cell, in meters
CELL = 0.25
# how far a cart's corner reaches from its middle as it turns on the spot, with a margin
RADIUS = math.hypot(factory.CART_LEN / 2, factory.CART_WIDE / 2) + 0.05
# a fixed part whose bottom stands below HIGH meters blocks a cart that carries a box
HIGH = factory.CART_DECK + factory.BOX + 0.1
# the grid's corner and its size in cells, which cover the floor
X0, Y0 = factory.FLOOR_X[0], factory.FLOOR_Y[0]
# how many grids around obstacles a grid keeps
AROUNDS = 400
# how many distance fields a grid and its grids around obstacles keep together,
# about 107 KB each
FIELDS = 256
NX = int(math.ceil((factory.FLOOR_X[1] - X0) / CELL))
NY = int(math.ceil((factory.FLOOR_Y[1] - Y0) / CELL))
# the gaps a docked cart's front keeps from the box, across which the box slides
GAPS = (factory.DOCK_GAP, 0.4, 0.8)
# how far beside the box's middle the line runs that a cart docks along
SIDES = (0.0, 0.15, -0.15, 0.3, -0.3)
# how many directions a cart docks from, and how far back along its line it may turn, at most
HEADINGS = 16
LONG = 12.0
# how close a cart's body comes to a part or a box as it docks
MARGIN = 0.02
# the eight cells around a cell, as a step in x, a step in y and its length
STEPS = [(dx, dy, CELL * math.hypot(dx, dy)) for dx in (-1, 0, 1) for dy in (-1, 0, 1) if dx or dy]


def footprint(at, size, orient=(1.0, 0.0, 0.0, 0.0)):
    """The ground under a box of SIZE, a width, a depth and a height, whose
    bottom's middle stands at AT, turned by ORIENT, a quaternion with its real
    part first: the rectangle that holds its corners projected onto the floor, as
    [x, y, a, b, h] with its middle X, Y, its half sizes A along and B across the
    heading of H degrees, and then the height of its lowest corner."""
    w, x, y, z = orient
    n = math.sqrt(w * w + x * x + y * y + z * z) or 1.0
    w, x, y, z = w / n, x / n, y / n, z / n
    rot = numpy.array([[1 - 2 * (y * y + z * z), 2 * (x * y - w * z), 2 * (x * z + w * y)],
                       [2 * (x * y + w * z), 1 - 2 * (x * x + z * z), 2 * (y * z - w * x)],
                       [2 * (x * z - w * y), 2 * (y * z + w * x), 1 - 2 * (x * x + y * y)]])
    corners = numpy.array([(sx * size[0] / 2, sy * size[1] / 2, sz * size[2])
                           for sx in (-1, 1) for sy in (-1, 1) for sz in (0, 1)])
    pts = numpy.asarray(at[:3], dtype=float) + corners @ rot.T
    best = None
    for k in range(3):
        if math.hypot(rot[0, k], rot[1, k]) < 1e-6:
            continue
        h = math.atan2(rot[1, k], rot[0, k])
        u = pts[:, 0] * math.cos(h) + pts[:, 1] * math.sin(h)
        v = -pts[:, 0] * math.sin(h) + pts[:, 1] * math.cos(h)
        area = (u.max() - u.min()) * (v.max() - v.min())
        if best is None or area < best[0]:
            mu, mv = (u.max() + u.min()) / 2, (v.max() + v.min()) / 2
            best = (area, [mu * math.cos(h) - mv * math.sin(h), mu * math.sin(h) + mv * math.cos(h),
                           (u.max() - u.min()) / 2, (v.max() - v.min()) / 2, math.degrees(h)])
    return [round(v, 3) for v in best[1]], round(float(pts[:, 2].min()), 3)


def distance(xs, ys, ob):
    """How far the points XS, YS lie from the obstacle OB: a circle [x, y, r] or a
    rectangle [x, y, a, b, h] as footprint() gives it, 0 inside it."""
    if len(ob) == 3:
        return numpy.maximum(numpy.hypot(xs - ob[0], ys - ob[1]) - ob[2], 0.0)
    c, s = math.cos(math.radians(ob[4])), math.sin(math.radians(ob[4]))
    du = numpy.abs((xs - ob[0]) * c + (ys - ob[1]) * s) - ob[2]
    dv = numpy.abs(-(xs - ob[0]) * s + (ys - ob[1]) * c) - ob[3]
    return numpy.hypot(numpy.maximum(du, 0.0), numpy.maximum(dv, 0.0))


def corners(rects):
    """The corners of RECTS, rectangles [x, y, a, b, h] as footprint() gives them,
    as an n by 4 by 2 array."""
    r = numpy.asarray(rects, dtype=float)
    c, s = numpy.cos(numpy.radians(r[:, 4]))[:, None], numpy.sin(numpy.radians(r[:, 4]))[:, None]
    u = numpy.array([-1.0, 1.0, 1.0, -1.0])[None, :] * r[:, 2:3]
    v = numpy.array([-1.0, -1.0, 1.0, 1.0])[None, :] * r[:, 3:4]
    return numpy.stack([r[:, 0:1] + u * c - v * s, r[:, 1:2] + u * s + v * c], axis=2)


class Grid:
    """The cells of the floor that SOLIDS block, a list of boxes as
    factory.solids() returns them, and the field of each goal asked for so far."""

    def __init__(self, solids):
        xs = X0 + (numpy.arange(NX) + 0.5) * CELL
        ys = Y0 + (numpy.arange(NY) + 0.5) * CELL
        (x0, x1), (y0, y1) = factory.FLOOR_X, factory.FLOOR_Y
        # a point of a cell stands up to half the cell's diagonal from its middle
        reach = RADIUS + CELL / math.sqrt(2.0)
        edge_x = numpy.minimum(xs - x0, x1 - xs) < reach
        edge_y = numpy.minimum(ys - y0, y1 - ys) < reach
        blocked = edge_x[:, None] | edge_y[None, :]
        # the cells whose middle stands under a fixed part that blocks a cart
        self.under = numpy.zeros((NX, NY), dtype=bool)
        for lo, hi, _ in solids:
            if lo[2] >= HIGH or hi[2] <= 0.02:
                continue
            dx = numpy.maximum(numpy.maximum(lo[0] - xs, xs - hi[0]), 0.0)
            dy = numpy.maximum(numpy.maximum(lo[1] - ys, ys - hi[1]), 0.0)
            blocked |= numpy.hypot(dx[:, None], dy[None, :]) < reach
            self.under |= (dx[:, None] == 0.0) & (dy[None, :] == 0.0)
        self.blocked = blocked
        (x0, x1), (y0, y1) = factory.FLOOR_X, factory.FLOOR_Y
        edges = [((x0 - 1, y0 - 1, 0), (x0, y1 + 1, 1)), ((x1, y0 - 1, 0), (x1 + 1, y1 + 1, 1)),
                 ((x0, y0 - 1, 0), (x1, y0, 1)), ((x0, y1, 0), (x1, y1 + 1, 1))]
        # the corners of each fixed part that blocks a cart and of the floor's edges
        self.corners = numpy.array([[(lo[0], lo[1]), (hi[0], lo[1]), (hi[0], hi[1]), (lo[0], hi[1])]
                                    for lo, hi in [b[:2] for b in solids] + edges
                                    if lo[2] < HIGH and hi[2] > 0.02])
        # the distance fields asked for lately, least recent first, by the obstacles
        # of the grid that computed one and its goal cell; the grids around
        # obstacles share it, and KEY names this grid's obstacles in it
        self.fields = {}
        self.key = ()
        # the grids around each list of obstacles asked for lately, by the list; the
        # dispatch asks for one per box on the floor, so the cache holds a floor full
        self.arounds = {}

    def around(self, points):
        """The grid with each of POINTS added to the fixed parts, a circle [x, y, r]
        or a rectangle [x, y, a, b, h] as footprint() gives it; the grid itself
        for no points."""
        key = tuple(tuple(p) for p in points)
        if not key:
            return self
        if key not in self.arounds:
            if len(self.arounds) >= AROUNDS:
                self.arounds.pop(next(iter(self.arounds)))
            g = Grid.__new__(Grid)
            g.blocked = self.blocked.copy()
            g.under = self.under
            g.corners = self.corners
            g.fields = self.fields
            g.key = self.key + key
            g.arounds = {}
            xs = X0 + (numpy.arange(NX) + 0.5) * CELL
            ys = Y0 + (numpy.arange(NY) + 0.5) * CELL
            reach = RADIUS + CELL / math.sqrt(2.0)
            for ob in key:
                g.blocked |= distance(xs[:, None], ys[None, :], ob) < reach
            self.arounds[key] = g
        return self.arounds[key]

    def cell(self, p):
        """The cell that holds the point P, an x and a y, or the nearest cell of the
        grid when P is off the floor."""
        i = int(min(max((p[0] - X0) / CELL, 0), NX - 1))
        j = int(min(max((p[1] - Y0) / CELL, 0), NY - 1))
        return i, j

    def middle(self, c):
        """The middle of the cell C, as an x and a y."""
        return (X0 + (c[0] + 0.5) * CELL, Y0 + (c[1] + 0.5) * CELL)

    def on_floor(self, foot):
        """Whether a box whose footprint FOOT, as footprint() gives it, lies on the
        floor in the carts' way: its lowest corner below HIGH, on the floor or on
        other boxes, and its middle off every fixed part, such as a shelf, a table,
        a pallet or the belt."""
        rect, low = foot
        return low < HIGH and not self.under[self.cell(rect)]

    def free(self, p):
        """Whether a cart may stand at the point P and turn there."""
        return not self.blocked[self.cell(p)]

    def exit(self, pose):
        """The point where a cart at POSE, an x, y and heading, may turn: its own
        point when it may turn there, else the first such point straight back along
        its heading, or else ahead, up to LONG meters short of a fixed part; None
        when neither line leads to one."""
        if self.free(pose):
            return tuple(pose[:2])
        h = math.radians(pose[2])
        (x0, x1), (y0, y1) = factory.FLOOR_X, factory.FLOOR_Y
        for sign in (-1.0, 1.0):
            for d in numpy.arange(CELL / 2, LONG, CELL / 2):
                p = (float(pose[0] + sign * d * math.cos(h)), float(pose[1] + sign * d * math.sin(h)))
                if not (x0 < p[0] < x1 and y0 < p[1] < y1) or self.under[self.cell(p)]:
                    break
                if self.free(p):
                    return p
        return None

    def field(self, goal):
        """The meters a cart drives from each cell to the cell of the point GOAL, as
        an NX by NY array, with inf where no way leads.  The goal's cell counts as
        free, so a goal at a dock is reached too.  A diagonal step passes between
        two free cells only."""
        g = self.cell(goal)
        k = (self.key, g)
        if k in self.fields:
            self.fields[k] = self.fields.pop(k)
            return self.fields[k]
        blocked = self.blocked
        dist = numpy.full((NX, NY), math.inf)
        dist[g] = 0.0
        heap = [(0.0, g)]
        while heap:
            d, (i, j) = heapq.heappop(heap)
            if d > dist[i, j]:
                continue
            for dx, dy, w in STEPS:
                a, b = i + dx, j + dy
                if not (0 <= a < NX and 0 <= b < NY) or blocked[a, b]:
                    continue
                if dx and dy and (blocked[a, j] or blocked[i, b]):
                    continue
                if d + w < dist[a, b]:
                    dist[a, b] = d + w
                    heapq.heappush(heap, (d + w, (a, b)))
        if len(self.fields) >= FIELDS:
            self.fields.pop(next(iter(self.fields)))
        self.fields[k] = dist
        return dist

    def dist(self, a, b):
        """The meters a cart drives from the point A to the point B, or the straight
        distance when no way leads, as from a cell that a part blocks."""
        d = self.field(b)[self.cell(a)]
        return float(d) if math.isfinite(d) else math.dist(a[:2], b[:2])

    def clear(self, a, b):
        """Whether a cart drives the straight line from the point A to the point B
        over free cells, past the cell of A."""
        n = int(math.dist(a, b) / (CELL / 2)) + 1
        start = self.cell(a)
        for k in range(1, n + 1):
            c = self.cell((a[0] + (b[0] - a[0]) * k / n, a[1] + (b[1] - a[1]) * k / n))
            if c != start and self.blocked[c]:
                return False
        return True

    def slots(self, at, rect, others=()):
        """The slots of a box whose bottom's middle stands at AT, an x, y and z, and
        which covers RECT, a rectangle [x, y, a, b, h] as footprint() gives it, the
        preferred first, and the region [x0, y0, x1, y1] of the floor whose parts and
        boxes the search looked at.  A docked cart faces the box from one of
        HEADINGS directions, GAPS clear of it, its line SIDES beside the box's
        middle; its body keeps MARGIN clear of the fixed parts and of OTHERS,
        rectangles as RECT is, all along the line it drives in on from its
        approach, the first point back along that line where it may turn on this
        grid, up to LONG meters back.  A smaller gap comes first, then a line
        nearer the box's middle."""
        obs = self.corners if not others else numpy.concatenate([self.corners, corners(others)])
        # the parts and the boxes that a line of this box may reach
        mid = obs.mean(axis=1)
        size = numpy.hypot(*(obs[:, 0] - mid).T)
        obs = obs[numpy.hypot(mid[:, 0] - rect[0], mid[:, 1] - rect[1]) < LONG + 4.0 + size]
        lines = []
        for gap in GAPS:
            for side in SIDES:
                for k in range(HEADINGS):
                    hd = 360.0 * k / HEADINGS
                    h = math.radians(hd)
                    turn = h - math.radians(rect[4])
                    far = abs(rect[2] * math.cos(turn)) + abs(rect[3] * math.sin(turn)) + gap + factory.CART_LEN / 2
                    lines.append((hd, rect[0] - side * math.sin(h) - far * math.cos(h),
                                  rect[1] + side * math.cos(h) - far * math.sin(h)))
        hd, x, y = (numpy.array(v) for v in zip(*lines))
        c, s = numpy.cos(numpy.radians(hd))[:, None, None], numpy.sin(numpy.radians(hd))[:, None, None]
        dx, dy = obs[None, :, :, 0] - x[:, None, None], obs[None, :, :, 1] - y[:, None, None]
        # each part's and box's corners along the line, and across it
        u, v = dx * c + dy * s, dy * c - dx * s
        umin, umax, vmin, vmax = u.min(axis=2), u.max(axis=2), v.min(axis=2), v.max(axis=2)
        long, wide = factory.CART_LEN / 2 + MARGIN, factory.CART_WIDE / 2 + MARGIN
        band = (vmax > -wide) & (vmin < wide)
        hit = (band & (umax > -long) & (umin < long)).any(axis=1)
        # how far the cart backs along the line before its body touches a part or a box
        room = numpy.minimum(numpy.where(band & (umax <= -long), -long - umax, math.inf).min(axis=1, initial=math.inf), LONG)
        out = []
        ends = [(rect[0], rect[1])]
        for m in range(len(lines)):
            stop = 0.0
            if not hit[m] and room[m] >= factory.BACK:
                back = numpy.arange(factory.BACK, room[m], CELL / 2)
                h = math.radians(hd[m])
                px, py = x[m] - back * math.cos(h), y[m] - back * math.sin(h)
                i = numpy.clip(((px - X0) / CELL).astype(int), 0, NX - 1)
                j = numpy.clip(((py - Y0) / CELL).astype(int), 0, NY - 1)
                turn = numpy.flatnonzero(~self.blocked[i, j])
                stop = back[turn[0]] if len(turn) else room[m]
                if len(turn):
                    out.append(factory.Slot(tuple(at), (float(x[m]), float(y[m]), float(hd[m])),
                                            (float(px[turn[0]]), float(py[turn[0]]))))
            h = math.radians(hd[m])
            ends += [(x[m], y[m]), (x[m] - stop * math.cos(h), y[m] - stop * math.sin(h))]
        # a part or a box farther than a cart's body or its turn from every line leaves the slots alone
        pad = RADIUS + CELL + factory.CART_LEN / 2
        xs, ys = zip(*ends)
        return out, [min(xs) - pad, min(ys) - pad, max(xs) + pad, max(ys) + pad]

    def slot(self, at, rect, others=()):
        """The preferred slot of a box at AT covering RECT clear of OTHERS, as slots()
        gives them, or None when there is none."""
        out, _ = self.slots(at, rect, others)
        return out[0] if out else None

    def path(self, a, b):
        """The points a cart drives through from the point A to the point B, B the
        last.  The cart follows the field of B downhill cell by cell, and a point
        stays only where the line from the point before it to the next is blocked.
        None when no way leads from A to B."""
        a, b = tuple(a[:2]), tuple(b[:2])
        dist = self.field(b)
        c, g = self.cell(a), self.cell(b)
        cells = []
        while c != g:
            best = None
            for dx, dy, w in STEPS:
                n = (c[0] + dx, c[1] + dy)
                if 0 <= n[0] < NX and 0 <= n[1] < NY and (best is None or dist[n] + w < best[0]):
                    best = (dist[n] + w, n)
            if not math.isfinite(best[0]) or best[0] >= dist[c] + 1e-9 and math.isfinite(dist[c]):
                break
            c = best[1]
            cells.append(c)
        if c != g:
            return None
        pts = [self.middle(c) for c in cells[:-1]] + [b]
        out = []
        at = a
        k = 0
        while k < len(pts):
            far = k
            while far + 1 < len(pts) and self.clear(at, pts[far + 1]):
                far += 1
            out.append(pts[far])
            at = pts[far]
            k = far + 1
        return out

    def map(self):
        """The grid as a dict: the corner X0, Y0, the CELL side, the size NX by NY,
        FREE, one '1' or '0' per cell, row after row from the south, for a free or
        a blocked cell, UNDER, one '1' per cell under a fixed part, HIGH, a cart's
        length and width, and each box's width, depth and height by path."""
        free = ''.join('0' if self.blocked[i, j] else '1' for j in range(NY) for i in range(NX))
        under = ''.join('1' if self.under[i, j] else '0' for j in range(NY) for i in range(NX))
        boxes = {p: [round(v, 3) for v in size] for p, (_, size) in sorted(factory.boxes().items())}
        return {'x0': X0, 'y0': Y0, 'cell': CELL, 'nx': NX, 'ny': NY, 'free': free, 'under': under, 'high': HIGH,
                'cart': [factory.CART_LEN, factory.CART_WIDE], 'boxes': boxes}


def main():
    """Parse the command line, write the map of the factory's grid, and return the
    exit code."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('-out', required=True, help='directory to write nav.json to')
    args = parser.parse_args([a.replace(':', '=', 1) if a.startswith('-') else a for a in sys.argv[1:]])
    os.makedirs(args.out, exist_ok=True)
    m = Grid(factory.solids()).map()
    with open(os.path.join(args.out, 'nav.json'), 'w') as f:
        json.dump(m, f, separators=(',', ':'))
    print('samp_usdedit.grid  nx:%d  ny:%d  free:%d  out:%s' % (m['nx'], m['ny'], m['free'].count('1'), args.out))
    return 0


if __name__ == '__main__':
    sys.exit(main())
