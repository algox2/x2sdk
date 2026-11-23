#!/usr/bin/env python3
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
# Source: py/samp_usdedit/factory.py
#

"""The warehouse of the demo: its floor plan, and the USD file that draws it.

The warehouse holds rows of pallet racks in its west half, packing tables beside
a conveyor along its east side, stacks of pallets in a receiving corner, and
walls with dock doors on its north and west sides.  Three carts work it.  env.py
gives a cart the task to fetch a box from a pick slot, and the cart carries the
box to a dock of its own beside the conveyor and puts it on the belt.  The pick
slots hold the cubes, on the lowest shelf of the north and middle rack rows from
the south, on packing table 3, and on the lowest shelf of two rack rows from the
north as stock, and every box on a shelf of a rack row that faces an aisle, at
any height, which a cart reaches from that aisle.

A box names the writer that holds it in the attribute x2:owner, and the composer
lets only that writer move it.  A cart holds a box while it carries it, and
anyone may take any other box.  env.py drops a free box onto what is under it,
carries a box on the conveyor out through the open north door, where it
hides until a reset brings it home.

Every part is a component built from boxes, so the browser draws it from the
meshes export.py writes.  The stage is Z-up, in meters, with x running east.
The racks, tables and walls are one component each, and only the carts and the
boxes move.

  factory.py -out:temp/samp_usdedit/factory/factory.usda

cart.py reads the slots from this module, so a cart docks where the file puts
the racks, the tables and the conveyor.  A box's origin is the middle of its bottom face, and a
cart's is the middle of its chassis on the floor.
"""

import argparse
import collections
import functools
import math
import os
import random
import sys

import record

ROOT = '/factory'
# the path every movable box's begins with
BOX_PREFIX = ROOT + '/box_'
# the component whose x2:reset a page edits to reset the warehouse to its start,
# and whose x2:quake shakes the warehouse
FLOOR_PATH = ROOT + '/floor'
# the floor, and the walls along its north and west edges
FLOOR_X = (-18.5, 15.0)
FLOOR_Y = (-12.5, 12.5)
WALL_H = 6.0
# a rack row runs east from RACK_X[0] to RACK_X[1] in bays of BAY meters, and holds
# boxes on a shelf at each of LEVELS meters above the floor
RACK_X = (-16.0, -4.0)
BAY = 3.0
RACK_DEPTH = 1.0
# half the thickness of a rack's upright, which stands out of the rack's face by as much
POST = 0.05
RACK_H = 3.6
LEVELS = (0.45, 1.6, 2.75)
# a table is TABLE_LEN long along y and TABLE_DEPTH deep, with its top TABLE_TOP up
TABLE_X = 10.0
TABLE_LEN = 2.4
TABLE_DEPTH = 1.0
TABLE_TOP = 0.8
TABLE_DY = (-0.7, 0.0, 0.7)
BOX = 0.5
# a cart is CART_LEN long along its heading and CART_WIDE across, and its deck
# stands CART_DECK above the floor; a docked cart stops DOCK_GAP short of a rack or
# a table, and backs out BACK meters before it turns
CART_LEN = 1.2
CART_WIDE = 0.8
CART_DECK = 0.4
DOCK_GAP = 0.05
BACK = 0.9
# the colors of the parts, as linear RGB
CART_COLOR = ((0.85, 0.35, 0.1), (0.1, 0.55, 0.6), (0.5, 0.3, 0.75))
CARDBOARD = ((0.55, 0.38, 0.2), (0.62, 0.45, 0.26), (0.48, 0.33, 0.18), (0.66, 0.52, 0.33))
TOTE = (0.15, 0.3, 0.55)
UPRIGHT = (0.1, 0.25, 0.55)
BEAM = (0.9, 0.4, 0.05)
DECK = (0.6, 0.6, 0.6)
WOOD = (0.6, 0.45, 0.28)
TABLE = (0.5, 0.52, 0.55)
FLOOR = (0.42, 0.42, 0.43)
WALL = (0.7, 0.72, 0.75)
DOOR = (0.3, 0.32, 0.35)
STRIPE = (0.8, 0.7, 0.1)
DARK = (0.08, 0.08, 0.08)

