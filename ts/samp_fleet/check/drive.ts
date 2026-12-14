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
// Source: ts/samp_fleet/check/drive.ts
//

// Drive the fleet past the open page, and check that the page draws what
// samp_geo computed:
// 1. Open the page in a headless Chrome, and wait until it reads both streams.
// 2. Publish NMSG simulated positions of twelve vehicles over MQTT, as a vehicle
//    would, with mosquitto_pub.  The positions carry event times from the
//    check's start, so they differ from every earlier run's.
// 3. Check that the page holds the seven zones samp_geo writes, with their
//    centers and radii, and draws a circle for each.
// 4. Check that the page holds and draws twelve vehicles, that each one's trail
//    grew, and that it read the last position the simulator printed in this
//    run, with its event time.
// 5. Publish one position of vehicle 1 in tribeca, on a trip to tribeca that
//    this run names, twice.  Check that the page holds one delivery of that
//    trip, lists it in the delivery records, and draws tribeca's bar in the
//    reports.
// 6. Check that the page read at least one alert, and lists it in the feed.
//    The page reads samp_geo's table from its first record, so the alert may
//    come from an earlier run.
//
//   pnpm check [--url http://127.0.0.1:5189/] [--mqtt 127.0.0.1:10007] [--nmsg 600]
//              [--chrome path] [--shot file.png]
//
// The dev server must be up, relaying to a cluster that samp_fleet -start made
// (pnpm dev).  --mqtt names that cluster's MQTT port, which -start prints, and
// --shot saves a screenshot of the page at the end.
import { parseArgs } from 'node:util'
import { execSync } from 'node:child_process'
import path from 'node:path'
import { chromium, type Page } from 'playwright-core'

// the top of the tree, where bin/samp_fleet is
const ROOT = path.resolve(import.meta.dirname, '../../..')

const { values } = parseArgs({
  options: {
    url: { type: 'string', default: 'http://127.0.0.1:5189/' },
    mqtt: { type: 'string', default: '127.0.0.1:10007' },
    nmsg: { type: 'string', default: '600' },
    chrome: { type: 'string' },
    shot: { type: 'string' },
  },
})

// What the page shows: its status, its zones, its vehicles with the length of
// each trail, the number of alerts it read, and what its map and feed draw.
interface Shown {
  status: string
  zones: Array<{ name: string; lat: number; lon: number; radius_m: number }>
  vehicles: Array<{ id: number; lat: number; lon: number; time_ms: number; trail: number }>
  nalert: number
  trips: string[]
  records: number
  bars: string[]
  drawn_zone: string[]
  drawn_vehicle: number
  feed: number
}

// Read what PAGE shows, off window.fleet and the DOM.  The function passed to
// the page names no function of its own, since tsx would wrap it in a helper
// that the page lacks.
async function Read(page: Page): Promise<Shown> {
  return page.evaluate(() => {
    const fleet = (window as unknown as { fleet?: any }).fleet
    return {
      status: fleet ? fleet.status + (fleet.why ? `: ${fleet.why}` : '') : 'loading',
      zones: fleet ? [...fleet.zones.values()] : [],
      vehicles: fleet
        ? [...fleet.vehicles.values()].map((v) => ({ id: v.id, lat: v.lat, lon: v.lon, time_ms: v.time_ms, trail: v.trail.length }))
        : [],
      nalert: fleet ? fleet.nalert : 0,
      trips: fleet ? fleet.deliveries.map((d) => d.trip) : [],
      records: document.querySelectorAll('.record').length,
      bars: Array.from(document.querySelectorAll('.bar')).map((e) => (e as Element).getAttribute('data-zone')),
      drawn_zone: Array.from(document.querySelectorAll('.zone')).map((e) => (e as Element).getAttribute('data-zone')),
      drawn_vehicle: document.querySelectorAll('.vehicle').length,
      feed: document.querySelectorAll('.alert').length,
    }
  })
}

