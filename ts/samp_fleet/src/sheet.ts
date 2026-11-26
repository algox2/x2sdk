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
// The sheet beside the map, as a dispatcher's app shows it: the counts of the
// fleet, the picked car, the geofence alerts, and every car with where it
// drives to.
//
// The sheet updates its elements in place, so a row keeps its hover while the
// cars move.  A click on a car's row picks it on the map, and the button at
// the bottom, shown while a car is picked, follows it.

import { El, Title, type FleetMap } from './map'
import type { Fleet, Vehicle } from './fleet'

const CAR_URL = `${import.meta.env.BASE_URL}car.svg`
const REDRAW_MS = 250
// how many alerts the sheet lists
const NSHOWN = 8

// TIME_MS, ms since the epoch, as the clock on the wall reads it.
function Clock(time_ms: number): string {
  return new Date(time_ms).toLocaleTimeString([], { hour: '2-digit', minute: '2-digit', second: '2-digit' })
}

// The car image, sized by CLS.
function CarImg(cls: string): HTMLElement {
  const ret = document.createElement('img')
  ret.src = CAR_URL
  ret.alt = ''
  ret.className = cls
  ret.draggable = false
  return ret
}

// Where V drives, in a few words.
function Trip(v: Vehicle): string {
  return v.to ? `To ${Title(v.to)}` : 'On the road'
}

// The elements of one car's row in the list.
interface Row {
  el: HTMLElement
  trip: HTMLElement
  chip: HTMLElement
}

export class Sheet {
  #fleet: Fleet
  #map: FleetMap
  #live: HTMLElement
  #summary: HTMLElement
  #note: HTMLElement
  #picked: HTMLElement
  #cars: HTMLElement
  #rows = new Map<number, Row>()
  #feed: HTMLElement
  #feedKey = ''
  #foot: HTMLElement
  #button: HTMLButtonElement
  #queued = false

  // The sheet of FLEET, beside MAP, built in ROOT.
  constructor(root: HTMLElement, fleet: Fleet, map: FleetMap) {
    this.#fleet = fleet
    this.#map = map
    const head = El('header', 'head')
    const brand = El('div', 'brand')
    const mark = El('span', 'mark')
    mark.innerHTML = '<svg viewBox="0 0 24 24" width="18" height="18"><path d="M4 15.5l1.6-5.2A2 2 0 0 1 7.5 9h9a2 2 0 0 1 1.9 1.3L20 15.5V19a1 1 0 0 1-1 1h-1a1 1 0 0 1-1-1v-1H7v1a1 1 0 0 1-1 1H5a1 1 0 0 1-1-1z" fill="currentColor"/></svg>'  // ignore:inner_html a constant
    brand.append(mark, El('span', 'word', 'fleet'), El('span', 'sub', 'dispatch'))
    this.#live = El('span', 'live', 'connecting')
    head.append(brand, this.#live)
    this.#summary = El('div', 'summary')
    this.#note = El('div', 'note')
    this.#picked = El('section', 'picked')
    const feedHead = El('h2', '', 'Geofence activity')
    this.#feed = El('ol', 'feed')
    this.#feed.id = 'feed'
    const carsHead = El('h2', '', 'Cars on the road')
    this.#cars = El('div', 'carlist')
    const body = El('div', 'body')
    body.append(this.#note, this.#picked, feedHead, this.#feed, carsHead, this.#cars)
    this.#button = El('button', 'primary') as HTMLButtonElement
    this.#button.addEventListener('click', () => this.#map.select(this.#map.selected, !this.#map.follow))
    this.#foot = El('div', 'foot')
    this.#foot.append(this.#button)
    root.append(El('div', 'grab'), head, this.#summary, body, this.#foot)
    fleet.onChange(() => this.#queue())
    map.onSelect(() => {
      this.#draw()
      body.scrollTop = 0
    })
    this.#draw()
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
    this.#live.textContent = fleet.status === 'live' ? 'Live' : fleet.status
    this.#live.dataset.status = fleet.status
    this.#summary.replaceChildren(
      this.#stat(String(vehicles.length), vehicles.length === 1 ? 'car' : 'cars'),
      this.#stat(String(vehicles.filter((v) => v.zone).length), 'in a geofence'),
      this.#stat(String(fleet.nalert), fleet.nalert === 1 ? 'alert' : 'alerts'),
    )
    this.#note.textContent =
      fleet.status === 'waiting'
        ? "Waiting for the fleet.  Run the Demo script's first step."
        : fleet.status === 'failed'
          ? `The page stopped: ${fleet.why}`
          : fleet.status === 'offline'
            ? 'The connection dropped.  The page reconnects by itself.'
            : vehicles.length === 0
              ? "No car is on the road yet.  Run the Demo script's drive step."
              : ''
    this.#note.hidden = this.#note.textContent === ''
    const v = map.selected !== null ? fleet.vehicles.get(map.selected) : undefined
    this.#picked.replaceChildren(...(v ? [this.#pickedCard(v)] : []))
    this.#picked.hidden = !v
    for (const c of vehicles) {
      this.#drawRow(c, c.id === map.selected)
    }
    this.#drawFeed()
    this.#foot.hidden = !v
    this.#button.textContent = v ? (map.follow ? 'Stop following' : `Follow car ${v.id}`) : ''
  }

  // One number of the summary: VALUE over its LABEL.
  #stat(value: string, label: string): HTMLElement {
    const ret = El('div', 'stat')
    ret.append(El('b', '', value), El('span', '', label))
    return ret
  }

  // The card of the picked car V.
  #pickedCard(v: Vehicle): HTMLElement {
    const card = El('div', 'card')
    const info = El('div', 'info')
    const title = El('div', 'title')
    title.append(El('b', '', `Car ${v.id}`))
    const badge = El('span', v.zone ? 'badge in' : 'badge out', v.zone ? `In ${Title(v.zone)}` : 'Outside every geofence')
    info.append(title, El('div', 'sub', Trip(v)), badge)
    card.append(CarImg('side'), info)
    return card
  }

  // Draw the row of car V in the list, in place, marked when PICKED.
  #drawRow(v: Vehicle, picked: boolean) {
    let row = this.#rows.get(v.id)
    if (!row) {
      const el = El('button', 'car')
      el.dataset.vehicle = String(v.id)
      const text = El('div', 'text')
      const trip = El('span')
      text.append(El('b', '', `Car ${v.id}`), trip)
      const chip = El('span', 'chip')
      el.append(CarImg('thumb'), text, chip)
      el.addEventListener('click', () => {
        const on = this.#map.selected === v.id
        this.#map.select(on ? null : v.id, false, !on)
      })
      row = { el, trip, chip }
      this.#rows.set(v.id, row)
      const next = [...this.#rows.entries()].filter(([id]) => id > v.id).sort((a, b) => a[0] - b[0])[0]
      this.#cars.insertBefore(el, next ? next[1].el : null)
    }
    row.trip.textContent = Trip(v)
    row.chip.textContent = v.zone ? Title(v.zone) : 'On the road'
    row.chip.className = v.zone ? 'chip in' : 'chip'
    row.el.classList.toggle('picked', picked)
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
          El('span', 'what', `Car ${a.vehicle} ${a.kind === 'enter' ? 'entered' : 'left'} ${Title(a.zone)}`),
          El('time', 'time', Clock(a.time_ms)),
        )
        li.addEventListener('click', () => this.#map.select(a.vehicle, false, true))
        return li
      })
      this.#feed.replaceChildren(...(rows.length > 0 ? rows : [El('li', 'empty', 'An alert appears here when a car enters or leaves a geofence.')]))
    }
  }
}
