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
# Source: py/samp_usdedit/cart.py
#

"""One cart of the warehouse demo, which carries out the tasks env.py gives it
and publishes where it and the box it carries stand.

  cart.py -name:alice [-hz:30] [-speed:0] [-seconds:0]

env.py gives the cart a task by the attribute x2:task of the cart's prim: fetch
a box from its pick slot, or from the place AT on the floor where the task says
it lies, from the slot grid.py works out around it.  The cart starts a run for the task.  It writes the
run to its own attribute x2:run, with the time it starts and the pose it starts
from, and plans it (Plan): drive to the slot's approach, dock, slide the box onto
its deck, back out, drive to its own dock beside the belt, slide the box onto
the belt, and back out.  When the run ends, the cart writes the run as ended,
and env.py gives it the next task.  A cart that carries nothing and stands still
with its task for STALL_SEC writes the run as quit, and env.py gives it another
box.  A drive turns the cart on the spot to face
where it goes, then moves it straight there, along the legs that grid.py plans
around the fixed parts.

A cart keeps clear of the other carts and of the boxes on the floor.  When a run
starts, the cart plans around each cart that stands parked and each box that
lies on the floor, and then times the plan against the open runs of the other
carts, which it rebuilds from their x2:run rows, and against every other cart
standing still where it stands now.  Where its footprint would
come within GAP of another cart's, it waits before that leg, up to WAIT_SEC.
A wait that would last longer is a cart in the way, and the cart plans around
where that cart stands.  The run row names the obstacles and the waits.  Runs
rank by their start and then by the cart's path, and a run yields to every run
that ranks before it, so two carts never wait for each other.  Two runs that
started before either cart read the other's row did not see each other, so a
cart that reads a run ranked before its own and crossing its path starts its
task again from where it stands, and the new run yields to it.  A box that lands on the floor in the way of a driving
cart makes the cart start the task again from where it stands, around the box.

The pose of a cart is a pure function of its run and the wall clock.  So a cart
that restarts reads its run from the view, stands where the run has it now,
and goes on.

The cart is a writer of its own, named in factory.WRITER, such as alice.  It
writes the stream <prefix>/in/<writer>, embedded in the partition the composer
reads.  HZ times a second it works out where the cart and the box it carries
stand, and publishes each translate and orient that moved since it last
published it.  A cart at rest publishes nothing.  The cart claims the box while
it carries it, and reads the view to drop a task whose box a visitor holds or
moved (Cart).

A row of x2:reset drops the cart's task and run, and the cart publishes its
pose at home, along with the box it held, at its slot and free.  Those edits
undo the moves of the cart that the composer applied after the reset.

The cart shows itself when it starts.  A stop by SIGTERM, which
`userproc -stop` and `userproc -del` send, hides the cart and the box it holds.
"""

import argparse
import json
import math
import signal
import sys
import time

import bisect

import compose
import factory
import grid
import record
from grid import footprint

# seconds a cart takes to slide a box between a slot and its deck, and to lift or
# lower it to the height it goes to
TRANSFER_SEC = 1.5
LIFT_SEC = 0.5
# degrees a second the cart turns on the spot
TURN_DPS = 120.0
# how far from its slot's place a box may stand and still be taken, in meters
NEAR = 0.15
# meters two carts keep between their footprints
GAP = 0.15
# the longest a cart waits for another before it plans around it, and the step by
# which a wait grows, in seconds
WAIT_SEC = 8.0
WAIT_STEP = 0.5
# the longest a cart waits for a cart whose avoid point would close its way, in seconds
WAIT_MAX = 60.0
# the most seconds the waits of a run may add up to; a run that waits longer is no
# run a cart makes, and sampling it would cost the other carts each tick
WAIT_SUM = 600.0
# seconds a cart that finds no way to its goal holds its task before it plans again
RETRY_SEC = 1.0
# seconds a cart with a task and no box stands still before it quits the task
STALL_SEC = 10.0
# seconds between the moments at which a cart compares its plan with another's
DT = 0.1
# how far a parked cart reaches from its middle, in meters
CART_R = math.hypot(factory.CART_LEN / 2, factory.CART_WIDE / 2)
# how far ahead along its path a driving cart looks for a box on the floor, and
# the meters between two looks, in meters
AHEAD = 3.0
LOOK = 0.25
# the meters a box on the belt keeps from the box a cart puts down beside it
BELT_GAP = 0.1


def log(text):
    """Write one log line to stderr."""
    print('samp_usdedit.cart  ' + text, file=sys.stderr, flush=True)


def add_wait(waits, k, sec):
    """Append the wait of SEC seconds before step K to WAITS, a run's list of
    [step index, seconds] pairs, adding it to the last pair when that one waits
    before the same step."""
    if waits and waits[-1][0] == k:
        waits[-1][1] = round(waits[-1][1] + sec, 3)
    else:
        waits.append([k, sec])


