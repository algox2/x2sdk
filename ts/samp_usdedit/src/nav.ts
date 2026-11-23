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
// Target: samp_usdedit (custom) -- The samp_usdedit sample: carts and visitors edit one USD warehouse through X2
// Source: ts/samp_usdedit/src/nav.ts
//

// The carts' map of the floor, drawn as a graph: a node every second cell of the
// grid that py/samp_usdedit/grid.py wrote, and an edge to the node east and north
// of it when both nodes and the cell between them are free.  An edge turns red
// while a cart or a box on the floor covers one of its cells, and green when the
// last of them leaves.
import * as THREE from 'three'

// The map that grid.py wrote: the corner X0, Y0 and the side CELL of its cells in
// meters, its size NX by NY, FREE, a '1' for each cell where a cart's middle may
// stand, row after row from the south, UNDER, a '1' for each cell under a fixed
// part, HIGH, the height in meters that a cart with a box reaches, a cart's length
// and width, and each box's width and depth by path.
export interface Nav {
  x0: number
  y0: number
  cell: number
  nx: number
  ny: number
  free: string
  under?: string
  high?: number
  cart?: [number, number]
  boxes?: Record<string, [number, number, number]>
}

// The ground under a box of SIZE, a width, a depth and a height, whose world
// transform M puts the middle of its bottom at its origin: the smallest rectangle
// along one of the box's axes that holds its corners projected onto the floor, as
// its middle X, Y, its half sizes A and B, its heading H in radians, and the
// height LOW of the box's lowest corner.
export function footprint(m: ArrayLike<number>, size: [number, number, number]) {
  const pts: [number, number, number][] = []
  for (const sx of [-0.5, 0.5])
    for (const sy of [-0.5, 0.5])
      for (const sz of [0, 1]) {
        const x = sx * size[0]
        const y = sy * size[1]
        const z = sz * size[2]
        pts.push([m[0] * x + m[4] * y + m[8] * z + m[12], m[1] * x + m[5] * y + m[9] * z + m[13], m[2] * x + m[6] * y + m[10] * z + m[14]])
      }
  let best = { area: Infinity, x: m[12], y: m[13], a: 0, b: 0, h: 0 }
  for (const k of [0, 4, 8]) {
    if (Math.hypot(m[k], m[k + 1]) < 1e-6) continue
    const h = Math.atan2(m[k + 1], m[k])
    const c = Math.cos(h)
    const s = Math.sin(h)
    const u = pts.map((p) => p[0] * c + p[1] * s)
    const v = pts.map((p) => -p[0] * s + p[1] * c)
    const [u0, u1, v0, v1] = [Math.min(...u), Math.max(...u), Math.min(...v), Math.max(...v)]
    const area = (u1 - u0) * (v1 - v0)
    if (area < best.area) {
      const mu = (u0 + u1) / 2
      const mv = (v0 + v1) / 2
      best = { area, x: mu * c - mv * s, y: mu * s + mv * c, a: (u1 - u0) / 2, b: (v1 - v0) / 2, h }
    }
  }
  return { x: best.x, y: best.y, a: best.a, b: best.b, h: best.h, low: Math.min(...pts.map((p) => p[2])) }
}

const GREEN = [0.25, 0.8, 0.45]
const RED = [0.95, 0.2, 0.2]

export class NavGraph {
  lines: THREE.LineSegments
  private nav: Nav
  private color: Float32Array
  // the edges that touch each cell, and how many parts cover each cell
  private edgesOf = new Map<number, number[]>()
  private count: Uint16Array
  // the cells that each part covers now, by path
  private covers = new Map<string, number[]>()
  private edgeCells: number[][] = []

