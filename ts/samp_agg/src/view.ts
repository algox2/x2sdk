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
// Source: ts/samp_agg/src/view.ts
//
// The view: a product-analytics dashboard of a small web site's traffic.
//
// A click is a pageview, and samp_agg is the analytics backend that counts the
// pageviews of each page in windows of event time.  The dashboard has two tabs.
// The first holds the cards:
// - a demo of the site, whose links send pageviews, and whose second row sends
//   a late pageview, stamped inside the window before the open one;
// - a trend of the pageviews per page over the last windows, whose last point
//   is the open window that the page tallies itself;
// - the pageviews of the open window, and how far the wall clock has gone
//   through it;
// - the pageviews per page of the newest window that samp_agg counted;
// - the late pageviews that samp_agg wrote;
// - a table of the windows that samp_agg counted.
// The second tab lists the newest pageviews as they arrive.
//
// The view draws again after each change of the counter, at most once a frame,
// and every quarter second for the window's progress.

import { PAGES, type Counter } from './clicks'
import { DrawBars, DrawTrend, type Series } from './chart'

// how many windows the trend shows, the open one included
const NTREND = 20
// how many counted windows the table shows
const NSHOWN = 8
// how many pageviews the event list shows
const NEVENT = 60
// one color per page, in the order of PAGES
const COLOR = ['#1d4aff', '#cd0f74', '#43827e', '#621da6']
// what each page of the demo site says
const PAGE_TEXT: Record<string, [string, string]> = {
  '/home': ['Ship faster with Acme', 'The demo site whose traffic this dashboard counts.'],
  '/docs': ['Documentation', 'Guides, reference and examples for every Acme API.'],
  '/pricing': ['Simple pricing', 'Start free.  Pay as your traffic grows.'],
  '/help': ['How can we help?', 'Search the help center, or talk to support.'],
}

// The time of day of TIME_MS, ms since the epoch, as the clock on the wall reads it.
function Clock(time_ms: number): string {
  return new Date(time_ms).toLocaleTimeString([], { hour: '2-digit', minute: '2-digit', second: '2-digit', hour12: false })
}

// Make the element TAG with class CLS and text TEXT.
function El(tag: string, cls = '', text = ''): HTMLElement {
  const ret = document.createElement(tag)
  ret.className = cls
  ret.textContent = text
  return ret
}

// Make the element TAG with class CLS holding the markup HTML, for an icon.
function Icon(html: string): HTMLElement {
  const ret = El('span', 'ico')
  ret.innerHTML = `<svg viewBox="0 0 24 24" width="20" height="20" fill="none" stroke="currentColor" stroke-width="1.8" stroke-linecap="round" stroke-linejoin="round">${html}</svg>`  // ignore:inner_html icon paths from a constant table
  return ret
}

const ICON = {
  home: '<path d="M3 11l9-7 9 7"/><path d="M5 10v10h14V10"/>',
  dash: '<path d="M4 18a8 8 0 1 1 16 0"/><path d="M12 18l4-6"/>',
  web: '<circle cx="12" cy="12" r="9"/><path d="M3 12h18M12 3c3 3 3 15 0 18M12 3c-3 3-3 15 0 18"/>',
  events: '<path d="M4 6h16M4 12h16M4 18h10"/>',
  people: '<circle cx="9" cy="8" r="3.5"/><path d="M2.5 20c.8-3.5 3.4-5.5 6.5-5.5s5.7 2 6.5 5.5"/><circle cx="17" cy="9" r="2.5"/><path d="M17 14.5c2.3 0 4 1.6 4.5 4"/>',
  pipe: '<path d="M4 7h7a3 3 0 0 1 3 3v4a3 3 0 0 0 3 3h3"/><circle cx="4" cy="7" r="1.5"/><circle cx="20" cy="17" r="1.5"/>',
  sql: '<rect x="3" y="4" width="18" height="16" rx="2"/><path d="M3 9h18M9 9v11"/>',
  gear: '<circle cx="12" cy="12" r="3"/><path d="M12 2v3M12 19v3M2 12h3M19 12h3M4.9 4.9l2.1 2.1M17 17l2.1 2.1M4.9 19.1L7 17M17 7l2.1-2.1"/>',
  info: '<circle cx="12" cy="12" r="9"/><path d="M12 11v6M12 7.5v.5"/>',
}

