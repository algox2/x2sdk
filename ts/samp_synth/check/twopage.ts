#!/usr/bin/env -S tsx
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
// Source: ts/samp_synth/check/twopage.ts
//

// Drive two pages of the sequencer in one room, and check that they reach one
// pattern:
// 1. Open the page twice in a headless Chrome, in a fresh room, and wait until
//    both read the room live.
// 2. Toggle three cells in the first page and two in the second, one of them
//    a cell the first page toggled too, at the same moment.
// 3. Set the tempo to 0.3 in the first page and to 0.7 in the second, at the
//    same moment.
// 4. Check that each page's edits came back, that both pages hold the same
//    log in the same order, and that each page's grid and state show the
//    pattern of that log.  Check that both pages hold the tempo of the later
//    tempo edit in the log.
// 5. Publish a tempo of 2, out of range, and then a cell, from the first page.
//    Check that both pages skip the tempo and take the cell, and that the
//    first page waits for no edit.
// 6. Reload the second page, and check that it reads the same log, the same
//    pattern and the same tempo back from the stream.
// 7. Check that the pattern as of every earlier position is the same in both.
//
//   pnpm check [--url http://127.0.0.1:5188/] [--room name] [--chrome path]
//
// The dev server must be up, relaying to a running X2 (pnpm dev).  --chrome
// names the browser, by default the Chrome that playwright finds installed.
import { parseArgs } from 'node:util'
import { chromium, type Page } from 'playwright-core'

const { values } = parseArgs({
  options: {
    url: { type: 'string', default: 'http://127.0.0.1:5188/' },
    room: { type: 'string', default: `check-${Math.random().toString(36).slice(2, 8)}` },
    chrome: { type: 'string' },
  },
})

// What a page shows: its status, the edits it read, the edits it waits for,
// the pattern as of every position of its log, the pattern of its state, the
// pattern its grid draws, its tempo, and the tempo of the last tempo edit in
// its log.
interface Shown {
  status: string
  log: string[]
  pending: number
  history: string[]
  state: string
  grid: string
  tempo: number | null
  lastTempo: number | null
}

// The tempo of the last tempo edit in EDITS, or null when it holds none.
function LastTempo(edits: Array<{ k: string; v: number }>): number | null {
  return edits.filter((e) => e.k === 'tempo').at(-1)?.v ?? null
}

// The cells that are on after the first N of EDITS, sorted, as one string.
function Pattern(edits: Array<{ k: string; v: number }>, n: number): string {
  const state = new Map<string, number>()
  edits.slice(0, n).forEach((e) => state.set(e.k, e.v))
  return JSON.stringify([...state].filter(([k, v]) => k.startsWith('cell/') && v).map(([k]) => k).sort())
}

// Read what PAGE shows, off window.synth.  The function passed to the page
// names no function of its own, since tsx would wrap it in a helper that the
// page lacks.
async function Read(page: Page): Promise<Shown> {
  const r = await page.evaluate(() => {
    const room = (window as unknown as { synth?: { room: any } }).synth?.room
    return room
      ? {
          status: room.status + (room.why ? `: ${room.why}` : ''),
          edits: room.log.map((e) => ({ pos: String(e.pos), k: e.k, v: e.v })),
          pending: room.pending.size,
          state: [...room.state].map(([k, v]) => ({ k, v })),
          on: Array.from(document.querySelectorAll('.cell.on')).map((e) => (e as HTMLElement).title),
          tempo: room.state.get('tempo') ?? null,
        }
      : { status: 'loading', edits: [], pending: 0, state: [], on: [], tempo: null }
  })
  // a cell's title is "track T, step S", counted from 1
  const grid = r.on.map((title) => title.match(/^track (\d+), step (\d+)$/)).map((m) => `cell/${Number(m[1]) - 1}/${Number(m[2]) - 1}`)
  return {
    status: r.status,
    log: r.edits.map((e) => `${e.pos} ${e.k}=${e.v}`),
    pending: r.pending,
    history: r.edits.map((_, i) => Pattern(r.edits, i + 1)),
    state: Pattern(r.state, r.state.length),
    grid: JSON.stringify(grid.sort()),
    tempo: r.tempo,
    lastTempo: LastTempo(r.edits),
  }
}