# A place a cart picks a box from or drops it on: where the box stands, as x, y,
# z; where the cart stands to reach it, as x, y and the heading in degrees that
# faces it; and the point it backs out to, as x, y.
Slot = collections.namedtuple('Slot', 'place dock approach')


def shelf_slot(place, side):
    """The slot of the box whose bottom's middle stands at PLACE on a shelf of the
    rack row at PLACE's y, which a cart reaches from the aisle on SIDE of the row,
    -1 south or 1 north, facing the row."""
    dock_y = place[1] + side * (RACK_DEPTH / 2 + POST + DOCK_GAP + CART_LEN / 2)
    return Slot(tuple(place), (place[0], dock_y, 90.0 if side < 0 else 270.0), (place[0], dock_y + side * BACK))


def rack_slot(row_y, x, side=-1):
    """The slot on the lowest shelf of the rack row at ROW_Y, at X, which a cart
    reaches from the aisle on SIDE of the row, -1 south or 1 north, facing the row."""
    return shelf_slot((x, row_y, LEVELS[0]), side)


def table_slot(table_y, dy):
    """The slot DY along the table at TABLE_Y, which a cart reaches from the west,
    facing east."""
    dock_x = TABLE_X - TABLE_DEPTH / 2 - DOCK_GAP - CART_LEN / 2
    return Slot((TABLE_X, table_y + dy, TABLE_TOP), (dock_x, table_y + dy, 0.0), (dock_x - BACK, table_y + dy))


# the middle of each bay of a rack row, and the bays whose lowest shelf holds a
# cube a cart fetches; every other spot of the lowest shelf that no slot takes
# holds a box of its own size
BAY_X = (-14.5, -11.5, -8.5, -5.5)
PICK_X = BAY_X[:3]
RACK_ROW = {'rack_n2': 10.6, 'rack_n': 9.0, 'rack_m3': 4.8, 'rack_m2': 2.6, 'rack_m': 1.5,
            'rack_s2': -3.8, 'rack_s': -5.0}
# the side of each rack row that faces an aisle where a cart docks, -1 south or 1
# north; the rows left out stand too close to their neighbors on both sides
FACE = {'rack_n': -1, 'rack_m3': 1, 'rack_m': -1, 'rack_s2': 1, 'rack_s': -1}
# the tables by the y of their middle
TABLE_ROW = {'table_1': 9.0, 'table_2': 3.5, 'table_3': -8.0}
# The three groups of pick slots, each holding a cube box_<group>_<k> at the
# start: the north and middle rack rows from the south, and packing table 3.
GROUP = (
    [rack_slot(RACK_ROW['rack_n'], x) for x in PICK_X],
    [rack_slot(RACK_ROW['rack_m'], x) for x in PICK_X],
    [table_slot(TABLE_ROW['table_3'], dy) for dy in TABLE_DY],
)
# The rack slots that hold the stock, cubes box_s<k> in bays of the lowest shelf
# that a cart reaches from the north.
STOCK = [rack_slot(RACK_ROW['rack_m3'], x, 1) for x in BAY_X] + [rack_slot(RACK_ROW['rack_s2'], x, 1) for x in BAY_X]
# bays of the south rack row's lowest shelf that stand empty, for a visitor to shelve a box
EMPTY = [rack_slot(RACK_ROW['rack_s'], x) for x in PICK_X]
# the writer that drives each cart, which names its stream and its edits
WRITER = ('alice', 'bob', 'carol')
# the meters a second each cart drives
SPEED = (1.2, 1.5, 1.8)
# The conveyor runs north along x BELT_X, BELT_WIDE wide with its belt BELT_TOP
# up, from BELT_Y[0] out through the open dock door of the north wall to
# BELT_Y[1], moving BELT_SPEED meters a second.  A box whose middle passes
# GONE_Y has left the hall.
BELT_X = 12.5
BELT_WIDE = 0.7
BELT_TOP = 0.72
BELT_Y = (FLOOR_Y[0] + 1.0, FLOOR_Y[1] + 1.5)
BELT_SPEED = 0.6
GONE_Y = FLOOR_Y[1] + 0.8
# the dock door of the north wall that stands open for the conveyor, by its x
OPEN_DOOR = 12.0
DOOR_WIDE = 3.0
DOOR_H = 4.0


