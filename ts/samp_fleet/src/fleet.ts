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
// Source: ts/samp_fleet/src/fleet.ts
//

// The fleet as the page knows it, read from two streams.
//
// The vehicles report their positions to /public/fleet/pos.  A position is an
// x2 RawMsg whose text is the JSON {"id":<n>,"t":<ms>,"lat":<deg>,"lon":<deg>},
// whichever language's samp_fleet or MQTT client wrote it.  samp_fleet adds
// the speed "spd" and the landmark the vehicle drives to, "to", and on a trip
// to a delivery area the trip's key "trip" and the time its delivery is due,
// "due".  The page reads the newest POS_BACK positions and follows the tail,
// and keeps each vehicle's last TRAIL positions as its trail.
//
// samp_geo reads the same positions and writes its table to /public/imdb.  Each
// row is an x2 SsimMsg, a verb and an ssim tuple: a public.zone row for each
// geofence, a public.vehicle row with the zone the vehicle's last position fell
// in, a public.alert row each time a vehicle enters or leaves a zone, and a
// public.delivery row for each trip whose vehicle reached its delivery area.
// The page reads that stream from its first record, since the zones come
// first, so its delivery counts cover every delivery the stream holds.
//
// The fleet runs on the JavaScript event loop beside the page.  Its fields
// change only in its listener on the Client, and the listener notifies the page
// through onChange.
import * as x2 from '../../gen/x2_gen'
import { Client, MessagesOf, RawText, TAIL, type ClientEvent } from '../../lib_x2cli/client'
import { readStream, type StreamRead } from '../../lib_x2cli/reader'
import { ReadTuple } from '../../lib_x2cli/algo_lib'

export const POS_PATH = '/public/fleet/pos'
export const TABLE_PATH = '/public/imdb'
// how many positions back from the eof the page starts its read of the positions
const POS_BACK = 2000n
// how many positions a vehicle's trail holds
const TRAIL = 40
// how many alerts the page keeps, newest first
const NALERT = 50
// how many deliveries the page keeps, newest first
const NDELIVERY = 50
// how far before the page opened an alert's event time may lie and still
// flash, for the skew between the writer's clock and the browser's
const FRESH_MS = 2000
// how long a refused open waits before the page asks again: the streams appear
// when the Demo script's first step runs
const RETRY_MS = 3000

// A geofence: a circle of RADIUS_M meters around LAT, LON.
export interface Zone {
  name: string
  lat: number
  lon: number
  radius_m: number
}

// A vehicle: where it is, when it was there in ms since the epoch, its speed
// in m/s, the landmark it drives to ('' when its positions do not say), the
// trip it is on and when that trip's delivery is due ('' and 0 on the way to
// the depot), its heading in radians clockwise from north, the zone samp_geo
// placed it in ('' outside every zone), the text of its public.vehicle row as
// samp_geo wrote it last, and its trail, oldest first.  The heading is the
// direction of its last move.
export interface Vehicle {
  id: number
  lat: number
  lon: number
  time_ms: number
  spd: number
  to: string
  trip: string
  due_ms: number
  heading: number
  zone: string
  row: string
  trail: Array<[number, number]>
}

// One alert row: VEHICLE entered or left ZONE, as KIND says, at TIME_MS.  AT is
// when the page read it, in ms of the page's clock, which times its flash, or
// -Infinity for an alert from before the page opened, which does not flash.
export interface Alert {
  id: string
  vehicle: number
  zone: string
  kind: string
  time_ms: number
  at: number
}

// One delivery row: on TRIP, VEHICLE reached delivery area ZONE at TIME_MS,
// and was due at DUE_MS.
export interface Delivery {
  trip: string
  vehicle: number
  zone: string
  time_ms: number
  due_ms: number
}

// Whether delivery D reached its area by its due time.
export function OnTime(d: Delivery): boolean {
  return d.time_ms <= d.due_ms
}

// How delivery D met its due time, in a few words that start a label.  A late delivery
// rounds up, so it never reads as zero seconds late.
export function Punctual(d: Delivery): string {
  return OnTime(d) ? 'On time' : `${Math.ceil((d.time_ms - d.due_ms) / 1000)} s late`
}

