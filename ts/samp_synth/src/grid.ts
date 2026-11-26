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
// Source: ts/samp_synth/src/grid.ts
//

// The grid of the sequencer: a pattern of STEPS steps by TRACKS tracks over a
// Room, with a history slider and buttons to go live, fork and reset.
//
// A click on a cell publishes the cell's key with the opposite value, and the
// cell shows the edit as pending until it comes back on the stream.  The
// slider picks how many edits of the room's log the grid shows.  At its right
// end the grid is live and follows every new edit; anywhere else it shows the
// pattern as of that edit, and refuses clicks.  Fork writes the pattern shown
// to a new room and opens that room.  Reset publishes an off for every cell
// that is on, so every tab clears.
import { ICON } from './icons'
import { Room, StateAt } from './room'

export const TRACKS = 5
export const STEPS = 16

// How the grid labels one track: its name, and an icon as SVG markup, which
// the grid shows in place of the name.
export interface TrackLabel {
  name: string
  icon?: string
}

// The key of the cell at TRACK and STEP.
export function CellKey(track: number, step: number): string {
  return `cell/${track}/${step}`
}

// Make an element of tag TAG with class CLS and text TEXT under PARENT.
export function El<K extends keyof HTMLElementTagNameMap>(parent: HTMLElement, tag: K, cls = '', text = ''): HTMLElementTagNameMap[K] {
  const ret = document.createElement(tag)
  ret.className = cls
  ret.textContent = text
  parent.appendChild(ret)
  return ret
}

// Make an icon button under PARENT that shows ICON and is named TITLE.
export function IconButton(parent: HTMLElement, icon: string, title: string, cls = 'key icon'): HTMLButtonElement {
  const ret = El(parent, 'button', cls)
  ret.innerHTML = icon  // ignore:inner_html an ICON constant
  ret.title = title
  ret.setAttribute('aria-label', title)
  return ret
}

export class Grid {
  room: Room
  view: number | null = null // the number of edits shown, or null to follow the tail
  #cells: HTMLButtonElement[][] = []
  #stepNo: HTMLElement[] = []
  #head = -1 // the step the audio plays, or -1
  #root: HTMLElement
  #path: HTMLElement
  #slider: HTMLInputElement
  #readout: HTMLElement
  #live: HTMLButtonElement
  #fork: HTMLButtonElement
  #reset: HTMLButtonElement
  #forking = false // a fork runs, and has not settled
  #forkWhy = '' // why the last fork failed, or empty

  // Draw the grid of ROOM under ROOT, with LABELS naming the tracks.
  constructor(root: HTMLElement, room: Room, labels: TrackLabel[]) {
    this.room = room
    this.#root = root
    this.#path = El(root, 'div', 'path', room.path)

    const grid = El(root, 'div', 'grid')
    for (let t = 0; t < TRACKS; t++) {
      const label = labels[t] ?? { name: `T${t + 1}` }
      const tag = El(El(grid, 'div', 'slot label'), 'span', 'track', label.icon ? '' : label.name)
      tag.title = label.name
      if (label.icon) {
        tag.innerHTML = label.icon  // ignore:inner_html an ICON constant
      }
      const row: HTMLButtonElement[] = []
      for (let s = 0; s < STEPS; s++) {
        const cell = El(El(grid, 'div', s % 4 === 0 ? 'slot beat' : 'slot'), 'button', 'key cell')
        cell.title = `track ${t + 1}, step ${s + 1}`
        cell.onclick = () => this.#toggle(t, s)
        row.push(cell)
      }
      this.#cells.push(row)
    }
    El(grid, 'div', 'spacer')
    for (let s = 0; s < STEPS; s++) {
      this.#stepNo.push(El(grid, 'div', 'step-no', String(s + 1)))
    }

    const hist = El(root, 'div', 'row history')
    this.#slider = El(hist, 'input', 'slider')
    this.#slider.type = 'range'
    this.#slider.min = '0'
    this.#slider.oninput = () => {
      const n = Number(this.#slider.value)
      this.view = n >= this.room.log.length ? null : n
      this.render()
    }
    this.#readout = El(hist, 'span', 'readout')
    this.#live = IconButton(hist, ICON.live, 'back to live')
    this.#live.onclick = () => {
      this.view = null
      this.render()
    }
    this.#fork = IconButton(hist, ICON.fork, 'fork this pattern into a new room')
    this.#fork.onclick = () => this.#forkRoom()
    this.#reset = IconButton(hist, ICON.reset, 'clear the pattern')
    this.#reset.onclick = () => this.#clear()