def belt_slot(y):
    """The slot of the belt at Y, which a cart reaches from the west, facing east."""
    dock_x = BELT_X - BELT_WIDE / 2 - 0.05 - DOCK_GAP - CART_LEN / 2
    return Slot((BELT_X, y, BELT_TOP), (dock_x, y, 0.0), (dock_x - BACK, y))


# the slot of the belt where each cart drops the boxes it fetches, beside no table
BELT_DOCK = (belt_slot(6.3), belt_slot(0.5), belt_slot(-3.0))


def cart_path(lane):
    """The prim path of cart LANE, counted from 0."""
    return '%s/cart_%d' % (ROOT, lane + 1)


def box_path(group, k):
    """The prim path of box K of pick slot group GROUP, both counted from 0."""
    return '%s/box_%d_%d' % (ROOT, group + 1, k + 1)


def stock_path(k):
    """The prim path of stock box K, counted from 0."""
    return '%s/box_s%d' % (ROOT, k + 1)


# the pick slot of each box a cart fetches, by the box's path: the cubes here,
# and every box on a shelf of a rack row in FACE once the module has loaded
PICK = {**{box_path(g, k): slot for g, slots in enumerate(GROUP) for k, slot in enumerate(slots)},
        **{stock_path(k): slot for k, slot in enumerate(STOCK)}}
# the paths of the cubes, which PICK holds besides the shelf boxes
CUBE = tuple(PICK)


def home(lane):
    """Where cart LANE stands when the warehouse starts: backed out of the first slot
    of the group of its number, facing it."""
    slot = GROUP[lane][0]
    return slot.approach + (slot.dock[2],)


def cuboid(lo, hi):
    """The points, face vertex counts and indices of the box from corner LO to
    corner HI, with four points of its own per face, so each face shades flat."""
    (x0, y0, z0), (x1, y1, z1) = lo, hi
    faces = (((x0, y0, z0), (x0, y1, z0), (x1, y1, z0), (x1, y0, z0)),
             ((x0, y0, z1), (x1, y0, z1), (x1, y1, z1), (x0, y1, z1)),
             ((x0, y0, z0), (x1, y0, z0), (x1, y0, z1), (x0, y0, z1)),
             ((x0, y1, z0), (x0, y1, z1), (x1, y1, z1), (x1, y1, z0)),
             ((x0, y0, z0), (x0, y0, z1), (x0, y1, z1), (x0, y1, z0)),
             ((x1, y0, z0), (x1, y1, z0), (x1, y1, z1), (x1, y0, z1)))
    return [p for face in faces for p in face], [4] * 6, list(range(24))


def strip(a, b, width, z):
    """The points, face vertex count and indices of a flat strip WIDTH wide from
    point A to point B, at height Z, facing up."""
    dx, dy = b[0] - a[0], b[1] - a[1]
    n = math.hypot(dx, dy)
    nx, ny = -dy / n * width / 2, dx / n * width / 2
    points = [(a[0] - nx, a[1] - ny, z), (b[0] - nx, b[1] - ny, z), (b[0] + nx, b[1] + ny, z), (a[0] + nx, a[1] + ny, z)]
    return points, [4], [0, 1, 2, 3]


