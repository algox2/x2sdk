// Copyright (C) 2026 AlgoX2 Corp
//
// License: Apache
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//     http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.
//
// Target: samp_usdedit (custom) -- The samp_usdedit sample: carts and visitors edit one USD warehouse through X2
// Source: ts/samp_usdedit/src/main.ts
//

// The warehouse viewer: draws /public/samp_usdedit/view, where the composer
// publishes the stage that the carts edit, and keeps every row it reads, so the
// timeline can show the warehouse as it stood at any moment since the view began.
//
// The timeline is a log of the view's records, each with the row it set and the
// row it replaced.  The stage shows the first AT entries of the log.  Each frame
// moves AT toward TARGET: forward, by applying an entry's row, or back, by
// applying the row it replaced.  Live, TARGET is the log's end.  A drag of the
// slider sets TARGET to the entries sequenced up to the time it points at, and
// the time then moves on with the clock until the user pauses or it catches up.
//
// The page opens at the composer's newest snapshot on /public/samp_usdedit/state,
// which holds every row of the view as it stood at one view position, and follows
// the view from there.  A drag of the slider to a time before the log's front
// loads the newest snapshot sequenced at or before it, and the view's records from
// that snapshot up to the front join the log ahead of it.
//
// An overlay boxes the components each writer moves, and names the writer, which
// the edit id of each row it shows says.  A box joins the overlay of the writer
// that holds it alone, so a box let go loses its label.  A click on a box that
// nobody holds selects it and puts a gizmo on it, and the environment drops it
// once the selection clears.  The environment's moves name no writer in the
// overlay.
import * as THREE from 'three'
import { OrbitControls } from 'three/examples/jsm/controls/OrbitControls.js'
import { TransformControls } from 'three/examples/jsm/controls/TransformControls.js'
import { Conn, type Msg } from './x2'
import { Stage, authorOf, rowOf, type Row } from './scene'

const PREFIX = '/public/samp_usdedit'
const params = new URLSearchParams(location.search)
// the dev server proxies the gateway at the page's own origin
const wsbase = `${location.protocol === 'https:' ? 'wss' : 'ws'}://${location.host}`
const gw = params.get('gw') ?? `${wsbase}/.well-known/x2`
// x2ui's credential goes only to the gateway at /.well-known/x2 on the page's own
// origin; a page that ?gw= points at any gateway signs in there as anon.
const ownGw = !params.has('gw')

const el = (id: string) => document.getElementById(id)!

// An error that stops the page shows in the panel, since the canvas then stays black.
// show() rewrites the panel, so it shows FAILURE too.
let failure = ''
const fail = (text: string) => {
  failure = text
  el('stattext').textContent += `\nerror    ${text}`
}
window.addEventListener('error', (e) => fail(e.message))
window.addEventListener('unhandledrejection', (e) => fail(String(e.reason)))
if (!document.createElement('canvas').getContext('webgl2')) {
  el('stattext').textContent = 'this browser gives the page no WebGL 2: turn on hardware acceleration'
}

// The scene, the camera and the orbit control.
const renderer = new THREE.WebGLRenderer({ antialias: true, preserveDrawingBuffer: true })
renderer.setPixelRatio(window.devicePixelRatio)
renderer.setSize(window.innerWidth, window.innerHeight)
el('view').appendChild(renderer.domElement)
const scene = new THREE.Scene()
scene.background = new THREE.Color(0x1d1f22)
scene.add(new THREE.HemisphereLight(0xffffff, 0x404040, 2.2))
const sun = new THREE.DirectionalLight(0xffffff, 1.5)
sun.position.set(10, 30, 20)
scene.add(sun)
const camera = new THREE.PerspectiveCamera(45, window.innerWidth / window.innerHeight, 0.1, 500)
const orbit = new OrbitControls(camera, renderer.domElement)
const stage = new Stage()
scene.add(stage.root)

// One record of the view, as the timeline keeps it: when X2 sequenced it, in ms
// since the epoch, its key, the row it set, and the row it replaced; a null row
// is a delete, or a key that had none.  SEQ is its position on the view.
interface Entry {
  seq: bigint
  time: number
  key: string
  row: Row | null
  prev: Row | null
  prev_time: number
}
const log: Entry[] = []
// the timeline reaches back over the view's newest WINDOW_MS, ?window=<seconds> or
// 10 minutes, through the composer's older snapshots
const WINDOW_MS = (Number(params.get('window')) || 600) * 1000
// the view position the page opened at, -1 before it opens
let opened = -1n
// the newest row of each key, and when it was sequenced, which the next entry of
// that key replaces
const head = new Map<string, { row: Row | null; time: number }>()
// the entries the stage shows, and the entries it is to show
let at = 0
let target = 0
// LIVE keeps TARGET at the log's end.  Otherwise the page shows PLAY_TIME, which
// moves on with the clock unless PAUSED, and the page goes live once it reaches
// the newest record.  HOLDING is set while the user holds the slider's thumb.
let live = true
let paused = false
let holding = false
let play_time = 0