def overlap(a, b, gap=GAP):
    """Whether carts at poses A and B, each an x, y and heading in degrees, come
    within GAP meters of each other: whether their footprints, each grown by
    GAP/2, overlap along every axis of both."""
    hl, hw = factory.CART_LEN / 2 + gap / 2, factory.CART_WIDE / 2 + gap / 2
    frames = []
    for x, y, h in (a[:3], b[:3]):
        c, s = math.cos(math.radians(h)), math.sin(math.radians(h))
        frames.append((x, y, c, s))
    for _, _, c, s in frames:
        for ax, ay in ((c, s), (-s, c)):
            span = []
            for x, y, fc, fs in frames:
                m = x * ax + y * ay
                r = hl * abs(fc * ax + fs * ay) + hw * abs(-fs * ax + fc * ay)
                span.append((m - r, m + r))
            if span[0][1] < span[1][0] or span[1][1] < span[0][0]:
                return False
    return True


class Step:
    """One step of a run, from T0 to T1 seconds into it: the cart goes from pose AT
    to pose TO, each an x, y and heading in degrees.  While the step runs, the box
    CARRY rides on the cart's deck, or the box MOVE slides from place SRC to place
    DST, each an x, y, z and heading."""

    def __init__(self, t0, dur, at, to, carry=None, move=None, src=None, dst=None, still=False):
        self.still = still
        self.t0 = t0
        self.t1 = t0 + dur
        self.at = at
        self.to = to
        self.carry = carry
        self.move = move
        self.src = src
        self.dst = dst


def lerp(a, b, s):
    """The point a fraction S of the way from A to B, member by member."""
    return tuple(x + (y - x) * s for x, y in zip(a, b))


def deck(pose):
    """Where a box on the deck of a cart at POSE stands: x, y, z and heading."""
    return (pose[0], pose[1], factory.CART_DECK, pose[2])


class Plan:
    """The steps of a run in which a cart that stands at pose AT, an x, y and
    heading, and drives SPEED meters a second over GRID, a grid.Grid, fetches
    the box at the path BOX from its pick slot and puts it on the belt at BELT, a
    slot, or from PICK, a slot, when given.  The run starts at 0 seconds and ends
    at END; PUT is where the box stands once it is on the belt.  A cart that stands
    where it may not turn, as one docked at a slot, first backs out.  A LOADED cart
    carries the box from the start, and drives it to the belt.  NOWAY says that the
    grid found no way to one of the points that the cart drives to."""

    def __init__(self, grid, at, box, belt, speed, pick=None, loaded=False):
        self.grid = grid
        self.speed = speed
        self.steps = []
        self.t = 0.0
        self.pose = tuple(at)
        self.noway = False
        carry = box if loaded else None
        if not grid.free(self.pose):
            out = grid.exit(self.pose)
            if out is None:
                self.noway = True
            else:
                self.move(out, carry)
        if not loaded:
            pick = pick or factory.PICK[box]
            self.drive(pick.approach)
            self.dock(pick)
            self.slide(box, pick.place + (self.pose[2],), deck(self.pose))
            self.move(pick.approach, box)
        self.drive(belt.approach, box)
        self.dock(belt, box)
        self.put = belt.place + (self.pose[2],)
        # the step that starts the slide onto the belt
        self.belt_k = len(self.steps)
        self.slide(box, deck(self.pose), self.put)
        self.move(belt.approach)
        self.end = self.t

    def add(self, dur, to, **kw):
        """Append a step of DUR seconds that takes the cart to pose TO."""
        self.steps.append(Step(self.t, dur, self.pose, to, **kw))
        self.t += dur
        self.pose = to

    def turn(self, heading, carry=None):
        """Turn the cart on the spot to HEADING, the short way round."""
        delta = (heading - self.pose[2] + 180.0) % 360.0 - 180.0
        if abs(delta) > 1e-6:
            self.add(abs(delta) / TURN_DPS, self.pose[:2] + (self.pose[2] + delta,), carry=carry)

    def move(self, to, carry=None):
        """Move the cart straight to the point TO, keeping its heading, so it backs
        out when TO is behind it."""
        dist = math.hypot(to[0] - self.pose[0], to[1] - self.pose[1])
        if dist > 1e-6:
            self.add(dist / self.speed, (to[0], to[1], self.pose[2]), carry=carry)

    def go(self, to, carry=None):
        """Drive the cart to the point TO: turn to face it, then move straight there."""
        if math.hypot(to[0] - self.pose[0], to[1] - self.pose[1]) > 1e-6:
            self.turn(math.degrees(math.atan2(to[1] - self.pose[1], to[0] - self.pose[0])), carry)
            self.move(to, carry)

    def drive(self, to, carry=None):
        """Drive the cart to the point TO along the legs the grid plans, and mark the
        plan NOWAY when no way leads there."""
        path = self.grid.path(self.pose, to)
        if path is None:
            self.noway = True
        for p in path or []:
            self.go(p, carry)

    def dock(self, slot, carry=None):
        """Drive the cart from SLOT's approach into its dock, facing the slot."""
        self.go(slot.dock[:2], carry)
        self.turn(slot.dock[2], carry)

    def slide(self, box, src, dst):
        """Slide BOX from place SRC to place DST while the cart stands still.  A box
        that goes up lifts first, and one that goes down slides first, so it
        clears the edge of the deck, the shelf or the belt."""
        if dst[2] > src[2]:
            mid = (src[0], src[1], dst[2], src[3])
            self.add(LIFT_SEC, self.pose, move=box, src=src, dst=mid)
            self.add(TRANSFER_SEC, self.pose, move=box, src=mid, dst=dst)
        else:
            mid = (dst[0], dst[1], src[2], dst[3])
            self.add(TRANSFER_SEC, self.pose, move=box, src=src, dst=mid)
            self.add(LIFT_SEC, self.pose, move=box, src=mid, dst=dst)

    def delay(self, k, sec):
        """Hold the cart still for SEC seconds before step K, which then starts, as
        every step after it, SEC seconds later.  A wait that step K or the step
        before it already holds grows by SEC, so the steps keep their indices."""
        still = k if self.steps[k].still else k - 1 if k > 0 and self.steps[k - 1].still else None
        if still is None:
            step = self.steps[k]
            if k <= self.belt_k:
                self.belt_k += 1
            for later in self.steps[k:]:
                later.t0 += sec
                later.t1 += sec
            # before a slide the cart carries what it carried as the step before ended
            carry = step.carry if step.move is None or k == 0 else self.steps[k - 1].carry
            self.steps.insert(k, Step(step.t0 - sec, sec, step.at, step.at, carry=carry, still=True))
        else:
            self.steps[still].t1 += sec
            for later in self.steps[still + 1:]:
                later.t0 += sec
                later.t1 += sec
        self.t += sec
        self.end += sec

    def index(self, t):
        """The index of the step that runs at T seconds into the run, or the number
        of steps after the end."""
        return bisect.bisect_right([step.t1 for step in self.steps], t)

    def at(self, t):
        """The cart's pose at T seconds into the run, the box it holds then or None,
        and the box's place, as (pose, box, place).  After the end, the cart
        stands where the run left it and holds no box."""
        k = self.index(t)
        for step in self.steps[k:k + 1]:
            if t < step.t1:
                s = max(0.0, (t - step.t0) / (step.t1 - step.t0))
                pose = lerp(step.at, step.to, s)
                if step.carry:
                    return pose, step.carry, deck(pose)
                if step.move:
                    return pose, step.move, lerp(step.src, step.dst, s)
                return pose, None, None
        return self.pose, None, None