class Builder:
    """Defines the meshes of a stage, each under the component it belongs to, and
    names each mesh by its component and a count."""

    def __init__(self, stage):
        self.stage = stage
        self.n = collections.Counter()

    def mesh(self, comp, geom, color):
        """Define a mesh of GEOM, the points, counts and indices that cuboid or
        strip returns, under the component at COMP, in COLOR."""
        from pxr import Gf, UsdGeom, Vt
        points, counts, indices = geom
        self.n[comp] += 1
        mesh = UsdGeom.Mesh.Define(self.stage, '%s/m%d' % (comp, self.n[comp]))
        mesh.CreatePointsAttr(Vt.Vec3fArray([Gf.Vec3f(*p) for p in points]))
        mesh.CreateFaceVertexCountsAttr(Vt.IntArray(counts))
        mesh.CreateFaceVertexIndicesAttr(Vt.IntArray(indices))
        mesh.CreateDisplayColorAttr(Vt.Vec3fArray([Gf.Vec3f(*color)]))

    def box(self, comp, lo, hi, color):
        """Define the box mesh from corner LO to corner HI under COMP, in COLOR."""
        self.mesh(comp, cuboid(lo, hi), color)

    def component(self, name, at, heading=None):
        """Define the component NAME under the root at AT, an x, y, z, turned by
        HEADING degrees about z when HEADING is given, and return its path.  A part
        that moves gets the orient op, which holds its whole turn, so every edit of
        a cart, env or a page sets ops the file declares."""
        from pxr import Gf, Kind, Usd, UsdGeom
        path = '%s/%s' % (ROOT, name)
        xf = UsdGeom.Xform.Define(self.stage, path)
        Usd.ModelAPI(xf.GetPrim()).SetKind(Kind.Tokens.component)
        xf.AddTranslateOp(UsdGeom.XformOp.PrecisionDouble).Set(Gf.Vec3d(*at))
        if heading is not None:
            w, x, y, z = record.orient_z(heading)
            xf.AddOrientOp(UsdGeom.XformOp.PrecisionDouble).Set(Gf.Quatd(w, x, y, z))
        return path


class Solids:
    """A builder that records the bounds of every box rather than defining a mesh,
    so env.py knows what a falling box lands on without USD.  A strip lies flat on
    the floor and adds nothing."""

    def __init__(self):
        self.at = {}
        self.n = collections.Counter()
        # the corners LO and HI of each box of a fixed part in world space, with its
        # component's path; and each movable box's place and size, by its path
        self.box_list = []
        self.loose = {}

    def component(self, name, at, heading=None):
        path = '%s/%s' % (ROOT, name)
        self.at[path] = at
        return path

    def box(self, comp, lo, hi, color):
        at = self.at[comp]
        if comp.startswith(BOX_PREFIX):
            self.loose[comp] = (at, tuple(h - l for l, h in zip(lo, hi)))
        else:
            self.box_list.append((tuple(a + b for a, b in zip(lo, at)), tuple(a + b for a, b in zip(hi, at)), comp))

    def mesh(self, comp, geom, color):
        pass


def fixed(b):
    """Define every part of the warehouse that never moves on B, a Builder or Solids:
    the floor, the walls, the conveyor, the staging area, the racks and the tables.
    The decoration follows a fixed seed, so every run makes the same parts."""
    rnd = random.Random(1)
    building(b, rnd)
    obstacles(b, rnd)
    for name, y in RACK_ROW.items():
        rack(b, name, y, rnd)
    for name, y in TABLE_ROW.items():
        table(b, name, y)


def solids():
    """The bounds of every box of the parts that never move, as Solids records them."""
    s = Solids()
    fixed(s)
    return s.box_list


@functools.lru_cache(maxsize=1)
def boxes():
    """Every box anyone may move, by path: where the factory puts it, the middle of
    its bottom, and its size as a width, a depth and a height."""
    s = Solids()
    fixed(s)
    ret = dict(s.loose)
    for path in CUBE:
        ret[path] = (PICK[path].place, (BOX, BOX, BOX))
    return ret


def shelf_boxes():
    """The slot of each box on a shelf of a rack row in FACE, by the box's path,
    which names the row as box_<row>_<level>_<n>."""
    s = Solids()
    fixed(s)
    out = {}
    for path, (home, _) in s.loose.items():
        row = path.rsplit('/', 1)[-1][len('box_'):].rsplit('_', 2)[0]
        if row in FACE:
            out[path] = shelf_slot(home, FACE[row])
    return out


def loose_box(b, prefix, x0, y0, z, size, color):
    """Define a box of SIZE, a width, a depth and a height, whose bottom's corner
    stands at X0, Y0, Z, as a component of its own named box_<PREFIX>_<n>, so
    anyone may move it."""
    w, d, h = size
    b.n[prefix] += 1
    comp = b.component('box_%s_%d' % (prefix, b.n[prefix]), (x0 + w / 2, y0 + d / 2, z), 0.0)
    b.box(comp, (-w / 2, -d / 2, 0.0), (w / 2, d / 2, h), color)