// Who moves each component in the picture shown: the author of the translate row
// the stage shows for it, and when that row was sequenced.  A row the composer
// published on its own, which names no edit, has no author.
const SUFFIX = '.xformOp:translate'
const mover = new Map<string, { author: string; time: number }>()
// The writer that holds each component in the picture shown, which alone may
// move it; a component missing here is free.
const OWNER_SUFFIX = '.x2:owner'
// the key whose edit resets the warehouse to its start, and whose row says the
// composer did
const RESET_KEY = '/factory/floor.x2:reset'
// the key whose row shakes the warehouse, the ground's peak acceleration in g, and
// that acceleration in the picture shown, 0 while the ground stands still
const QUAKE_KEY = '/factory/floor.x2:quake'
let quake = 0
// how far the camera shakes for a g of the ground's acceleration, in meters
const SHAKE_M = 0.2
const owner = new Map<string, string>()
// a writer's overlay holds the components it moved within GROUP_MS of its newest
// move, so a cart and the box on its deck share one box
const GROUP_MS = 500
// a frame spends up to STEP_MS moving AT, so the page draws while it catches up
const STEP_MS = 8

// STATE names the stage the page has reached, so a page that draws nothing says why
const stat = { state: 'loading geometry', rows: 0, caught: false, error: '', reconnects: 0 }
// the live rows of each author counted in the current second, and their rate in the last one
const nrow = new Map<string, number>()
const rate = new Map<string, number>()

// The number of entries sequenced at or before TIME, found by bisection, since
// the view's records come in the order X2 sequenced them.
function countUpTo(time: number): number {
  let lo = 0
  let hi = log.length
  while (lo < hi) {
    const mid = (lo + hi) >> 1
    if (log[mid].time <= time) {
      lo = mid + 1
    } else {
      hi = mid
    }
  }
  return lo
}

// The time the stage shows: that of the last entry applied, or of the first entry.
function shownTime(): number {
  return at > 0 ? log[at - 1].time : log.length > 0 ? log[0].time : 0
}

// The entry of MSG, a record of the view, over HEAD, the newest row of each key
// before it, which the entry's row then replaces in HEAD; null for a record that
// holds no row.
function entryOf(msg: Msg, head: Map<string, { row: Row | null; time: number }>): Entry | null {
  const row = msg.key === null ? undefined : msg.del || msg.value === null ? null : rowOf(msg.value)
  if (msg.key === null || row === undefined) return null
  const prev = head.get(msg.key)
  head.set(msg.key, { row, time: msg.time })
  return { seq: msg.seq, time: msg.time, key: msg.key, row, prev: prev?.row ?? null, prev_time: prev?.time ?? 0 }
}

// A view record joins the log, and a live one counts toward its author's rate.  A
// record that holds no row is skipped, and the reading goes on past it.
let next_view = 0n
function onView(msg: Msg) {
  next_view = msg.seq + 1n
  const e = entryOf(msg, head)
  if (!e) return
  stat.rows++
  log.push(e)
  const author = e.row ? authorOf(e.row.edit) : ''
  if (live) target = log.length
  if (msg.live && author) nrow.set(author, (nrow.get(author) ?? 0) + 1)
  trim()
}

// The view position of the log's first entry, where an older stretch of the view
// read back ends.
function frontSeq(): bigint {
  return log.length > 0 ? log[0].seq : next_view
}

// Drop the entries older than WINDOW_MS before the newest one, once a tenth of a
// window more has built up.  The stage first shows each entry it drops, so the
// picture at the log's new front is the one those entries left, and a page that
// showed an earlier time moves to the front.  A hidden page draws no frames, so
// its stage moves on here alone.
function trim() {
  const newest = log[log.length - 1].time
  if (log[0].time >= newest - WINDOW_MS * 1.1) return
  const n = countUpTo(newest - WINDOW_MS)
  while (at < n) {
    const e = log[at++]
    show_row(e.key, e.row, e.time)
  }
  log.splice(0, n)
  older = true
  at -= n
  target = Math.max(0, target - n)
  play_time = Math.max(play_time, log[0].time)
}

// A snapshot of the composer: the view's rows as they stood at view position VIEW,
// by key, the time X2 sequenced the snapshot's end, in ms, and the position on the
// state stream where it begins.
interface Snap {
  rows: Record<string, unknown>
  view: bigint
  time: number
  at: bigint
}