def pick_of(grid, run):
    """The slot the box of RUN, a task or a run, is fetched from: its pick slot,
    the dock and approach that the run names, or the slot GRID works out around
    the place AT where the run says it lies; None when there is none."""
    box = run.get('box')
    at = run.get('at')
    size = factory.boxes().get(box)
    dock, approach = run.get('dock'), run.get('approach')
    if isinstance(at, list) and len(at) == 3 and isinstance(dock, list) and len(dock) == 3 \
            and isinstance(approach, list) and len(approach) == 2:
        return factory.Slot(tuple(at), tuple(dock), tuple(approach))
    if isinstance(at, list) and len(at) == 3 and size is not None:
        foot = run.get('foot')
        return grid.slot(at, foot if isinstance(foot, list) and len(foot) == 5 else footprint(at, size[1])[0])
    return factory.PICK.get(box)


def slot_ok(d):
    """Whether the place, footprint, dock and approach that D, a task or a run,
    names are each of their shape and stand over the warehouse floor, where a
    cart may reach them."""
    return all(k not in d or floor_point(record.point(d[k], n))
               for k, n in (('at', 3), ('foot', 5), ('dock', 3), ('approach', 2)))


def floor_point(p):
    """Whether P, a point whose first two parts are x and y, stands over the
    warehouse floor; False for None."""
    return p is not None and factory.FLOOR_X[0] <= p[0] <= factory.FLOOR_X[1] \
        and factory.FLOOR_Y[0] <= p[1] <= factory.FLOOR_Y[1]


def task_of(v):
    """The task row V as a dict, or None when it is none, or when a cart could not
    carry it out: an integer id, a box of the warehouse, and a slot of its shape.
    The view takes a cart's task from any writer, so a malformed row is skipped."""
    task = record.parse_dict(v)
    ok = task is not None and isinstance(task.get('id'), int) and not isinstance(task['id'], bool) \
        and task.get('box') in factory.boxes() and slot_ok(task)
    return task if ok else None


def run_of(v):
    """The run row V as a dict, or None when it is none, or when a cart could not
    rank or plan it: every run names its integer task, and a started run needs a
    t0, a box of the warehouse, the pose it starts from, a slot of its shape, and
    any speed, waits and obstacles it names in their shapes.  The view takes a
    cart's run from any writer, so a malformed row is skipped."""
    run = record.parse_dict(v)
    if run is None:
        return None
    wait, avoid = run.get('wait', []), run.get('avoid', [])
    ok = isinstance(run.get('task'), int) and not isinstance(run['task'], bool) and ('t0' not in run or (
        record.num(run['t0'], 1e12) and run.get('box') in factory.boxes() and slot_ok(run)
        and record.point(run.get('from'), 3) is not None
        and record.num(run.get('speed', 1.0), 100.0) and run.get('speed', 1.0) > 0
        and isinstance(wait, list)
        and all(isinstance(w, list) and len(w) == 2 and isinstance(w[0], int) and not isinstance(w[0], bool)
                and 0 <= w[0] and record.num(w[1], WAIT_SUM) and w[1] > 0 for w in wait)
        and sum(w[1] for w in wait) <= WAIT_SUM
        and isinstance(avoid, list)
        and all(isinstance(a, list) and len(a) in (3, 5) and record.point(a, len(a)) is not None for a in avoid)))
    return run if ok else None