export class CounterView {
  #counter: Counter
  #live: HTMLElement
  #banner: HTMLElement
  #tabs = new Map<string, HTMLElement>()
  #panes = new Map<string, HTMLElement>()
  #url: HTMLElement
  #hero: HTMLElement
  #badge = new Map<string, HTMLElement>()
  #trend: HTMLElement
  #tip: HTMLElement
  #legend: HTMLElement
  #total: HTMLElement
  #progress: HTMLElement
  #closes: HTMLElement
  #split: HTMLElement
  #bars: HTMLElement
  #barsSub: HTMLElement
  #late: HTMLElement
  #table: HTMLElement
  #events: HTMLElement
  #status: HTMLElement
  #hidden = new Set<string>() // the pages whose line the legend hides
  #shown = '/home' // the page the demo site shows
  #seen = new Set<string>() // the counted cells drawn before, so a new one flashes
  #queued = false
  #trendKey = '' // what the trend last drew, so a redraw with the same data keeps the pointer's tooltip

  // The view of COUNTER, built in ROOT.
  constructor(root: HTMLElement, counter: Counter) {
    this.#counter = counter
    const side = this.#sidebar()
    const main = El('div', 'main')
    const top = El('header', 'top')
    const crumbs = El('div', 'crumbs')
    const proj = El('span', 'proj', 'A')
    crumbs.append(proj, El('span', '', 'Acme site'), El('span', 'sep', '/'), El('span', '', 'Dashboards'), El('span', 'sep', '/'))
    const title = El('h1', '', 'Website traffic')
    const left = El('div', '')
    left.append(crumbs, title)
    this.#live = El('span', 'live', 'connecting')
    top.append(left, this.#live)
    this.#banner = El('div', 'banner')
    const tabs = El('nav', 'tabs')
    for (const [key, text] of [
      ['dashboard', 'Dashboard'],
      ['events', 'Live events'],
    ]) {
      const tab = El('button', 'tab', text)
      tab.addEventListener('click', () => this.#tab(key))
      this.#tabs.set(key, tab)
      tabs.append(tab)
    }
    const filters = El('div', 'filters')
    this.#legend = El('div', 'legend')
    filters.append(this.#legend)

    // the dashboard's cards
    const grid = El('div', 'grid')
    this.#url = El('span', 'url')
    this.#hero = El('div', 'hero')
    const site = this.#card('site', 'Try it · live site', 'Acme', 'Each link sends a pageview to /public/clicks.')
    const browser = El('div', 'browser')
    const chrome = El('div', 'chrome')
    chrome.append(El('i'), El('i'), El('i'), this.#url)
    const nav = El('div', 'sitenav')
    nav.append(El('b', 'logo', 'acme'))
    for (const page of PAGES) {
      const button = El('button', 'click') as HTMLButtonElement
      button.dataset.page = page
      const badge = El('span', 'badge', '0')
      this.#badge.set(page, badge)
      button.append(El('span', '', page.slice(1)), badge)
      button.addEventListener('click', () => {
        this.#shown = page
        this.#counter.click(page)
        this.#queue()
      })
      nav.append(button)
    }
    browser.append(chrome, nav, this.#hero)
    const lateRow = El('div', 'laterow')
    lateRow.append(El('span', 'latehint', 'Send a late pageview, from a client that was offline:'))
    for (const page of PAGES) {
      const late = El('button', 'clicklate', page) as HTMLButtonElement
      late.dataset.page = page
      late.title = `A pageview of ${page} stamped inside the window before the open one`
      late.addEventListener('click', () => this.#counter.clickLate(page))
      lateRow.append(late)
    }
    site.body.append(browser, lateRow)

    const trend = this.#card('trend', 'Trends · last windows', 'Pageviews', 'Per page, in 15 s windows of event time.  The dashed segment is the open window.')
    this.#trend = El('div', 'trendbox')
    this.#tip = El('div', 'tip')
    const trendWrap = El('div', 'trendwrap')
    trendWrap.append(this.#trend, this.#tip)
    trend.body.append(trendWrap)

    const now = this.#card('now', 'Live · open window', 'Pageviews this window', 'Tallied by the page; samp_agg counts it when it closes.')
    this.#total = El('div', 'bignum', '0')
    this.#progress = El('div', 'fill')
    const bar = El('div', 'progress')
    bar.append(this.#progress)
    this.#closes = El('div', 'closes')
    this.#split = El('div', 'split')
    now.body.append(this.#total, bar, this.#closes, this.#split)

    const bars = this.#card('bars', 'Counted · newest window', 'Pageviews by page', '')
    this.#barsSub = bars.sub
    this.#bars = El('div', 'bars')
    bars.body.append(this.#bars)

    const late = this.#card('late', 'Late · after their window closed', 'Late pageviews', 'samp_agg writes each one it reads after its window was counted.')
    this.#late = El('ol', 'latelist')
    late.body.append(this.#late)

    const table = this.#card('table', 'Counted · by window', 'Windows', 'The counts samp_agg wrote to /public/clickstat, newest first.')
    this.#table = El('table', 'windows')
    const scroll = El('div', 'tablescroll')
    scroll.append(this.#table)
    table.body.append(scroll)
    grid.append(site.card, trend.card, now.card, bars.card, late.card, table.card)

    this.#events = El('table', 'events')
    const eventsPane = El('div', 'card eventscard')
    const eventsScroll = El('div', 'tablescroll')
    eventsScroll.append(this.#events)
    eventsPane.append(eventsScroll)

    const dashPane = El('div', 'pane')
    dashPane.append(filters, grid)
    const evPane = El('div', 'pane')
    evPane.append(eventsPane)
    this.#panes.set('dashboard', dashPane)
    this.#panes.set('events', evPane)
    this.#status = El('footer', 'status')
    const content = El('div', 'content')
    content.append(this.#banner, tabs, dashPane, evPane, this.#status)
    main.append(top, content)
    root.append(side, main)
    this.#tab('dashboard')
    counter.onChange(() => this.#queue())
    setInterval(() => this.#queue(), 250)
    new ResizeObserver(() => this.#queue()).observe(grid)
    this.#queue()
  }

  // The sidebar of the analytics tool.  Dashboards is the page shown, and the
  // other pages are muted, since the demo has only this one.
  #sidebar(): HTMLElement {
    const ret = El('aside', 'side')
    ret.append(El('div', 'brand', 'x2Clicks'))
    const items: Array<[string, string, boolean]> = [
      ['home', 'Home', false],
      ['dash', 'Dashboards', true],
      ['web', 'Web analytics', false],
      ['events', 'Events', false],
      ['people', 'People', false],
      ['sql', 'SQL editor', false],
      ['pipe', 'Data pipelines', false],
    ]
    for (const [icon, text, on] of items) {
      const item = El('div', on ? 'item on' : 'item muted')
      item.append(Icon(ICON[icon]), El('span', 'label', text))
      ret.append(item)
    }
    ret.append(El('div', 'grow'))
    const settings = El('div', 'item muted')
    settings.append(Icon(ICON.gear), El('span', 'label', 'Settings'))
    ret.append(settings)
    return ret
  }

  // A card named KEY: its OVERLINE, its TITLE and its description SUB.
  #card(key: string, overline: string, title: string, sub: string): { card: HTMLElement; body: HTMLElement; sub: HTMLElement } {
    const card = El('section', `card ${key}`)
    const head = El('div', 'cardhead')
    const subEl = El('p', 'sub', sub)
    head.append(El('div', 'overline', overline), El('h2', '', title), subEl)
    const body = El('div', 'cardbody')
    card.append(head, body)
    return { card, body, sub: subEl }
  }

  // Show the tab KEY.
  #tab(key: string) {
    for (const [k, tab] of this.#tabs) {
      tab.classList.toggle('on', k === key)
      this.#panes.get(k).hidden = k !== key
    }
    this.#queue()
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
    const c = this.#counter
    const open = c.openCount()
    this.#live.textContent = c.status === 'live' ? 'Live' : c.status
    this.#live.dataset.status = c.status
    this.#drawBanner()
    for (const [page, badge] of this.#badge) {
      badge.textContent = String(open.get(page) ?? 0)
    }
    this.#url.textContent = `acme.example${this.#shown}`
    const [h, p] = PAGE_TEXT[this.#shown]
    const heading = El('h3', '', h)
    this.#hero.replaceChildren(heading, El('p', '', p), El('div', 'skel'), El('div', 'skel short'))
    if (!this.#panes.get('dashboard').hidden) {
      this.#drawLegend()
      this.#drawTrend(open)
      this.#drawOpen(open)
      this.#drawBars()
      this.#drawTable()
    }
    this.#drawLate()
    if (!this.#panes.get('events').hidden) {
      this.#drawEvents()
    }
    this.#status.textContent = [`${c.nclick} pageviews read`, `${c.windows.size} counts`, `${c.nlate} late`, `${c.size_ms / 1000} s windows`].join(' · ')
  }

  // The banner over the tabs: what the dashboard counts, or what the page waits for.
  #drawBanner() {
    const c = this.#counter
    let text = 'Every count on this dashboard comes from samp_agg.  It reads the pageviews on /public/clicks, and writes the pageviews of each page per window to /public/clickstat.'
    let kind = 'info'
    if (c.status === 'waiting') {
      text = `Waiting for the streams: ${c.why}.  Run the Demo script's first step.`
      kind = 'warn'
    } else if (c.status === 'failed') {
      text = `The page stopped: ${c.why}`
      kind = 'warn'
    } else if (c.stalledQ()) {
      text = 'A pageview closed a window, and samp_agg has written no count for it.  Run the Demo script up to its counter step.'
      kind = 'warn'
    }
    this.#banner.className = `banner ${kind}`
    this.#banner.replaceChildren(Icon(ICON.info), El('span', '', text))
  }

  // The legend, whose items hide and show their page's line.  The page builds
  // the buttons once and updates their class in place, so a redraw keeps a
  // button's press, hover and focus.
  #drawLegend() {
    if (this.#legend.childElementCount === 0) {
      this.#legend.append(
        ...PAGES.map((page, i) => {
          const item = El('button', 'key')
          item.dataset.page = page
          const dot = El('i')
          dot.style.background = COLOR[i]
          item.append(dot, El('span', '', page))
          item.addEventListener('click', () => {
            if (this.#hidden.has(page)) {
              this.#hidden.delete(page)
            } else {
              this.#hidden.add(page)
            }
            this.#queue()
          })
          return item
        }),
      )
    }
    for (const item of Array.from(this.#legend.children)) {
      const page = (item as HTMLElement).dataset.page ?? ''
      item.classList.toggle('off', this.#hidden.has(page))
    }
  }

  // The trend of the last NTREND windows, from the counts samp_agg wrote, and
  // the OPEN window's tally as its last point.
  #drawTrend(open: Map<string, number>) {
    const c = this.#counter
    const last = c.openStart()
    const starts: number[] = []
    for (let i = NTREND - 1; i >= 0 && last > 0; i--) {
      starts.push(last - i * c.size_ms)
    }
    const series: Series[] = PAGES.map((page, i) => ({
      name: page,
      color: COLOR[i],
      values: starts.map((s) => (s === last ? (open.get(page) ?? 0) : (c.windows.get(`${s} ${page}`)?.count ?? 0))),
    })).filter((s) => !this.#hidden.has(s.name))
    const key = JSON.stringify([starts[0], this.#trend.clientWidth, series.map((s) => s.values)])
    if (key === this.#trendKey) {
      // nothing moved
    } else if (starts.length === 0) {
      this.#trend.replaceChildren(El('p', 'empty', 'No pageviews yet.  Click a link of the demo site.'))
    } else {
      DrawTrend(this.#trend, this.#tip, starts.map(Clock), series, 330)
    }
    this.#trendKey = key
  }

  // The open window: its OPEN tally, and a bar of how far the wall clock has
  // gone through it.  The window closes at the first pageview stamped after
  // its end, which may come long after the end.
  #drawOpen(open: Map<string, number>) {
    const c = this.#counter
    const start = c.openStart()
    const end = start + c.size_ms
    const total = [...open.values()].reduce((a, b) => a + b, 0)
    this.#total.textContent = String(total)
    const now = Date.now()
    const done = start > 0 ? Math.min(1, Math.max(0, (now - start) / c.size_ms)) : 0
    this.#progress.style.width = `${(done * 100).toFixed(1)}%`
    this.#progress.classList.toggle('over', done >= 1)
    this.#closes.textContent =
      start === 0
        ? 'No window is open.  The first pageview opens one.'
        : now < end
          ? `${Clock(start)} – ${Clock(end)} · ends in ${Math.ceil((end - now) / 1000)} s`
          : `${Clock(start)} – ${Clock(end)} · ended; the next pageview closes it`
    this.#split.replaceChildren(
      ...PAGES.map((page, i) => {
        const cell = El('div', 'splitcell')
        const dot = El('i')
        dot.style.background = COLOR[i]
        cell.append(dot, El('span', '', page), El('b', '', String(open.get(page) ?? 0)))
        return cell
      }),
    )
  }

  // The pageviews per page of the newest window samp_agg counted.
  #drawBars() {
    const w = this.#counter.closed()[0]
    this.#barsSub.textContent = w ? `Window ${Clock(w.start)} – ${Clock(w.end)}, as samp_agg counted it.` : 'No window has closed yet.'
    DrawBars(
      this.#bars,
      PAGES.map((page, i) => ({ name: page, color: COLOR[i], value: w?.count.get(page)?.count ?? 0 })),
    )
  }

  // The windows samp_agg counted, newest first.  A count that a late pageview
  // raised is marked, and a count the table shows for the first time flashes.
  #drawTable() {
    const shown = this.#counter.closed().slice(0, NSHOWN)
    const head = El('tr')
    head.append(El('th', '', 'Window'))
    for (const page of PAGES) {
      head.append(El('th', 'num', page))
    }
    head.append(El('th', 'num', 'Total'))
    const rows = [head]
    for (const w of shown) {
      const tr = El('tr')
      tr.append(El('td', 'when', `${Clock(w.start)} – ${Clock(w.end)}`))
      let total = 0
      for (const page of PAGES) {
        const win = w.count.get(page)
        const n = win?.count ?? 0
        total += n
        const key = `${w.start} ${page} ${n}`
        const cls = ['num', n === 0 ? 'zero' : '', win && win.nemit > 1 ? 'raised' : '', this.#seen.has(key) ? '' : 'new'].join(' ')
        const td = El('td', cls, String(n))
        td.title = win && win.nemit > 1 ? 'samp_agg wrote this window again for a late pageview' : ''
        tr.append(td)
        this.#seen.add(key)
      }
      tr.append(El('td', 'num total', String(total)))
      rows.push(tr)
    }
    if (shown.length === 0) {
      const tr = El('tr')
      const td = El('td', 'empty', 'No window has closed yet.  A pageview stamped after the open window ends closes it.')
      td.setAttribute('colspan', String(PAGES.length + 2))
      tr.append(td)
      rows.push(tr)
    }
    this.#table.replaceChildren(...rows)
  }

  // The late pageviews, newest first.
  #drawLate() {
    const rows = this.#counter.late.map((l) => {
      const li = El('li', 'lateclick')
      li.append(El('span', 'tag', 'late'), El('b', '', l.page), El('span', 'when', `stamped ${Clock(l.time)}`))
      return li
    })
    this.#late.replaceChildren(...(rows.length > 0 ? rows : [El('li', 'empty', 'None yet.  Send a late pageview from the demo site.')]))
  }

  // The newest pageviews, as they arrive.
  #drawEvents() {
    const c = this.#counter
    const head = El('tr')
    for (const h of ['Event', 'URL', 'Event time', 'Read']) {
      head.append(El('th', '', h))
    }
    const now = Date.now()
    const rows = c.clicks
      .slice(-NEVENT)
      .reverse()
      .map((e) => {
        const tr = El('tr')
        const ev = El('td', 'ev')
        ev.append(El('span', 'evdot'), El('span', '', 'Pageview'))
        const lag = e.read_at - e.time
        tr.append(ev, El('td', 'mono', `acme.example${e.page}`), El('td', 'mono', `${Clock(e.time)}${lag > 2000 ? ' · late' : ''}`), El('td', 'ago', Ago(now - e.read_at)))
        return tr
      })
    if (rows.length === 0) {
      const tr = El('tr')
      const td = El('td', 'empty', 'No pageviews yet.')
      td.setAttribute('colspan', '4')
      tr.append(td)
      rows.push(tr)
    }
    this.#events.replaceChildren(head, ...rows)
  }
}

// MS milliseconds ago, as a person says it.
function Ago(ms: number): string {
  return ms < 5000 ? 'just now' : ms < 60000 ? `${Math.floor(ms / 1000)} s ago` : `${Math.floor(ms / 60000)} min ago`
}
