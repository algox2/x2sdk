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
# Source: py/samp_usdedit/dispatch.py
#

"""The dispatch of the warehouse demo, which env.py runs: it gives each idle cart
the task to fetch a box from a pick slot to the belt.

A pick box is free when it shows, nobody holds it, it stands at its slot, and
no cart's open task names it.  A cart is idle when it shows and its run of its
newest task ended, or when it has had no task yet.  The dispatch pairs each
idle cart with the free box nearest to it, by the meters the cart drives around
the boxes on the floor (grid.py), the nearest pair first.  A box
goes to a cart only when a way around those boxes leads from the cart to the
box's slot, and no other cart stands parked in the way of the slot, so a parked
cart in the way gets the box itself.  A cart that quit its task, as one does
that stood still with it for cart.STALL_SEC, counts as idle, and for QUIT_SEC it
gets any box but the one it quit, which goes to another cart.  The meters a cart
drives count from where it backs out to, when it stands where it may not turn
(grid.py).  It writes the task to the cart's
attribute x2:task, as {"id": n, "box": path}, with ids counted up from the
largest the view holds.
A cart that hides, as one a demo.sh carts deleted, keeps its task, and its box
is free to the other carts until it shows again.  A row of x2:reset drops
every task, and puts every cart and box home.

The boxes that lie on the floor, as one a visitor dropped or a cart knocked off a
shelf, are paired first, and the free pick boxes go to the carts left over.  The dispatch counts a box as on the floor once it shows,
nobody holds it, it lies on the floor or on other boxes off every fixed part
below the height a cart reaches, no other box lies on it, no row moved it for
REST_SEC, and a cart finds a slot around it clear of the other boxes on the
floor (grid.py).  Of the box's slots, the dispatch takes the first whose approach
an idle cart reaches.  Its task names where the box lies, the rectangle of the
ground it covers and the slot, as {"id": n, "box": path, "at": [x, y, z], "foot":
[x, y, a, b, h], "dock": [x, y, heading], "approach": [x, y]}.  A box on the floor goes to an idle
cart, or to a cart that drives to a pick box nobody holds yet, which drops that
run for the box on the floor.

The box that a cart put on the belt rides out through the door and stays away
until a reset (env.py), so the carts empty the warehouse and then stand idle.
"""

import json
import math

import numpy

import cart
import factory
import grid
import record

# a box on the floor counts as at rest once no row moved it for REST_SEC seconds
REST_SEC = 1.0
# seconds for which a cart that quit a box gets other boxes
QUIT_SEC = 60.0


def near(rects, region):
    """The rectangles of RECTS, as grid.footprint() gives them, that reach into
    REGION, [x0, y0, x1, y1], as a tuple."""
    x0, y0, x1, y1 = region
    return tuple(tuple(r) for r in rects
                 if x0 - r[2] - r[3] < r[0] < x1 + r[2] + r[3] and y0 - r[2] - r[3] < r[1] < y1 + r[2] + r[3])