// The deliveries into one area: how many, and how many of them on time.
export interface AreaCount {
  n: number
  ontime: number
}

export type FleetStatus = 'connecting' | 'waiting' | 'live' | 'offline' | 'failed'

// The distance from one position to the next, in meters, past which the page
// reads the second as a jump rather than a drive
const JUMP_M = 500

// The distance in meters from LAT0, LON0 to LAT1, LON1, all in degrees, by the
// equirectangular approximation that samp_geo uses too.
function DistanceM(lat0: number, lon0: number, lat1: number, lon1: number): number {
  const rad = Math.PI / 180
  const dx = (lon1 - lon0) * rad * Math.cos((lat0 + lat1) * 0.5 * rad)
  const dy = (lat1 - lat0) * rad
  return 6371000 * Math.sqrt(dx * dx + dy * dy)
}

// The URL of the gateway that serves this page: the page's own origin, at
// /.well-known/x2, which the dev server or x2ui's nginx relays.
export function SameOriginGw(): string {
  return `${location.protocol === 'https:' ? 'wss' : 'ws'}://${location.host}/.well-known/x2`
}

// The attributes of ssim tuple TEXT, read as the C++ tools read a tuple,
// with the type under the empty name.
function AttrsOf(text: string): Map<string, string> {
  const tuple = ReadTuple(text)
  return new Map<string, string>([['', tuple.head], ...tuple.attrs])
}

// The ssim tuple that record frame PAYLOAD carries: an SsimMsg, or an SsimMsg
// that a KeyedMsg wraps.  Null for any other record.
function SsimOf(payload: Uint8Array): string | null {
  const view = new DataView(payload.buffer, payload.byteOffset, payload.byteLength)
  const type = payload.length >= 8 ? view.getUint32(0, true) : -1
  let ret: string | null = null
  if (type === x2.x2_Msgtype.SsimMsg) {
    ret = x2.SsimMsg_Decode(view, 0).data
  } else if (type === x2.x2_Msgtype.KeyedMsg) {
    const keyed = x2.KeyedMsg_Decode(view, 0)
    ret = keyed.flags.del ? null : SsimOf(keyed.payload)
  }
  return ret
}

export class Fleet {
  readonly client: Client
  zones = new Map<string, Zone>()
  vehicles = new Map<number, Vehicle>()
  alerts: Alert[] = [] // newest first
  nalert = 0 // alerts read, from the table's first record on, beyond the kept ones
  deliveries: Delivery[] = [] // newest first
  ndelivery = 0 // deliveries read, from the table's first record on
  nontime = 0 // those of them on time
  areas = new Map<string, AreaCount>() // the deliveries into each area, by zone name
  lastDelivery = new Map<number, Delivery>() // each vehicle's newest delivery, by vehicle id
  #opened_ms = Date.now() // when the page opened, in ms of the wall clock
  // when each of the last positions arrived, in ms of the page's clock, for the rate
  arrivals: number[] = []
  status: FleetStatus = 'connecting'
  why = '' // why the page failed, or which stream it waits for
  #pos: StreamRead | null = null
  #table: StreamRead | null = null
  #retry: ReturnType<typeof setTimeout> | undefined
  #listeners: Array<() => void> = []