// The whole snapshots that MSGS, records of the state stream in order, hold,
// oldest first.  A snapshot runs from an x2.SnapBegMsg through the pieces of its
// JSON to an x2.SnapEndMsg, so one a crash tore, one that began before MSGS and one
// whose JSON does not parse are passed over.
function snapsOf(msgs: Msg[]): Snap[] {
  const ret: Snap[] = []
  let run: { view: bigint; at: bigint; parts: string[] } | null = null
  for (const m of msgs) {
    if (m.snap === 'beg') {
      run = { view: m.out_seq, at: m.seq, parts: [] }
    } else if (m.snap === 'end' && run) {
      try {
        const state = JSON.parse(run.parts.join('')) as { rows?: unknown }
        if (typeof state?.rows === 'object' && state.rows !== null) {
          ret.push({ rows: state.rows as Record<string, unknown>, view: run.view, time: m.time, at: run.at })
        }
      } catch {
        // a snapshot that does not parse is passed over, as a torn one is
      }
      run = null
    } else if (run && m.key === null && m.value !== null) {
      run.parts.push(m.value)
    }
  }
  return ret
}

// The row that V, a row of a snapshot, sets.  A snapshot's row carries no edit
// id, so it names no author, as a row of the base scene does.
function snapRow(v: unknown): Row | null | undefined {
  return typeof v === 'object' && v !== null ? rowOf(JSON.stringify({ ...v, edit: '' })) : undefined
}

// OLDER holds while the view holds records before the log's front, and SNAP_PER
// and SNAP_GAP say how far apart two snapshots stand on the state stream: in
// records, and in ms, a guess until a read holds two.  LOADING is set while an
// older snapshot is read.
let older = false
let snap_per = 64n
let snap_gap = 10000
let loading = false

// Measure SNAPS, whole snapshots in the order of the state stream, for how far
// apart two stand, when they hold two.
function measure(snaps: Snap[]) {
  if (snaps.length >= 2) {
    const [a, b] = snaps.slice(-2)
    snap_per = b.at - a.at > 0n ? b.at - a.at : snap_per
    snap_gap = Math.max(b.time - a.time, 1000)
  }
}

// Open the view at the composer's newest snapshot, and follow the view from the
// position it accounts for.  The page reads the state stream's last BACK records,
// and four times as many each time those hold no whole snapshot; with none on the
// whole stream, it follows the view from its first record, where the composer's
// first start writes it from.  While the state stream is missing, it tries again.
function openView(back = 64n) {
  stat.state = 'reading the snapshot'
  conn.range(`${PREFIX}/state`, back, back, (msgs, eof) => {
    const snaps = snapsOf(msgs)
    if (eof < 0n) {
      stat.state = 'waiting for the demo'
      later(conn, () => openView())
    } else if (snaps.length === 0 && back < eof) {
      openView(back * 4n)
    } else {
      measure(snaps)
      followView(snaps[snaps.length - 1] ?? null)
    }
  })
}

// Show the rows of FROM, sequenced at its time, as the picture at the log's
// front, and follow the view from its view position; follow the view from its
// first record when FROM is null.
function followView(from: Snap | null) {
  opened = 0n
  if (from) {
    for (const [key, v] of Object.entries(from.rows)) {
      const row = snapRow(v)
      if (row === undefined) continue
      head.set(key, { row, time: from.time })
      show_row(key, row, from.time)
    }
    opened = from.view
  }
  older = from !== null
  next_view = opened
  tailView()
}

// Follow the view from NEXT_VIEW, the record after the last one the page read.
function tailView() {
  stat.state = 'reading the view'
  conn.follow(`${PREFIX}/view`, next_view, onView, () => {
    stat.caught = true
    stat.state = 'live'
  }, () => {
    stat.state = 'waiting for the demo'
    later(conn, tailView)
  })
}

// Open the stream the page publishes its edits to.
function openWeb() {
  conn.write(`${PREFIX}/in/web`, () => {}, () => later(conn, openWeb))
}

// Run AGAIN a second later, while C is still the page's connection.  The gateway
// refuses an open of a demo stream that demo.sh has not made yet, as on a fresh
// cluster whose page loads before the demo starts.
function later(c: Conn, again: () => void) {
  stat.error = ''
  setTimeout(() => {
    if (c === conn) again()
  }, 1000)
}

// Load the newest snapshot sequenced at or before TIME, in ms, and the view from
// it up to the log's front, ahead of the log.  The page reads the end of the state
// stream that the snapshots' spacing says reaches back to TIME, plus one snapshot,
// and MULT times that when the stretch holds none at or before TIME.  TIME lies
// inside the window, so both reads grow with the window.  The first snapshot of a
// stream that holds none at or before TIME stands in for one, and a stream that
// holds none at all leaves the log as it is.
function loadBack(time: number, mult = 1n) {
  if (loading || !older) return
  const newest = log[log.length - 1].time
  const n = mult * snap_per * BigInt(Math.max(1, Math.ceil((newest - time) / snap_gap) + 1))
  loading = true
  stat.state = 'reading an older snapshot'
  conn.range(`${PREFIX}/state`, n, n, (msgs, eof) => {
    loading = false
    const snaps = snapsOf(msgs)
    measure(snaps)
    const before = snaps.filter((s) => s.time <= time)
    const snap = before[before.length - 1] ?? (n >= eof ? snaps[0] : undefined)
    if (eof < 0n) {
      stat.state = stat.caught ? 'live' : 'reading the view'
    } else if (snap && snap.view < frontSeq()) {
      prepend(snap)
    } else if (!snap && n < eof) {
      loadBack(time, mult * 2n)
    } else {
      older = false
      stat.state = stat.caught ? 'live' : 'reading the view'
    }
  })
}

