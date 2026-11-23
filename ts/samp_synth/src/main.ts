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
// Target: tssamp_synth (custom) -- The samp_synth sample: a step sequencer that every browser tab shares over X2
// Source: ts/samp_synth/src/main.ts
//

// The page: the room the URL's hash names (#demo when it names none), its
// grid, and the audio module beside the grid.  Drop the line that makes the
// Audio, and the page is the template alone.
//
// window.synth holds the room and the grid, so the headless check can read the
// pattern each page shows.
import { Audio, LABELS } from './audio'
import { Grid } from './grid'
import { Room } from './room'
import './style.css'

const name = /^[a-z0-9-]{1,40}$/.test(location.hash.slice(1)) ? location.hash.slice(1) : 'demo'
const room = new Room(name)
const panel = document.getElementById('panel')
const grid = new Grid(document.getElementById('grid'), room, LABELS)
new Audio(document.getElementById('audio'), room, (step) => grid.setPlayhead(step))
panel.classList.add('ready')
window.addEventListener('hashchange', () => location.reload())
;(window as unknown as { synth: object }).synth = { room, grid }
room.start()
