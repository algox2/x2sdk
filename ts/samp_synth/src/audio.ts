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
// Target: tssamp_synth (custom) -- The samp_synth sample: a step sequencer that every browser tab shares over X2
// Source: ts/samp_synth/src/audio.ts
//

// The audio of the sequencer, a module beside the grid.  It reads the pattern
// from the room's state and plays it, and adds its own keys to the room:
// tempo, in beats a minute, and knob/<name>, each a value from 0 to 1.  The
// grid and the room know nothing of it, so a developer who copies the template
// leaves this file out.
//
// The tracks play three drum voices (kick, snare, hat) and one saw synth at two
// notes, through a lowpass filter and a decay envelope.  A lookahead scheduler
// on the AudioContext clock wakes every 25 ms and schedules each step that
// starts in the next 100 ms.  The scheduler takes the room's state at the
// first step of each loop, so an edit takes effect on the next loop, in every
// tab at once.  The space bar plays and stops.
import { CellKey, El, IconButton, STEPS, TRACKS, type TrackLabel } from './grid'
import { ICON } from './icons'
import { Room } from './room'

// The voice of each track, as the grid labels it.
export const LABELS: TrackLabel[] = [
  { name: 'kick', icon: ICON.kick },
  { name: 'snare', icon: ICON.snare },
  { name: 'hat', icon: ICON.hat },
  { name: 'synth, A1', icon: ICON.sawLow },
  { name: 'synth, E2', icon: ICON.sawHigh },
]

const LOOKAHEAD = 0.1 // seconds of steps scheduled ahead
const WAKE_MS = 25
const NOTE = [0, 0, 0, 55, 82.41] // the synth's pitch per track, Hz: A1 and E2

// One knob of the panel: the room key it writes, the letter over it, the group
// whose bracket it sits under, its value when the room holds none, and how to
// print the value it maps to.
interface Knob {
  key: string
  letter: string
  group: string
  init: number
  print: (v: number) => string
}

// The value from 0 to 1 that bpm BPM maps to, and back.
const BPM_MIN = 60
const BPM_MAX = 180
const Bpm = (v: number) => Math.round(BPM_MIN + v * (BPM_MAX - BPM_MIN))
// Cutoff in Hz, exponential from 80 Hz to 8 kHz.
const Cutoff = (v: number) => 80 * Math.pow(100, v)

const KNOBS: Knob[] = [
  { key: 'tempo', letter: 'T', group: 'CLK', init: 0.5, print: (v) => `${Bpm(v)} bpm` },
  { key: 'knob/cutoff', letter: 'C', group: 'FLT', init: 0.55, print: (v) => `${(Cutoff(v) / 1000).toFixed(2)} kHz` },
  { key: 'knob/res', letter: 'Q', group: 'FLT', init: 0.3, print: (v) => (v * 20).toFixed(1) },
  { key: 'knob/decay', letter: 'D', group: 'ENV', init: 0.3, print: (v) => `${(0.05 + v).toFixed(2)} s` },
  { key: 'knob/vol', letter: 'V', group: 'OUT', init: 0.8, print: (v) => v.toFixed(2) },
]

export class Audio {
  room: Room
  #ctx: AudioContext | null = null
  #out: GainNode | null = null
  #noise: AudioBuffer | null = null
  #timer: ReturnType<typeof setInterval> | null = null
  #step = 0 // the next step to schedule
  #at = 0 // when it starts, on the AudioContext clock
  #loop = new Map<string, number>() // the room's state as the loop began
  #heads: Array<[number, number]> = [] // the steps scheduled and when each starts
  #onStep: (step: number) => void
  #play: HTMLButtonElement
  #drag = new Map<string, number>() // the value of each knob being dragged
  #dials: Array<{ knob: Knob; svg: SVGSVGElement; value: HTMLElement }> = []