// Read the view from SNAP's view position up to the log's front, and put SNAP's
// picture and those records ahead of the log.  A log whose front moved meanwhile
// takes nothing, and the next drag asks again.
function prepend(snap: Snap) {
  const front = frontSeq()
  loading = true
  conn.span(`${PREFIX}/view`, () => [snap.view, front], (msgs) => {
    loading = false
    stat.state = stat.caught ? 'live' : 'reading the view'
    if (front !== frontSeq()) return
    const h = new Map<string, { row: Row | null; time: number }>()
    for (const [key, v] of Object.entries(snap.rows)) {
      const row = snapRow(v)
      if (row !== undefined) h.set(key, { row, time: snap.time })
    }
    const ahead: Entry[] = []
    for (const m of msgs) {
      const e = entryOf(m, h)
      if (e) ahead.push(e)
    }
    const rest = log.splice(0)
    for (const e of ahead) log.push(e)
    for (const e of rest) log.push(e)
    at += ahead.length
    older = snap.view > 0n
    if (!live) target = countUpTo(play_time)
  })
}

// Show ROW, sequenced at TIME, under KEY, and note who moves its component and
// who holds it.
function show_row(key: string, row: Row | null, time: number) {
  stage.apply(key, row)
  if (key.endsWith(SUFFIX)) {
    // the environment moves what nobody holds, so its moves name no writer
    const author = row ? authorOf(row.edit) : ''
    mover.set(key.slice(0, -SUFFIX.length), { author: author === ENV ? '' : author, time })
  } else if (key.endsWith(OWNER_SUFFIX)) {
    owner.set(key.slice(0, -OWNER_SUFFIX.length), row && typeof row.v === 'string' ? row.v : '')
  } else if (key === QUAKE_KEY) {
    quake = row && typeof row.v === 'number' && row.v > 0 ? row.v : 0
    showQuake()
  } else if (key === RESET_KEY && sel) {
    // the reset freed every box, so the selection goes without a word
    sel = null
    gizmo.detach()
  }
}

// Move AT toward TARGET for up to STEP_MS, and place what moved.
function step() {
  const t0 = performance.now()
  while (at !== target && performance.now() - t0 < STEP_MS) {
    if (at < target) {
      const e = log[at++]
      show_row(e.key, e.row, e.time)
    } else {
      const e = log[--at]
      show_row(e.key, e.prev, e.prev_time)
    }
  }
  stage.update()
}

// The overlay of each writer: a box around the components it moves now, and its
// name above the box, in a color of its own.
const overlay = new Map<string, { box: THREE.Box3Helper; label: HTMLDivElement }>()

// The colors a writer's overlay takes, far apart from one another.
const PALETTE = [0xff5c5c, 0x3fd6e0, 0xffe14d, 0xc77dff, 0x7ee35f, 0xffa23a, 0x5c8dff, 0xff6ec7]
// The color that marks the writer NAME, by a hash of the name, so every page
// colors a writer alike, whatever stretch of the view it read.
function writerColor(name: string): THREE.Color {
  let h = 0
  for (const c of name) h = (h * 31 + c.charCodeAt(0)) >>> 0
  return new THREE.Color(PALETTE[h % PALETTE.length])
}

// The visible components each writer moved within GROUP_MS of its newest move, by
// writer, leaving out a box that the writer no longer holds.  A deleted cart hides
// its parts, so its writer's overlay goes with them.
function moving(): Map<string, string[]> {
  const newest = new Map<string, number>()
  for (const m of mover.values()) {
    if (m.author) newest.set(m.author, Math.max(newest.get(m.author) ?? 0, m.time))
  }
  const ret = new Map<string, string[]>()
  for (const [path, m] of mover) {
    const held = !path.startsWith(BOX_PREFIX) || owner.get(path) === m.author
    if (m.author && held && m.time >= newest.get(m.author)! - GROUP_MS && stage.comp.get(path)?.group.visible) {
      ret.set(m.author, [...(ret.get(m.author) ?? []), path])
    }
  }
  return ret
}

