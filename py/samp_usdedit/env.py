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
# Source: py/samp_usdedit/env.py
#

"""The environment of the warehouse demo, which moves every box that no writer
holds as a rigid body with a mass: a box falls, slides, tips over an edge and
knocks other boxes, the conveyor carries a box out through the open north door,
and a box that left stays hidden until a reset.

  env.py [-hz:30] [-prefix:/public/samp_usdedit] [-part:/sys/txn/part-1]

The environment is a writer of its own, named env, and it writes the stream
<prefix>/in/env, embedded in the partition the composer reads.  It reads the
view, which says where each box stands, whether it shows, and which writer
holds it.  It runs a MuJoCo model of the warehouse: each fixed part of the
factory is a static box, and each box anyone may move is a body of DENSITY.
HZ times a second it steps the model, and publishes the translate and orient of
each box that moved:

- a box that nobody holds moves as gravity, friction and the boxes around it
  push it, and lands on the floor, a shelf, a table, the conveyor or a box;
- the belt moves north at its speed and carries what lies on it, and once a
  box's middle passes factory.GONE_Y, beyond the door, it hides until a reset.

The environment also gives the carts their tasks (dispatch.py).

A row of x2:reset says the composer reset the stage to its start.  The
environment then puts every box home, at rest, free and showing, and publishes
again each box it published before, since a move of its own that the composer
applied after the reset would leave the box where the move put it.

A box at rest sleeps in the model, and wakes when a box that moves touches it,
or when a row moves it or a box near it.  So a tick costs what the moving
boxes cost, whatever the number of boxes.

A box a writer holds stays where the holder's rows put it, since a page edits
it or a cart carries it, and pushes the free boxes it meets.  A claim lapses
once its holder stops editing the box (record.LEASE_SEC), as when a page
closes, and the environment then frees the box, which falls.  When a writer
claims a box while the environment moves it, the composer skips the
environment's later moves of it, and the environment stops once the view says
who holds it.  Besides the speeds of the moving boxes and which boxes sleep, the environment keeps nothing that the view does not hold, so a
restart reads the view and goes on from rest.
"""

import argparse
import json
import math
import signal
import sys
import time

import mujoco
import numpy

import dispatch
import factory
import grid
import record

# seconds after a held box's newest row that the environment frees it: the
# composer's lease on a claim, and a margin for the environment's clock
LAPSE_SEC = record.LEASE_SEC + 2.0
# seconds between two passes of the dispatch, whose pass over a floor full of
# boxes takes a fraction of a second
DISPATCH_SEC = 1.0
# the writer the environment publishes as
NAME = 'env'
# kilograms a cubic meter of a box, a carton of goods
DENSITY = 150.0
# the friction of cardboard on steel, wood and cardboard
FRICTION = 0.6
# seconds of one step of the model
STEP = 0.004
# how far a box moves, in meters, and turns, in radians, before its pose goes out
MOVE_EPS = 0.001
TURN_EPS = math.radians(0.5)
# where a hidden box waits, far from the warehouse, at its own spot
PARK = (-500.0, 0.0, 500.0)
# the belt is a body that slides north at the belt's speed and jumps back by
# BELT_JUMP meters once it went that far, so friction carries what lies on it
BELT_JUMP = 0.1
# how far from a box that a row moved another box wakes, in meters: the largest
# box's width, since MuJoCo wakes a sleeping box that a moving box touches, and
# leaves asleep one whose support a row took away
WAKE = 1.2
# a held or hidden box floats: its body's gravity compensation, against a free
# box's FREE, which stays above 0 so MuJoCo keeps the compensation for every body
HOLD, FREE = 1.0, 1e-9
# the earth's gravity, in meters a second squared
G = 9.81
# the shaking of the ground in an earthquake, along x, y and z: sines of each
# frequency in hertz with its weight and phase, which never repeat together and
# add up to at most 1 along each axis
QUAKE_WAVE = (((0.7, 0.6, 0.0), (1.9, 0.4, 1.3)),
              ((0.55, 0.55, 2.1), (1.3, 0.45, 0.4)),
              ((2.3, 0.3, 0.9),))


