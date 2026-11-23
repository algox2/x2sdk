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
// Source: ts/samp_usdedit/scripts/check.ts
//

// Drive headless Chrome pages of the warehouse viewer, and check that the carts
// move, that each cart's overlay names its writer, and that the timeline shows
// the warehouse as it stood earlier and plays on from there:
// 1. Open a page and wait until it shows the whole view.
// 2. Check that it draws the three carts, and that cart 1 moves within 5 s.
// 3. Check that the overlay of the writer of each cart, alice, bob or carol, holds
//    that cart, and that its label shows.
// 4. Delete carol with demo.sh carts; check that her overlay and label go.  Add her back,
//    and check that they return.
// 5. Note where cart 1 stands and the time the page shows, and wait 3 s, again
//    until cart 1 moved in those 3 s.  Pause,
//    and drag the timeline back to that time; check that cart 1 stands where it
//    stood, and still does 1 s later.
// 6. Play for as long as cart 1 was seen to move; check that the time shown moves
//    on, cart 1 with it, and that the page stays behind live.
// 7. Go live; check that the page follows the newest record again.
// 8. Open a second page, which reads the whole view.  Pause it and drag its
//    timeline to the same time; check that it draws cart 1 where the first page
//    did.  Play, drag it there again, and check that it moves on after the drag.
// 9. Select a shelf box that no cart fetches on the first page; check that both pages name its holder,
//    and that the second page may not select it.  Move it 1 m above the open
//    floor; check that it stays there while selected, and that it lands on the
//    floor and nobody holds it once the selection clears.
// 10. Put it on the conveyor; check that it hides past the north door, and that it
//    stays hidden, since only a reset brings it back.
// 11. Wait until a cart carries a box; check that neither page may select it,
//    and that the first page may select a pick box that rests.  Check that it may
//    select a box on a top shelf.
// 12. Open a third page whose tab holds the root token as x2ui keeps it, under the
//    cluster the gateway names; check that it edits as root, that a box it selects
//    names root as its holder, and that a frame it sends carries the token.
// 13. Open a page that ?gw= points at the same gateway, and a page whose tab holds
//    the token under another cluster; check that each edits as a guest and that no
//    frame it sends carries the token (#2317).
// 14. Save a screenshot of each page under temp/samp_usdedit/shots.
// The dev server, the cluster, the composer and the carts must already run, on the
// instance that $X2INITDIR names, temp/samp_usdedit/x2sup by default.
import puppeteer, { type Page } from 'puppeteer-core'
import { spawnSync } from 'node:child_process'
import { mkdir } from 'node:fs/promises'
import path from 'node:path'

const url = process.env.USDEDIT_URL ?? 'http://127.0.0.1:5180/'
const chrome = process.env.CHROME ?? '/usr/bin/google-chrome'
const root = path.resolve(import.meta.dirname, '../../..')
const shots = path.join(root, 'temp/samp_usdedit/shots')
const CART = '/factory/cart_1'
// the writer of each cart, as py/samp_usdedit/factory.py names them
const WRITER = ['alice', 'bob', 'carol']
// how far apart two positions of a cart may be and still be the same, in meters
const NEAR = 0.05
// a box on a lowest shelf that no cart fetches, a spot of open floor and a spot
// of the belt, in USD world meters,
// and the lowest shelf's deck, as py/samp_usdedit/factory.py places them
const SHELF_BOX = '/factory/box_rack_n2_0_1'
const FLOOR_AT = [0, -1]
const BELT_AT = [12.5, 5]
const BELT_TOP = 0.72
// the cubes of the pick slots and the stock boxes, which the carts fetch besides shelf boxes
const PICK_BOX = [1, 2, 3].flatMap((c) => [1, 2, 3].map((k) => `/factory/box_${c}_${k}`))
  .concat([1, 2, 3, 4, 5, 6, 7, 8].map((k) => `/factory/box_s${k}`))

// Wait until FN, evaluated in PAGE, returns true, or fail after MS milliseconds.
async function until(page: Page, what: string, fn: string, ms = 30000) {
  const t0 = Date.now()
  while (Date.now() - t0 < ms) {
    if (await page.evaluate(fn)) return Date.now() - t0
    await new Promise((r) => setTimeout(r, 50))
  }
  throw new Error(`timed out: ${what}`)
}

