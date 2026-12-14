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
// Source: ts/samp_fleet/src/map.ts
//
// The map: the city's streets, the geofences (the depot and the delivery
// areas), and a van for each vehicle, the way a courier's tracking page draws
// its vans.  Under class customer the map draws the picked van alone, as that
// van's customer sees it, with a dot on the area the van drives to that names
// the area and says about when the van enters it.
//
// The map has two layers.  An SVG draws the city and the geofences in meters,
// under one transform, so a pan or a zoom changes one attribute.  Over it, an
// HTML layer draws in pixels what keeps its size at every zoom: the vans, the
// street names, and a callout over each geofence that counts the vans inside.
// An alert flashes its geofence; the sheet beside the map lists it.
//
// A van glides from its last drawn position to its newest one over the time
// the vehicle takes between two positions, so it moves smoothly at any rate.
// Drag the map to pan it, and use the wheel or the buttons to zoom.  A click on
// a van picks it, and the map then draws its route.

import { BLOCK_M, EDGE_M, NSTREET, StreetKind, NorthSouthName, EastWestName, Hash01, ToPt, type Pt } from './city'
import { Punctual, type Fleet, type Vehicle, type Zone } from './fleet'

const SVGNS = 'http://www.w3.org/2000/svg'
// the van image, which faces east
const VAN_URL = `${import.meta.env.BASE_URL}van.svg`
// how far the land reaches past the outermost streets, in meters
const SHORE_M = 260
// how long a geofence flashes after an alert, in ms
const FLASH_MS = 1600
// the zoom limits, in pixels per meter, as multiples of the zoom that fits the city
const ZOOM_MIN = 0.8
const ZOOM_MAX = 14

// Make the SVG element TAG with ATTRS.
function Svg(tag: string, attrs: Record<string, string | number> = {}): SVGElement {
  const ret = document.createElementNS(SVGNS, tag)
  for (const [k, v] of Object.entries(attrs)) {
    ret.setAttribute(k, String(v))
  }
  return ret
}

// TIME_MS, ms since the epoch, as the clock on the wall reads it.
export function Clock(time_ms: number): string {
  return new Date(time_ms).toLocaleTimeString([], { hour: '2-digit', minute: '2-digit', second: '2-digit' })
}

// Make the HTML element TAG with class CLS and text TEXT.
export function El(tag: string, cls = '', text = ''): HTMLElement {
  const ret = document.createElement(tag)
  ret.className = cls
  ret.textContent = text
  return ret
}

// Where the map draws a van: it glides from FROM to TO, starting at START in
// ms of the page's clock and taking DUR ms.
interface Glide {
  from: Pt
  to: Pt
  start: number
  dur: number
  el: HTMLElement
}

// The view: the point at the map's center, in meters, and the zoom in pixels
// per meter.
// The elements of one geofence's callout that a redraw updates.
interface Callout {
  box: HTMLElement
  num: HTMLElement
  unit: HTMLElement
}

interface View {
  e: number
  n: number
  s: number
}

export class FleetMap {
  readonly root: HTMLElement
  #fleet: Fleet
  #svg: SVGSVGElement
  #world: SVGGElement // drawn in meters
  #zoneLayer: SVGGElement
  #routeLayer: SVGGElement
  #labelLayer: HTMLElement
  #calloutLayer: HTMLElement
  #callout = new Map<string, Callout>() // each geofence's callout, by geofence name
  #vanLayer: HTMLElement
  #dest: HTMLElement // the dot on the area the picked van drives to, under class customer
  #destName: HTMLElement
  #destWhen: HTMLElement
  view: View = { e: 0, n: 0, s: 0.15 }
  #fit = 0.15 // the zoom that fits the city
  #w = 0
  #h = 0
  // the part of the map the panels cover: a width on the left and on the right, or a height at the bottom
  inset = { left: 0, right: 0, bottom: 0 }
  selected: number | null = null
  follow = false
  #glide = new Map<number, Glide>()
  #dirty = true
  #listeners: Array<() => void> = []