    room.onChange(() => this.render())
    this.render()
  }

  // Show STEP as the step the audio plays, or none for -1.
  setPlayhead(step: number) {
    if (step !== this.#head) {
      this.#cells.forEach((row) => row[this.#head]?.classList.remove('head'))
      this.#stepNo[this.#head]?.classList.remove('head')
      this.#head = step
      this.#cells.forEach((row) => row[step]?.classList.add('head'))
      this.#stepNo[step]?.classList.add('head')
    }
  }

  // The pattern the grid shows: the room's state, or the state the first VIEW
  // edits make.
  shown(): Map<string, number> {
    return this.view === null ? this.room.state : StateAt(this.room.log, this.view)
  }

  // Bring every element up to the room's fields and the slider.
  render() {
    const room = this.room
    const n = room.log.length
    const shown = this.shown()
    const at = this.view ?? n
    for (let t = 0; t < TRACKS; t++) {
      for (let s = 0; s < STEPS; s++) {
        const k = CellKey(t, s)
        const cls = this.#cells[t][s].classList
        cls.toggle('on', (shown.get(k) ?? 0) !== 0)
        cls.toggle('pending', this.view === null && room.pending.has(k))
      }
    }
    this.#root.classList.toggle('past', this.view !== null)
    this.#path.textContent = room.status === 'failed' ? `${room.path}: ${room.why}` : this.#forkWhy ? `fork failed: ${this.#forkWhy}` : room.path
    this.#path.dataset.status = room.status
    this.#slider.max = String(n)
    this.#slider.value = String(at)
    this.#readout.textContent = at > 0 ? `@${room.log[at - 1].pos}` : '@0'
    this.#live.disabled = this.view === null
    this.#fork.disabled = room.status !== 'live' || this.#forking
    this.#reset.disabled = room.status !== 'live' || this.view !== null
  }

  // Publish the opposite of the cell at TRACK and STEP, when the grid is live.
  #toggle(track: number, step: number) {
    if (this.view === null && this.room.status === 'live') {
      const k = CellKey(track, step)
      const v = this.room.pending.get(k) ?? this.room.state.get(k) ?? 0
      this.room.edit([[k, v ? 0 : 1]])
    }
  }

  // Publish an off for every cell that is on, or that this tab turned on and
  // waits for, in one publish.
  #clear() {
    const edits: Array<[string, number]> = []
    for (const k of new Set([...this.room.state.keys(), ...this.room.pending.keys()])) {
      if (k.startsWith('cell/') && (this.room.pending.get(k) ?? this.room.state.get(k)) !== 0) {
        edits.push([k, 0])
      }
    }
    if (edits.length > 0) {
      this.room.edit(edits)
    }
  }

  // Write the pattern shown to a new room, and open it.  The new room's name
  // is this room's, cut to 35 characters, and then a dash and four random
  // characters, so it stays within the 40 that main.ts takes.  The fork
  // button stays off until the fork settles, and a failure shows in place of
  // the path until the next fork.
  async #forkRoom() {
    const digits = 'abcdefghijklmnopqrstuvwxyz0123456789'
    const suffix = [...crypto.getRandomValues(new Uint8Array(4))].map((b) => digits[b % digits.length]).join('')
    const name = `${this.room.name.slice(0, 35)}-${suffix}`
    this.#forking = true
    this.#forkWhy = ''
    this.render()
    try {
      await this.room.fork(this.view ?? this.room.log.length, name)
      location.hash = name
      location.reload()
    } catch (e) {
      this.#forking = false
      this.#forkWhy = String(e)
      this.render()
    }
  }
}
