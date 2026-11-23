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
// Source: ts/samp_fleet/src/city.ts
//
// The city the simulated vehicles drive in, and the map's coordinates.
//
// samp_fleet -sim moves each vehicle along a grid of streets.  One street runs
// east-west every BLOCK_M meters north of the center, and one runs north-south
// every BLOCK_M meters east of it, out to EDGE_M meters each way.  The three
// numbers here are the simulator's own, so the map draws the streets that the
// vehicles drive on (txt/rule/samp_fleet.md).
//
// The map works in meters east and north of the center.  The simulator converts
// degrees to meters with the center's scale everywhere, and so does the page.

// the center of the city, lower Manhattan, in degrees
export const CENTER_LAT = 40.7128
export const CENTER_LON = -74.006
// the spacing of the streets, and how far from the center they reach, in meters
export const BLOCK_M = 200
export const EDGE_M = 1600

const M_PER_LAT = 111320
const M_PER_LON = 111320 * Math.cos((CENTER_LAT * Math.PI) / 180)

// A point in meters east and north of the center.
export interface Pt {
  e: number
  n: number
}

// The point at LAT, LON in degrees.
export function ToPt(lat: number, lon: number): Pt {
  return { e: (lon - CENTER_LON) * M_PER_LON, n: (lat - CENTER_LAT) * M_PER_LAT }
}

// how many streets the grid has on each side of the center: street I, from
// -NSTREET to NSTREET, runs I * BLOCK_M meters from it
export const NSTREET = EDGE_M / BLOCK_M

// The kind of street I: the ring road at the edge, an avenue every fourth
// street, or a side street.
export function StreetKind(i: number): 'ring' | 'avenue' | 'street' {
  return Math.abs(i) === NSTREET ? 'ring' : i % 4 === 0 ? 'avenue' : 'street'
}

const AVENUE_NAME = ['Harbor Ave', 'Market Ave', 'Union Ave', 'Central Ave', 'Park Ave', 'Mill Ave', 'Ferry Ave']
const ORDINAL = ['th', 'st', 'nd', 'rd', 'th', 'th', 'th', 'th', 'th', 'th']

// The name of the north-south street at index I, counted east of the center.
export function NorthSouthName(i: number): string {
  return i === -NSTREET ? 'West Shore Hwy' : i === NSTREET ? 'East Shore Hwy' : i % 4 === 0 ? AVENUE_NAME[(i + NSTREET) / 4] : `${Ordinal(i + NSTREET + 1)} Ave`
}

// The name of the east-west street at index J, counted north of the center.
export function EastWestName(j: number): string {
  return j === -NSTREET ? 'Battery Pkwy' : j === NSTREET ? 'North Pkwy' : `${Ordinal(j + NSTREET + 1)} St`
}

// N with its English ordinal suffix: 1st, 2nd, 11th, 23rd.
function Ordinal(n: number): string {
  const teen = n % 100 >= 11 && n % 100 <= 13
  return `${n}${teen ? 'th' : ORDINAL[n % 10]}`
}

// A random number in [0,1) that depends only on A and B, so the map draws the
// same parks and buildings on every load.
export function Hash01(a: number, b: number): number {
  let x = (Math.imul(a | 0, 73856093) ^ Math.imul(b | 0, 19349663)) >>> 0
  x = Math.imul(x ^ (x >>> 15), 2246822519) >>> 0
  x = Math.imul(x ^ (x >>> 13), 3266489917) >>> 0
  return ((x ^ (x >>> 16)) >>> 0) / 4294967296
}
