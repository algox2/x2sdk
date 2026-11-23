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
// Source: ts/samp_usdedit/src/scene.ts
//

// The scene as three.js draws it: one group per component, holding the meshes
// that py/samp_usdedit/export.py wrote.
// The view holds one row per USD path.  A component's prim path says that the
// component exists, and a property path holds one attribute's composed value: an
// xformOp, the xformOpOrder or the visibility of a prim at or above a component.
// The page works out each prim's local transform from its xformOps as USD does,
// and a group's matrix is the product of the local transforms from the top prim
// down, the component's world transform.  The root turns the Z-up USD world into
// three.js's Y-up one.
import * as THREE from 'three'
import { NavGraph, type Nav } from './nav'

// One row of /public/samp_usdedit/view, as the composer publishes it: the value V
// that its key composes to, and EDIT, the id <writer>-<n> of the event that last
// moved it.
export interface Row {
  v: unknown
  edit: string
}

// The author of the edit with id EDIT: its writer up to the first -, since a
// writer's name holds none.
export function authorOf(edit: string): string {
  const cut = edit.indexOf('-')
  return cut < 0 ? edit : edit.slice(0, cut)
}

// The row that TEXT, a view record's value, holds, or undefined when it is no row:
// not JSON, or not an object whose edit is a string.
export function rowOf(text: string): Row | undefined {
  let row: unknown
  try {
    row = JSON.parse(text)
  } catch {
    row = undefined
  }
  const ok = typeof row === 'object' && row !== null && typeof (row as Row).edit === 'string'
  return ok ? (row as Row) : undefined
}

// A prim at or above a component: its xformOps by attribute name, its
// xformOpOrder, its visibility token, and the transform and visibility it ends
// with in the world.
interface Prim {
  path: string
  parent: Prim | null
  child: Set<Prim>
  op: Map<string, unknown>
  order: string[]
  vis: string
  world: THREE.Matrix4
  visible: boolean
}

// The prim path of the view key KEY and the property it names, empty for a prim key.
export function splitKey(key: string): [string, string] {
  const dot = key.indexOf('.', key.lastIndexOf('/'))
  return dot < 0 ? [key, ''] : [key.slice(0, dot), key.slice(dot + 1)]
}

// The matrix of the xformOp of TYPE, such as translate or rotateXYZ, with value V,
// as USD defines it.  A rotation takes degrees, and rotateXYZ turns about X first.
// A value of another shape than the op takes makes the identity.
function opMatrix(type: string, v: unknown): THREE.Matrix4 {
  const m = new THREE.Matrix4()
  const a = v as number[]
  const rad = THREE.MathUtils.degToRad
  // how many numbers the op takes, 0 for a single number
  const n = /^rotate[XYZ]$/.test(type) ? 0 : type === 'orient' ? 4 : type === 'transform' ? 16 : 3
  const shaped = n === 0 ? typeof v === 'number'
    : Array.isArray(v) && v.length === n && v.every((x) => typeof x === 'number')
  if (!shaped) {
    // a bad row then moves nothing, and the page keeps drawing
  } else if (type === 'translate') {
    m.makeTranslation(a[0], a[1], a[2])
  } else if (type === 'scale') {
    m.makeScale(a[0], a[1], a[2])
  } else if (type === 'rotateX') {
    m.makeRotationX(rad(v as number))
  } else if (type === 'rotateY') {
    m.makeRotationY(rad(v as number))
  } else if (type === 'rotateZ') {
    m.makeRotationZ(rad(v as number))
  } else if (/^rotate[XYZ]{3}$/.test(type)) {
    // three.js names first the axis it turns about last, so its order is USD's reversed
    const order = type.slice(6).split('').reverse().join('') as THREE.EulerOrder
    m.makeRotationFromEuler(new THREE.Euler(rad(a[0]), rad(a[1]), rad(a[2]), order))
  } else if (type === 'orient') {
    m.makeRotationFromQuaternion(new THREE.Quaternion(a[1], a[2], a[3], a[0]))
  } else if (type === 'transform') {
    m.fromArray(a)
  }
  return m
}

// The local transform that ORDER, an xformOpOrder, makes of the xformOps OP, and
// whether the order resets the transform stack, which leaves out the parent's.
function localOf(order: string[], op: Map<string, unknown>): [THREE.Matrix4, boolean] {
  const m = new THREE.Matrix4()
  let reset = false
  for (const name of order) {
    if (name === '!resetXformStack!') {
      reset = true
      m.identity()
      continue
    }
    const invert = name.startsWith('!invert!')
    const attr = invert ? name.slice(8) : name
    const v = op.get(attr)
    if (v === undefined) continue
    const one = opMatrix(attr.split(':')[1], v)
    if (invert) one.invert()
    m.multiply(one)
  }
  return [m, reset]
}

interface MeshEntry {
  name: string
  geom: string
  xf: number[]
  color: number[]
}

interface Manifest {
  upAxis: string
  components: Record<string, MeshEntry[]>
  // each geometry's byte offset in geom.bin, point count and triangle index count
  geoms: Record<string, [number, number, number]>
}

// A placed component: its path, and the group that holds its meshes.
export interface Comp {
  path: string
  group: THREE.Group
}