  // The fleet, on a Client that dials the gateway GW.
  constructor(gw: string = SameOriginGw()) {
    this.client = new Client({ gw, hb: true })
    this.client.on((ev) => this.#event(ev))
  }

  // Call FN after every change of the fleet's fields.  Returns the call that stops it.
  onChange(fn: () => void): () => void {
    this.#listeners = [...this.#listeners, fn]
    return () => {
      this.#listeners = this.#listeners.filter((l) => l !== fn)
    }
  }

  // Dial the gateway.  The first login reads both streams.  After a lost
  // connection the x2cli library reopens them and carries each read on.
  start() {
    this.client.start()
  }

  // Positions per second over the last two seconds, at NOW in ms.
  rate(now: number = performance.now()): number {
    return this.arrivals.filter((t) => t > now - 2000).length / 2
  }

  // Take one event of the Client.
  #event(ev: ClientEvent) {
    if (ev.kind === 'authok' && !this.#pos) {
      this.#read()
    } else if (ev.kind === 'authok' && this.status === 'offline') {
      this.status = 'live'
      this.#notify()
    } else if (ev.kind === 'records' && this.#pos?.fetches.has(this.#sidOf(this.#pos, ev.rid))) {
      for (const m of MessagesOf(ev, this.#sidOf(this.#pos, ev.rid))) {
        this.#position(RawText(m.payload))
      }
      this.#notify()
    } else if (ev.kind === 'records' && this.#table?.fetches.has(this.#sidOf(this.#table, ev.rid))) {
      for (const m of MessagesOf(ev, this.#sidOf(this.#table, ev.rid))) {
        this.#row(SsimOf(m.payload))
      }
      this.#notify()
    } else if (ev.kind === 'disconnected' && this.status !== 'failed') {
      this.status = 'offline'
      this.#notify()
    } else if (ev.kind === 'ended') {
      this.#fail(`the client ended, reason ${ev.reason}`)
    }
  }

  // The stream id whose fetch in READ has request id RID, or -1.
  #sidOf(read: StreamRead, rid: bigint): bigint {
    let ret = -1n
    for (const [sid, fetch] of read.fetches) {
      if (fetch === rid) {
        ret = sid
      }
    }
    return ret
  }

  // Read both streams.  An open the gateway refuses, for a stream that does not
  // exist yet, asks again after RETRY_MS.  The table is read from its first record
  // each time, so what the page counts from it starts over.
  #read() {
    this.#pos?.stop()
    this.#table?.stop()
    clearTimeout(this.#retry)
    this.alerts = []
    this.nalert = 0
    this.deliveries = []
    this.ndelivery = 0
    this.nontime = 0
    this.areas.clear()
    this.lastDelivery.clear()
    let refused = ''
    const onRefused = (path: string) => () => {
      refused = path
    }
    const back = (o: Extract<ClientEvent, { kind: 'opened' }>): [bigint, bigint] => [
      o.eof > o.beg + POS_BACK ? o.eof - POS_BACK : o.beg,
      TAIL,
    ]
    this.#pos = readStream(this.client, POS_PATH, back, new x2.FetchFlags(), onRefused(POS_PATH))
    this.#table = readStream(this.client, TABLE_PATH, (o) => [o.beg, TAIL], new x2.FetchFlags(), onRefused(TABLE_PATH))
    this.status = refused ? 'waiting' : 'live'
    this.why = refused
    this.#watchOpen(this.#pos, POS_PATH)
    this.#watchOpen(this.#table, TABLE_PATH)
    this.#notify()
  }

  // Ask again, after RETRY_MS, for the streams when the gateway refuses READ's
  // open of PATH, or ends it with no stream, as it does for a stream that does
  // not exist yet.
  #watchOpen(read: StreamRead, path: string) {
    const off = this.client.on((ev) => {
      const end = (ev.kind === 'openend' || ev.kind === 'gwerror') && ev.rid === read.open
      if (end) {
        off()
        if (read.fetches.size === 0) {
          this.status = 'waiting'
          this.why = path
          this.#retry = setTimeout(() => this.#read(), RETRY_MS)
          this.#notify()
        }
      } else if (ev.kind === 'disconnected' || ev.kind === 'ended') {
        off()
      }
    })
  }