def stack(b, prefix, at, rnd, x0, x1, y, z, depth, high):
    """Fill the stretch from X0 to X1 at Y and height Z, DEPTH meters deep, each
    from AT, with boxes and totes of sizes that RND picks, none taller than HIGH.
    Each is a component of its own, named after PREFIX."""
    x = x0 + 0.05
    while True:
        w = rnd.choice((0.4, 0.5, 0.6, 0.8))
        if x + w > x1 - 0.05:
            break
        d = min(depth - 0.1, rnd.choice((0.4, 0.6, 0.8)))
        h = min(high, rnd.choice((0.3, 0.4, 0.5, 0.7)))
        color = TOTE if rnd.random() < 0.15 else rnd.choice(CARDBOARD)
        loose_box(b, prefix, at[0] + x, at[1] + y - d / 2, at[2] + z, (w, d, h), color)
        x += w + rnd.choice((0.05, 0.1, 0.2))


def rack(b, name, y, rnd):
    """Define the rack row NAME at Y: uprights at each bay's ends, a beam and a deck
    at each level, and boxes on every level.  The lowest level holds no box in a
    bay where a pick slot or an empty slot stands."""
    comp = b.component(name, (0.0, y, 0.0))
    slots = [PICK[p] for p in CUBE] + EMPTY
    taken = [s.place[0] for s in slots if abs(s.place[1] - y) < 0.1 and abs(s.place[2] - LEVELS[0]) < 0.01]
    hd = RACK_DEPTH / 2
    nbay = int(round((RACK_X[1] - RACK_X[0]) / BAY))
    for i in range(nbay + 1):
        x = RACK_X[0] + i * BAY
        for side in (-1, 1):
            b.box(comp, (x - POST, side * hd - POST, 0.0), (x + POST, side * hd + POST, RACK_H), UPRIGHT)
    for z in LEVELS:
        for side in (-1, 1):
            b.box(comp, (RACK_X[0], side * hd - 0.04, z - 0.12), (RACK_X[1], side * hd + 0.04, z - 0.02), BEAM)
        b.box(comp, (RACK_X[0], -hd, z - 0.02), (RACK_X[1], hd, z), DECK)
    for level, z in enumerate(LEVELS):
        high = (LEVELS[level + 1] - z - 0.2) if level + 1 < len(LEVELS) else 0.7
        for i in range(nbay):
            x0 = RACK_X[0] + i * BAY + 0.05
            mid = x0 + BAY / 2
            if level == 0 and any(abs(mid - x) < 0.1 for x in taken):
                continue
            stack(b, '%s_%d' % (name, level), (0.0, y, 0.0), rnd, x0, x0 + BAY - 0.1, 0.0, z, RACK_DEPTH, high)


def table(b, name, y):
    """Define the packing table NAME at Y: a top on four legs."""
    comp = b.component(name, (TABLE_X, y, 0.0))
    hd, hl = TABLE_DEPTH / 2, TABLE_LEN / 2
    b.box(comp, (-hd, -hl, TABLE_TOP - 0.05), (hd, hl, TABLE_TOP), TABLE)
    for sx, sy in ((-1, -1), (-1, 1), (1, -1), (1, 1)):
        cx, cy = sx * (hd - 0.05), sy * (hl - 0.05)
        b.box(comp, (cx - 0.04, cy - 0.04, 0.0), (cx + 0.04, cy + 0.04, TABLE_TOP - 0.05), TABLE)