export class Stage {
  root = new THREE.Group()
  comp = new Map<string, Comp>()
  // the carts' map of the floor, drawn just above it
  nav: NavGraph | null = null
  private manifest: Manifest | null = null
  private pack: ArrayBuffer | null = null
  private geom = new Map<string, THREE.BufferGeometry>()
  // the prims at and above the components, and the prims whose transform or
  // visibility must be worked out again
  private prim = new Map<string, Prim>()
  private moved = new Set<Prim>()

  // Load the manifest and the geometry pack beside it, and turn the root to make
  // the stage's up axis three.js's.
  async load(dir: string) {
    const [m, pack] = await Promise.all([fetch(`${dir}manifest.json`), fetch(`${dir}geom.bin`)])
    this.manifest = (await m.json()) as Manifest
    this.pack = await pack.arrayBuffer()
    if (this.manifest.upAxis === 'Z') this.root.rotation.x = -Math.PI / 2
    const nav = await fetch(`${dir}nav.json`).then((r) => (r.ok ? r.json() : null)).catch(() => null)
    if (nav) {
      this.nav = new NavGraph(nav as Nav)
      this.root.add(this.nav.lines)
    }
  }

  // The geometry with id GID, made once from its slice of the pack.
  private geometry(gid: string): THREE.BufferGeometry {
    let ret = this.geom.get(gid)
    if (!ret) {
      const [off, npoint, ntri] = this.manifest!.geoms[gid]
      ret = new THREE.BufferGeometry()
      ret.setAttribute('position', new THREE.BufferAttribute(new Float32Array(this.pack!, off, npoint * 3), 3))
      ret.setIndex(new THREE.BufferAttribute(new Uint32Array(this.pack!, off + npoint * 12, ntri), 1))
      ret.computeVertexNormals()
      this.geom.set(gid, ret)
    }
    return ret
  }

  // Make the component at PATH, with the meshes the manifest lists for it.
  private add(path: string) {
    const group = new THREE.Group()
    group.matrixAutoUpdate = false
    for (const e of this.manifest?.components[path] ?? []) {
      const color = new THREE.Color(e.color[0], e.color[1], e.color[2])
      const mesh = new THREE.Mesh(this.geometry(e.geom), new THREE.MeshStandardMaterial({ color, side: THREE.DoubleSide }))
      mesh.matrixAutoUpdate = false
      mesh.matrix.fromArray(e.xf)
      group.add(mesh)
    }
    this.comp.set(path, { path, group })
    this.root.add(group)
    this.moved.add(this.primAt(path))
  }

  // Apply ROW, the view row under KEY, or the delete of KEY when ROW is null.  A
  // prim key makes or removes a component, and an xformOp, xformOpOrder or
  // visibility row moves the prim it names and the components under it at the
  // next update.
  apply(key: string, row: Row | null) {
    const v = row === null ? undefined : row.v
    const [path, prop] = splitKey(key)
    if (prop === '') {
      const c = this.comp.get(path)
      if (v === undefined && c) {
        // each mesh owns its material, and shares its geometry with other components
        for (const m of c.group.children) ((m as THREE.Mesh).material as THREE.Material).dispose()
        this.root.remove(c.group)
        this.comp.delete(path)
      } else if (v !== undefined && !c) {
        this.add(path)
      }
      return
    }
    const p = this.primAt(path)
    if (prop === 'xformOpOrder') {
      // an order that is not a list of names moves nothing, so a bad row stops no page
      const names = Array.isArray(v) && v.every((n) => typeof n === 'string')
      p.order = names ? (v as string[]) : []
    } else if (prop.startsWith('xformOp:')) {
      if (v === undefined) {
        p.op.delete(prop)
      } else {
        p.op.set(prop, v)
      }
    } else if (prop === 'visibility') {
      p.vis = v === undefined ? 'inherited' : (v as string)
    }
    this.moved.add(p)
  }

  // The prim at PATH, made with its ancestors the first time a row names it.
  private primAt(path: string): Prim {
    let p = this.prim.get(path)
    if (!p) {
      const cut = path.lastIndexOf('/')
      const parent = cut > 0 ? this.primAt(path.slice(0, cut)) : null
      p = { path, parent, child: new Set(), op: new Map(), order: [], vis: 'inherited',
            world: new THREE.Matrix4(), visible: true }
      parent?.child.add(p)
      this.prim.set(path, p)
    }
    return p
  }

  // Where the component at PATH stands in USD world space, or null when there is none.
  originOf(path: string): number[] | null {
    const c = this.comp.get(path)
    return c ? new THREE.Vector3().setFromMatrixPosition(c.group.matrix).toArray() : null
  }

  // Work out again the world transform and visibility of every prim that a row
  // moved and of the prims under it, and place the components among them.
  update() {
    if (this.moved.size === 0) return
    const top = [...this.moved].filter((p) => {
      for (let q = p.parent; q; q = q.parent) if (this.moved.has(q)) return false
      return true
    })
    this.moved.clear()
    for (const p of top) this.place(p)
  }

  // Work out P's world transform and visibility from its parent's, then do the
  // same for every prim under it.
  private place(p: Prim) {
    const [local, reset] = localOf(p.order, p.op)
    p.world = reset || !p.parent ? local : p.parent.world.clone().multiply(local)
    p.visible = p.vis !== 'invisible' && (p.parent?.visible ?? true)
    const c = this.comp.get(p.path)
    if (c) {
      c.group.matrix.copy(p.world)
      c.group.matrixWorldNeedsUpdate = true
      c.group.visible = p.visible
      this.nav?.place(p.path, p.world, p.visible)
    }
    for (const q of p.child) this.place(q)
  }
}