// the environment of a tool that acts on the demo's instance
const x2env = { ...process.env, X2INITDIR: process.env.X2INITDIR ?? 'temp/samp_usdedit/x2sup' }

// Run py/samp_usdedit/demo.sh carts with ARGS, which sets the carts that run.
function carts(...args: string[]) {
  const res = spawnSync('py/samp_usdedit/demo.sh', ['carts', ...args], {
    cwd: root,
    encoding: 'utf-8',
    timeout: 120000,
    env: x2env,
  })
  if (res.status !== 0) throw new Error(`demo.sh carts ${args.join(' ')}: ${res.stderr}`)
  console.log(res.stdout.trim().replace(/\n/g, ', '))
}

// The frames PAGE sends on its WebSockets from now on, each as text, a binary
// frame byte for byte.
async function sentFrames(page: Page): Promise<string[]> {
  const ret: string[] = []
  const cdp = await page.createCDPSession()
  await cdp.send('Network.enable')
  cdp.on('Network.webSocketFrameSent', (e) => {
    const f = e.response
    ret.push(f.opcode === 2 ? Buffer.from(f.payloadData, 'base64').toString('latin1') : f.payloadData)
  })
  return ret
}

const sleep = (ms: number) => new Promise((r) => setTimeout(r, ms))
const dist = (a: number[], b: number[]) => Math.hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2])
const origin = async (p: Page) => (await p.evaluate(`window.factory.origin('${CART}')`)) as number[]
const shown = async (p: Page) => (await p.evaluate('window.factory.shownTime()')) as number