def building(b, rnd):
    """Define the floor with a line in each cart's color to its belt dock, the
    north and west walls with their dock doors, the conveyor along the east side,
    which leaves through the open door of the north wall, and the pallets of the
    receiving corner."""
    (x0, x1), (y0, y1) = FLOOR_X, FLOOR_Y
    floor = b.component('floor', (0.0, 0.0, 0.0))
    b.box(floor, (x0, y0, -0.05), (x1, y1, 0.0), FLOOR)
    for lane, slot in enumerate(BELT_DOCK):
        color = tuple(0.6 * c + 0.2 for c in CART_COLOR[lane])
        b.mesh(floor, strip(slot.approach, slot.dock[:2], 0.1, 0.004), color)
    # a safety stripe along the foot of the walls
    b.box(floor, (x0, y1 - 0.4, 0.0), (x1, y1 - 0.3, 0.004), STRIPE)
    b.box(floor, (x0 + 0.3, y0, 0.0), (x0 + 0.4, y1, 0.004), STRIPE)
    walls = b.component('walls', (0.0, 0.0, 0.0))
    # the north wall, with the opening of the door the conveyor leaves through
    d0, d1 = OPEN_DOOR - DOOR_WIDE / 2, OPEN_DOOR + DOOR_WIDE / 2
    b.box(walls, (x0 - 0.2, y1, 0.0), (d0, y1 + 0.2, WALL_H), WALL)
    b.box(walls, (d1, y1, 0.0), (x1, y1 + 0.2, WALL_H), WALL)
    b.box(walls, (d0, y1, DOOR_H), (d1, y1 + 0.2, WALL_H), WALL)
    b.box(walls, (x0 - 0.2, y0, 0.0), (x0, y1, WALL_H), WALL)
    for y in (-8.0, -2.0, 4.0):
        b.box(walls, (x0, y - 1.5, 0.0), (x0 + 0.05, y + 1.5, DOOR_H), DOOR)
    for x in (0.0, 6.0):
        b.box(walls, (x - 1.5, y1 - 0.05, 0.0), (x + 1.5, y1, DOOR_H), DOOR)
    conveyor = b.component('conveyor', (BELT_X, 0.0, 0.0))
    hw = BELT_WIDE / 2
    b.box(conveyor, (-hw - 0.05, BELT_Y[0], BELT_TOP - 0.12), (hw + 0.05, BELT_Y[1], BELT_TOP - 0.02), DECK)
    b.box(conveyor, (-hw, BELT_Y[0], BELT_TOP - 0.02), (hw, BELT_Y[1], BELT_TOP), DARK)
    nleg = 14
    for i in range(nleg):
        y = BELT_Y[0] + 0.5 + i * (BELT_Y[1] - BELT_Y[0] - 1.0) / (nleg - 1)
        b.box(conveyor, (-hw - 0.05, y - 0.05, 0.0), (hw + 0.05, y + 0.05, BELT_TOP - 0.12), DECK)
    pallets = b.component('pallets', (0.0, 0.0, 0.0))
    for i in range(5):
        for j in range(2):
            x, y = -15.5 + i * 1.6, -11.2 + j * 1.4
            b.box(pallets, (x - 0.6, y - 0.5, 0.0), (x + 0.6, y + 0.5, 0.15), WOOD)
            for level in range(rnd.choice((1, 2, 3))):
                z = 0.15 + level * 0.48
                loose_box(b, 'pallet', x - 0.55, y - 0.45, z, (1.1, 0.9, 0.48), rnd.choice(CARDBOARD))