  // Draw the transport and the knobs under ROOT.  ONSTEP hears the step that
  // sounds, -1 once stopped.
  constructor(root: HTMLElement, room: Room, onStep: (step: number) => void) {
    this.room = room
    this.#onStep = onStep
    const row = El(root, 'div', 'row audio')
    const slot = El(row, 'div', 'slot round')
    this.#play = IconButton(slot, ICON.play, 'play / stop (space)', 'play')
    this.#play.onclick = () => this.toggle()
    // a space plays or stops wherever the focus is; the keyup is cancelled
    // too, since a browser clicks a focused button on it
    window.addEventListener('keydown', (e) => {
      if (e.code === 'Space') {
        e.preventDefault()
        if (!e.repeat) {
          this.toggle()
        }
      }
    })
    window.addEventListener('keyup', (e) => {
      if (e.code === 'Space') {
        e.preventDefault()
      }
    })
    let group: HTMLElement | null = null
    for (const knob of KNOBS) {
      if (!group || group.dataset.name !== knob.group) {
        group = El(row, 'div', 'group')
        group.dataset.name = knob.group
        El(El(group, 'div', 'bracket'), 'span', '', knob.group)
      }
      this.#dials.push(this.#dial(El(group, 'div', 'knob'), knob))
    }
    room.onChange(() => this.render())
    this.render()
  }

  // The value of the knob KNOB in STATE, the room's state by default.
  value(knob: Knob, state = this.room.state): number {
    return state.get(knob.key) ?? knob.init
  }

  // The value the knob KNOB shows: the one being dragged, else the one this
  // tab published and waits for, else the room's.
  shown(knob: Knob): number {
    return this.#drag.get(knob.key) ?? this.room.pending.get(knob.key) ?? this.value(knob)
  }

  // Play when stopped, and stop when playing.
  toggle() {
    if (this.#timer) {
      this.stop()
    } else {
      this.start()
    }
  }

  // Bring each knob up to the value it shows.
  render() {
    for (const d of this.#dials) {
      const v = this.shown(d.knob)
      const a = (-135 + 270 * v) * (Math.PI / 180)
      const x = 20 + 13 * Math.sin(a)
      const y = 20 - 13 * Math.cos(a)
      const line = d.svg.querySelector('line')
      line.setAttribute('x2', x.toFixed(2))
      line.setAttribute('y2', y.toFixed(2))
      d.value.textContent = d.knob.print(v)
    }
  }

