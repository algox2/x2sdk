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
// Source: ts/samp_synth/check/reconnect.ts
//

// Drop a page's connection to the gateway, and check that its next edit
// reaches the stream:
// 1. Build the page, and serve the bundle with vite preview on its own port,
//    relaying to the gateway as the dev server does.  The bundle has no hot
//    reload, so the page lives through the drop.
// 2. Open the page in a fresh room, wait until it reads the room live, and
//    toggle one cell.
// 3. Kill the preview server, which drops the page's WebSocket and leaves the
//    gateway up, and start it again.
// 4. Wait until the page reads the room live again, toggle a second cell, and
//    check that the room stays live and its log holds both edits.
//
//   pnpm check:reconnect [--port 5189] [--room name] [--chrome path]
//
// A running X2 must be up, as for pnpm dev: the server relays to the gateway
// that SYNTH_GW or X2INITDIR names.
import { spawn, spawnSync, type ChildProcess } from 'node:child_process'
import { parseArgs } from 'node:util'
import { chromium, type Page } from 'playwright-core'

const { values } = parseArgs({
  options: {
    port: { type: 'string', default: '5189' },
    room: { type: 'string', default: `check-${Math.random().toString(36).slice(2, 8)}` },
    chrome: { type: 'string' },
  },
})

// What the page shows: its status, why it failed, and the number of edits it read.
interface Shown {
  status: string
  why: string
  n: number
}

// Read what PAGE shows, off window.synth.
async function Read(page: Page): Promise<Shown> {
  return page.evaluate(() => {
    const room = (window as unknown as { synth?: { room: any } }).synth?.room
    return room ? { status: room.status, why: room.why, n: room.log.length } : { status: 'loading', why: '', n: 0 }
  })
}

// Wait until PRED holds of what PAGE shows, for at most 30 s.
async function Until(page: Page, what: string, pred: (s: Shown) => boolean): Promise<Shown> {
  const end = Date.now() + 30000
  let s = await Read(page)
  while (!pred(s) && Date.now() < end) {
    await page.waitForTimeout(200)
    s = await Read(page)
  }
  if (!pred(s)) {
    throw new Error(`timed out waiting for ${what}; the page shows ${JSON.stringify(s)}`)
  }
  return s
}

// Start vite preview on the port, in a process group of its own, so a kill
// takes pnpm and vite together.
function Serve(): ChildProcess {
  return spawn('pnpm', ['exec', 'vite', 'preview', '--port', values.port, '--strictPort'], { stdio: 'ignore', detached: true })
}

// Kill SERVER and every process in its group.  A server that died already
// takes no kill.
function Kill(server: ChildProcess) {
  try {
    process.kill(-server.pid, 'SIGKILL')
  } catch {
    // the server died already
  }
}

// Whether a server on the port answers.
async function AnswersQ(): Promise<boolean> {
  return fetch(`http://127.0.0.1:${values.port}/`).then(
    (r) => r.ok,
    () => false,
  )
}

// Wait until something listens on the port, for at most 10 s.
async function Listening(): Promise<void> {
  const end = Date.now() + 10000
  let ok = false
  while (!ok && Date.now() < end) {
    ok = await AnswersQ()
    if (!ok) {
      await new Promise((r) => setTimeout(r, 200))
    }
  }
  if (!ok) {
    throw new Error(`vite preview did not start on port ${values.port}`)
  }
}

async function main() {
  const build = spawnSync('pnpm', ['exec', 'vite', 'build'], { stdio: 'ignore' })
  if (build.status !== 0) {
    throw new Error('vite build failed')
  }
  if (await AnswersQ()) {
    throw new Error(`port ${values.port} is taken; stop the server on it, or pass --port`)
  }
  let server = Serve()
  // An interrupt skips the finally below, and the server's own process group
  // misses the terminal's signal, so kill the server on the way out.
  for (const sig of ['SIGINT', 'SIGTERM'] as const) {
    process.on(sig, () => {
      Kill(server)
      process.exit(130)
    })
  }
  const browser = await chromium.launch(values.chrome ? { executablePath: values.chrome } : { channel: 'chrome' })
  try {
    await Listening()
    const page = await browser.newPage()
    await page.goto(`http://127.0.0.1:${values.port}/#${values.room}`)
    await Until(page, 'the page live', (s) => s.status === 'live')
    console.log(`room /public/synth/${values.room}`)
    await page.click('.cell[title="track 1, step 1"]')
    await Until(page, 'the first edit', (s) => s.n === 1)

    Kill(server)
    await Until(page, 'the page offline', (s) => s.status !== 'live')
    server = Serve()
    await Listening()
    await Until(page, 'the page live again', (s) => s.status === 'live')

    await page.click('.cell[title="track 2, step 2"]')
    const s = await Until(page, 'the second edit', (s) => s.n === 2 || s.status === 'failed')
    console.log(`${s.status === 'live' ? 'ok  ' : 'FAIL'}  the room stays live after a reconnect${s.why ? `: ${s.why}` : ''}`)
    console.log(`${s.n === 2 ? 'ok  ' : 'FAIL'}  the edit after a reconnect reaches the stream`)
    if (s.status !== 'live' || s.n !== 2) {
      process.exitCode = 1
    }
  } finally {
    await browser.close()
    Kill(server)
  }
}

main().catch((e) => {
  console.error(`check: ${e.message ?? e}`)
  process.exit(1)
})
