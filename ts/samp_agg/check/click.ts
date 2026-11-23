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
// Target: tssamp_agg (custom) -- The samp_agg page: click buttons, and the counts samp_agg makes of each window
// Source: ts/samp_agg/check/click.ts
//

// Click pages in the open page, and check that samp_agg counts what the page
// tallied:
// 1. Make the streams and let x2ui's principal ui write the clicks, and start
//    samp_agg as userproc clicks unless it runs already, as the Demo script does.
// 2. Open the page in a headless Chrome, and wait until it reads both streams.
// 3. Wait for the first ten seconds of a window, then click /home three times
//    and /docs once.  Check that the open window's counts rose by three and one.
// 4. Wait until the window has ended, and click /help, which closes it.  Check
//    that samp_agg counts /home and /docs in that window as the page tallied.
// 5. Send a late click on /pricing, stamped in the window that closed.  Check
//    that samp_agg writes it as a late click, and the page lists it.
//
//   pnpm check [--url http://127.0.0.1:5190/] [--initdir dir] [--chrome path] [--shot file.png]
//
// The dev server must be up, relaying to a running cluster (pnpm dev).
// --initdir names that cluster's instance directory, X2INITDIR by default, in
// which the check starts samp_agg as root.
import { parseArgs } from 'node:util'
import { execSync } from 'node:child_process'
import path from 'node:path'
import { chromium, type Page } from 'playwright-core'

// the top of the tree, where bin/x2cli is
const ROOT = path.resolve(import.meta.dirname, '../../..')

const { values } = parseArgs({
  options: {
    url: { type: 'string', default: 'http://127.0.0.1:5190/' },
    initdir: { type: 'string', default: process.env.X2INITDIR ?? '' },
    chrome: { type: 'string' },
    shot: { type: 'string' },
  },
})

// What the page shows: its status, its window size, the open window's start
// and counts, the counts samp_agg wrote by window start and page, and the late
// clicks.
interface Shown {
  status: string
  size_ms: number
  start: number
  open: Record<string, number>
  counted: Record<string, number>
  nlate: number
  drawn_late: number
}

// Read what PAGE shows, off window.counter and the DOM.
async function Read(page: Page): Promise<Shown> {
  return page.evaluate(() => {
    const c = (window as unknown as { counter?: any }).counter
    return c
      ? {
          status: c.status + (c.why ? `: ${c.why}` : ''),
          size_ms: c.size_ms,
          start: c.openStart(),
          open: Object.fromEntries(c.openCount()),
          counted: Object.fromEntries([...c.windows.values()].map((w) => [`${w.start} ${w.page}`, w.count])),
          nlate: c.nlate,
          drawn_late: document.querySelectorAll('.lateclick').length,
        }
      : { status: 'loading', size_ms: 0, start: 0, open: {}, counted: {}, nlate: 0, drawn_late: 0 }
  })
}

// Wait until PRED holds of what PAGE shows, for at most MS milliseconds.
async function Until(page: Page, what: string, pred: (s: Shown) => boolean, ms = 15000): Promise<Shown> {
  const end = Date.now() + ms
  let s = await Read(page)
  while (!pred(s) && Date.now() < end) {
    await page.waitForTimeout(100)
    s = await Read(page)
  }
  if (!pred(s)) {
    throw new Error(`${what}: the page shows ${JSON.stringify(s, null, 1)}`)
  }
  return s
}

// Throw WHAT when OK is false.
function Check(ok: boolean, what: string) {
  if (!ok) {
    throw new Error(what)
  }
  console.log(`samp_agg.check  ok:Y  ${what}`)
}

// Feed SCRIPT to x2cli as root on the cluster, and return what it printed.
function X2cli(script: string): string {
  const env = { ...process.env, X2INITDIR: values.initdir }
  return execSync('bin/x2cli -r -gw:first', { cwd: ROOT, env, input: script, encoding: 'utf-8' })
}

// Click PAGE_NAME's button, or its late button when LATE, on PAGE.
async function Click(page: Page, page_name: string, late = false) {
  await page.click(`button.${late ? 'clicklate' : 'click'}[data-page="${page_name}"]`)
}

X2cli('path /public/clicks /public/clickstat /public/clickstate -create -p\nacl /public/clicks -addperm:ui:+w\n')
if (!X2cli('userproc clicks -ssim\n').includes('state:run')) {
  X2cli(
    "userproc clicks -t:native-api -create -cmd:'samp_agg -in:/public/clicks -out:/public/clickstat -cut:/cut/clicks -snap:/public/clickstate -ckpt_every:2'\n",
  )
  const end = Date.now() + 20000
  while (!X2cli('userproc clicks -ssim\n').includes('state:run') && Date.now() < end) {
    execSync('sleep 0.2')
  }
}

const browser = await chromium.launch(values.chrome ? { executablePath: values.chrome } : { channel: 'chrome' })
try {
  const page = await browser.newPage({ viewport: { width: 900, height: 700 } })
  page.on('pageerror', (e) => console.log(`page error: ${e.message}`))
  await page.goto(values.url)
  const s0 = await Until(page, 'the page reads both streams', (s) => s.status === 'live')

  // a window boundary between the clicks would split them over two windows
  while (Date.now() % s0.size_ms > s0.size_ms - 5000) {
    await page.waitForTimeout(100)
  }
  const start = Date.now() - (Date.now() % s0.size_ms)
  const before = await Read(page)
  const base = (p: string) => (before.start === start ? before.open[p] : 0)
  const want = { '/home': base('/home') + 3, '/docs': base('/docs') + 1 }
  for (const p of ['/home', '/home', '/home', '/docs']) {
    await Click(page, p)
  }
  await Until(page, 'the open window counts the clicks', (s) => s.start === start && s.open['/home'] === want['/home'] && s.open['/docs'] === want['/docs'])
  Check(true, `the open window counts /home ${want['/home']} and /docs ${want['/docs']}`)

  while (Date.now() < start + s0.size_ms + 300) {
    await page.waitForTimeout(100)
  }
  await Click(page, '/help')
  const s = await Until(page, 'samp_agg counts the window', (s) => `${start} /home` in s.counted && `${start} /docs` in s.counted)
  Check(
    s.counted[`${start} /home`] === want['/home'] && s.counted[`${start} /docs`] === want['/docs'],
    `samp_agg counts the window as the page tallied: /home ${s.counted[`${start} /home`]}, /docs ${s.counted[`${start} /docs`]}`,
  )

  await Click(page, '/pricing', true)
  const l = await Until(page, 'samp_agg writes the late click', (t) => t.nlate > s.nlate && t.drawn_late > 0)
  Check(l.nlate === s.nlate + 1, 'samp_agg writes the late click, and the page lists it')
  if (values.shot) {
    await page.screenshot({ path: values.shot })
  }
} finally {
  await browser.close()
}