// Wait until PRED holds of what PAGE shows, for at most 10 s.
async function Until(page: Page, what: string, pred: (s: Shown) => boolean): Promise<Shown> {
  const end = Date.now() + 10000
  let s = await Read(page)
  while (!pred(s) && Date.now() < end) {
    await page.waitForTimeout(100)
    s = await Read(page)
  }
  if (!pred(s)) {
    throw new Error(`timed out waiting for ${what}; the page shows ${JSON.stringify(s)}`)
  }
  return s
}

// Report the check NAME, and fail when OK is false.
function Check(name: string, ok: boolean) {
  console.log(`${ok ? 'ok  ' : 'FAIL'}  ${name}`)
  if (!ok) {
    process.exitCode = 1
  }
}

async function main() {
  const browser = await chromium.launch(values.chrome ? { executablePath: values.chrome } : { channel: 'chrome' })
  try {
    const url = `${values.url}#${values.room}`
    const [a, b] = await Promise.all([browser.newPage(), browser.newPage()])
    for (const [name, page] of [['A', a], ['B', b]] as const) {
      page.on('pageerror', (e) => console.error(`page ${name}: ${e.message}`))
    }
    await Promise.all([a.goto(url), b.goto(url)])
    await Until(a, 'page A live', (s) => s.status === 'live')
    await Until(b, 'page B live', (s) => s.status === 'live')
    console.log(`room /public/synth/${values.room}`)

    const cell = (t: number, s: number) => `.cell[title="track ${t}, step ${s}"]`
    await Promise.all([
      a.click(cell(1, 1)).then(() => a.click(cell(1, 9))).then(() => a.click(cell(3, 5))),
      b.click(cell(2, 5)).then(() => b.click(cell(3, 5))),
    ])
    const tempo = (page: Page, v: number) => page.evaluate((v) => (window as unknown as { synth: { room: any } }).synth.room.edit([['tempo', v]]), v)
    await Promise.all([tempo(a, 0.3), tempo(b, 0.7)])
    const sa = await Until(a, 'seven edits on page A', (s) => s.log.length === 7)
    const sb = await Until(b, 'seven edits on page B', (s) => s.log.length === 7)
    const shows = (s: Shown) => s.grid === s.history.at(-1) && s.state === s.history.at(-1)
    Check('each page saw its own edits come back', sa.pending === 0 && sb.pending === 0)
    Check('both pages read one log in one order', JSON.stringify(sa.log) === JSON.stringify(sb.log))
    Check('each page draws the pattern of the log', shows(sa) && shows(sb))
    Check('both pages hold the tempo of the later tempo edit', sa.tempo !== null && sa.tempo === sa.lastTempo && sb.tempo === sa.tempo)
    console.log(`pattern ${sa.history.at(-1)}, tempo ${sa.tempo}`)

    await tempo(a, 2)
    await a.click(cell(5, 16))
    const sa2 = await Until(a, 'eight edits on page A', (s) => s.log.length === 8)
    const sb2 = await Until(b, 'eight edits on page B', (s) => s.log.length === 8)
    Check('both pages skip a tempo out of range', sa2.tempo === sa.tempo && sb2.tempo === sa.tempo)
    Check('both pages take the cell after it', shows(sa2) && shows(sb2) && sb2.grid.includes('cell/4/15'))
    Check('page A waits for no edit after a tempo out of range', sa2.pending === 0)

    await b.reload()
    const sr = await Until(b, 'page B after reload', (s) => s.status === 'live' && s.log.length === 8)
    Check('a reloaded page reads the same log back', JSON.stringify(sr.log) === JSON.stringify(sa2.log))
    Check('a reloaded page shows the same pattern', shows(sr) && sr.grid === sa2.grid)
    Check('a reloaded page holds the same tempo', sr.tempo === sa.tempo)
    Check('both pages show one pattern at every position', JSON.stringify(sr.history) === JSON.stringify(sa2.history))
  } finally {
    await browser.close()
  }
}

main().catch((e) => {
  console.error(`check: ${e.message ?? e}`)
  process.exit(1)
})