def ground(t, force):
    """The acceleration of the ground T seconds into an earthquake whose peak is
    FORCE g along x and y, as an x, y, z in meters a second squared."""
    return [force * G * sum(w * math.sin(2 * math.pi * f * t + p) for f, w, p in axis) for axis in QUAKE_WAVE]


def log(text):
    """Write one log line to stderr."""
    print('samp_usdedit.env  ' + text, file=sys.stderr, flush=True)


def rotate(q, v):
    """Vector V turned by the quaternion Q."""
    out = numpy.zeros(3)
    mujoco.mju_rotVecQuat(out, numpy.asarray(v, dtype=float), q)
    return out


def turned(a, b):
    """The angle in radians between the turns of the quaternions A and B."""
    return 2 * math.acos(min(1.0, abs(float(numpy.dot(a, b)))))


class Box:
    """One box: its PATH, its HOME and SIZE from the factory, and its body in the
    model.  Its pose as the view states it is the middle of its bottom X, Y, Z
    and its ORIENT, the whole turn of the box.  The box also
    keeps whether it shows, the writer holding it, '' for none, when another writer last moved it, when the environment last tried to free
    it, and the pose it last published."""

    def __init__(self, k, path, home, size, body, qpos, dof):
        self.k = k
        self.path = path
        self.home = home
        self.size = size
        self.body = body
        self.qpos = qpos
        self.dof = dof
        self.x, self.y, self.z = home
        self.orient = numpy.array([1.0, 0.0, 0.0, 0.0])
        self.visible = True
        self.owner = ''
        self.seen = 0.0
        self.freed = 0.0
        self.pub = (numpy.array(home, dtype=float), self.orient.copy())

    def middle(self):
        """The middle of the box, where its body's frame stands."""
        return numpy.array([self.x, self.y, self.z]) + rotate(self.orient, (0.0, 0.0, self.size[2] / 2))


def is_belt(hi, comp):
    """Whether the fixed box of COMP whose upper corner is HI is the belt's top."""
    return comp.endswith('/conveyor') and abs(hi[2] - factory.BELT_TOP) < 1e-6


def model_xml(solids, boxes):
    """The MJCF text of the warehouse: SOLIDS, the corners of each fixed box as
    factory.solids() gives them, on a ground plane; the belt as a body that
    slides north, BELT_JUMP longer at its south end than the belt it stands for;
    and a free body for each box of BOXES, factory.boxes(), at its home and
    asleep.  The belt meets the boxes alone, since the fixed boxes under it would
    brake it."""
    out = ['<mujoco><option timestep="%g"><flag sleep="enable"/></option>' % STEP,
           '<default><geom friction="%g 0.005 0.0001" contype="1" conaffinity="1"/></default><worldbody>' % FRICTION,
           '<geom type="plane" size="100 100 1"/>']
    for k, (lo, hi, comp) in enumerate(solids):
        mid = [(a + b) / 2 for a, b in zip(lo, hi)]
        half = [max((b - a) / 2, 0.001) for a, b in zip(lo, hi)]
        if is_belt(hi, comp):
            out.append('<body name="belt" pos="%g %g %g" sleep="never"><joint name="belt" type="slide" axis="0 1 0"/>'
                       '<geom type="box" size="%g %g %g" mass="1000" contype="2" conaffinity="2"/></body>'
                       % (mid[0], mid[1] - BELT_JUMP / 2, mid[2], half[0], half[1] + BELT_JUMP / 2, half[2]))
        else:
            out.append('<geom type="box" pos="%g %g %g" size="%g %g %g"/>' % (*mid, *half))
    for k, (home, size) in enumerate(boxes.values()):
        out.append('<body name="b%d" pos="%g %g %g" sleep="init" gravcomp="%g"><freejoint/>'
                   '<geom type="box" size="%g %g %g" density="%g" contype="3" conaffinity="3"/></body>'
                   % (k, home[0], home[1], home[2] + size[2] / 2, FREE, size[0] / 2, size[1] / 2, size[2] / 2, DENSITY))
    out.append('</worldbody></mujoco>')
    return '\n'.join(out)