class Dispatch:
    """The tasks of the carts, which go out through OUT, an object with an
    edit(layer, key, value) method, and GRID, a grid.Grid, which says how far a
    cart drives: what the view says of each cart and each pick box."""

    def __init__(self, out, grid):
        self.out = out
        self.grid = grid
        self.cart = {factory.cart_path(lane): {'at': factory.home(lane)[:2], 'pose': factory.home(lane),
                                               'visible': True, 'task': None, 'run': None, 'quit': {}}
                     for lane in range(len(factory.WRITER))}
        boxes = factory.boxes()
        self.home = {path: home for path, (home, _) in boxes.items()}
        self.size = {path: size for path, (_, size) in boxes.items()}
        self.box = {path: {'at': home, 'owner': '', 'visible': True, 'since': 0.0,
                           'orient': [1.0, 0.0, 0.0, 0.0]}
                    for path, home in self.home.items()}
        self.next_id = 1
        self.nevent = 0
        # the slots of each box on the floor, as (rect, near, region, slots): the
        # box's rectangle, the other boxes in the region whose parts and boxes the
        # slots depend on, the region, and the slots
        self.slotted = {}
        # whether the reader caught up with the view; it takes a reset row only
        # from then on, since the rows it read before already hold what the reset did
        self.started = False

    def row(self, key, text, t=0.0):
        """Take TEXT, the view's row under KEY, None for a delete, which X2
        sequenced at T seconds since the epoch, when it is one of a cart or of a
        pick box, whoever wrote it.  A task row older than the
        cart's task that the dispatch knows is skipped, since it echoes a task
        that the dispatch already replaced."""
        path, _, prop = key.partition('.')
        if prop == record.RESET:
            if self.started:
                self.reset(t)
            return
        v = None if text is None else json.loads(text).get('v')
        c = self.cart.get(path)
        b = self.box.get(path)
        if c is not None:
            if prop == 'xformOp:translate' and record.point(v, 3):
                c['at'] = record.point(v, 3)[:2]
                c['pose'] = c['at'] + (c['pose'][2],)
            elif prop == 'xformOp:orient' and record.orient(v):
                c['pose'] = (c['pose'][0], c['pose'][1], record.heading_of(record.orient(v)))
            elif prop == 'visibility':
                c['visible'] = v != 'invisible'
            elif prop == record.TASK:
                task = cart.task_of(v)
                if task is not None:
                    self.next_id = max(self.next_id, task['id'] + 1)
                    if c['task'] is None or task['id'] >= c['task']['id']:
                        c['task'] = task
                        self.note_quit(c, t)
            elif prop == record.RUN:
                c['run'] = record.parse_dict(v)
                self.note_quit(c, t)
        elif b is not None:
            b['since'] = t
            if prop == 'xformOp:translate' and record.point(v, 3):
                b['at'] = record.point(v, 3)
            elif prop == 'xformOp:orient' and record.orient(v):
                b['orient'] = record.orient(v)
            elif prop == 'visibility':
                b['visible'] = v != 'invisible'
            elif prop == record.OWNER:
                b['owner'] = v if isinstance(v, str) else ''

    def note_quit(self, c, t):
        """Record that the cart C quit the box of its task at T seconds since the epoch,
        when its run quit that task.  A snapshot holds a cart's run row before its task
        row, so each of the two rows calls it."""
        run, task = c['run'], c['task']
        if run is not None and run.get('quit') and task is not None and run.get('task') == task['id']:
            c['quit'][task['box']] = t

    def reset(self, t):
        """Drop every task, and put every cart and box home, as a reset at T seconds
        since the epoch has them."""
        for lane in range(len(factory.WRITER)):
            self.cart[factory.cart_path(lane)].update(at=factory.home(lane)[:2], pose=factory.home(lane),
                                                      task=None, run=None, quit={})
        for path, home in self.home.items():
            self.box[path].update(at=home, owner='', visible=True, since=t, orient=[1.0, 0.0, 0.0, 0.0])

    def in_way(self, path, slot):
        """Whether a cart other than the one at PATH stands parked, idle and
        showing, where it overlaps a cart at SLOT's dock or approach."""
        dock = slot.dock
        approach = slot.approach + (dock[2],)
        return any(q != path and self.idle(c) and any(cart.overlap(c['pose'], p) for p in (dock, approach))
                   for q, c in self.cart.items())

    def field(self, ground, path):
        """The meters the cart at PATH drives to each cell over GROUND, the grid
        around the boxes on the floor, from where it backs out to, as Grid.field()
        gives them; inf everywhere when no line leads it out."""
        out = ground.exit(self.cart[path]['pose'])
        return ground.field(out) if out is not None else numpy.full((grid.NX, grid.NY), math.inf)

    def reach(self, ground, path, slot):
        """The meters the cart at PATH drives to the approach of SLOT over GROUND,
        the grid around the boxes on the floor, or inf when no way leads there."""
        return float(self.field(ground, path)[ground.cell(slot.approach)])

    def idle(self, c):
        """Whether the cart C shows and its run of its task ended, or it has no task.
        A cart that holds its task to plan it again is not idle."""
        if not c['visible']:
            return False
        run = c['run']
        return c['task'] is None or (run is not None and run.get('task') == c['task']['id'] and 't0' not in run
                                     and not run.get('hold'))

    def spare(self, c):
        """Whether the cart C shows and runs its task of a pick box that nobody holds
        yet, so it may drop the run for a box on the floor."""
        task, run = c['task'], c['run']
        if not c['visible'] or task is None or 'at' in task or run is None or 't0' not in run:
            return False
        b = self.box.get(task['box'])
        return run.get('task') == task['id'] and b is not None and not b['owner']

    def free(self, path, taken):
        """Whether the box at PATH shows, nobody holds it, it stands at its slot,
        and TAKEN, the boxes of open tasks, leaves it out."""
        b = self.box[path]
        return (path in factory.PICK and path not in taken and b['visible'] and not b['owner']
                and math.dist(b['at'], factory.PICK[path].place) < cart.NEAR)

    def floor(self):
        """The rectangle of the ground under each box that shows, that nobody holds
        and that lies on the floor, by the box's path in sorted order."""
        return {p: [round(v, 2) for v in self.foot(p)[0]] for p, b in sorted(self.box.items())
                if b['visible'] and not b['owner'] and self.grid.on_floor(self.foot(p))}

    def fallen(self, path, taken, now, floor, over, ground, reached):
        """The slot of the box at PATH when it lies on the floor at NOW seconds since
        the epoch, shows, nobody holds it, and TAKEN, the boxes of open tasks,
        leaves it out; else None.  FLOOR holds the boxes on the floor as floor()
        gives them, and OVER the boxes stacked with each as stacks() gives them.
        The slot keeps clear of the other boxes on the floor, so a box that they
        wall in waits until they leave.  Of the box's slots, the first whose
        approach is a cell of REACHED, a mask of the cells of GROUND that a cart
        reaches, wins, else the first.  The slots of a box hold until it or a box
        in the region they depend on moves."""
        b = self.box[path]
        if path in taken or path not in floor or now - b['since'] < REST_SEC or self.covered(path, over):
            return None
        rect = self.foot(path)[0]
        others = [r for p, r in floor.items() if p != path and p not in over[path]]
        hit = self.slotted.get(path)
        if hit is None or hit[0] != rect or hit[1] != near(others, hit[2]):
            slots, region = ground.slots([round(v, 3) for v in b['at']], rect, others)
            hit = (rect, near(others, region), region, slots)
            self.slotted[path] = hit
        slots = hit[3]
        return next((s for s in slots if reached[ground.cell(s.approach)]), slots[0] if slots else None)

    def foot(self, path):
        """The footprint of the box at PATH, as grid.footprint() gives it, worked
        out once for each pose of the box."""
        b = self.box[path]
        pose = (b['at'], tuple(b['orient']))
        if b.get('foot', (None,))[0] != pose:
            b['foot'] = (pose, grid.footprint(b['at'], self.size[path], b['orient']))
        return b['foot'][1]

    def stacked(self, path, other):
        """Whether the footprints of the boxes at PATH and OTHER overlap where the
        middle of one of them stands, so one of them lies on the other."""
        mine, theirs = self.foot(path)[0], self.foot(other)[0]
        return grid.distance(theirs[0], theirs[1], mine) == 0.0 or grid.distance(mine[0], mine[1], theirs) == 0.0

    def stacks(self, paths):
        """The boxes among PATHS that each box at PATHS is stacked with, by its path.
        Only two boxes whose middles stand closer than their half diagonals added
        up can be stacked, so the check runs on those pairs alone."""
        rects = numpy.array([self.foot(p)[0] for p in paths], dtype=float).reshape(-1, 5)
        r = numpy.hypot(rects[:, 2], rects[:, 3])
        d = numpy.hypot(rects[:, None, 0] - rects[None, :, 0], rects[:, None, 1] - rects[None, :, 1])
        over = {p: set() for p in paths}
        for i, j in numpy.argwhere(numpy.triu(d < r[:, None] + r[None, :], 1)):
            if self.stacked(paths[i], paths[j]):
                over[paths[i]].add(paths[j])
                over[paths[j]].add(paths[i])
        return over

    def covered(self, path, over):
        """Whether another box lies on the box at PATH, of those that OVER, as
        stacks() gives it, says are stacked with it, so a cart takes that one first."""
        low = self.foot(path)[1]
        return any(self.foot(p)[1] > low + self.size[path][2] / 2 for p in over[path])

    def tick(self, now):
        """Pair the idle carts at NOW seconds since the epoch with the boxes on the
        floor, the nearest pair first, and then the idle carts left over with the
        free pick boxes the same way; send each pair's task, and return how many
        tasks went out."""
        floor = self.floor()
        # one grid around every box on the floor measures the way to each slot, since
        # a slot's approach stands farther from its own box than that box blocks
        ground = self.grid.around(list(floor.values()))
        for c in self.cart.values():
            c['quit'] = {box: t for box, t in c['quit'].items() if now - t < QUIT_SEC}
        idle = [path for path, c in sorted(self.cart.items()) if self.idle(c)]
        spare = [path for path, c in sorted(self.cart.items()) if self.spare(c)]
        if not idle and not spare:
            return 0
        taken = {c['task']['box'] for path, c in self.cart.items() if c['visible'] and c['task'] and path not in idle}
        over = self.stacks([p for p, b in sorted(self.box.items()) if b['visible'] and not b['owner']])
        reached = numpy.zeros((grid.NX, grid.NY), dtype=bool)
        for path in idle + spare:
            reached |= numpy.isfinite(self.field(ground, path))
        fallen = [(p, self.fallen(p, taken, now, floor, over, ground, reached)) for p in floor]
        n = self.pair(idle + spare, [(p, s) for p, s in fallen if s is not None], ground, True)
        idle = [path for path in idle if self.idle(self.cart[path])]
        free = [p for p in factory.PICK if self.free(p, taken)]
        return n + self.pair(idle, [(p, factory.PICK[p]) for p in free], ground, False)

    def pair(self, carts, work, ground, floor):
        """Give each of CARTS a task of one box of WORK, a list of a box's path and
        its slot, the pair whose cart drives the fewest meters over GROUND first,
        and return how many tasks went out.  FLOOR says that the boxes lie on the
        floor, so each task names where its box lies.  Two slots in one cell of the
        grid tie, so the straight line to each approach breaks the tie."""
        pairs = sorted((self.reach(ground, q, slot), math.dist(self.cart[q]['at'], slot.approach), q, box, slot)
                       for q in carts for box, slot in work)
        done = set()
        for d, _, path, box, slot in pairs:
            if math.isinf(d):
                break
            if path in done or box in done or box in self.cart[path]['quit'] or self.in_way(path, slot):
                continue
            done |= {path, box}
            c = self.cart[path]
            c['task'] = {'id': self.next_id, 'box': box}
            if floor:
                c['task']['at'] = list(slot.place)
                c['task']['foot'] = [round(v, 2) for v in self.foot(box)[0]]
                c['task']['dock'] = [round(v, 3) for v in slot.dock]
                c['task']['approach'] = [round(v, 3) for v in slot.approach]
            self.next_id += 1
            key = record.make_key('%s.%s' % (path, record.TASK), 'default')
            self.out.edit('layout', key, record.value('string', json.dumps(c['task'], sort_keys=True)))
            self.nevent += 1
        return len(done) // 2