def plan_of(grid, run, belt, speed):
    """The plan of RUN, a run row's dict, of a cart that drives over GRID to BELT,
    its belt dock, at SPEED meters a second unless the run names its own: around
    the obstacles the run names, with the waits it names; None when the run names
    no box that a cart may fetch, or when no way leads around its obstacles.  The
    cart fetches a box on the floor from the side that keeps clear of the
    obstacles, when one does, and drives around the box until it docks."""
    avoid = run.get('avoid', [])
    loaded = bool(run.get('loaded'))
    pick = pick_of(grid.around(avoid), run) or pick_of(grid, run)
    if pick is None and not loaded:
        return None
    at, size, foot = run.get('at'), factory.boxes().get(run['box']), run.get('foot')
    if not loaded and isinstance(foot, list) and len(foot) == 5:
        avoid = avoid + [foot]
    elif not loaded and isinstance(at, list) and size is not None:
        avoid = avoid + [[round(at[0], 2), round(at[1], 2), round(math.hypot(*size[1][:2]) / 2, 2)]]
    plan = Plan(grid.around(avoid), run['from'], run['box'], belt, run.get('speed', speed), pick, loaded)
    if plan.noway:
        return None
    for k, sec in run.get('wait', []):
        if 0 <= k < len(plan.steps):
            plan.delay(k, sec)
    return plan


def clear(step, other, t):
    """Whether a cart standing where STEP starts keeps clear of OTHER, a pose as a
    function of time, from the start of STEP until T seconds into the plan."""
    u = step.t0
    while u <= t + 1e-9:
        if overlap(step.at, other(u)):
            return False
        u += DT
    return True


def schedule(plan, others, most=WAIT_SEC):
    """Delay PLAN so that the cart keeps GAP from every other cart, and return the
    waits as [step index, seconds] pairs in the order they went in, along with the
    pose of the cart in the way, or None when the waits stayed within MOST seconds
    in all and each found a place clear of that cart.
    OTHERS gives each other cart's pose at a time in seconds into the plan.  A
    wait goes in before the latest step whose pose stays clear of the other cart
    until the conflict, so the cart waits out of its way; a slide never stops.
    The check samples the plan at every multiple of DT."""
    waits = []
    total = 0.0
    t = 0.0
    while t <= plan.end + DT:
        pose = plan.at(t)[0]
        hit = next((o for o in others if overlap(pose, o(t))), None)
        if hit is None:
            t += DT
            continue
        k = min(plan.index(t), len(plan.steps) - 1)
        while k >= 0 and (plan.steps[k].move or not clear(plan.steps[k], hit, t)):
            k -= 1
        if k < 0 or total + WAIT_STEP > most:
            return waits, hit(t)
        t = math.floor(plan.steps[k].t0 / DT) * DT
        plan.delay(k, WAIT_STEP)
        add_wait(waits, k, WAIT_STEP)
        total += WAIT_STEP
    return waits, None


