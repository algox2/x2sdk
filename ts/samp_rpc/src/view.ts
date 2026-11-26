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
// Source: ts/samp_rpc/src/view.ts
//
// The view: a mobile banking app whose bank is the account service.
//
// The app shows one account at a time, in four cards:
// - the balance: the account's newest reply, whichever client made the call;
// - payments: an amount and three buttons that call the service.  Add money
//   deposits the amount, Withdraw takes it out, and Balance asks the balance.
//   Under the buttons, a line says what the page's last call did;
// - the accounts the service has answered for; a click picks one;
// - the transactions of the picked account, newest first, with this page's
//   own calls marked.
// The service refuses a withdrawal that would leave the balance below 0, and
// the app shows the refusal as a declined payment.
//
// The view updates its elements in place, and draws only when the service
// changes, so a card keeps its hover and focus while replies arrive.  A
// narrow tile shows one column, as a phone does, and a wide one two.

import type { Call, Reply, Service } from './service'

// how many transactions the app lists
const NTX = 30
// the amounts the chips put in the amount field
const PRESET = [10, 50, 100, 500]

// Make the element TAG with class CLS and text TEXT.
function El(tag: string, cls = '', text = ''): HTMLElement {
  const ret = document.createElement(tag)
  ret.className = cls
  ret.textContent = text
  return ret
}

// An icon of stroked paths HTML, SIZE pixels square.
function Icon(html: string, size = 22): HTMLElement {
  const ret = El('span', 'ico')
  ret.innerHTML = `<svg viewBox="0 0 24 24" width="${size}" height="${size}" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round">${html}</svg>`  // ignore:inner_html icon paths from a constant table
  return ret
}

const ICON = {
  plus: '<path d="M12 5v14M5 12h14"/>',
  out: '<path d="M7 17L17 7M9 7h8v8"/>',
  in: '<path d="M17 7L7 17M15 17H7V9"/>',
  refresh: '<path d="M20 11a8 8 0 1 0-2.3 5.7"/><path d="M20 5v6h-6"/>',
  bank: '<path d="M3 10l9-6 9 6"/><path d="M5 10v8M9.5 10v8M14.5 10v8M19 10v8M3 20h18"/>',
  x: '<path d="M6 6l12 12M18 6L6 18"/>',
  clock: '<circle cx="12" cy="12" r="9"/><path d="M12 7v5l3 2"/>',
}

// AMOUNT as money, with a sign when SIGNED.
function Money(amount: number, signed = false): string {
  const text = `$${Math.abs(amount).toLocaleString('en-US')}`
  return signed && amount !== 0 ? `${amount > 0 ? '+' : '−'}${text}` : amount < 0 ? `−${text}` : text
}

// The time of day of AT, ms since the epoch.
function Clock(at: number): string {
  return new Date(at).toLocaleTimeString([], { hour: '2-digit', minute: '2-digit' })
}

// What REPLY did, as a statement line names it.
function Title(reply: Reply): string {
  return reply.amount === 0 ? 'Balance check' : reply.amount > 0 ? 'Added money' : reply.ok ? 'Withdrawal' : 'Declined withdrawal'
}

// What the page's last call, REPLY, did, in a sentence.
function Outcome(reply: Reply): string {
  return reply.amount === 0
    ? `The balance is ${Money(reply.balance)}.`
    : reply.amount > 0
      ? `Added ${Money(reply.amount)}.  The balance is now ${Money(reply.balance)}.`
      : reply.ok
        ? `Withdrew ${Money(-reply.amount)}.  The balance is now ${Money(reply.balance)}.`
        : `Declined: ${Money(-reply.amount)} is more than the balance of ${Money(reply.balance)}.`
}

// Restart the one-shot animation of class CLS on EL.
function Flash(el: HTMLElement, cls: string) {
  el.classList.remove('moved', 'refused')
  void el.offsetWidth
  el.classList.add(cls)
}

// The elements of one account's row in the list.
interface Row {
  el: HTMLElement
  balance: HTMLElement
  nonce: bigint
}

export class ServiceView {
  #service: Service
  #acct: HTMLInputElement
  #amount: HTMLInputElement
  #banner: HTMLElement
  #big: HTMLElement
  #balanceSub: HTMLElement
  #shownNonce = -1n // the reply the balance shows, so a new one flashes
  #shownAcct = -1
  #result: HTMLElement
  #cards: HTMLElement
  #rows = new Map<number, Row>()
  #empty: HTMLElement
  #txHead: HTMLElement
  #feed: HTMLElement
  #feedKey = ''
  #queued = false

