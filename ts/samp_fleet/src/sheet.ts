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
// Target: tssamp_fleet (custom) -- The samp_fleet page: vehicles on a map, with the geofences samp_geo checks them against
// Source: ts/samp_fleet/src/sheet.ts
//
// The two panels over the map, as a courier's dispatcher sees them.
//
// The sheet on the left holds the tracking page of the picked van, which its
// button opens as the van's customer sees it, the lookup of a van by its
// number, the delivery records, the areas' activity, and every van.  The
// panel on the right holds the counts of the fleet and the report: the
// on-time rate and the deliveries into each area.
//
// txt/custom/tssamp_fleet/README.md names the reader (Redis, Postgres, Kafka)
// that receives the records of each section with a stock client.
//
// The panels update their elements in place, so a row keeps its hover while
// the vans move.  A click on a van's row picks it on the map.

import { Clock, El, Title, type FleetMap } from './map'
import { OnTime, Punctual, type Delivery, type Fleet, type Vehicle } from './fleet'

const VAN_URL = `${import.meta.env.BASE_URL}van.svg`
const REDRAW_MS = 250
// how many alerts and how many deliveries the sheet lists
const NSHOWN = 6

// The van image, sized by CLS.
function VanImg(cls: string): HTMLElement {
  const ret = document.createElement('img')
  ret.src = VAN_URL
  ret.alt = ''
  ret.className = cls
  ret.draggable = false
  return ret
}

// The name of zone NAME as the sheet shows it: the depot, or a delivery area.
function Place(name: string): string {
  return name === 'depot' ? 'the depot' : `the ${Title(name)} delivery area`
}

// Where V drives, in a few words.
function Trip(v: Vehicle): string {
  return v.trip ? `To ${Title(v.to)}, due ${Clock(v.due_ms)}` : v.to ? `To ${Title(v.to)}` : 'On the road'
}

// The heading of the section named USE.
function Heading(use: string): HTMLElement {
  return El('h2', '', use)
}

// The elements of one van's row in the list.
interface Row {
  el: HTMLElement
  trip: HTMLElement
  chip: HTMLElement
}

export class Sheet {
  #root: HTMLElement
  #side: HTMLElement
  #fleet: Fleet
  #map: FleetMap
  #tracking: HTMLElement
  #summary: HTMLElement
  #note: HTMLElement
  #picked: HTMLElement
  #lookup: HTMLInputElement
  #lookupRow: HTMLElement
  #records: HTMLElement
  #recordsKey = ''
  #report: HTMLElement
  #vans: HTMLElement
  #rows = new Map<number, Row>()
  #feed: HTMLElement
  #feedKey = ''
  #button: HTMLButtonElement
  #customer = false // whether the sheet shows the picked van as its customer sees it
  #queued = false