async function main() {
  const browser = await puppeteer.launch({
    executablePath: chrome,
    headless: true,
    args: ['--use-angle=swiftshader', '--enable-unsafe-swiftshader', '--ignore-gpu-blocklist', '--no-sandbox'],
  })
  let ok = false
  try {
    // a page opens at a checkpoint about its window ago, and replays the view after it
    const open = async (name: string, query = '') => {
      const p = await browser.newPage()
      await p.setViewport({ width: 1280, height: 800 })
      p.on('pageerror', (e) => console.log(`${name} pageerror`, e))
      await p.goto(`${url}?name=${name}${query}`)
      const t = await until(p, `${name} view`, `window.factory?.stat.caught && window.factory.shown() === window.factory.entries()`, 120000)
      const at = await p.evaluate('window.factory.opened()')
      console.log(`${name} shows the view after ${t} ms: ${await p.evaluate('window.factory.entries()')} rows from view position ${at}`)
      return p
    }
    const one = await open('one')
    if (!((await one.evaluate('window.factory.opened()')) as number > 0)) throw new Error('one read the view from its first record')
    for (const k of [1, 2, 3]) {
      if (!(await one.evaluate(`window.factory.origin('/factory/cart_${k}') !== null`))) throw new Error(`cart ${k} is not drawn`)
    }
    const start = await origin(one)
    await until(one, 'cart 1 moves', `(() => { const o = window.factory.origin('${CART}'); return Math.hypot(o[0] - ${start[0]}, o[1] - ${start[1]}) > 0.1 })()`, 5000)

    for (const [k, who] of WRITER.entries()) {
      await until(one, `the overlay of ${who} holds cart ${k + 1} and shows its label`,
        `(window.factory.overlay()['${who}'] ?? []).includes('/factory/cart_${k + 1}') && window.factory.labels().includes('${who}')`, 10000)
    }
    console.log(`overlay: ${JSON.stringify(await one.evaluate('window.factory.overlay()'))}`)

    // a deleted cart hides its parts, and its writer's overlay goes with them
    const carol = `(window.factory.overlay()['carol'] !== undefined || window.factory.labels().includes('carol'))`
    carts('alice', 'bob')
    await until(one, "carol's overlay and label go once she is deleted", `!${carol}`, 10000).catch(async (e) => {
      console.log(`overlay: ${JSON.stringify(await one.evaluate('window.factory.overlay()'))}`,
        `cart_3 visible: ${await one.evaluate("window.factory.visible('/factory/cart_3')")}`)
      throw e
    })
    carts('alice', 'bob', 'carol')
    await until(one, "carol's overlay and label return once she is back", carol, 15000)
    console.log('a deleted cart takes its overlay with it, and a cart added back brings it')

    // a cart waits 4 s at each end of its loop, so the note is taken again until
    // cart 1 moves in the 3 s after it
    let then = 0
    let there: number[] = []
    for (let i = 0; i < 5 && (i === 0 || dist(await origin(one), there) < 0.5); i++) {
      then = await shown(one)
      there = await origin(one)
      await sleep(3000)
    }
    if (dist(await origin(one), there) < 0.5) throw new Error('cart 1 stood still for 15 s')
    await one.evaluate('window.factory.playPause()')
    await one.evaluate(`window.factory.scrub(${then})`)
    await until(one, 'one shows the earlier time', `window.factory.shownTime() <= ${then} && !window.factory.isLive()`, 5000)
    await sleep(200)
    const back = await origin(one)
    if (dist(back, there) > NEAR) throw new Error(`cart 1 is drawn at ${back} at the earlier time, and stood at ${there}`)
    console.log(`timeline: cart 1 back at ${back.map((v) => v.toFixed(2))}, ${((Date.now() - then) / 1000).toFixed(1)} s ago`)
    await sleep(1000)
    if (dist(await origin(one), there) > NEAR) throw new Error('the paused page moved on')

    await one.evaluate('window.factory.playPause()')
    // the page replays the 3 s in which cart 1 was seen to move
    await sleep(3300)
    const moved = (await shown(one)) - then
    if (moved < 2500) throw new Error(`the playing page moved on ${moved} ms in 3.3 s`)
    if (dist(await origin(one), there) < 0.5) throw new Error('cart 1 stood still while the page played')
    if (await one.evaluate('window.factory.isLive()')) throw new Error('the page went live while it played behind')
    console.log(`play: the page moved on ${(moved / 1000).toFixed(1)} s and stays behind live`)

    await one.evaluate('window.factory.goLive()')
    await until(one, 'one is live again', `window.factory.isLive() && window.factory.shown() === window.factory.entries()`, 5000)

    // two keeps a window of 20 s, so it drops older rows while the check runs
    const WINDOW_S = 20
    const two = await open('two', `&window=${WINDOW_S}`)
    await two.evaluate('window.factory.playPause()')
    await two.evaluate(`window.factory.scrub(${then})`)
    await until(two, 'two shows the earlier time', `window.factory.shownTime() <= ${then} && !window.factory.isLive()`, 5000)
    await sleep(200)
    const late = await origin(two)
    if (dist(late, there) > NEAR) throw new Error(`a late page draws cart 1 at ${late} at the earlier time, and it stood at ${there}`)
    await two.evaluate('window.factory.playPause()')
    await two.evaluate(`window.factory.scrub(${then})`)
    await sleep(1500)
    if ((await shown(two)) - then < 1000) throw new Error('a late page stopped after its drag')
    console.log('a late page draws the same history, and plays on after a drag')

    await two.evaluate('window.factory.goLive()')
    await until(two, 'two is live again', `window.factory.isLive() && window.factory.canEdit()`, 5000)
    const box = `'${SHELF_BOX}'`
    const near = (x: number, y: number, z: number) =>
      `(() => { const o = window.factory.origin(${box}); return Math.hypot(o[0] - ${x}, o[1] - ${y}, o[2] - ${z}) < ${NEAR} })()`
    // a hidden page draws no frames, and an edit publishes from the frame loop
    await one.bringToFront()
    if ((await one.evaluate('window.factory.editor()')) !== 'one') throw new Error('one does not edit as one')
    if (!(await one.evaluate(`window.factory.select(${box})`))) throw new Error('one may not select a shelf box')
    for (const [name, p] of [['one', one], ['two', two]] as const) {
      await until(p, `${name} names one as the holder`, `window.factory.holder(${box}) === 'one'`, 5000)
    }
    if (await two.evaluate(`window.factory.select(${box})`)) throw new Error('two selected the box that one holds')
    await one.evaluate(`window.factory.moveTo(${FLOOR_AT[0]}, ${FLOOR_AT[1]}, 1)`)
    await until(one, 'the box follows the gizmo', near(FLOOR_AT[0], FLOOR_AT[1], 1), 5000)
    await sleep(1500)
    if (!(await one.evaluate(near(FLOOR_AT[0], FLOOR_AT[1], 1)))) throw new Error('the selected box fell')
    await one.evaluate('window.factory.clear()')
    await until(two, 'the box lands on the floor, free', `window.factory.origin(${box})[2] < 0.01 && window.factory.holder(${box}) === ''`, 5000)
    for (const [name, p] of [['one', one], ['two', two]] as const) {
      if ((await p.evaluate(`window.factory.overlay().one ?? []`) as string[]).includes(SHELF_BOX)) {
        throw new Error(`${name} still labels ${SHELF_BOX} with one, which let it go`)
      }
    }
    console.log('select: a selected box stays 1 m up, and lands on the floor once the selection clears')

    // a turn of 45 degrees about z, which leaves the box standing on the floor
    const s = Math.sin(Math.PI / 8)
    await one.evaluate(`window.factory.select(${box})`)
    await one.evaluate(`window.factory.turnTo(${Math.cos(Math.PI / 8)}, 0, 0, ${s})`)
    await sleep(300)
    await one.evaluate('window.factory.clear()')
    await until(two, 'two draws the box turned 45 degrees',
      `(() => { const q = window.factory.turn(${box}); return Math.abs(Math.abs(q[3]) - ${s}) < 0.02 && Math.abs(q[1]) + Math.abs(q[2]) < 0.02 })()`, 5000)
    console.log('turn: a box turned by the gizmo is drawn turned on another page')

    await one.evaluate(`window.factory.select(${box})`)
    await one.evaluate('window.factory.turnTo(1, 0, 0, 0)')
    await one.evaluate(`window.factory.moveTo(${BELT_AT[0]}, ${BELT_AT[1]}, ${BELT_TOP + 0.05})`)
    await until(one, 'the box reaches the belt', near(BELT_AT[0], BELT_AT[1], BELT_TOP + 0.05), 5000)
    await one.evaluate('window.factory.clear()')
    const ride = await until(one, 'the box rides north on the belt',
      `(() => { const o = window.factory.origin(${box}); return o[1] > ${BELT_AT[1] + 1} && Math.abs(o[2] - ${BELT_TOP}) < 0.01 })()`, 10000)
    const t = await until(one, 'the box rides out through the door', `!window.factory.visible(${box})`, 40000)
    // the belt carries the box about 8 m to the door at 0.6 m/s
    if (ride + t < 10000) throw new Error(`the box rode to the door in ${ride + t} ms, faster than the belt moves`)
    await sleep(3000)
    if (await one.evaluate(`window.factory.visible(${box})`)) throw new Error(`${box} showed again after it left, with no reset`)
    console.log(`belt: the box rode on after ${(ride / 1000).toFixed(1)} s, left ${(t / 1000).toFixed(1)} s later, and stayed hidden`)

    // a box a cart carries is the cart's, and any other box is anyone's
    const carried = JSON.stringify(PICK_BOX)
    // a cart drives up to half a minute to the box of its task, a cube or a shelf box
    const cartBox = `Object.entries(window.factory.overlay()).filter(([w]) => ${JSON.stringify(WRITER)}.includes(w))
      .flatMap(([, ps]) => ps).find((b) => b.startsWith('/factory/box_') && ${JSON.stringify(WRITER)}.includes(window.factory.holder(b)))`
    await until(one, 'a cart carries a box', `!!(${cartBox})`, 60000)
    const held = await one.evaluate(cartBox) as string
    for (const [name, p] of [['one', one], ['two', two]] as const) {
      if (await p.evaluate(`window.factory.select('${held}')`)) throw new Error(`${name} selected ${held}, which a cart carries`)
    }
    const free = await one.evaluate(`${carried}.find((b) => window.factory.holder(b) === '' && window.factory.visible(b))`) as string
    if (!(await one.evaluate(`window.factory.select('${free}')`))) throw new Error(`one may not select ${free}, which rests`)
    await one.evaluate('window.factory.clear()')
    console.log(`carts: nobody may select ${held}, which a cart carries, and one selects ${free}, which rests`)

    // every box is a part of its own, the top shelf's included
    const top = '/factory/box_rack_n2_2_1'
    if (!(await one.evaluate(`window.factory.select('${top}')`))) throw new Error(`one may not select ${top}, on a top shelf`)
    await until(one, 'one holds the top shelf box', `window.factory.holder('${top}') === 'one'`, 5000)
    await one.evaluate('window.factory.clear()')
    console.log(`top shelf: one selects ${top}`)

    // a tab that x2ui signed in keeps the token under x2ui.cred.<cluster>, and the
    // page signs in with it and edits as the principal the gateway names
    const token = spawnSync('bin/x2cfg', ['-token', '-user:root'], { cwd: root, encoding: 'utf-8', env: x2env }).stdout.trim()
    if (!token) throw new Error('x2cfg printed no root token')
    const cluster = (await one.evaluate('window.factory.cluster()')) as string
    if (!cluster) throw new Error('the gateway named no cluster')
    // a page at QUERY whose tab holds the root token under x2ui.cred.KEY, live,
    // with the frames it sent
    const signed = async (name: string, query: string, key: string) => {
      const p = await browser.newPage()
      await p.setViewport({ width: 1280, height: 800 })
      const frames = await sentFrames(p)
      await p.evaluateOnNewDocument((k: string, t: string) => sessionStorage.setItem(k, JSON.stringify({ token: t })), `x2ui.cred.${key}`, token)
      await p.goto(`${url}${query}`)
      await until(p, `${name} is live and may edit`, `window.factory?.stat.caught && window.factory.canEdit()`, 60000)
      return { p, frames }
    }
    const { p: three, frames: threeSent } = await signed('three', '', cluster)
    const who = await three.evaluate('window.factory.editor()')
    if (who !== 'root') throw new Error(`a page signed in as root edits as ${who}`)
    if (!threeSent.some((f) => f.includes(token))) throw new Error('no frame of three carries the token it signed in with')
    if (!(await three.evaluate(`window.factory.select('${top}')`))) throw new Error(`three may not select ${top}`)
    await until(one, 'one names root as the holder', `window.factory.holder('${top}') === 'root'`, 5000)
    await three.evaluate('window.factory.clear()')
    await until(one, 'root frees the box', `window.factory.holder('${top}') === ''`, 5000)
    await three.close()
    console.log('sign-in: a page x2ui signed in as root edits as root')

    // the token goes only to the page's own gateway, and only for the cluster it
    // is stored under: ?gw= naming that same gateway, or a token stored under
    // another cluster, leaves the page a guest
    const owngw = new URL('/.well-known/x2', url)
    owngw.protocol = owngw.protocol === 'https:' ? 'wss:' : 'ws:'
    for (const [name, query, key] of [
      ['four', `?gw=${encodeURIComponent(owngw.href)}`, cluster],
      ['five', '', `${cluster}_other`],
    ]) {
      const { p, frames } = await signed(name, query, key)
      const as = await p.evaluate('window.factory.editor()')
      if (as === 'root') throw new Error(`${name} edits as root`)
      if (frames.some((f) => f.includes(token))) throw new Error(`a frame of ${name} carries the root token`)
      await p.close()
    }
    console.log(`token: a page that ?gw= points at a gateway, or whose token names another cluster than ${cluster}, sends no token`)

    // two drops a tenth of a window at a time, and the check reads its clock late
    const age = Date.now() - ((await two.evaluate('window.factory.first()')) as number)
    if (age > WINDOW_S * 1100 + 3000) throw new Error(`two keeps rows from ${age} ms ago, past its window of ${WINDOW_S} s`)
    console.log(`window: two keeps the last ${(age / 1000).toFixed(1)} s, in a window of ${WINDOW_S} s`)

    await mkdir(shots, { recursive: true })
    // the live shot shows the gizmo on a selected box
    await one.bringToFront()
    await one.evaluate(`window.factory.select('${top}')`)
    await until(one, 'one holds the box for the shot', `window.factory.holder('${top}') === 'one'`, 5000)
    await one.screenshot({ path: path.join(shots, 'live.png') })
    await one.evaluate('window.factory.clear()')
    await two.screenshot({ path: path.join(shots, 'history.png') })
    console.log(`screenshots in ${shots}`)
    ok = true
  } finally {
    await browser.close()
  }
  process.exit(ok ? 0 : 1)
}

main().catch((e) => { console.log('check failed:', e.message); process.exit(1) })
