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
// Source: ts/samp_fleet/src/main.ts
//

// The page: the fleet read from its two streams, the map that draws it, and
// the two panels over the map.  In a wide tile the sheet covers the map's left
// side and the counts its right side; in a narrow one the sheet covers the
// bottom.  The map keeps its view of the city clear of them.
//
// window.fleet holds the fleet, so the headless check can read what the page
// knows.
import { Fleet } from './fleet'
import { FleetMap } from './map'
import { Sheet } from './sheet'
import './style.css'

const fleet = new Fleet()
const mapEl = document.getElementById('map')
const sheetEl = document.getElementById('sheet')
const sideEl = document.getElementById('stats')
const map = new FleetMap(mapEl, fleet)
new Sheet(sheetEl, sideEl, fleet, map)
let fitted = false
new ResizeObserver(() => {
  const wide = mapEl.clientWidth >= 720
  map.inset = wide ? { left: sheetEl.offsetWidth + 24, right: sideEl.offsetWidth + 24, bottom: 0 } : { left: 0, right: 0, bottom: sheetEl.offsetHeight }
  if (!fitted) {
    fitted = true
    map.fitCity()
  }
}).observe(document.body)
;(window as unknown as { fleet: Fleet }).fleet = fleet
fleet.start()