def obstacles(b, rnd):
    """Define the staging area that stands where cart 3 would drive straight from
    the receiving table to the south rack row: pallets stacked with boxes, a ring
    of hazard bollards around them, and a parked forklift."""
    comp = b.component('staging', (0.0, 0.0, 0.0))
    for x in (-0.3, 1.1, 2.5):
        for y in (-8.2, -6.9):
            b.box(comp, (x - 0.6, y - 0.5, 0.0), (x + 0.6, y + 0.5, 0.15), WOOD)
            for level in range(rnd.choice((2, 3, 4))):
                z = 0.15 + level * 0.48
                loose_box(b, 'staging', x - 0.55, y - 0.45, z, (1.1, 0.9, 0.48), rnd.choice(CARDBOARD))
    for i in range(7):
        for y in (-8.95, -6.15):
            x = -1.1 + i * 0.75
            b.box(comp, (x - 0.06, y - 0.06, 0.0), (x + 0.06, y + 0.06, 0.9), STRIPE)
            b.box(comp, (x - 0.065, y - 0.065, 0.55), (x + 0.065, y + 0.065, 0.7), DARK)
    # a forklift parked east of the pallets, its forks toward them
    x, y = 4.3, -7.5
    b.box(comp, (x - 0.5, y - 0.45, 0.15), (x + 0.6, y + 0.45, 1.0), STRIPE)
    b.box(comp, (x - 0.3, y - 0.45, 1.0), (x + 0.4, y + 0.45, 1.05), DARK)
    for sy in (-0.4, 0.4):
        b.box(comp, (x - 0.35, y + sy - 0.03, 1.05), (x - 0.3, y + sy + 0.03, 2.1), DARK)
        b.box(comp, (x + 0.35, y + sy - 0.03, 1.05), (x + 0.4, y + sy + 0.03, 2.1), DARK)
    b.box(comp, (x - 0.35, y - 0.45, 2.1), (x + 0.4, y + 0.45, 2.15), DARK)
    b.box(comp, (x - 0.65, y - 0.4, 0.1), (x - 0.55, y + 0.4, 2.2), DARK)
    for sy in (-0.25, 0.25):
        b.box(comp, (x - 1.4, y + sy - 0.06, 0.08), (x - 0.65, y + sy + 0.06, 0.13), DARK)
    for sx in (-0.3, 0.4):
        for sy in (-0.45, 0.45):
            b.box(comp, (x + sx - 0.17, y + sy - 0.06, 0.0), (x + sx + 0.17, y + sy + 0.06, 0.34), DARK)


def cart(b, lane):
    """Define cart LANE, at home: a chassis in its color, four wheels,
    and a light bar across its front that shows which way it faces."""
    x, y, heading = home(lane)
    comp = b.component(cart_path(lane)[len(ROOT) + 1:], (x, y, 0.0), heading)
    hx, hy = CART_LEN / 2, CART_WIDE / 2
    b.box(comp, (-hx, -hy, 0.1), (hx, hy, CART_DECK), CART_COLOR[lane])
    b.box(comp, (hx - 0.06, -hy + 0.1, CART_DECK), (hx, hy - 0.1, CART_DECK + 0.08), STRIPE)
    for sx, sy in ((-1, -1), (-1, 1), (1, -1), (1, 1)):
        cx, cy = sx * (hx - 0.2), sy * hy
        b.box(comp, (cx - 0.12, cy - 0.05, 0.0), (cx + 0.12, cy + 0.05, 0.24), DARK)


def build(stage):
    """Define the warehouse on STAGE: the fixed parts, the carts, and the box of
    each pick slot."""
    b = Builder(stage)
    fixed(b)
    for g, slots in enumerate(GROUP):
        for k, slot in enumerate(slots):
            comp = b.component(box_path(g, k)[len(ROOT) + 1:], slot.place, slot.dock[2])
            b.box(comp, (-BOX / 2, -BOX / 2, 0.0), (BOX / 2, BOX / 2, BOX), CARDBOARD[g])
    for lane in range(len(WRITER)):
        cart(b, lane)
    for k in range(len(STOCK)):
        comp = b.component(stock_path(k)[len(ROOT) + 1:], STOCK[k].place, 0.0)
        b.box(comp, (-BOX / 2, -BOX / 2, 0.0), (BOX / 2, BOX / 2, BOX), CARDBOARD[3] if k % 2 else TOTE)


PICK.update(shelf_boxes())


def main():
    """Parse the command line, write the warehouse, and return the exit code."""
    from pxr import Usd, UsdGeom
    import compose
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('-out', required=True, help='the .usda file to write')
    args = parser.parse_args([compose.x2_flag(a) for a in sys.argv[1:]])
    os.makedirs(os.path.dirname(os.path.abspath(args.out)), exist_ok=True)
    stage = Usd.Stage.CreateNew(args.out)
    UsdGeom.SetStageUpAxis(stage, UsdGeom.Tokens.z)
    UsdGeom.SetStageMetersPerUnit(stage, 1.0)
    stage.SetDefaultPrim(UsdGeom.Xform.Define(stage, ROOT).GetPrim())
    build(stage)
    stage.GetRootLayer().Save()
    print('samp_usdedit.factory  out:%s  carts:%d  pick_boxes:%d  boxes:%d'
          % (args.out, len(WRITER), len(PICK), len(boxes())))
    return 0


if __name__ == '__main__':
    sys.exit(main())