  // The view of SERVICE, built in ROOT.
  constructor(root: HTMLElement, service: Service) {
    this.#service = service
    const top = El('header', 'top')
    top.append(El('h1', '', 'x2Bank'))
    this.#banner = El('div', 'banner')

    // the balance of the picked account
    this.#acct = this.#input('acct', '1')
    this.#acct.addEventListener('input', () => this.#queue())
    const acctRow = El('label', 'acctrow')
    acctRow.append(El('span', '', 'Account'), this.#acct)
    this.#big = El('div', 'big')
    this.#balanceSub = El('div', 'balsub')
    const balance = El('section', 'panel balancecard')
    balance.append(acctRow, this.#big, this.#balanceSub)

    // the payments
    this.#amount = this.#input('amount', '100')
    const pay = El('section', 'panel paycard')
    const form = El('form', 'call')
    form.addEventListener('submit', (e) => e.preventDefault())
    const amountRow = El('label', 'amountrow')
    amountRow.append(El('span', 'cur', '$'), this.#amount)
    const chips = El('div', 'chips')
    for (const v of PRESET) {
      const chip = El('button', 'chip', `$${v}`) as HTMLButtonElement
      chip.type = 'button'
      chip.addEventListener('click', () => {
        this.#amount.value = String(v)
      })
      chips.append(chip)
    }
    const actions = El('div', 'actions')
    actions.append(
      this.#action('deposit', 'Add money', ICON.plus, () => service.call(this.#acctValue(), this.#amountValue())),
      this.#action('withdraw', 'Withdraw', ICON.out, () => service.call(this.#acctValue(), -this.#amountValue())),
      this.#action('ask', 'Balance', ICON.refresh, () => service.call(this.#acctValue(), 0)),
    )
    this.#result = El('div', 'result')
    form.append(amountRow, chips, actions)
    const payHead = El('div', 'panelhead')
    payHead.append(El('h2', '', 'Payments'))
    pay.append(payHead, form, this.#result)

    // every account
    const accounts = El('section', 'panel accounts')
    const accHead = El('div', 'panelhead')
    accHead.append(El('h2', '', 'Accounts'))
    this.#cards = El('div', 'cards')
    this.#empty = El('p', 'empty', 'No account yet.  Add money to one.')
    this.#cards.append(this.#empty)
    accounts.append(accHead, this.#cards)

    // the transactions of the picked account
    const activity = El('section', 'panel activity')
    const actHead = El('div', 'panelhead')
    this.#txHead = El('h2', '', 'Transactions')
    actHead.append(this.#txHead)
    this.#feed = El('ol', 'feed')
    activity.append(actHead, this.#feed)

    const left = El('div', 'col')
    left.append(balance, pay)
    const right = El('div', 'col')
    right.append(accounts, activity)
    const cols = El('div', 'cols')
    cols.append(left, right)
    root.append(top, this.#banner, cols)
    service.onChange(() => this.#queue())
    // a call that waits too long shows the banner, with no change of the service
    setInterval(() => this.#drawBanner(), 1000)
    this.#queue()
  }

  #input(name: string, value: string): HTMLInputElement {
    const ret = document.createElement('input')
    ret.name = name
    ret.type = 'number'
    ret.min = '0'
    ret.step = '1'
    ret.inputMode = 'numeric'
    ret.value = value
    return ret
  }

  // A round action button named NAME, captioned TEXT, with the icon ICON, that calls FN.
  #action(name: string, text: string, icon: string, fn: () => void): HTMLElement {
    const ret = El('button', `action ${name}`) as HTMLButtonElement
    ret.type = 'button'
    ret.name = name
    const disc = El('span', 'disc')
    disc.append(Icon(icon))
    ret.append(disc, El('span', 'cap', text))
    ret.addEventListener('click', () => {
      fn()
      this.#queue()
    })
    return ret
  }

  // The account the form names, a whole number from 0 up to the largest u32,
  // which is what the call carries.
  #acctValue(): number {
    return Math.min(0xffffffff, Math.max(0, Math.floor(Number(this.#acct.value) || 0)))
  }

  // The amount the form names, a whole number from 0 up to the largest number
  // that a double holds exactly, which fits the call's i64.
  #amountValue(): number {
    return Math.min(Number.MAX_SAFE_INTEGER, Math.max(0, Math.floor(Number(this.#amount.value) || 0)))
  }

  #queue() {
    if (!this.#queued) {
      this.#queued = true
      requestAnimationFrame(() => {
        this.#queued = false
        this.#draw()
      })
    }
  }

  #draw() {
    this.#drawBanner()
    this.#drawBalance()
    this.#drawResult()
    this.#drawCards()
    this.#drawFeed()
  }

  // The banner: what the app waits for, or that the bank does not answer.
  #drawBanner() {
    const s = this.#service
    const text =
      s.status === 'waiting'
        ? "Connecting to the bank.  Run the Demo script's first step."
        : s.status === 'failed'
          ? `The app stopped: ${s.why}`
          : s.status === 'offline'
            ? 'You are offline.  The app reconnects by itself.'
            : s.stalledQ()
              ? 'The bank has not answered for five seconds.  Run the Demo script up to its service step.'
              : ''
    this.#banner.textContent = text
    this.#banner.hidden = text === ''
  }

  // The picked account's balance.  It flashes when a new reply moves it.
  #drawBalance() {
    const acct = this.#acctValue()
    const r = this.#service.balance.get(acct)
    this.#big.replaceChildren(El('span', 'sym', '$'), El('span', r ? '' : 'unknown', r ? r.balance.toLocaleString('en-US') : '0'))
    this.#balanceSub.textContent = r ? `Available balance · updated ${Clock(r.at)}` : 'New account.  Add money to open it.'
    if (r && acct === this.#shownAcct && r.nonce !== this.#shownNonce) {
      Flash(this.#big, r.ok ? 'moved' : 'refused')
    }
    this.#shownAcct = acct
    this.#shownNonce = r?.nonce ?? -1n
  }

  // What the page's last call on the picked account did, or that it waits.
  #drawResult() {
    const s = this.#service
    const acct = this.#acctValue()
    const waiting = [...s.waiting.values()].find((c: Call) => c.acct === acct)
    const mine = s.replies.find((r) => r.mine && r.acct === acct)
    this.#result.className = waiting ? 'result wait' : mine ? (mine.ok ? 'result ok' : 'result no') : 'result'
    this.#result.textContent = waiting ? 'Sending…' : mine ? Outcome(mine) : ''
  }

  // A row per account with its newest balance, updated in place.  A click
  // picks the account; a balance that moves flashes.
  #drawCards() {
    const s = this.#service
    const picked = this.#acctValue()
    for (const r of [...s.balance.values()].sort((a, b) => a.acct - b.acct)) {
      let row = this.#rows.get(r.acct)
      if (!row) {
        const el = El('button', 'card')
        el.dataset.acct = String(r.acct)
        const text = El('span', 'text')
        text.append(El('b', '', `Account ${r.acct}`), El('span', '', 'Personal'))
        const money = El('span', 'money')
        const balance = El('span', 'balance')
        money.append(El('span', 'cur', '$'), balance)
        el.append(El('span', 'tile', String(r.acct).slice(-2)), text, money)
        el.addEventListener('click', () => {
          this.#acct.value = String(r.acct)
          this.#queue()
        })
        row = { el, balance, nonce: r.nonce }
        this.#rows.set(r.acct, row)
        this.#insertRow(r.acct, el)
      } else if (row.nonce !== r.nonce) {
        Flash(row.el, r.ok ? 'moved' : 'refused')
        row.nonce = r.nonce
      }
      row.balance.textContent = String(r.balance)
      row.el.classList.toggle('picked', r.acct === picked)
    }
    this.#empty.hidden = this.#rows.size > 0
  }

  // Put EL, the row of ACCT, in the list in the order of the accounts.
  #insertRow(acct: number, el: HTMLElement) {
    const next = [...this.#rows.entries()].filter(([a]) => a > acct).sort((x, y) => x[0] - y[0])[0]
    this.#cards.insertBefore(el, next ? next[1].el : null)
  }

  // The transactions of the picked account, newest first, under this page's
  // calls on it that wait for their reply.  The list draws again only when
  // what it holds changes.
  #drawFeed() {
    const s = this.#service
    const acct = this.#acctValue()
    const waiting = [...s.waiting.values()].filter((c) => c.acct === acct)
    const replies = s.replies.filter((r) => r.acct === acct).slice(0, NTX)
    const key = `${acct} ${s.nreply} ${waiting.map((c) => c.nonce).join(',')}`
    if (key !== this.#feedKey) {
      this.#feedKey = key
      this.#txHead.textContent = `Account ${acct} transactions`
      const pending = waiting.map((c) => {
        const li = El('li', 'tx waiting')
        const icon = El('span', 'avatar spin')
        icon.append(Icon(ICON.clock, 18))
        const text = El('div', 'text')
        text.append(El('b', '', c.amount === 0 ? 'Balance check' : c.amount > 0 ? 'Adding money' : 'Withdrawing'), El('span', '', 'Pending'))
        li.append(icon, text, El('span', 'amt', Money(c.amount, true)))
        return li
      })
      const rows = replies.map((r) => {
        const li = El('li', ['tx', r.ok ? 'ok' : 'no', r.mine ? 'mine' : ''].join(' '))
        const icon = El('span', `avatar ${r.amount > 0 ? 'in' : r.amount < 0 ? (r.ok ? 'out' : 'no') : 'ask'}`)
        icon.append(Icon(r.amount > 0 ? ICON.in : r.amount < 0 ? (r.ok ? ICON.out : ICON.x) : ICON.bank, 18))
        const text = El('div', 'text')
        text.append(El('b', '', Title(r)), El('span', '', Clock(r.at)))
        const amt = El('div', 'amtcol')
        amt.append(
          El('span', 'amt', r.amount === 0 ? Money(r.balance) : Money(r.amount, true)),
          El('span', 'after', r.ok ? `balance ${Money(r.balance)}` : 'insufficient funds'),
        )
        li.append(icon, text, amt)
        return li
      })
      const all = [...pending, ...rows]
      this.#feed.replaceChildren(...(all.length > 0 ? all : [El('li', 'empty', 'No transactions yet.')]))
    }
  }
}