class Env:
    """The boxes of the warehouse in a MuJoCo model, which publishes their moves
    through OUT, an object with an edit(layer, key, value) method."""

    def __init__(self, out):
        self.out = out
        solids = factory.solids()
        boxes = factory.boxes()
        self.model = mujoco.MjModel.from_xml_string(model_xml(solids, boxes))
        self.data = mujoco.MjData(self.model)
        self.box = {}
        # the box of each body
        self.of_body = {}
        for k, (path, (home, size)) in enumerate(boxes.items()):
            body = self.model.body('b%d' % k).id
            jnt = self.model.body_jntadr[body]
            b = Box(k, path, home, size, body, self.model.jnt_qposadr[jnt], self.model.jnt_dofadr[jnt])
            self.box[path] = b
            self.of_body[body] = b
        belt = self.model.joint('belt')
        self.belt_q, self.belt_v = belt.qposadr[0], belt.dofadr[0]
        mujoco.mj_forward(self.model, self.data)
        # the value last published under each key, so a value goes out once
        self.last = {}
        # the boxes the environment moved since the last reset, and those to
        # publish again at the next tick, after a reset
        self.moved = set()
        self.again = set()
        self.nevent = 0
        # whether the reader caught up with the view; it takes a reset row only
        # from then on, since the rows it read before already hold what the reset did
        self.started = False
        # the peak acceleration of the ground in g, 0 while the ground stands still
        self.quake = 0.0
        # the steps of the model owed past the whole ones taken, so time keeps pace
        # with the wall clock when a tick is no whole number of steps
        self.owed = 0.0

    def awake(self, b):
        """Whether the body of box B moves in the model."""
        return self.data.body_awake[b.body] == mujoco.mjtSleepState.mjS_AWAKE

    def nawake(self):
        """How many boxes move in the model."""
        return sum(self.awake(b) for b in self.box.values())

    def put(self, b, at=None, q=None):
        """Stand the body of box B with its middle at AT and turned by Q, at rest,
        by default where the view says the box stands.  A body that already stands
        there is left alone, so it may sleep on."""
        at = b.middle() if at is None else numpy.asarray(at, dtype=float)
        q = b.orient.copy() if q is None else q
        pos = self.data.qpos[b.qpos:b.qpos + 7]
        if numpy.abs(pos[:3] - at).max() < 1e-6 and turned(pos[3:], q) < 1e-6:
            return
        self.wake_near(pos[:3])
        pos[:3] = at
        pos[3:] = q
        self.data.qvel[b.dof:b.dof + 6] = 0.0
        self.wake_near(at)

    def wake(self, b):
        """Wake box B when it sleeps, by moving its body by a nanometer, which
        MuJoCo takes as a move to wake it for."""
        if not self.awake(b):
            self.data.qpos[b.qpos + 2] += 1e-9

    def wake_near(self, at):
        """Wake every box within WAKE of AT, an x, y, z."""
        for o in self.box.values():
            if abs(o.x - at[0]) < WAKE and abs(o.y - at[1]) < WAKE:
                self.wake(o)

    def hold(self, b):
        """Make box B float where it is put when a writer holds it or it hides, and
        fall otherwise; and put its body where the view says, or at its own spot
        far away when it hides.  A box that starts or stops floating wakes, since
        MuJoCo leaves a sleeping body asleep when its forces change."""
        g = HOLD if b.owner or not b.visible else FREE
        if self.model.body_gravcomp[b.body] != g:
            self.model.body_gravcomp[b.body] = g
            self.wake(b)
        if b.visible:
            self.put(b)
        else:
            self.put(b, (PARK[0] - 3.0 * b.k, PARK[1], PARK[2]), numpy.array([1.0, 0.0, 0.0, 0.0]))

    def row(self, key, text, mine, t=0.0):
        """Take TEXT, the view's row under KEY, None for a delete, which X2
        sequenced at T seconds since the epoch.  MINE says the row came from the
        environment's own edit.  Such a row of a move is one the environment
        already made, and an older row would undo it, so it is skipped, while an
        owner row is taken whoever wrote it.  A row that another writer moved puts
        the box's body where the row says, at rest, and takes that pose as the one
        last published, so the box's next move past MOVE_EPS or TURN_EPS goes out
        whatever the environment published before."""
        path, prop = key.split('.', 1) if '.' in key[key.rfind('/'):] else (key, '')
        if prop == record.RESET:
            if self.started:
                self.reset()
            return
        if prop == record.QUAKE and path == factory.FLOOR_PATH:
            v = None if text is None else json.loads(text).get('v')
            self.quake = min(float(v), record.QUAKE_MAX) if record.num(v) and v > 0 else 0.0
            return
        b = self.box.get(path)
        if b is None or (mine and prop != record.OWNER):
            return
        v = None if text is None else json.loads(text).get('v')
        if prop == 'xformOp:translate' and record.point(v, 3):
            b.x, b.y, b.z = record.point(v, 3)
        elif prop == 'xformOp:orient' and record.orient(v):
            b.orient = numpy.array(record.orient(v), dtype=float)
        elif prop == 'visibility':
            b.visible = v != 'invisible'
        elif prop == record.OWNER:
            b.owner = v if isinstance(v, str) else ''
        else:
            return
        self.hold(b)
        if not mine:
            b.seen = t
            b.pub = (numpy.array([b.x, b.y, b.z], dtype=float), b.orient.copy())
            for k in [k for k in self.last if k.startswith(path + '.')]:
                del self.last[k]

    def reset(self):
        """Put every box home, at rest, free and showing, as the composer's reset of
        the stage has it, and note each box the environment published, to publish
        it again."""
        self.again, self.moved = self.moved, set()
        self.last = {}
        self.quake = 0.0
        for b in self.box.values():
            b.x, b.y, b.z = b.home
            b.orient = numpy.array([1.0, 0.0, 0.0, 0.0])
            b.visible, b.owner, b.seen, b.freed = True, '', 0.0, 0.0
            b.pub = (numpy.array(b.home, dtype=float), b.orient.copy())
            self.hold(b)

    def set(self, path, attr, type_name, v):
        """Publish V, of USD type TYPE_NAME, as the attribute ATTR of the box at PATH,
        when it differs from what the environment last published there."""
        key = record.make_key('%s.%s' % (path, attr), 'default')
        if self.last.get(key) != v:
            self.out.edit('layout', key, record.value(type_name, v))
            self.last[key] = v
            self.nevent += 1

    def free(self, b, now):
        """Publish the delete of the owner of box B, whose holder's claim lapsed, at
        NOW seconds since the epoch, so the box falls once the view says nobody
        holds it.  The environment tries again every LAPSE_SEC while the box stays
        held, since a composer that restarted starts the lease of a claim at the
        first event that meets it."""
        b.freed = now
        self.out.edit('layout', record.make_key('%s.%s' % (b.path, record.OWNER), 'default'), None)
        self.nevent += 1

    def place(self, b):
        """Publish where box B stands, as a translate and an orient."""
        self.set(b.path, 'xformOp:translate', 'double3', [round(b.x, 3), round(b.y, 3), round(b.z, 3)])
        self.set(b.path, 'xformOp:orient', 'quatd', [round(float(c), 4) for c in b.orient])
        self.moved.add(b.path)
        b.pub = (numpy.array([b.x, b.y, b.z]), b.orient.copy())

    def follow(self, b):
        """Take the pose of box B from its body, as the middle of its bottom and a
        whole turn."""
        pos = self.data.qpos[b.qpos:b.qpos + 7]
        b.orient = numpy.array(pos[3:]) / numpy.linalg.norm(pos[3:])
        b.x, b.y, b.z = numpy.array(pos[:3]) - rotate(b.orient, (0.0, 0.0, b.size[2] / 2))

    def convey(self):
        """Drive the belt north at its speed, and move it back by BELT_JUMP once it
        went that far, which leaves what lies on it in place."""
        if self.data.qpos[self.belt_q] >= BELT_JUMP:
            self.data.qpos[self.belt_q] -= BELT_JUMP
        self.data.qvel[self.belt_v] = factory.BELT_SPEED

    def shake(self, t):
        """Set the model's gravity at T seconds of simulated time: the earth's alone,
        or in an earthquake that less the ground's acceleration, which pushes every
        free box as the shaking ground would while the fixed parts stand still."""
        a = ground(t, self.quake) if self.quake > 0 else [0.0, 0.0, 0.0]
        self.model.opt.gravity[:] = (-a[0], -a[1], -G - a[2])

    def tick(self, now, dt):
        """Step the model DT seconds at NOW seconds since the epoch, and publish the
        pose of every free box that moved past MOVE_EPS or TURN_EPS.  Before the
        steps, free each box whose claim lapsed, and put each held box back where its holder put it, since
        a free box may have pushed it.  After them, hide each box past the door.
        The boxes a reset noted go out first."""
        for path in sorted(self.again):
            self.place(self.box[path])
            self.set(path, 'visibility', 'token', 'inherited')
        self.again = set()
        for b in self.box.values():
            if b.owner and b.seen and min(now - b.seen, now - b.freed) > LAPSE_SEC:
                self.free(b, now)
            if b.visible and b.owner:
                self.put(b)
        if self.quake > 0:
            for b in self.box.values():
                if b.visible and not b.owner:
                    self.wake(b)
        self.owed += dt / STEP
        nstep = int(self.owed)
        self.owed -= nstep
        for _ in range(nstep):
            self.convey()
            self.shake(self.data.time)
            mujoco.mj_step(self.model, self.data)
        for body in numpy.flatnonzero(self.data.body_awake == mujoco.mjtSleepState.mjS_AWAKE):
            b = self.of_body.get(body)
            if b is None or b.owner or not b.visible:
                continue
            self.follow(b)
            at = numpy.array([b.x, b.y, b.z])
            if numpy.abs(at - b.pub[0]).max() > MOVE_EPS or turned(b.orient, b.pub[1]) > TURN_EPS:
                self.place(b)
            if b.y > factory.GONE_Y:
                b.visible = False
                self.hold(b)
                self.set(b.path, 'visibility', 'token', 'invisible')