// Draw each writer's overlay where its components stand, and hide the overlay of
// a writer that moves no visible component.
function showOverlay() {
  const now = moving()
  for (const [who, o] of overlay) {
    if (!now.has(who)) {
      o.box.visible = false
      o.label.hidden = true
    }
  }
  stage.root.updateMatrixWorld(true)
  for (const [who, paths] of now) {
    let o = overlay.get(who)
    if (!o) {
      const color = writerColor(who)
      const label = document.createElement('div')
      label.className = 'label'
      label.textContent = who
      label.style.borderColor = `#${color.getHexString()}`
      el('labels').appendChild(label)
      o = { box: new THREE.Box3Helper(new THREE.Box3(), color), label }
      scene.add(o.box)
      overlay.set(who, o)
    }
    const box = o.box.box.makeEmpty()
    for (const p of paths) box.union(new THREE.Box3().setFromObject(stage.comp.get(p)!.group))
    box.expandByScalar(0.08)
    o.box.visible = true
    const top = new THREE.Vector3((box.min.x + box.max.x) / 2, box.max.y, (box.min.z + box.max.z) / 2).project(camera)
    o.label.hidden = top.z > 1
    o.label.style.left = `${((top.x + 1) / 2) * window.innerWidth}px`
    o.label.style.top = `${((1 - top.y) / 2) * window.innerHeight}px`
  }
}

// Follow the view from the record after the last one read.  A connection that
// ends is replaced a second later, as anon once the gateway refused x2ui's token.
let conn: Conn
let anon = false
// the cluster x2ui keeps the tab's token for, '' when the page dials no gateway of x2ui's,
// and why the page edits as a guest although the tab holds that token
let served = ''
let mismatch = ''
function connect() {
  conn = new Conn(gw, served && !anon ? x2uiToken : () => '')
  stat.state = 'connecting'
  conn.onerror = (text) => { stat.error = text }
  conn.onclose = (text) => {
    anon ||= conn.authRefused
    loading = false
    stat.error = text
    stat.state = 'reconnecting'
    stat.reconnects++
    setTimeout(connect, 1000)
  }
  conn.onopen = () => {
    stat.state = 'reading the view'
    stat.error = mismatch
    me = cleanName(conn.username === 'anon' ? '' : conn.username) || guest
    openWeb()
    // a page that reconnects goes on from the record after the last one it read
    if (opened < 0n) {
      openView()
    } else {
      tailView()
    }
  }
}

// Point the camera once the factory is drawn: from above its south edge, at its middle.
let framed = false
function frame() {
  if (framed || !stat.caught || at < target || stage.comp.size === 0) return
  stage.root.updateMatrixWorld(true)
  const box = new THREE.Box3().setFromObject(stage.root)
  const mid = box.getCenter(new THREE.Vector3())
  const d = box.getSize(new THREE.Vector3())
  const w = Math.max(d.x, d.z)
  camera.position.set(mid.x, mid.y + 0.75 * w, mid.z + 0.8 * w)
  orbit.target.copy(mid)
  orbit.update()
  framed = true
}

// The timeline's controls.  A drag of the slider moves the picture to the time
// it points at, and the picture plays on from there unless paused.  While the
// user holds the thumb, the time waits for the hand.
const slider = el('slider') as HTMLInputElement
slider.addEventListener('input', () => {
  clear()
  live = false
  play_time = Number(slider.value)
  target = countUpTo(play_time)
  if (log.length > 0 && play_time < log[0].time) loadBack(play_time)
})
slider.addEventListener('pointerdown', () => { holding = true })
window.addEventListener('pointerup', () => { holding = false })
el('play').addEventListener('click', () => {
  if (!paused && live) {
    live = false
    play_time = shownTime()
  }
  paused = !paused
})
el('live').addEventListener('click', () => {
  live = true
  paused = false
  target = log.length
})
// Show or hide the carts' map of the floor.
el('map').addEventListener('click', () => {
  if (stage.nav) stage.nav.lines.visible = !stage.nav.lines.visible
})

// Reset the warehouse to its start: every box home and free, and every cart home
// with no task.  The page drops its selection, since the reset frees the box.
el('reset').addEventListener('click', () => {
  if (!live || !conn?.out) return
  sel = null
  gizmo.detach()
  edit(RESET_KEY.split('.')[0], 'x2:reset', { type: 'string', v: `${me} ${new Date().toISOString()}` })
})

// Start an earthquake at the slider's force, or stop the one that shakes the
// warehouse.  Moving the slider while the ground shakes changes the force.
const force = el('force') as HTMLInputElement
el('quake').addEventListener('click', () => {
  if (!live || !conn?.out) return
  edit(QUAKE_KEY.split('.')[0], 'x2:quake', quake > 0 ? null : { type: 'double', v: Number(force.value) })
})
force.addEventListener('input', () => {
  el('forcev').textContent = `${Number(force.value).toFixed(1)} g`
})
force.addEventListener('change', () => {
  if (quake > 0 && live && conn?.out) edit(QUAKE_KEY.split('.')[0], 'x2:quake', { type: 'double', v: Number(force.value) })
})

// Show whether the ground shakes in the picture shown, and at what force.
function showQuake() {
  el('quake').textContent = `earthquake: ${quake > 0 ? 'on' : 'off'}`
  el('quake').classList.toggle('on', quake > 0)
  if (quake > 0) {
    force.value = String(quake)
    el('forcev').textContent = `${quake.toFixed(1)} g`
  }
}