class Cart:
    """Cart LANE, which drives SPEED meters a second over GRID, a grid.Grid, and
    publishes its edits through OUT, an object with an edit(layer, key, value)
    method such as a writer.Writer: its task and run, where it stands, the value
    it last published under each key, and the box it holds.

    The cart holds the box of its run while it slides or carries it.  When the
    slide off the slot starts, it claims the box in its writer's name, and when the
    slide onto the belt ends, it frees the box.  It takes the box only when nobody
    else holds it and it stands at its slot, by the view's rows.  Otherwise a
    visitor took or moved it, and the cart ends the run where it stands.  A box the
    view said nothing of counts as at its slot.

    The cart takes its own pose and run from the view's rows until START says it
    runs, and from then on keeps them itself, since the view's rows of them echo
    what the cart already published."""

    def __init__(self, out, lane, speed, grid):
        self.lane = lane
        self.path = factory.cart_path(lane)
        self.name = factory.WRITER[lane]
        self.belt = factory.BELT_DOCK[lane]
        # every box's home and size, by path
        self.sizes = factory.boxes()
        self.speed = speed
        self.grid = grid
        self.out = out
        self.last = {}
        self.nevent = 0
        self.pose = factory.home(lane)
        self.task = None
        self.run = None
        self.plan = None
        self.holding = None
        # the time the cart last published its claim of the box it holds
        self.claimed = 0.0
        # whether the cart caught up with the view: from then on it keeps its own
        # pose and run, and takes a reset row, since the rows it read before
        # already hold what the reset did
        self.started = False
        # after a reset, the box the cart held then, '' for none, until the cart
        # publishes the reset; None while no reset waits
        self.homing = None
        # where each box stands and who holds it, by the view
        self.view = {}
        # each other cart's pose, run and visibility, by the view, and the plan of
        # each run, by its row's text
        self.other = {factory.cart_path(k): {'pose': factory.home(k), 'run': None, 'visible': True}
                      for k in range(len(factory.WRITER)) if k != lane}
        self.plans = {}
        # whether a run of another cart came in since the cart last compared its
        # plan with the runs ranked before it
        self.recheck = False
        # the time before which a cart that found no way holds its task
        self.retry = 0.0
        # the pose the cart last published and the id of its task, and the time
        # since which both stand as they are
        self.still = None
        self.still_since = 0.0

    def row(self, key, text):
        """Take TEXT, the view's row under KEY, None for a delete, when it is one of
        the cart or of a pick box."""
        path, _, prop = key.partition('.')
        if prop == record.RESET and not self.started:
            return
        if prop == record.RESET:
            self.homing = self.holding or ''
            self.holding = self.task = self.run = self.plan = None
            self.pose = factory.home(self.lane)
            self.view = {}
            for k in range(len(factory.WRITER)):
                if k != self.lane:
                    self.other[factory.cart_path(k)].update(pose=factory.home(k), run=None, visible=True)
            return
        v = None if text is None else json.loads(text).get('v')
        if path == self.path:
            if prop == record.TASK and (v is None or task_of(v) is not None):
                self.task = task_of(v)
            elif self.started:
                return
            elif prop == record.RUN:
                self.run = run_of(v)
            elif prop == 'xformOp:translate' and record.point(v, 3):
                self.pose = record.point(v, 3)[:2] + (self.pose[2],)
            elif prop == 'xformOp:orient' and record.orient(v):
                self.pose = (self.pose[0], self.pose[1], record.heading_of(record.orient(v)))
        elif path in self.other:
            o = self.other[path]
            if prop == record.RUN:
                o['run'] = run_of(v)
                self.recheck = True
            elif prop == 'visibility':
                o['visible'] = v != 'invisible'
            elif prop == 'xformOp:translate' and record.point(v, 3):
                o['pose'] = record.point(v, 3)[:2] + (o['pose'][2],)
            elif prop == 'xformOp:orient' and record.orient(v):
                o['pose'] = (o['pose'][0], o['pose'][1], record.heading_of(record.orient(v)))
        elif path.startswith(factory.BOX_PREFIX):
            seen = self.view.setdefault(path, {'at': None, 'owner': '', 'orient': [1.0, 0.0, 0.0, 0.0]})
            if prop == 'xformOp:translate' and record.point(v, 3):
                seen['at'] = list(record.point(v, 3))
            elif prop == 'xformOp:orient' and record.orient(v):
                seen['orient'] = record.orient(v)
            elif prop == record.OWNER:
                seen['owner'] = v if isinstance(v, str) else ''

    def pick(self, task):
        """The slot the box of TASK, a task or a run, is fetched from, or None."""
        return pick_of(self.grid, task)

    def foot(self, path):
        """The footprint of the box at PATH as the view has it, as grid.footprint()
        gives it, or None when the view holds no place for it.  It is worked out once
        for each pose of the box, with the rectangle of the ground under it when the
        box lies on the floor."""
        s = self.view.get(path)
        if s is None or s['at'] is None or path not in self.sizes:
            return None
        pose = (tuple(s['at']), tuple(s['orient']))
        if s.get('foot', (None,))[0] != pose:
            foot = grid.footprint(s['at'], self.sizes[path][1], s['orient'])
            rect = [round(v, 2) for v in foot[0]] if self.grid.on_floor(foot) else None
            s['foot'] = (pose, foot, rect)
        return s['foot'][1]

    def floor(self, box):
        """The boxes other than BOX that lie on the floor and that nobody holds, as
        (path, rect), RECT the rectangle [x, y, a, b, h] of the ground under it."""
        out = []
        for p, s in sorted(self.view.items()):
            if p != box and not s['owner'] and self.foot(p) is not None and s['foot'][2] is not None:
                out.append((p, s['foot'][2]))
        return out

    def ranks_before(self, o, rank):
        """Whether O, another cart, runs a run ranked before RANK, a (t0, path) pair."""
        path = next(p for p, q in self.other.items() if q is o)
        return bool(o['run']) and 't0' in o['run'] and (o['run']['t0'], path) < rank

    def timelines(self, now, before=None):
        """The pose of each other cart that shows and runs, as a function of the
        seconds after NOW; only of the runs ranked before BEFORE, a (t0, path)
        pair, when given."""
        out = []
        for path, o in sorted(self.other.items()):
            run = o['run']
            if not o['visible'] or run is None or 't0' not in run:
                continue
            if before is not None and (run['t0'], path) >= before:
                continue
            key = json.dumps(run, sort_keys=True)
            if key not in self.plans:
                if len(self.plans) > 16:
                    self.plans.clear()
                lane = int(path.rsplit('_', 1)[1]) - 1
                self.plans[key] = plan_of(self.grid, run, factory.BELT_DOCK[lane], factory.SPEED[lane])
            plan, t0 = self.plans[key], run['t0']
            if plan is not None:
                out.append(lambda t, plan=plan, d=now - t0: plan.at(t + d)[0])
        return out
    def takes(self, path):
        """Whether the cart may take the box at PATH: the cart holds it already, or
        nobody holds it and it stands at the slot of the run."""
        seen = self.view.get(path)
        place = self.pick(self.run).place
        return (seen is None or seen['owner'] == self.name
                or (not seen['owner'] and (seen['at'] is None or math.dist(seen['at'], place) < NEAR)))

    def set(self, path, attr, type_name, v):
        """Publish V, of USD type TYPE_NAME, as the attribute ATTR of the part at
        PATH, or its delete when V is None, when it differs from what the cart
        last published there."""
        key = record.make_key('%s.%s' % (path, attr), 'default')
        if self.last.get(key, '') != v:
            self.out.edit('layout', key, None if v is None else record.value(type_name, v))
            self.last[key] = v
            self.nevent += 1

    def place(self, path, x, y, z, heading):
        """Publish the translate X, Y, Z of the part at PATH and its orient, a turn of
        HEADING degrees about z that stands a box upright, each when it moved since
        the last publish."""
        self.set(path, 'xformOp:translate', 'double3', [round(x, 3), round(y, 3), round(z, 3)])
        self.set(path, 'xformOp:orient', 'quatd', record.orient_z(heading))

    def show(self):
        """Publish the cart as visible."""
        self.set(self.path, 'visibility', 'token', 'inherited')

    def hide(self):
        """Publish the cart, and the box it holds, as invisible."""
        for path in [self.path, self.holding]:
            if path:
                self.set(path, 'visibility', 'token', 'invisible')

    def running(self):
        """Whether the cart's run has started and not ended."""
        return self.run is not None and 't0' in self.run

    def start(self, now, loaded=False):
        """Start the run of the cart's task at NOW seconds since the epoch, from
        where the cart stands, LOADED when it carries the box already: plan around
        the parked carts and the boxes on the floor, and wait for the carts that
        run, or plan around one that a wait outlasts.  When planning around that
        cart leaves no way, wait for it up to WAIT_MAX.  When no way leads around
        the parked carts and the boxes, or no plan keeps clear of the running
        carts, hold the task for RETRY_SEC, stopping where the cart stands when it
        runs, and return False; else return True."""
        run = {'task': self.task['id'], 'box': self.task['box'], 't0': round(now, 3),
               'from': [round(v, 3) for v in self.pose], 'speed': self.speed}
        if 'at' in self.task:
            run['at'] = self.task['at']
        for key in ('foot', 'dock', 'approach'):
            if key in self.task:
                run[key] = self.task[key]
        if loaded:
            run['loaded'] = True
        avoid = [[round(o['pose'][0], 2), round(o['pose'][1], 2), round(CART_R, 2)]
                 for _, o in sorted(self.other.items())
                 if o['visible'] and not (o['run'] and 't0' in o['run'])]
        avoid += [rect for _, rect in self.floor(run['box'])]
        rank = (run['t0'], self.path)
        others = self.timelines(now, rank) + [lambda t, p=o['pose']: p for _, o in sorted(self.other.items())
                                              if o['visible'] and not self.ranks_before(o, rank)]
        run['avoid'] = avoid
        if plan_of(self.grid, run, self.belt, self.speed) is None:
            return self.hold(now)
        for _ in range(3):
            run['avoid'] = avoid
            run.pop('wait', None)
            plan = plan_of(self.grid, run, self.belt, self.speed)
            if plan is None:
                run['avoid'] = avoid[:-1]
                run['wait'], blocker = schedule(plan_of(self.grid, run, self.belt, self.speed), others, WAIT_MAX)
                break
            run['wait'], blocker = schedule(plan, others)
            if blocker is None:
                break
            avoid = avoid + [[round(blocker[0], 2), round(blocker[1], 2), round(CART_R, 2)]]
        if blocker is not None:
            return self.hold(now)
        for key in ('avoid', 'wait'):
            if not run.get(key):
                run.pop(key, None)
        self.run = run
        self.plan = None
        self.set(self.path, record.RUN, 'string', json.dumps(self.run, sort_keys=True))
        return True

    def hold(self, now):
        """Hold the cart's task until RETRY_SEC after NOW seconds since the epoch,
        and end the run where the cart stands when it runs, so the other carts see
        it parked and the dispatch keeps the task.  Return False."""
        self.retry = now + RETRY_SEC
        if self.running():
            self.finish(self.pose, 'hold')
        return False

    def stalled(self, now):
        """Whether the cart has stood still for STALL_SEC up to NOW seconds since the
        epoch while it means to carry out its task and holds no box."""
        pose = tuple(self.last.get(record.make_key('%s.%s' % (self.path, a), 'default'))
                     for a in ('xformOp:translate', 'xformOp:orient'))
        state = (repr(pose), self.task and self.task.get('id'))
        if state != self.still:
            self.still, self.still_since = state, now
        done = self.run is not None and self.task is not None and self.run.get('task') == self.task.get('id') \
            and not self.running() and not self.run.get('hold')
        return self.task is not None and not done and self.holding is None and now - self.still_since >= STALL_SEC

    def quit(self, now):
        """Give up the task where the cart stands at NOW seconds since the epoch: end
        the run marked quit, so the dispatch gives the cart another box."""
        if self.running() and self.plan is not None:
            self.pose = self.plan.at(now - self.run['t0'])[0]
        log('quit  task:%s  box:%s  still for %.0f s' % (self.task['id'], self.task['box'], now - self.still_since))
        self.run = {'task': self.task['id']}
        self.finish(self.pose, 'quit')

    def finish(self, pose, mark=None):
        """End the run with the cart at POSE, its heading within one turn, and mark
        its task as MARK: 'hold' when the cart plans the task again, 'quit' when it
        gives the task up."""
        self.pose = (pose[0], pose[1], (pose[2] + 180.0) % 360.0 - 180.0)
        self.run = {'task': self.run['task'], mark: True} if mark else {'task': self.run['task']}
        self.plan = None
        self.set(self.path, record.RUN, 'string', json.dumps(self.run, sort_keys=True))

    def tick(self, now):
        """Drive the cart to NOW seconds since the epoch (drive), and repeat the claim
        of the box it holds before the composer's lease on it runs out, whether its
        run goes on or waits to be planned again."""
        self.drive(now)
        if self.holding and now - self.claimed >= record.LEASE_SEC / 2:
            # a box that stands still gets no pose edit, so the claim goes out again
            self.last.pop(record.make_key('%s.%s' % (self.holding, record.OWNER), 'default'), None)
            self.set(self.holding, record.OWNER, 'string', self.name)
            self.claimed = now

    def drive(self, now):
        """Publish where the cart and the box it holds stand at NOW seconds since
        the epoch: start the run of a new task, claim or free the box as a slide
        starts or ends, and end the run at its end or when the box is gone.  After
        a reset, publish the cart at home first, and the box it held at its slot."""
        if self.homing is not None:
            drop, self.homing = self.homing, None
            self.last = {}
            if drop:
                self.place(drop, *factory.boxes()[drop][0], 0.0)
                self.set(drop, 'visibility', 'token', 'inherited')
                self.set(drop, record.OWNER, 'string', None)
            self.place(self.path, *self.pose[:2], 0.0, self.pose[2])
            self.set(self.path, record.RUN, 'string', None)
            if self.started:
                self.show()
        if self.stalled(now):
            self.quit(now)
            return
        if not self.running() and self.task and (self.run is None or self.run.get('task') != self.task.get('id')
                                                 or self.run.get('hold')):
            if self.pick(self.task) and now >= self.retry:
                self.start(now, self.holding is not None)
        elif self.running() and self.holding is None and self.task and self.run.get('task') != self.task.get('id'):
            # the dispatch gave a box on the floor to the cart on its way to a pick box
            if self.pick(self.task) and now >= self.retry:
                if self.plan is not None:
                    self.pose = self.plan.at(now - self.run['t0'])[0]
                self.start(now)
        if not self.running():
            return
        if self.plan is None:
            self.plan = plan_of(self.grid, self.run, self.belt, self.speed)
            if self.plan is None:
                self.finish(self.pose)
                return
        t = now - self.run['t0']
        if self.holding and self.belt_taken(t):
            k = self.plan.belt_k
            self.plan.delay(k, WAIT_STEP)
            add_wait(self.run.setdefault('wait', []), k, WAIT_STEP)
            self.set(self.path, record.RUN, 'string', json.dumps(self.run, sort_keys=True))
        pose, held, place = self.plan.at(t)
        self.place(self.path, pose[0], pose[1], 0.0, pose[2])
        if self.holding and held != self.holding:
            self.place(self.holding, *self.plan.put)
            self.set(self.holding, record.OWNER, 'string', None)
            self.holding = None
        if held and held != self.holding:
            if not self.takes(held):
                self.finish(pose)
                return
            # env moved the box since the cart last carried it, so its pose goes out whole
            for k in [k for k in self.last if k.startswith(held + '.')]:
                del self.last[k]
            self.set(held, record.OWNER, 'string', self.name)
            self.set(held, 'visibility', 'token', 'inherited')
            self.holding = held
            self.claimed = now
        if self.holding:
            self.place(self.holding, *place)
        if t >= self.plan.end:
            self.finish(pose)
        elif now >= self.retry and (self.blocked(t) or self.crossed(now, t)):
            self.pose = pose
            if self.task is None:
                # a delete took the task, so the cart stops where it stands
                self.hold(now)
            else:
                self.start(now, self.holding is not None)

    def belt_taken(self, t):
        """Whether the slide onto the belt starts within DT of T seconds into the
        run while a box on the belt stands where the cart's box goes, or would reach
        that place before the slide ends."""
        steps = self.plan.steps
        k = self.plan.belt_k
        if k >= len(steps) or not steps[k].t0 - DT <= t < steps[k].t0:
            return False
        slide = steps[k + 1].t1 - steps[k].t0 if k + 1 < len(steps) else TRANSFER_SEC + LIFT_SEC
        size = self.sizes
        put = self.plan.put
        mine = max(size[self.holding][1][:2]) / 2 if self.holding in size else 0.3
        for path, seen in self.view.items():
            at = seen['at']
            if path == self.holding or at is None or path not in size:
                continue
            if abs(at[0] - factory.BELT_X) > factory.BELT_WIDE or at[2] < factory.BELT_TOP - 0.15:
                continue
            gap = mine + max(size[path][1][:2]) / 2 + BELT_GAP
            if -gap - factory.BELT_SPEED * slide < at[1] - put[1] < gap:
                return True
        return False

    def crossed(self, now, t):
        """Whether a run ranked before the cart's own, which came in since the last
        look, crosses what is left of the cart's plan from T seconds into it, at
        NOW seconds since the epoch.  The cart looks while it drives a leg."""
        k = self.plan.index(t)
        if not self.recheck or k >= len(self.plan.steps) or self.plan.steps[k].move:
            return False
        self.recheck = False
        others = self.timelines(now, (self.run['t0'], self.path))
        u = t
        while others and u <= self.plan.end + DT:
            pose = self.plan.at(u)[0]
            if any(overlap(pose, o(u - t)) for o in others):
                return True
            u += DT
        return False

    def blocked(self, t):
        """Whether a box that the run's obstacles leave out lies on the floor in the
        way of the cart, within AHEAD meters along its path from T seconds into the
        run, while it drives a leg."""
        k = self.plan.index(t)
        if k >= len(self.plan.steps) or self.plan.steps[k].move or self.plan.steps[k].still:
            return False
        known = self.run.get('avoid', [])
        boxes = [rect for _, rect in self.floor(self.run['box'])
                 if not any(math.hypot(rect[0] - a[0], rect[1] - a[1]) < 0.3 for a in known)]
        for n in range(1, int(AHEAD / LOOK) + 1) if boxes else ():
            pose = self.plan.at(t + n * LOOK / self.speed)[0]
            if any(grid.distance(pose[0], pose[1], rect) < CART_R for rect in boxes):
                return True
        return False