  // Take one position TEXT off the position stream.  Text that names no vehicle
  // is passed over.
  #position(text: string | null) {
    let pos: { id?: unknown; t?: unknown; lat?: unknown; lon?: unknown; spd?: unknown; to?: unknown; trip?: unknown; due?: unknown } | null = null
    try {
      pos = text ? JSON.parse(text) : null
    } catch {
      pos = null
    }
    if (pos && typeof pos.id === 'number' && typeof pos.lat === 'number' && typeof pos.lon === 'number') {
      const v = this.#vehicle(pos.id)
      // A simulator started again begins each vehicle where it began before,
      // so a vehicle may jump across the city.  Its trail starts again there,
      // since a line across the jump would show a drive that never happened.
      const moved = v.trail.length > 0 ? DistanceM(v.lat, v.lon, pos.lat, pos.lon) : 0
      if (moved > JUMP_M) {
        v.trail = []
      } else if (moved > 0.05) {
        const rad = Math.PI / 180
        v.heading = Math.atan2((pos.lon - v.lon) * Math.cos(pos.lat * rad), pos.lat - v.lat)
      }
      v.spd = typeof pos.spd === 'number' ? pos.spd : v.spd
      v.to = typeof pos.to === 'string' ? pos.to : v.to
      v.trip = typeof pos.trip === 'string' ? pos.trip : ''
      v.due_ms = typeof pos.due === 'number' ? pos.due : 0
      v.lat = pos.lat
      v.lon = pos.lon
      v.time_ms = typeof pos.t === 'number' ? pos.t : v.time_ms
      v.trail.push([pos.lat, pos.lon])
      if (v.trail.length > TRAIL) {
        v.trail.shift()
      }
      const now = performance.now()
      this.arrivals.push(now)
      while (this.arrivals.length > 0 && this.arrivals[0] < now - 2000) {
        this.arrivals.shift()
      }
    }
  }

  // Take one row TEXT off samp_geo's table.  A row of another table, such as
  // the schema and srcpos rows, is passed over.
  #row(text: string | null) {
    const row = text ? AttrsOf(text) : null
    const type = row?.get('') ?? ''
    if (type === 'public.zone') {
      const name = row.get('zone') ?? ''
      this.zones.set(name, { name, lat: Number(row.get('lat')), lon: Number(row.get('lon')), radius_m: Number(row.get('radius_m')) })
    } else if (type === 'public.vehicle') {
      const v = this.#vehicle(Number(row.get('id')))
      v.zone = row.get('zone') ?? ''
      v.row = text ?? ''
      // the position stream moves the vehicle; the table places one whose
      // positions are older than the page's read of them
      if (v.trail.length === 0) {
        v.lat = Number(row.get('lat'))
        v.lon = Number(row.get('lon'))
        v.time_ms = Number(row.get('time_ms'))
      }
    } else if (type === 'public.alert') {
      this.alerts.unshift({
        id: row.get('id') ?? '',
        vehicle: Number(row.get('vehicle')),
        zone: row.get('zone') ?? '',
        kind: row.get('kind') ?? '',
        time_ms: Number(row.get('time_ms')),
        // an alert from before the page opened is history, which the page
        // lists and does not flash
        at: Number(row.get('time_ms')) >= this.#opened_ms - FRESH_MS ? performance.now() : -Infinity,
      })
      this.nalert++
      if (this.alerts.length > NALERT) {
        this.alerts.pop()
      }
    } else if (type === 'public.delivery') {
      const d: Delivery = {
        trip: row.get('trip') ?? '',
        vehicle: Number(row.get('vehicle')),
        zone: row.get('zone') ?? '',
        time_ms: Number(row.get('time_ms')),
        due_ms: Number(row.get('due_ms')),
      }
      const area = this.areas.get(d.zone) ?? { n: 0, ontime: 0 }
      area.n++
      area.ontime += OnTime(d) ? 1 : 0
      this.areas.set(d.zone, area)
      this.ndelivery++
      this.nontime += OnTime(d) ? 1 : 0
      this.lastDelivery.set(d.vehicle, d)
      this.deliveries.unshift(d)
      if (this.deliveries.length > NDELIVERY) {
        this.deliveries.pop()
      }
    }
  }

  // The vehicle of ID, made at its first mention.
  #vehicle(id: number): Vehicle {
    let ret = this.vehicles.get(id)
    if (!ret) {
      ret = { id, lat: 0, lon: 0, time_ms: 0, spd: 0, to: '', trip: '', due_ms: 0, heading: 0, zone: '', row: '', trail: [] }
      this.vehicles.set(id, ret)
    }
    return ret
  }

  // Fail the page for WHY; the first failure stands.
  #fail(why: string) {
    if (this.status !== 'failed') {
      this.status = 'failed'
      this.why = why
      this.#notify()
    }
  }

  #notify() {
    for (const fn of this.#listeners) {
      fn()
    }
  }
}