// Shift the camera by the shaking of the ground at NOW milliseconds, by up to
// SHAKE_M a g of force, while an earthquake shakes the picture shown, and return the
// shift to take back once the frame is drawn.
function shakeCamera(now: number): THREE.Vector3 {
  const shift = new THREE.Vector3()
  if (quake <= 0) return shift
  const t = now / 1000
  const wave = (f: number[]) => f.reduce((s, hz, k) => s + Math.sin(2 * Math.PI * hz * t + k * 1.7), 0) / f.length
  shift.set(wave([0.7, 1.9, 7.3]), wave([2.3, 0.55, 9.1]), wave([1.3, 11.0])).multiplyScalar(SHAKE_M * quake)
  camera.position.add(shift)
  return shift
}

// Editing a box.  A click on a box that nobody holds selects it: the page claims
// it in the editor's name, which the composer grants to the first claim it
// reads, and a gizmo stands on the box.  Drag an arrow or a plane of the gizmo
// to move the box, or press R and drag a ring to turn it, and the page publishes
// its place at most every DRAG_MS.  A turn goes out as the box's whole turn in
// its orient, as the environment publishes it.  The box
// stays where the gizmo leaves it while it is selected.  A click on empty
// space or on a part that is no box clears the selection: the page publishes the
// last place and frees the box, and the environment then drops it onto what is
// under it.  A click on another free box moves the selection there.  The page edits
// only while it is live, through the lane it holds on in/web.
const DRAG_MS = 33
// a selected box has its place sent again every KEEP_MS, which renews the claim
// before the composer's lease on it lapses
const KEEP_MS = 1000
// a press that moves the pointer less than CLICK_PX is a click, and one that
// moves it more turns the camera
const CLICK_PX = 5
const BOX_PREFIX = '/factory/box_'
// the writers of the carts and of the environment, whose names the page leaves to them
const ENV = 'env'
const RESERVED = new Set(['alice', 'bob', 'carol', ENV])
// the name this page edits as: the principal the gateway signed it in as, else
// ?name=, else a guest's; and the count of its next edit, which starts at the
// clock in us so a page loaded again counts on past it
let me = ''
const guest = cleanName(params.get('name') ?? '') || `guest${Math.floor(Math.random() * 10000)}`
let nedit = Date.now() * 1000
// the box selected: its path, where it goes next and its next turn, each unsent,
// where it went last, and when its place went out
let sel: { path: string; to: number[] | null; turn: number[] | null; at: number[]; sent: number } | null = null

// RAW as a writer's name, '' when it keeps nothing.  A name keeps to lowercase
// letters, digits and _, since an edit id puts a - after it, and a name that is
// a cart's or the environment's gets a _ added.
function cleanName(raw: string): string {
  const name = raw.toLowerCase().replace(/[^a-z0-9_]/g, '').slice(0, 16)
  return name && RESERVED.has(name) ? name + '_' : name
}

// The cluster that /api/v1/uiconfig on the page's own origin marks wantconnect:Y,
// which x2ui keeps the tab's token under, or '' when none answers.
async function servedCluster(): Promise<string> {
  let ret = ''
  try {
    const rows = (await (await fetch('/api/v1/uiconfig', { cache: 'no-store' })).json()) as Record<string, string>[]
    ret = rows.find((r) => r['@type'] === 'x2rest.UiCluster' && r.wantconnect === 'Y')?.cluster ?? ''
  } catch {
    ret = ''
  }
  return ret
}

// The token x2ui signed this tab in to the served cluster with, which it keeps in
// the tab's session storage under x2ui.cred.<cluster>, or '' when the tab holds
// none or the gateway names ANNOUNCED, another cluster, which the panel shows.
function x2uiToken(announced: string): string {
  let ret = ''
  try {
    ret = (JSON.parse(sessionStorage.getItem(`x2ui.cred.${served}`) ?? '{}') as { token?: string }).token ?? ''
  } catch {
    ret = ''
  }
  if (ret && announced !== served) {
    mismatch = `the gateway names cluster ${announced}, and x2ui signed this tab in to ${served}: editing as a guest`
    ret = ''
  }
  return ret
}

// Publish the edit of ATTR of the component at PATH to VALUE, a parsed value, or
// its delete when VALUE is null.
function edit(path: string, attr: string, value: { type: string; v: unknown } | null) {
  const event = { writer: me, n: nedit++, author: me, layer: 'layout', key: `${path}.${attr}{default}`, value }
  conn.publish(JSON.stringify(event))
}

// Whether the page may select the box at PATH: a box that shows, and that nobody
// but the page holds.
function selectable(path: string): boolean {
  const who = owner.get(path) ?? ''
  return path.startsWith(BOX_PREFIX) && (who === '' || who === me) && !!stage.comp.get(path)?.group.visible
}