  // The map of FLEET, built in ROOT.
  constructor(root: HTMLElement, fleet: Fleet) {
    this.root = root
    this.#fleet = fleet
    this.#svg = Svg('svg', { class: 'map' }) as SVGSVGElement
    this.#world = Svg('g') as SVGGElement
    this.#world.append(this.#drawCity())
    this.#zoneLayer = Svg('g', { class: 'zones' }) as SVGGElement
    this.#routeLayer = Svg('g', { class: 'routes' }) as SVGGElement
    this.#world.append(this.#zoneLayer, this.#routeLayer)
    this.#svg.append(this.#world)
    this.#labelLayer = El('div', 'labels')
    this.#calloutLayer = El('div', 'callouts')
    this.#vanLayer = El('div', 'cars')
    this.#dest = El('div', 'dest')
    this.#destName = El('b')
    this.#destWhen = El('span')
    const destCard = El('div', 'card')
    destCard.append(this.#destName, this.#destWhen)
    this.#dest.append(destCard, El('div', 'dot'))
    root.append(this.#svg, this.#labelLayer, this.#calloutLayer, this.#dest, this.#vanLayer, this.#controls())
    this.#interact()
    new ResizeObserver(() => this.#resize()).observe(root)
    fleet.onChange(() => {
      this.#dirty = true
    })
    requestAnimationFrame((t) => this.#frame(t))
  }

  // Call FN when the picked van or the follow mode changes.
  onSelect(fn: () => void) {
    this.#listeners.push(fn)
  }

  // Pick the van of vehicle ID, or none when ID is null.  A picked van is
  // followed when FOLLOW, and brought to the middle of the map when CENTER.
  select(id: number | null, follow = false, center = false) {
    this.selected = id
    this.follow = id !== null && follow
    if (this.follow || center) {
      this.view.s = Math.max(this.view.s, this.#fit * 3)
    }
    const g = id !== null ? this.#glide.get(id) : undefined
    if (g && center) {
      const p = this.#at(g, performance.now())
      this.view.e = p.e - (this.inset.left - this.inset.right) / (2 * this.view.s)
      this.view.n = p.n - this.inset.bottom / (2 * this.view.s)
    }
    this.#dirty = true
    for (const fn of this.#listeners) {
      fn()
    }
  }

  // Show the whole city, beside the sheet.
  fitCity() {
    const w = this.#w - this.inset.left - this.inset.right
    const h = this.#h - this.inset.bottom
    const span = 2 * (EDGE_M + SHORE_M)
    this.#fit = Math.max(0.02, Math.min((w - 32) / span, (h - 32) / span))
    this.view = { e: -(this.inset.left - this.inset.right) / (2 * this.#fit), n: -this.inset.bottom / (2 * this.#fit), s: this.#fit }
    this.follow = false
    this.#dirty = true
  }

  // Zoom by FACTOR about the screen point X, Y, which stays where it is.
  zoom(factor: number, x = this.#w / 2, y = this.#h / 2) {
    const s = Math.min(this.#fit * ZOOM_MAX, Math.max(this.#fit * ZOOM_MIN, this.view.s * factor))
    const at = this.#unproject(x, y)
    this.view.s = s
    if (!this.follow) {
      this.view.e = at.e - (x - this.#w / 2) / s
      this.view.n = at.n + (y - this.#h / 2) / s
    }
    this.#dirty = true
  }

  // The screen point of P.
  #project(p: Pt): [number, number] {
    return [this.#w / 2 + (p.e - this.view.e) * this.view.s, this.#h / 2 - (p.n - this.view.n) * this.view.s]
  }

  // The point under the screen point X, Y.
  #unproject(x: number, y: number): Pt {
    return { e: this.view.e + (x - this.#w / 2) / this.view.s, n: this.view.n - (y - this.#h / 2) / this.view.s }
  }

  #resize() {
    const first = this.#w === 0
    this.#w = this.root.clientWidth
    this.#h = this.root.clientHeight
    if (first) {
      this.fitCity()
    }
    this.#dirty = true
  }

  // The zoom and recenter buttons.
  #controls(): HTMLElement {
    const ret = El('div', 'mapctl')
    const zin = El('button', 'round zoom', '+')
    const zout = El('button', 'round zoom', '−')
    const center = El('button', 'round locate')
    center.innerHTML =  // ignore:inner_html a constant
      '<svg viewBox="0 0 24 24" width="24" height="24"><circle cx="12" cy="12" r="6.5" fill="none" stroke="currentColor" stroke-width="2.4"/><circle cx="12" cy="12" r="2.6" fill="currentColor"/><path d="M12 1.5v4M12 18.5v4M1.5 12h4M18.5 12h4" stroke="currentColor" stroke-width="2.4" stroke-linecap="round"/></svg>'
    zin.title = 'Zoom in'
    zout.title = 'Zoom out'
    center.title = 'Show the whole city'
    zin.addEventListener('click', () => this.zoom(1.6))
    zout.addEventListener('click', () => this.zoom(1 / 1.6))
    center.addEventListener('click', () => {
      this.select(null)
      this.fitCity()
    })
    const zooms = El('div', 'zooms')
    zooms.append(zin, zout)
    ret.append(zooms, center)
    return ret
  }

  // Pan on a drag and zoom on the wheel.  A drag stops following the picked van.
  #interact() {
    let drag: { x: number; y: number; e: number; n: number; moved: boolean } | null = null
    this.root.addEventListener('pointerdown', (ev) => {
      const target = ev.target as HTMLElement
      if (!target.closest('button, .vehicle, .callout')) {
        drag = { x: ev.clientX, y: ev.clientY, e: this.view.e, n: this.view.n, moved: false }
        this.root.setPointerCapture(ev.pointerId)
      }
    })
    this.root.addEventListener('pointermove', (ev) => {
      if (drag) {
        const dx = ev.clientX - drag.x
        const dy = ev.clientY - drag.y
        drag.moved = drag.moved || Math.abs(dx) + Math.abs(dy) > 3
        if (drag.moved) {
          this.follow = false
          this.view.e = drag.e - dx / this.view.s
          this.view.n = drag.n + dy / this.view.s
          this.root.classList.add('dragging')
          this.#dirty = true
        }
      }
    })
    const end = () => {
      if (drag && !drag.moved && this.selected !== null) {
        this.select(null)
      }
      drag = null
      this.root.classList.remove('dragging')
    }
    this.root.addEventListener('pointerup', end)
    this.root.addEventListener('pointercancel', end)
    this.root.addEventListener(
      'wheel',
      (ev) => {
        ev.preventDefault()
        const r = this.root.getBoundingClientRect()
        this.zoom(Math.exp(-ev.deltaY * 0.0015), ev.clientX - r.left, ev.clientY - r.top)
      },
      { passive: false },
    )
  }

  // The city in meters: water under everything, the land with its piers, the
  // buildings and parks of each block, and the streets.
  #drawCity(): SVGGElement {
    const ret = Svg('g', { class: 'city' }) as SVGGElement
    const far = EDGE_M * 4
    ret.append(Svg('rect', { x: -far, y: -far, width: 2 * far, height: 2 * far, class: 'water' }))
    ret.append(Svg('path', { d: this.#shore(), class: 'land' }))
    for (let j = -NSTREET + 2; j < NSTREET - 1; j += 3) {
      const len = 120 + Hash01(j, 7) * 90
      ret.append(Svg('rect', { x: -EDGE_M - SHORE_M - len + 30, y: j * BLOCK_M + 70, width: len, height: 34, class: 'pier' }))
      ret.append(Svg('rect', { x: EDGE_M + SHORE_M - 30, y: j * BLOCK_M + 90, width: len * 0.8, height: 30, class: 'pier' }))
    }
    // the big park, with a pond, takes six blocks west of the center
    const park = { e0: -6 * BLOCK_M, e1: -3 * BLOCK_M, n0: 2 * BLOCK_M, n1: 7 * BLOCK_M }
    const inPark = (e: number, n: number) => e >= park.e0 && e < park.e1 && n >= park.n0 && n < park.n1
    for (let i = -NSTREET; i < NSTREET; i++) {
      for (let j = -NSTREET; j < NSTREET; j++) {
        const e = i * BLOCK_M
        const n = j * BLOCK_M
        if (inPark(e, n)) {
          // drawn whole below
        } else if (Hash01(i, j) < 0.06) {
          ret.append(Svg('rect', { x: e + 14, y: n + 14, width: BLOCK_M - 28, height: BLOCK_M - 28, rx: 10, class: 'park' }))
        } else {
          ret.append(this.#block(i, j))
        }
      }
    }
    ret.append(Svg('rect', { x: park.e0 + 14, y: park.n0 + 14, width: park.e1 - park.e0 - 28, height: park.n1 - park.n0 - 28, rx: 18, class: 'park' }))
    ret.append(Svg('ellipse', { cx: (park.e0 + park.e1) / 2, cy: park.n0 + 640, rx: 170, ry: 110, class: 'pond' }))
    for (const kind of ['street', 'avenue', 'ring'] as const) {
      for (const layer of ['casing', 'road']) {
        for (let i = -NSTREET; i <= NSTREET; i++) {
          if (StreetKind(i) === kind) {
            const x = i * BLOCK_M
            ret.append(Svg('line', { x1: x, y1: -EDGE_M, x2: x, y2: EDGE_M, class: `${layer} ${kind}` }))
            ret.append(Svg('line', { x1: -EDGE_M, y1: x, x2: EDGE_M, y2: x, class: `${layer} ${kind}` }))
          }
        }
      }
    }
    return ret
  }

  // The coastline: a ring of points SHORE_M past the edge, nudged in and out
  // so it reads as a shore, and joined by curves through their midpoints.
  #shore(): string {
    const r = EDGE_M + SHORE_M
    const pts: Array<[number, number]> = []
    const step = 220
    const side = (x0: number, y0: number, dx: number, dy: number, nx: number, ny: number, k: number) => {
      for (let d = 0; d < 2 * r; d += step) {
        const jitter = (Hash01(k, d) - 0.5) * 80
        pts.push([x0 + dx * d + nx * jitter, y0 + dy * d + ny * jitter])
      }
    }
    side(-r, -r, 1, 0, 0, -1, 1)
    side(r, -r, 0, 1, 1, 0, 2)
    side(r, r, -1, 0, 0, 1, 3)
    side(-r, r, 0, -1, -1, 0, 4)
    const mid = (a: [number, number], b: [number, number]) => `${((a[0] + b[0]) / 2).toFixed(0)},${((a[1] + b[1]) / 2).toFixed(0)}`
    const segs = pts.map((p, i) => `Q${p[0].toFixed(0)},${p[1].toFixed(0)} ${mid(p, pts[(i + 1) % pts.length])}`)
    return `M${mid(pts[pts.length - 1], pts[0])} ${segs.join(' ')}Z`
  }

  // The buildings of the block whose south-west corner is street I, J: the
  // block split into two to four lots.
  #block(i: number, j: number): SVGGElement {
    const ret = Svg('g', { class: 'block' }) as SVGGElement
    const inset = 16
    const x0 = i * BLOCK_M + inset
    const y0 = j * BLOCK_M + inset
    const size = BLOCK_M - 2 * inset
    const gap = 7
    const cut = 0.35 + Hash01(j, i) * 0.3
    if (Hash01(i + 99, j) < 0.5) {
      const a = size * cut
      ret.append(Svg('rect', { x: x0, y: y0, width: a - gap / 2, height: size, rx: 3 }))
      ret.append(Svg('rect', { x: x0 + a + gap / 2, y: y0, width: size - a - gap / 2, height: size / 2 - gap / 2, rx: 3 }))
      ret.append(Svg('rect', { x: x0 + a + gap / 2, y: y0 + size / 2 + gap / 2, width: size - a - gap / 2, height: size / 2 - gap / 2, rx: 3 }))
    } else {
      const a = size * cut
      ret.append(Svg('rect', { x: x0, y: y0, width: size, height: a - gap / 2, rx: 3 }))
      ret.append(Svg('rect', { x: x0, y: y0 + a + gap / 2, width: size, height: size - a - gap / 2, rx: 3 }))
    }
    return ret
  }

  // Draw the geofences and the picked van's route, which change with the fleet.
  #drawZones(now: number) {
    const flashing = new Map<string, number>()
    for (const a of this.#fleet.alerts) {
      if (now - a.at < FLASH_MS && !flashing.has(a.zone)) {
        flashing.set(a.zone, a.at)
      }
    }
    const zones = [...this.#fleet.zones.values()]
    this.#zoneLayer.replaceChildren(
      ...zones.map((z) => {
        const p = ToPt(z.lat, z.lon)
        const g = Svg('g', { class: flashing.has(z.name) ? 'zone flash' : 'zone', 'data-zone': z.name })
        g.append(Svg('circle', { cx: p.e, cy: p.n, r: z.radius_m, class: 'fence' }))
        return g
      }),
    )
    const v = this.selected !== null ? this.#fleet.vehicles.get(this.selected) : undefined
    const route: SVGElement[] = []
    if (v && v.trail.length > 1) {
      const points = v.trail.map(([lat, lon]) => {
        const p = ToPt(lat, lon)
        return `${p.e.toFixed(1)},${p.n.toFixed(1)}`
      })
      route.push(Svg('polyline', { points: points.join(' '), class: 'route casing' }))
      route.push(Svg('polyline', { points: points.join(' '), class: 'route' }))
    }
    this.#routeLayer.replaceChildren(...route)
  }

  // Count the vans that samp_geo placed in each zone.
  #vansIn(): Map<string, number> {
    const ret = new Map<string, number>()
    for (const v of this.#fleet.vehicles.values()) {
      if (v.zone) {
        ret.set(v.zone, (ret.get(v.zone) ?? 0) + 1)
      }
    }
    return ret
  }

  // The callout over each geofence: how many vans are inside, and its name.
  // A redraw moves each callout and updates its count in place.
  #drawCallouts() {
    const count = this.#vansIn()
    const seen = new Set<string>()
    for (const z of this.#fleet.zones.values()) {
      seen.add(z.name)
      let callout = this.#callout.get(z.name)
      if (callout === undefined) {
        callout = this.#makeCallout(z)
        this.#callout.set(z.name, callout)
        this.#calloutLayer.append(callout.box)
      }
      const p = ToPt(z.lat, z.lon)
      const [x, y] = this.#project({ e: p.e, n: p.n })
      const n = count.get(z.name) ?? 0
      callout.box.style.transform = `translate(${x.toFixed(1)}px, ${y.toFixed(1)}px)`
      callout.num.textContent = String(n)
      callout.unit.textContent = n === 1 ? 'VAN' : 'VANS'
    }
    for (const [name, callout] of this.#callout) {
      if (!seen.has(name)) {
        callout.box.remove()
        this.#callout.delete(name)
      }
    }
  }

  // Build the callout of geofence Z, whose click zooms to the geofence that
  // the fleet holds under Z's name at the time of the click.  The
  // callout lives as long as its geofence, so a click lands on it while the
  // vans drive and the map redraws.
  #makeCallout(z: Zone): Callout {
    const box = El('div', 'callout')
    const card = El('div', 'card')
    const num = El('b', '', '0')
    const unit = El('small', '', 'VANS')
    const numbox = El('div', 'num')
    numbox.append(num, unit)
    const name = El('div', 'name')
    name.append(El('span', '', Title(z.name)))
    card.append(numbox, name)
    box.append(card, El('div', 'stem'), El('div', 'pin'))
    box.addEventListener('click', () => {
      // the geofence as the fleet holds it now, since a later zone row may move it
      const zone = this.#fleet.zones.get(z.name) ?? z
      const p = ToPt(zone.lat, zone.lon)
      this.select(null)
      const zs = Math.max(this.view.s, Math.min(this.#w - this.inset.left - this.inset.right, this.#h - this.inset.bottom) / (zone.radius_m * 4.5))
      this.view = { e: p.e - (this.inset.left - this.inset.right) / (2 * zs), n: p.n - this.inset.bottom / (2 * zs), s: zs }
      this.#dirty = true
    })
    return { box, num, unit }
  }

  // The names of the streets in view.  Side streets get names only when the
  // zoom leaves room for them.
  #drawLabels() {
    const out: HTMLElement[] = []
    const side = this.view.s > 0.42
    const mid = this.#unproject(this.#w / 2, this.#h / 2)
    for (let i = -NSTREET; i <= NSTREET; i++) {
      const kind = StreetKind(i)
      if (kind !== 'street' || side) {
        const c = i * BLOCK_M
        // along the street, near the view's center, set off a little per street so the names do not line up
        const n = Math.max(-EDGE_M + 150, Math.min(EDGE_M - 150, Math.round(mid.n / BLOCK_M) * BLOCK_M + BLOCK_M / 2 + ((i * 3) % 2) * BLOCK_M))
        const e = Math.max(-EDGE_M + 150, Math.min(EDGE_M - 150, Math.round(mid.e / BLOCK_M) * BLOCK_M + BLOCK_M / 2 + ((i * 5) % 2) * BLOCK_M))
        const [x0, y0] = this.#project({ e: c, n })
        const [x1, y1] = this.#project({ e, n: c })
        out.push(this.#label(NorthSouthName(i), x0, y0, true, kind))
        out.push(this.#label(EastWestName(i), x1, y1, false, kind))
      }
    }
    this.#labelLayer.replaceChildren(...out.filter((e) => e !== null))
  }

  // The name TEXT of a street, centered on the screen point X, Y, and turned
  // to run up the screen when VERTICAL.  KIND styles it.  Null when the point
  // is off the screen.
  #label(text: string, x: number, y: number, vertical: boolean, kind: string): HTMLElement | null {
    let ret: HTMLElement | null = null
    if (x > -100 && y > -100 && x < this.#w + 100 && y < this.#h + 100) {
      ret = El('div', `street ${kind}`, text)
      ret.style.transform = `translate(${x.toFixed(1)}px, ${y.toFixed(1)}px) translate(-50%, -50%)${vertical ? ' rotate(-90deg)' : ''}`
    }
    return ret
  }

  // Draw one frame at NOW: glide each van, follow the picked one, and redraw
  // whatever the fleet or the view changed.
  #frame(now: number) {
    const fleet = this.#fleet
    for (const v of fleet.vehicles.values()) {
      this.#retarget(v, now)
    }
    const picked = this.selected !== null ? this.#glide.get(this.selected) : undefined
    if (picked && this.follow) {
      const p = this.#at(picked, now)
      this.view.e = p.e - (this.inset.left - this.inset.right) / (2 * this.view.s)
      this.view.n = p.n - this.inset.bottom / (2 * this.view.s)
      this.#dirty = true
    }
    const flashing = fleet.alerts.length > 0 && now - fleet.alerts[0].at < FLASH_MS + 100
    if (this.#dirty || flashing) {
      const { e, n, s } = this.view
      this.#world.setAttribute('transform', `matrix(${s} 0 0 ${-s} ${this.#w / 2 - e * s} ${this.#h / 2 + n * s})`)
      this.#drawZones(now)
      this.#drawCallouts()
      this.#drawLabels()
      this.#dirty = false
    }
    this.#drawVans(now)
    this.#drawDest()
    requestAnimationFrame((t) => this.#frame(t))
  }

  // Start V's van gliding toward V's newest position, when that moved.
  #retarget(v: Vehicle, now: number) {
    const to = ToPt(v.lat, v.lon)
    let g = this.#glide.get(v.id)
    if (!g) {
      const el = El('div', 'vehicle')
      el.dataset.vehicle = String(v.id)
      const img = document.createElement('img')
      img.src = VAN_URL
      img.alt = `Van ${v.id}`
      img.draggable = false
      el.append(El('div', 'halo'), img)
      el.addEventListener('click', (ev) => {
        ev.stopPropagation()
        this.select(this.selected === v.id ? null : v.id)
      })
      this.#vanLayer.append(el)
      g = { from: to, to, start: now, dur: 1, el }
      this.#glide.set(v.id, g)
    } else if (to.e !== g.to.e || to.n !== g.to.n) {
      const here = this.#at(g, now)
      const jump = Math.hypot(to.e - here.e, to.n - here.n) > 400
      // the next position comes about as long after this one as this one came after the last
      const dur = Math.min(2500, Math.max(80, now - g.start))
      g.from = jump ? to : here
      g.to = to
      g.start = now
      g.dur = dur
    }
  }

  // About when V enters ZONE, the area it drives to, in a few words.  The
  // estimate takes the street distance from V's last position to the area's
  // edge at V's speed, and compares it with the trip's due time.  Once
  // samp_geo wrote the trip's delivery row, the row's own times stand.
  #when(v: Vehicle, zone: Zone): string {
    const d = this.#fleet.lastDelivery.get(v.id)
    const p = ToPt(v.lat, v.lon)
    const c = ToPt(zone.lat, zone.lon)
    const eta_s = Math.max(0, Math.abs(c.e - p.e) + Math.abs(c.n - p.n) - zone.radius_m) / Math.max(1, v.spd)
    const late_s = Math.round((v.time_ms + eta_s * 1000 - v.due_ms) / 1000)
    let ret = ''
    if (d && v.trip && d.trip === v.trip) {
      ret = `Entered ${Clock(d.time_ms)} · ${Punctual(d).toLowerCase()}`
    } else if (v.trip) {
      ret = `In about ${Math.round(eta_s)} s · ${late_s > 0 ? `${late_s} s late` : 'on time'}`
    }
    return ret
  }

  // Under class customer, place the dot on the area the picked van drives to,
  // with the area's name and about when the van enters it.
  #drawDest() {
    const v = this.selected !== null ? this.#fleet.vehicles.get(this.selected) : undefined
    const zone = v ? this.#fleet.zones.get(v.to) : undefined
    const shown = this.root.classList.contains('customer') && v !== undefined && zone !== undefined
    this.#dest.hidden = !shown
    if (shown) {
      const [x, y] = this.#project(ToPt(zone.lat, zone.lon))
      this.#dest.style.transform = `translate(${x.toFixed(1)}px, ${y.toFixed(1)}px)`
      this.#destName.textContent = Title(zone.name)
      this.#destWhen.textContent = this.#when(v, zone)
      this.#destWhen.hidden = this.#destWhen.textContent === ''
    }
  }

  // Where glide G draws its van at NOW.
  #at(g: Glide, now: number): Pt {
    const k = Math.min(1, (now - g.start) / g.dur)
    return { e: g.from.e + (g.to.e - g.from.e) * k, n: g.from.n + (g.to.n - g.from.n) * k }
  }

  // Place every van at NOW, turned to its heading and kept in its lane: a
  // little to the right of the street's middle, as traffic drives.
  #drawVans(now: number) {
    const zoom = this.view.s / this.#fit
    const len = Math.round(30 * Math.min(1.9, Math.max(1, Math.sqrt(zoom) * 0.8)))
    const lane = Math.min(len * 0.32, 4 * this.view.s)
    for (const [id, g] of this.#glide) {
      const v = this.#fleet.vehicles.get(id)
      const p = this.#at(g, now)
      const h = v?.heading ?? 0
      const [x, y] = this.#project(p)
      const lx = x + Math.cos(h) * lane
      const ly = y + Math.sin(h) * lane
      const deg = (h * 180) / Math.PI - 90
      g.el.style.transform = `translate(${lx.toFixed(1)}px, ${ly.toFixed(1)}px)`
      g.el.style.setProperty('--len', `${len}px`)
      g.el.style.setProperty('--turn', `${deg.toFixed(1)}deg`)
      g.el.classList.toggle('picked', id === this.selected)
      g.el.classList.toggle('inzone', !!v?.zone)
    }
  }
}

// NAME with its first letter in capitals, as the app shows a place.
export function Title(name: string): string {
  return name ? name[0].toUpperCase() + name.slice(1) : name
}