  // The panels of FLEET over MAP: the sheet built in ROOT, and the counts and
  // the report built in SIDE.
  constructor(root: HTMLElement, side: HTMLElement, fleet: Fleet, map: FleetMap) {
    this.#root = root
    this.#side = side
    this.#fleet = fleet
    this.#map = map
    this.#summary = El('div', 'summary')
    this.#note = El('div', 'note')
    this.#picked = El('div', 'picked')
    this.#lookup = El('input', 'vannum') as HTMLInputElement
    this.#lookup.type = 'number'
    this.#lookup.min = '1'
    this.#lookup.placeholder = 'N'
    this.#lookup.addEventListener('input', () => {
      const id = Number(this.#lookup.value)
      this.#map.select(this.#fleet.vehicles.has(id) ? id : null, false, true)
    })
    const ask = El('label', 'ask')
    ask.append(El('span', '', 'Where is van'), this.#lookup)
    this.#lookupRow = El('div', 'kv')
    const lookup = El('section', 'lookup dispatch')
    lookup.append(ask, this.#lookupRow)
    this.#records = El('ol', 'records')
    const records = El('section', 'dispatch')
    records.append(Heading('Delivery records'), this.#records)
    this.#report = El('div', 'report')
    this.#feed = El('ol', 'feed')
    this.#feed.id = 'feed'
    const feed = El('section', 'dispatch')
    feed.append(Heading('Area activity'), this.#feed)
    this.#vans = El('div', 'vanlist')
    const vans = El('section', 'dispatch')
    vans.append(Heading('Vans'), this.#vans)
    this.#tracking = El('section', 'tracking')
    this.#button = El('button', 'primary') as HTMLButtonElement
    this.#button.addEventListener('click', () => this.#setCustomer(!this.#customer))
    this.#tracking.append(this.#picked, this.#button)
    const body = El('div', 'body')
    body.append(this.#note, this.#tracking, lookup, records, feed, vans)
    root.append(El('div', 'grab'), body)
    side.append(this.#summary, this.#report)
    fleet.onChange(() => this.#queue())
    map.onSelect(() => {
      if (this.#map.selected === null && this.#customer) {
        this.#setCustomer(false)
      }
      this.#draw()
      body.scrollTop = 0
    })
    this.#draw()
  }

  // Show the picked van as its customer sees it when ON: the map follows that
  // van alone and the sheet shows its trip.  Show the dispatcher's sheet otherwise.
  #setCustomer(on: boolean) {
    this.#customer = on && this.#map.selected !== null
    this.#root.classList.toggle('customer', this.#customer)
    this.#side.classList.toggle('customer', this.#customer)
    this.#map.root.classList.toggle('customer', this.#customer)
    this.#map.select(this.#map.selected, this.#customer)
  }

  #queue() {
    if (!this.#queued) {
      this.#queued = true
      setTimeout(() => {
        this.#queued = false
        this.#draw()
      }, REDRAW_MS)
    }
  }

  #draw() {
    const fleet = this.#fleet
    const map = this.#map
    const vehicles = [...fleet.vehicles.values()].sort((a, b) => a.id - b.id)
    this.#summary.replaceChildren(
      this.#stat(String(vehicles.length), vehicles.length === 1 ? 'van' : 'vans'),
      this.#stat(String(fleet.ndelivery), fleet.ndelivery === 1 ? 'delivery' : 'deliveries'),
      this.#stat(fleet.ndelivery > 0 ? `${Math.round((100 * fleet.nontime) / fleet.ndelivery)}%` : '–', 'on time'),
    )
    this.#note.textContent =
      fleet.status === 'waiting'
        ? "Waiting for the fleet.  Run the Demo script's first steps."
        : fleet.status === 'failed'
          ? `The page stopped: ${fleet.why}`
          : fleet.status === 'offline'
            ? 'The connection dropped.  The page reconnects by itself.'
            : vehicles.length === 0
              ? "No van is on the road yet.  Run the Demo script's drive step."
              : ''
    this.#note.hidden = this.#note.textContent === ''
    const v = map.selected !== null ? fleet.vehicles.get(map.selected) : undefined
    this.#picked.replaceChildren(...(v ? [this.#pickedCard(v)] : []))
    this.#tracking.hidden = !v
    this.#button.textContent = v ? (this.#customer ? 'Back to dispatch' : 'Customer view') : ''
    this.#drawLookup(v)
    for (const c of vehicles) {
      this.#drawRow(c, c.id === map.selected)
    }
    this.#drawRecords()
    this.#drawReport()
    this.#drawFeed()
  }

  // One number of the summary: VALUE over its LABEL.
  #stat(value: string, label: string): HTMLElement {
    const ret = El('div', 'stat')
    ret.append(El('b', '', value), El('span', '', label))
    return ret
  }

  // What the tracking page says of van V: its trip, and once samp_geo wrote
  // the trip's delivery row, when the van entered the delivery area.
  #status(v: Vehicle): string {
    const d = this.#fleet.lastDelivery.get(v.id)
    return d && d.trip === v.trip
      ? `Van ${v.id} entered ${Place(d.zone)} at ${Clock(d.time_ms)}.`
      : v.to
        ? `Van ${v.id} is on its way to ${Place(v.to)}.`
        : `Van ${v.id} is on the road.`
  }

  // The card of the picked van V.
  #pickedCard(v: Vehicle): HTMLElement {
    const d = this.#fleet.lastDelivery.get(v.id)
    const done = d && d.trip === v.trip ? d : undefined
    const card = El('div', 'card')
    const info = El('div', 'info')
    const title = El('div', 'title')
    title.append(El('b', '', `Van ${v.id}`))
    const due = done ? Punctual(done) : v.trip ? `Due by ${Clock(v.due_ms)}` : ''
    const badge = El('span', done ? (OnTime(done) ? 'badge in' : 'badge late') : 'badge out', due)
    badge.hidden = due === ''
    info.append(title, El('div', 'sub', this.#status(v)), badge)
    card.append(VanImg('side'), info)
    return card
  }

  // Draw the lookup of the picked van V: the row that samp_geo wrote under
  // its key last, an attribute per line.
  #drawLookup(v: Vehicle | undefined) {
    if (document.activeElement !== this.#lookup) {
      this.#lookup.value = v ? String(v.id) : ''
    }
    const out: HTMLElement[] = []
    if (v && v.row) {
      const [, ...attrs] = v.row.split(/\s\s+/)
      out.push(El('code', 'row', attrs.join('\n')))
    }
    this.#lookupRow.replaceChildren(...out)
  }

  // Draw the row of van V in the list, in place, marked when PICKED.
  #drawRow(v: Vehicle, picked: boolean) {
    let row = this.#rows.get(v.id)
    if (!row) {
      const el = El('button', 'van')
      el.dataset.vehicle = String(v.id)
      const text = El('div', 'text')
      const trip = El('span')
      text.append(El('b', '', `Van ${v.id}`), trip)
      const chip = El('span', 'chip')
      el.append(VanImg('thumb'), text, chip)
      el.addEventListener('click', () => {
        const on = this.#map.selected === v.id
        this.#map.select(on ? null : v.id, false, !on)
      })
      row = { el, trip, chip }
      this.#rows.set(v.id, row)
      const next = [...this.#rows.entries()].filter(([id]) => id > v.id).sort((a, b) => a[0] - b[0])[0]
      this.#vans.insertBefore(el, next ? next[1].el : null)
    }
    row.trip.textContent = Trip(v)
    row.chip.textContent = v.zone ? Title(v.zone) : 'On the road'
    row.chip.className = v.zone ? 'chip in' : 'chip'
    row.el.classList.toggle('picked', picked)
  }

  // The newest delivery records.  The list draws again only when one arrives.
  #drawRecords() {
    const fleet = this.#fleet
    const key = `${fleet.ndelivery}`
    if (key !== this.#recordsKey) {
      this.#recordsKey = key
      const rows = fleet.deliveries.slice(0, NSHOWN).map((d) => {
        const li = El('li', 'record')
        li.append(El('span', 'what', `Van ${d.vehicle} · ${Title(d.zone)}`), El('span', OnTime(d) ? 'chip in' : 'chip late', Punctual(d)), El('time', 'time', Clock(d.time_ms)))
        li.addEventListener('click', () => this.#map.select(d.vehicle, false, true))
        return li
      })
      this.#records.replaceChildren(...(rows.length > 0 ? rows : [El('li', 'empty', 'No delivery yet.')]))
    }
  }

  // A bar per area: its deliveries, with the on-time part filled.
  #drawReport() {
    const fleet = this.#fleet
    const areas = [...fleet.areas.entries()].sort((a, b) => a[0].localeCompare(b[0]))
    const most = Math.max(1, ...areas.map(([, a]) => a.n))
    const bars = areas.map(([name, a]) => {
      const row = El('div', 'bar')
      row.dataset.zone = name
      const track = El('div', 'track')
      const all = El('div', 'all')
      all.style.width = `${(100 * a.n) / most}%`
      const ontime = El('div', 'ontime')
      ontime.style.width = `${(100 * a.ontime) / a.n}%`
      all.append(ontime)
      track.append(all)
      row.append(El('span', 'name', Title(name)), track, El('span', 'n', `${a.ontime}/${a.n}`))
      return row
    })
    this.#report.replaceChildren(...bars)
  }

  // The newest alerts.  The list draws again only when an alert arrives.
  #drawFeed() {
    const fleet = this.#fleet
    const key = `${fleet.nalert}`
    if (key !== this.#feedKey) {
      this.#feedKey = key
      const rows = fleet.alerts.slice(0, NSHOWN).map((a) => {
        const li = El('li', `alert ${a.kind}`)
        li.append(
          El('span', 'icon', a.kind === 'enter' ? '↘' : '↗'),
          El('span', 'what', `Van ${a.vehicle} ${a.kind === 'enter' ? 'entered' : 'left'} ${a.zone === 'depot' ? 'the depot' : Title(a.zone)}`),
          El('time', 'time', Clock(a.time_ms)),
        )
        li.addEventListener('click', () => this.#map.select(a.vehicle, false, true))
        return li
      })
      this.#feed.replaceChildren(...(rows.length > 0 ? rows : [El('li', 'empty', 'No activity yet.')]))
    }
  }
}
