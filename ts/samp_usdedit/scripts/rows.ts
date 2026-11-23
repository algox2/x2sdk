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
// Source: ts/samp_usdedit/scripts/rows.ts
//

// Feed the stage view records of every shape a writer of the view can put there,
// and check that the page skips or draws each one and keeps going:
// 1. Check that rowOf takes a row and returns undefined for text that is not JSON,
//    a JSON scalar, null, and a row whose edit is not a string.
// 2. Place a component, and apply xformOpOrder rows holding a number, null, a
//    number in a list and an object; then an order of the translate, and translate
//    rows holding null and a number.
// 3. Check that update() throws on none of them, and that a good order and
//    translate after them move the component again.
import assert from 'node:assert/strict'
import { Stage, rowOf } from '../src/scene'

const COMP = '/factory/cart_1'

assert.deepEqual(rowOf('{"v":1,"edit":"alice-1"}'), { v: 1, edit: 'alice-1' })
for (const text of ['{', '5', 'null', '"x"', '{"v":1}', '{"v":1,"edit":7}']) {
  assert.equal(rowOf(text), undefined, `rowOf(${text})`)
}

const stage = new Stage()
stage.apply(COMP, { v: 'cart.usda', edit: 'a-0' })
const bad: [string, unknown][] = [
  ['xformOpOrder', 5], ['xformOpOrder', null], ['xformOpOrder', [1]], ['xformOpOrder', { a: 1 }],
  ['xformOpOrder', ['xformOp:translate']], ['xformOp:translate', null], ['xformOp:translate', 5],
]
for (const [prop, v] of bad) {
  stage.apply(`${COMP}.${prop}`, { v, edit: 'a-1' })
  assert.doesNotThrow(() => stage.update(), `${prop} ${JSON.stringify(v)}`)
}
stage.apply(`${COMP}.xformOpOrder`, { v: ['xformOp:translate'], edit: 'a-2' })
stage.apply(`${COMP}.xformOp:translate`, { v: [3, 0, 0], edit: 'a-2' })
stage.update()
assert.equal(stage.comp.get(COMP)!.group.matrix.elements[12], 3)
console.log('rows: ok')