// Wait until PRED holds of what PAGE shows, for at most MS milliseconds.
async function Until(page: Page, what: string, pred: (s: Shown) => boolean, ms = 15000): Promise<Shown> {
  const end = Date.now() + ms
  let s = await Read(page)
  while (!pred(s) && Date.now() < end) {
    await page.waitForTimeout(200)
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
  console.log(`samp_fleet.check  ok:Y  ${what}`)
}

const browser = await chromium.launch(values.chrome ? { executablePath: values.chrome } : { channel: 'chrome' })
try {
  const page = await browser.newPage({ viewport: { width: 1000, height: 700 } })
  page.on('pageerror', (e) => console.log(`page error: ${e.message}`))
  await page.goto(values.url)
  await Until(page, 'the page reads both streams', (s) => s.status === 'live')

  const [host, port] = values.mqtt.split(':')
  const t0 = Date.now()
  const sim = execSync(`bin/samp_fleet -sim -nvehicle:12 -rate:200 -nmsg:${values.nmsg} -t0_ms:${t0}`, { cwd: ROOT, encoding: 'utf-8' })
  execSync(`mosquitto_pub -l -h ${host} -p ${port} -t public/fleet/pos`, { input: sim })
  const last = sim.trim().split('\n').map((l) => JSON.parse(l))
  const want = new Map<number, { lat: number; lon: number; t: number }>()
  for (const p of last) {
    want.set(p.id, { lat: p.lat, lon: p.lon, t: p.t })
  }

  const s = await Until(
    page,
    'the page reads the last position of every vehicle in this run',
    (s) => s.vehicles.length >= 12 && [...want].every(([id, p]) => s.vehicles.some((v) => v.id === id && v.lat === p.lat && v.lon === p.lon && v.time_ms === p.t)),
  )
  const zones = JSON.stringify(s.zones.map((z) => [z.name, z.lat, z.lon, z.radius_m]).sort())
  const want_zones = [
    ['battery', 40.702, -74.0179, 300],
    ['chinatown', 40.7164, -73.9965, 300],
    ['depot', 40.7128, -74.006, 300],
    ['financial', 40.7074, -74.0131, 300],
    ['seaport', 40.7074, -74.0036, 300],
    ['soho', 40.7236, -74.0036, 300],
    ['tribeca', 40.7182, -74.0084, 300],
  ]
  Check(zones === JSON.stringify(want_zones), `the page holds the seven zones samp_geo writes: ${zones}`)
  Check(JSON.stringify([...s.drawn_zone].sort()) === JSON.stringify(want_zones.map((z) => z[0])), 'the map draws a circle for each zone')
  Check(s.drawn_vehicle === s.vehicles.length, `the map draws each of the ${s.vehicles.length} vehicles`)
  Check(s.vehicles.every((v) => v.trail > 1), 'each vehicle has a trail')
  const trip = `check-${t0}`
  const arrive = JSON.stringify({ id: 1, t: t0 + 60000, lat: 40.7182, lon: -74.0084, to: 'tribeca', trip, due: t0 + 90000 })
  execSync(`mosquitto_pub -l -h ${host} -p ${port} -t public/fleet/pos`, { input: `${arrive}\n${arrive}\n` })
  const d = await Until(page, 'the page reads the delivery of this run', (s) => s.trips.includes(trip) && s.records > 0)
  Check(d.trips.filter((t) => t === trip).length === 1, `the page holds one delivery of trip ${trip}`)
  Check(d.bars.includes('tribeca'), 'the reports draw the bar of tribeca')
  const a = await Until(page, 'the page reads an alert', (s) => s.nalert > 0 && s.feed > 0)
  Check(a.feed > 0, `the feed lists the alerts: ${a.nalert} read`)
  if (values.shot) {
    await page.screenshot({ path: values.shot })
  }
} finally {
  await browser.close()
}