const raycaster = new THREE.Raycaster()
// The path of the nearest part under the pointer of EV, or null over empty space.
function partAt(ev: PointerEvent): string | null {
  const p = new THREE.Vector2((ev.clientX / window.innerWidth) * 2 - 1, -(ev.clientY / window.innerHeight) * 2 + 1)
  raycaster.setFromCamera(p, camera)
  const comps = [...stage.comp.values()].filter((c) => c.group.visible)
  const hit = raycaster.intersectObjects(comps.map((c) => c.group), true)[0]
  for (let o: THREE.Object3D | null = hit?.object ?? null; o; o = o.parent) {
    const c = comps.find((c) => c.group === o)
    if (c) return c.path
  }
  return null
}

// The gizmo moves PROXY, a point under the stage's root, so it moves in USD's
// Z-up meters and the view's rows leave it alone; the page publishes where it is.
const proxy = new THREE.Object3D()
stage.root.add(proxy)
const gizmo = new TransformControls(camera, renderer.domElement)
gizmo.setMode('translate')
gizmo.setSpace('world')
scene.add(gizmo.getHelper())
gizmo.addEventListener('dragging-changed', (ev) => { orbit.enabled = !ev.value })
gizmo.addEventListener('objectChange', () => {
  if (gizmo.mode === 'rotate') {
    turnTo(proxy.quaternion.w, proxy.quaternion.x, proxy.quaternion.y, proxy.quaternion.z)
  } else {
    moveTo(proxy.position.x, proxy.position.y, proxy.position.z)
  }
})
window.addEventListener('keydown', (ev) => {
  if (ev.key === 'r' || ev.key === 'R') gizmo.setMode(gizmo.mode === 'rotate' ? 'translate' : 'rotate')
})

// Select the box at PATH, after clearing the selection, and return whether the
// page holds it now.
function select(path: string): boolean {
  const at = stage.originOf(path)
  if (!live || !at || !selectable(path) || !conn?.out) return false
  clear()
  edit(path, 'x2:owner', { type: 'string', v: me })
  sel = { path, to: null, turn: null, at, sent: performance.now() }
  proxy.position.set(at[0], at[1], at[2])
  // the proxy stands under the root, so its turn is the box's turn in the root's frame
  const turn = new THREE.Quaternion()
  stage.comp.get(path)?.group.getWorldQuaternion(turn)
  proxy.quaternion.copy(stage.root.getWorldQuaternion(new THREE.Quaternion()).invert().multiply(turn))
  gizmo.attach(proxy)
  return true
}

// Send the selected box to X, Y, Z, in USD world meters.
function moveTo(x: number, y: number, z: number) {
  if (sel) sel.to = [x, y, z]
}

// Turn the selected box by the quaternion W, X, Y, Z, in USD's frame.
function turnTo(w: number, x: number, y: number, z: number) {
  if (sel) sel.turn = [w, x, y, z]
}

// Publish where the selected box goes, when it moved and DRAG_MS passed since the
// last place went out, or at once when NOW is 0, and again every KEEP_MS while it
// stands still.  A box another writer took first is let go.
function sendPlace(now: number) {
  const who = sel ? owner.get(sel.path) ?? '' : ''
  if (sel && who !== '' && who !== me) {
    sel = null
    gizmo.detach()
  } else if (sel && !sel.to && now - sel.sent >= KEEP_MS) {
    sel.to = sel.at
  }
  if (sel && (sel.to || sel.turn) && (now === 0 || now - sel.sent >= DRAG_MS)) {
    const r = (v: number) => Math.round(v * 1000) / 1000
    if (sel.to) edit(sel.path, 'xformOp:translate', { type: 'double3', v: sel.to.map(r) })
    if (sel.turn) edit(sel.path, 'xformOp:orient', { type: 'quatd', v: sel.turn.map((v) => Math.round(v * 10000) / 10000) })
    sel.at = sel.to ?? sel.at
    sel.to = null
    sel.turn = null
    sel.sent = now
  }
}

// Clear the selection: publish the selected box's last place and free it.
function clear() {
  if (!sel) return
  sel.to = sel.to ?? sel.at
  sendPlace(0)
  if (sel) edit(sel.path, 'x2:owner', null)
  sel = null
  gizmo.detach()
}

// A click selects the box under the pointer, or clears the selection over empty
// space or a part that is no box.  A press on the gizmo moves the box, and a
// press that moves the pointer turns the camera; neither is a click.
let press: { x: number; y: number } | null = null
renderer.domElement.addEventListener('pointerdown', (ev) => {
  press = ev.button === 0 && gizmo.axis === null ? { x: ev.clientX, y: ev.clientY } : null
})
renderer.domElement.addEventListener('pointerup', (ev) => {
  if (press && Math.hypot(ev.clientX - press.x, ev.clientY - press.y) < CLICK_PX) {
    const path = partAt(ev)
    if (path && path !== sel?.path && selectable(path)) {
      select(path)
    } else if (!path || !path.startsWith(BOX_PREFIX)) {
      clear()
    }
  }
  press = null
})
renderer.domElement.addEventListener('pointermove', (ev) => {
  if (!press && !gizmo.dragging) {
    const path = partAt(ev)
    renderer.domElement.style.cursor = live && path && path !== sel?.path && selectable(path) ? 'pointer' : ''
  }
})