def main():
    """Parse the command line, run the environment, and return the exit code."""
    import compose
    import pyx2
    import writer
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('-hz', type=float, default=30, help='moves a second the environment publishes')
    parser.add_argument('-prefix', default='/public/samp_usdedit', help='directory of the writer and view streams')
    parser.add_argument('-part', default='/sys/txn/part-1', help='the partition the writer streams embed in')
    parser.add_argument('-proc', default='', help='native-api userproc spec, which x2sup appends')
    args = parser.parse_args([compose.x2_flag(a) for a in sys.argv[1:]])
    conn = pyx2.Connector(proc=args.proc) if args.proc else pyx2.Connector()
    out = writer.Writer(conn, args.prefix, args.part, NAME, NAME)
    env = Env(out)
    tasks = dispatch.Dispatch(out, grid.Grid(factory.solids()))
    signal.signal(signal.SIGTERM, signal.default_int_handler)
    signal.signal(signal.SIGINT, signal.default_int_handler)

    def take(key, text, t):
        # a row of this process's own edit echoes a move it made; an earlier env
        # process's rows are part of the state this one goes on from
        edit = json.loads(text).get('edit', '') if text is not None else ''
        env.row(key, text, out.own(edit), t)
        tasks.row(key, text, t)

    # start from the composer's newest snapshot and the view from there to its
    # end, so the first dispatch knows every task given since, then follow it
    rows, pos, t = compose.read_snapshot(conn, args.prefix)
    for key, text in rows:
        env.row(key, text, False, t)
        tasks.row(key, text, t)
    env.started = tasks.started = True
    reader = compose.read_tail(conn, args.prefix, pos, take)
    tick = 1.0 / args.hz
    log('ready  boxes:%d  hz:%g  view:%d' % (len(env.box), args.hz, pos))
    try:
        due = time.monotonic()
        report = due
        dispatch_due = due
        while True:
            for key, text, t in compose.take_view(reader):
                take(key, text, t)
            # a poll ends early when the view brings rows, so a tick runs only once
            # it is due, and an environment that fell behind skips the ticks it missed
            if time.monotonic() >= due:
                env.tick(time.time(), tick)
                due = max(due + tick, time.monotonic())
            if time.monotonic() >= dispatch_due:
                tasks.tick(time.time())
                dispatch_due = time.monotonic() + DISPATCH_SEC
            conn.poll(max(0.0, due - time.monotonic()))
            if time.monotonic() - report >= 10:
                log('events:%d  awake:%d  tasks:%d' % (env.nevent, env.nawake(), tasks.nevent))
                report = time.monotonic()
    except KeyboardInterrupt:
        pass
    out.flush(10)
    conn.close()
    log('end  events:%d' % env.nevent)
    return 0


if __name__ == '__main__':
    sys.exit(main())