  constructor(nav: Nav) {
    this.nav = nav
    this.count = new Uint16Array(nav.nx * nav.ny)
    const free = (i: number, j: number) => i < nav.nx && j < nav.ny && nav.free[j * nav.nx + i] === '1'
    const mid = (i: number) => nav.x0 + (i + 0.5) * nav.cell
    const midY = (j: number) => nav.y0 + (j + 0.5) * nav.cell
    const pos: number[] = []
    for (let j = 0; j < nav.ny; j += 2) {
      for (let i = 0; i < nav.nx; i += 2) {
        if (!free(i, j)) continue
        for (const [di, dj] of [[1, 0], [0, 1]]) {
          if (!free(i + di, j + dj) || !free(i + 2 * di, j + 2 * dj)) continue
          const cells = [0, 1, 2].map((s) => (j + s * dj) * nav.nx + i + s * di)
          const e = this.edgeCells.length
          this.edgeCells.push(cells)
          for (const c of cells) {
            const list = this.edgesOf.get(c) ?? []
            list.push(e)
            this.edgesOf.set(c, list)
          }
          pos.push(mid(i), midY(j), 0.02, mid(i + 2 * di), midY(j + 2 * dj), 0.02)
        }
      }
    }
    this.color = new Float32Array(pos.length)
    for (let k = 0; k < pos.length; k += 3) this.color.set(GREEN, k)
    const geom = new THREE.BufferGeometry()
    geom.setAttribute('position', new THREE.Float32BufferAttribute(pos, 3))
    geom.setAttribute('color', new THREE.BufferAttribute(this.color, 3))
    this.lines = new THREE.LineSegments(geom, new THREE.LineBasicMaterial({ vertexColors: true, transparent: true, opacity: 0.85 }))
    this.lines.renderOrder = 1
    // the map button shows it
    this.lines.visible = false
  }

  // Take the part at PATH, whose world transform is WORLD and which shows when
  // VISIBLE, as covering the cells under its footprint: a cart always, a box while
  // its lowest corner stands below HIGH and its middle off every fixed part.
  // Other parts cover nothing.
  place(path: string, world: THREE.Matrix4, visible: boolean) {
    const m = world.elements
    if (path.startsWith('/factory/cart_')) {
      const size = this.nav.cart
      if (size) this.cover(path, visible ? this.under(m[12], m[13], Math.atan2(m[1], m[0]), size[0] / 2, size[1] / 2) : [])
      return
    }
    const size = this.nav.boxes?.[path]
    if (!size) return
    const f = footprint(m, size)
    const onFloor = f.low < (this.nav.high ?? 0.1) && !this.overFixed(f.x, f.y)
    this.cover(path, visible && onFloor ? this.under(f.x, f.y, f.h, f.a, f.b) : [])
  }

  // Whether the point X, Y stands over a fixed part, by the map's UNDER cells.
  private overFixed(x: number, y: number): boolean {
    const { x0, y0, cell, nx, ny, under } = this.nav
    const i = Math.min(Math.max(Math.floor((x - x0) / cell), 0), nx - 1)
    const j = Math.min(Math.max(Math.floor((y - y0) / cell), 0), ny - 1)
    return under?.[j * nx + i] === '1'
  }

  // The cells whose middles lie within half a cell of the rectangle of half sizes
  // A by B around X, Y, turned by H radians.
  private under(x: number, y: number, h: number, a: number, b: number): number[] {
    const { x0, y0, cell, nx, ny } = this.nav
    const r = Math.hypot(a, b) + cell
    const c = Math.cos(h)
    const s = Math.sin(h)
    const out: number[] = []
    for (let j = Math.max(0, Math.floor((y - r - y0) / cell)); j <= Math.min(ny - 1, Math.floor((y + r - y0) / cell)); j++) {
      for (let i = Math.max(0, Math.floor((x - r - x0) / cell)); i <= Math.min(nx - 1, Math.floor((x + r - x0) / cell)); i++) {
        const dx = x0 + (i + 0.5) * cell - x
        const dy = y0 + (j + 0.5) * cell - y
        if (Math.abs(dx * c + dy * s) <= a + cell / 2 && Math.abs(-dx * s + dy * c) <= b + cell / 2) out.push(j * nx + i)
      }
    }
    return out
  }

  // Make CELLS the cells that the part at PATH covers, and color again every edge
  // whose cells changed.
  private cover(path: string, cells: number[]) {
    const old = this.covers.get(path) ?? []
    if (old.length === 0 && cells.length === 0) return
    for (const c of old) this.count[c]--
    for (const c of cells) this.count[c]++
    if (cells.length) {
      this.covers.set(path, cells)
    } else {
      this.covers.delete(path)
    }
    const edges = new Set<number>()
    for (const c of [...old, ...cells]) for (const e of this.edgesOf.get(c) ?? []) edges.add(e)
    for (const e of edges) {
      const rgb = this.edgeCells[e].some((c) => this.count[c] > 0) ? RED : GREEN
      this.color.set(rgb, e * 6)
      this.color.set(rgb, e * 6 + 3)
    }
    if (edges.size) this.lines.geometry.getAttribute('color').needsUpdate = true
  }
}
