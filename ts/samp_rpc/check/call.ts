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
// Target: tssamp_rpc (custom) -- The samp_rpc page: a client that calls the account service, and every account it answers for
// Source: ts/samp_rpc/check/call.ts
//

// Call the account service from the page and from samp_rpc's own client, and
// check what the page shows:
// 1. Make the streams and let x2ui's principal ui write the requests, and start
//    samp_rpc -serve as userproc rpc unless it runs already, as the Demo script
//    does.
// 2. Open the page in a headless Chrome, and wait until it reads the replies.
// 3. Deposit 100 into a fresh account from the page's form.  Check that the
//    reply is the page's own, ok, with balance 100, and that the account's
//    card shows 100.
// 4. Withdraw 130 from the form.  Check that the service refuses it, and that
//    the card still shows 100.
// 5. Deposit 5 into the same account with the command-line client.  Check that
//    the page shows its reply under that client's name, and the card 105.
// 6. Check that no call of the page waits for a reply.
//
//   pnpm check [--url http://127.0.0.1:5191/] [--initdir dir] [--chrome path] [--shot file.png]
//
// The dev server must be up, relaying to a running cluster (pnpm dev).
// --initdir names that cluster's instance directory, X2INITDIR by default, in
// which the check starts the service and the command-line client as root.
import { parseArgs } from 'node:util'
import { execSync } from 'node:child_process'
import path from 'node:path'
import { chromium, type Page } from 'playwright-core'

// the top of the tree, where bin/x2cli and bin/samp_rpc are
const ROOT = path.resolve(import.meta.dirname, '../../..')

const { values } = parseArgs({
  options: {
    url: { type: 'string', default: 'http://127.0.0.1:5191/' },
    initdir: { type: 'string', default: process.env.X2INITDIR ?? '' },
    chrome: { type: 'string' },
    shot: { type: 'string' },
  },
})

// One reply as the page holds it.
interface ShownReply {
  acct: number
  amount: number
  ok: boolean
  balance: number
  client: string
  mine: boolean
}

// What the page shows: its status, its name, its replies newest first, the
// balance each card draws, and how many of its calls wait.
interface Shown {
  status: string
  name: string
  replies: ShownReply[]
  card: Record<string, string>
  nwaiting: number
}

// Read what PAGE shows, off window.service and the DOM.
async function Read(page: Page): Promise<Shown> {
  return page.evaluate(() => {
    const s = (window as unknown as { service?: any }).service
    return s
      ? {
          status: s.status + (s.why ? `: ${s.why}` : ''),
          name: s.name,
          replies: s.replies.map((r) => ({ acct: r.acct, amount: r.amount, ok: r.ok, balance: r.balance, client: r.client, mine: r.mine })),
          card: Object.fromEntries(
            Array.from(document.querySelectorAll('.card')).map((e) => [
              (e as HTMLElement).dataset.acct,
              e.querySelector('.balance')?.textContent ?? '',
            ]),
          ),
          nwaiting: s.waiting.size,
        }
      : { status: 'loading', name: '', replies: [], card: {}, nwaiting: 0 }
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
  console.log(`samp_rpc.check  ok:Y  ${what}`)
}

// Run CMD from the top of the tree in the instance, and return what it printed.
function Run(cmd: string, input = ''): string {
  const env = { ...process.env, X2INITDIR: values.initdir }
  return execSync(cmd, { cwd: ROOT, env, input, encoding: 'utf-8' })
}

// Feed SCRIPT to x2cli as root in the instance, and return what it printed.
function X2cli(script: string): string {
  return Run('bin/x2cli -r -gw:first', script)
}

// Fill the form of PAGE with ACCT and AMOUNT, and press the button NAME.
async function Call(page: Page, acct: number, amount: number, name: string) {
  await page.fill('input[name=acct]', String(acct))
  await page.fill('input[name=amount]', String(amount))
  await page.click(`button[name=${name}]`)
}

X2cli('path /public/rpc -create -t:dir -p\npath /public/rpc/req /public/rpc/reply /public/rpc/state -create -p\nacl /public/rpc/req -addperm:ui:+w\n')
if (!X2cli('userproc rpc -ssim\n').includes('state:run')) {
  X2cli("userproc rpc -t:native-api -create -cmd:'samp_rpc -serve -ckpt_every:2'\n")
  const end = Date.now() + 20000
  while (!X2cli('userproc rpc -ssim\n').includes('state:run') && Date.now() < end) {
    execSync('sleep 0.2')
  }
}

const browser = await chromium.launch(values.chrome ? { executablePath: values.chrome } : { channel: 'chrome' })
try {
  const page = await browser.newPage({ viewport: { width: 900, height: 700 } })
  page.on('pageerror', (e) => console.log(`page error: ${e.message}`))
  await page.goto(values.url)
  await Until(page, 'the page reads the replies', (s) => s.status === 'live')
  const acct = 10000 + Math.floor(Math.random() * 80000)
  const on = (s: Shown) => s.replies.filter((r) => r.acct === acct)

  await Call(page, acct, 100, 'deposit')
  const d = await Until(page, 'the deposit is answered', (s) => on(s).length >= 1)
  const dep = on(d)[0]
  Check(dep.mine && dep.ok && dep.amount === 100 && dep.balance === 100, `the deposit is the page's own, ok, balance ${dep.balance}`)
  Check(d.card[String(acct)] === '100', `the card of account ${acct} shows ${d.card[String(acct)]}`)

  await Call(page, acct, 130, 'withdraw')
  const w = await Until(page, 'the withdrawal is answered', (s) => on(s).length >= 2)
  const wd = on(w)[0]
  Check(wd.mine && !wd.ok && wd.amount === -130 && wd.balance === 100, 'the service refuses the withdrawal of 130, and the balance stays 100')
  Check(w.card[String(acct)] === '100', 'the card still shows 100')

  Run(`bin/samp_rpc -r -acct:${acct} -amount:5`)
  const c = await Until(page, "the command-line client's call reaches the page", (s) => on(s).length >= 3)
  const cli = on(c)[0]
  Check(!cli.mine && cli.client === 'cli' && cli.balance === 105, `the page shows the reply to client ${cli.client}, balance ${cli.balance}`)
  await Until(page, 'the card shows 105', (s) => s.card[String(acct)] === '105')
  Check(c.nwaiting === 0, 'no call of the page waits for a reply')
  if (values.shot) {
    await page.screenshot({ path: values.shot })
  }
} finally {
  await browser.close()
}