// Move the picture on with the clock by MS milliseconds, unless it is live, paused
// or held, and go live once it reaches the newest record.
function play(ms: number) {
  if (!live && !paused && !holding) {
    play_time += ms
    target = countUpTo(play_time)
    if (target === log.length) live = true
  }
}

// The clock time of TIME, ms since the epoch, as hh:mm:ss.
const clock = (time: number) => new Date(time).toTimeString().slice(0, 8)

// Draw the timeline: the slider spans the log, and WINDOW_MS back from its end
// while an older snapshot may hold more, and its thumb stands at the time shown,
// unless a drag left it where the user put it.
function showTimeline() {
  if (log.length === 0) return
  const t1 = log[log.length - 1].time
  const t0 = older ? Math.min(log[0].time, t1 - WINDOW_MS) : log[0].time
  slider.min = String(t0)
  slider.max = String(t1)
  if (!holding) slider.value = String(live ? t1 : play_time)
  const behind = (t1 - shownTime()) / 1000
  el('when').textContent = live ? `${clock(t1)}  live` : `${clock(shownTime())}  -${behind.toFixed(1)} s`
  el('play').textContent = paused ? 'play' : 'pause'
}

function show() {
  el('stattext').textContent =
    `state    ${live || !stat.caught ? stat.state : paused ? 'history, paused' : 'history, playing'}\nrows     ${stat.rows}  shown ${at}\n` +
    `parts    ${stage.comp.size}` + [stat.error, failure].filter((e) => e).map((e) => `\nerror    ${e}`).join('')
  el('activity').textContent = 'writer   rows/s\n' +
    [...rate].sort().map(([who, n]) => `${who.padEnd(8)} ${n}`).join('\n')
}
setInterval(() => {
  rate.clear()
  for (const [who, n] of nrow) rate.set(who, n)
  nrow.clear()
}, 1000)
setInterval(show, 250)

window.addEventListener('resize', () => {
  camera.aspect = window.innerWidth / window.innerHeight
  camera.updateProjectionMatrix()
  renderer.setSize(window.innerWidth, window.innerHeight)
})
let last_frame = performance.now()
renderer.setAnimationLoop(() => {
  const now = performance.now()
  play(now - last_frame)
  last_frame = now
  if (!live) clear()
  sendPlace(now)
  step()
  frame()
  showTimeline()
  showOverlay()
  const shift = shakeCamera(now)
  renderer.render(scene, camera)
  camera.position.sub(shift)
})
// a hidden page draws no frames, so a timer moves its stage on
setInterval(() => { if (document.hidden) step() }, 50)

// The hook a headless check drives the page through.
declare global { interface Window { factory: unknown } }
window.factory = {
  stat,
  entries: () => log.length,
  // the view position the page opened at, 0 for the view's first record
  opened: () => Number(opened),
  shown: () => at,
  first: () => (log.length > 0 ? log[0].time : 0),
  shownTime,
  isLive: () => live,
  isPaused: () => paused,
  origin: (path: string) => stage.originOf(path),
  // the turn of the component at PATH in USD's frame, as W, X, Y, Z
  turn: (path: string) => {
    const q = new THREE.Quaternion()
    stage.comp.get(path)?.group.getWorldQuaternion(q)
    q.premultiply(stage.root.getWorldQuaternion(new THREE.Quaternion()).invert())
    return [q.w, q.x, q.y, q.z]
  },
  visible: (path: string) => !!stage.comp.get(path)?.group.visible,
  // the components each writer's overlay holds, and the text of each shown label
  overlay: () => Object.fromEntries(moving()),
  labels: () => [...overlay.values()].filter((o) => !o.label.hidden).map((o) => o.label.textContent),
  // show the factory as it stood at TIME, as a drag of the slider to it would
  scrub: (time: number) => {
    slider.value = String(time)
    slider.dispatchEvent(new Event('input'))
  },
  playPause: () => el('play').click(),
  // select the box at PATH, move it to X, Y, Z, and clear the selection, as a
  // click and the gizmo would
  select: (path: string) => select(path),
  moveTo: (x: number, y: number, z: number) => {
    proxy.position.set(x, y, z)
    moveTo(x, y, z)
  },
  turnTo: (w: number, x: number, y: number, z: number) => {
    proxy.quaternion.set(x, y, z, w)
    turnTo(w, x, y, z)
  },
  clear: () => clear(),
  editor: () => me,
  cluster: () => served,
  holder: (path: string) => owner.get(path) ?? '',
  canEdit: () => !!conn?.out,
  goLive: () => el('live').click(),
  reset: () => el('reset').click(),
}

// Load the geometry, then follow the view.
Promise.all([stage.load(''), ownGw ? servedCluster() : '']).then(([, cluster]) => {
  served = cluster
  connect()
  show()
}).catch((e) => {
  stat.state = 'stopped'
  stat.error = `geometry did not load: ${e}`
  show()
})