def main():
    """Parse the command line, run the cart, and return the exit code."""
    import pyx2
    import writer
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('-name', required=True, choices=factory.WRITER, help='the cart, which picks its route')
    parser.add_argument('-hz', type=float, default=30, help='positions a second the cart publishes')
    parser.add_argument('-speed', type=float, default=0, help="meters a second the cart drives, 0 for the cart's own in factory.SPEED")
    parser.add_argument('-seconds', type=float, default=0, help='run time, 0 for until interrupted')
    parser.add_argument('-prefix', default='/public/samp_usdedit', help='directory of the writer streams')
    parser.add_argument('-part', default='/sys/txn/part-1', help='the partition the writer streams embed in')
    parser.add_argument('-proc', default='', help='native-api userproc spec, which x2sup appends')
    args = parser.parse_args([compose.x2_flag(a) for a in sys.argv[1:]])
    lane = factory.WRITER.index(args.name)
    conn = pyx2.Connector(proc=args.proc) if args.proc else pyx2.Connector()
    out = writer.Writer(conn, args.prefix, args.part, args.name, args.name)
    cart = Cart(out, lane, args.speed or factory.SPEED[lane], grid.Grid(factory.solids()))
    # a stop by SIGTERM ends the run as Ctrl-C does, and so does SIGINT in a
    # background job, which the shell starts with SIGINT ignored; the handlers go
    # in after the connector, which installs its own
    signal.signal(signal.SIGTERM, signal.default_int_handler)
    signal.signal(signal.SIGINT, signal.default_int_handler)
    end = time.monotonic() + args.seconds if args.seconds > 0 else float('inf')
    tick = 1.0 / args.hz
    # the cart's run and pose, and where the pick boxes stand: the composer's
    # newest snapshot, and the view from there to its end, before the cart takes
    # its own rows no more; the follow starts at the last record read, since a row
    # read twice holds the same value
    rows, pos, _ = compose.read_snapshot(conn, args.prefix)
    for key, text in rows:
        cart.row(key, text)
    view = compose.read_tail(conn, args.prefix, pos, lambda key, text, _: cart.row(key, text))
    try:
        cart.started = True
        cart.show()
        log('ready  name:%s  hz:%g  view:%d  run:%s' % (args.name, args.hz, pos, json.dumps(cart.run, sort_keys=True)))
        due = time.monotonic()
        report = due
        # a view row wakes the poll early, so the cart takes the row then and ticks
        # only when the tick is due; a late tick moves the schedule to now
        while time.monotonic() < end:
            for key, text, _ in compose.take_view(view):
                cart.row(key, text)
            now = time.monotonic()
            if now >= due:
                cart.tick(time.time())
                due = max(due + tick, now)
            conn.poll(max(0.0, due - time.monotonic()))
            if time.monotonic() - report >= 10:
                log('events:%d' % cart.nevent)
                report = time.monotonic()
    except KeyboardInterrupt:
        cart.hide()
    out.flush(10)
    conn.close()
    log('end  events:%d' % cart.nevent)
    return 0


if __name__ == '__main__':
    sys.exit(main())