  // Draw knob KNOB under PARENT.  A vertical drag turns it, and the release
  // publishes its value on the room.
  #dial(parent: HTMLElement, knob: Knob) {
    El(parent, 'div', 'letter', knob.letter)
    const ns = 'http://www.w3.org/2000/svg'
    const svg = document.createElementNS(ns, 'svg')
    svg.setAttribute('viewBox', '0 0 40 40')
    svg.innerHTML = '<circle class="ring" cx="20" cy="20" r="17"/><line x1="20" y1="20" x2="20" y2="7"/>'  // ignore:inner_html a constant
    parent.appendChild(svg)
    const value = El(parent, 'div', 'value')
    svg.onpointerdown = (e) => {
      svg.setPointerCapture(e.pointerId)
      const y0 = e.clientY
      const v0 = this.shown(knob)
      svg.onpointermove = (m) => {
        this.#drag.set(knob.key, Math.min(1, Math.max(0, v0 + (y0 - m.clientY) / 150)))
        this.render()
      }
      svg.onpointerup = () => {
        svg.onpointermove = null
        svg.onpointerup = null
        const v = this.#drag.get(knob.key)
        this.#drag.delete(knob.key)
        if (v !== undefined && this.room.status === 'live') {
          this.room.edit([[knob.key, Math.round(v * 1000) / 1000]])
        }
        this.render()
      }
    }
    return { knob, svg, value }
  }

  // Start playing from step 0.
  start() {
    if (!this.#ctx) {
      this.#ctx = new AudioContext()
      this.#out = this.#ctx.createGain()
      this.#out.connect(this.#ctx.destination)
      const n = this.#ctx.sampleRate
      this.#noise = this.#ctx.createBuffer(1, n, n)
      const data = this.#noise.getChannelData(0)
      for (let i = 0; i < n; i++) {
        data[i] = Math.random() * 2 - 1
      }
    }
    this.#ctx.resume()
    this.#step = 0
    this.#at = this.#ctx.currentTime + 0.05
    this.#timer = setInterval(() => this.#schedule(), WAKE_MS)
    this.#play.innerHTML = ICON.stop  // ignore:inner_html a constant
    this.#play.classList.add('on')
    this.#schedule()
    requestAnimationFrame(() => this.#follow())
  }

  // Stop playing.
  stop() {
    clearInterval(this.#timer)
    this.#timer = null
    this.#heads = []
    this.#play.innerHTML = ICON.play  // ignore:inner_html a constant
    this.#play.classList.remove('on')
    this.#onStep(-1)
  }

  // Schedule every step that starts before the lookahead ends.  A step whose
  // time passed while the page slept, as a background tab's timer does, stays
  // silent: Web Audio would play it at once, and the steps a late wake missed
  // would sound together.  The steps after it stay on the beat.
  #schedule() {
    const ctx = this.#ctx
    while (this.#at < ctx.currentTime + LOOKAHEAD) {
      if (this.#step === 0) {
        this.#loop = new Map(this.room.state)
      }
      const tempo = Bpm(this.value(KNOBS[0], this.#loop))
      if (this.#at >= ctx.currentTime) {
        this.#out.gain.setValueAtTime(this.value(KNOBS[4], this.#loop), this.#at)
        for (let t = 0; t < TRACKS; t++) {
          if (this.#loop.get(CellKey(t, this.#step))) {
            this.#voice(t, this.#at)
          }
        }
        this.#heads.push([this.#at, this.#step])
      }
      this.#at += 60 / tempo / 4
      this.#step = (this.#step + 1) % STEPS
    }
  }

  // Move the playhead to the step that sounds now, once a frame.
  #follow() {
    if (this.#timer) {
      while (this.#heads.length > 0 && this.#heads[0][0] <= this.#ctx.currentTime) {
        this.#onStep(this.#heads.shift()[1])
      }
      requestAnimationFrame(() => this.#follow())
    }
  }

  // Play the voice of track TRACK at time AT.
  #voice(track: number, at: number) {
    const ctx = this.#ctx
    const env = ctx.createGain()
    env.connect(this.#out)
    if (track === 0) {
      // kick: a sine falling from 150 Hz to 45 Hz
      const osc = ctx.createOscillator()
      osc.frequency.setValueAtTime(150, at)
      osc.frequency.exponentialRampToValueAtTime(45, at + 0.12)
      env.gain.setValueAtTime(1, at)
      env.gain.exponentialRampToValueAtTime(0.001, at + 0.4)
      osc.connect(env)
      osc.start(at)
      osc.stop(at + 0.4)
    } else if (track === 1 || track === 2) {
      // snare and hat: noise through a highpass, the hat shorter and higher
      const src = ctx.createBufferSource()
      src.buffer = this.#noise
      const hp = ctx.createBiquadFilter()
      hp.type = 'highpass'
      hp.frequency.value = track === 1 ? 1200 : 7000
      const len = track === 1 ? 0.18 : 0.05
      env.gain.setValueAtTime(track === 1 ? 0.7 : 0.35, at)
      env.gain.exponentialRampToValueAtTime(0.001, at + len)
      src.connect(hp).connect(env)
      src.start(at)
      src.stop(at + len)
    } else {
      // synth: a saw through the lowpass, with the decay envelope
      const knob = (i: number) => this.value(KNOBS[i], this.#loop)
      const osc = ctx.createOscillator()
      osc.type = 'sawtooth'
      osc.frequency.value = NOTE[track]
      const lp = ctx.createBiquadFilter()
      lp.type = 'lowpass'
      lp.frequency.value = Cutoff(knob(1))
      lp.Q.value = knob(2) * 20
      const len = 0.05 + knob(3)
      env.gain.setValueAtTime(0.0001, at)
      env.gain.exponentialRampToValueAtTime(0.4, at + 0.005)
      env.gain.exponentialRampToValueAtTime(0.001, at + len)
      osc.connect(lp).connect(env)
      osc.start(at)
      osc.stop(at + len)
    }
  }
}
