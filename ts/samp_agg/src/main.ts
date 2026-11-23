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
// Target: tssamp_agg (custom) -- The samp_agg page: click buttons, and the counts samp_agg makes of each window
// Source: ts/samp_agg/src/main.ts
//

// The page: the click counter, read from its two streams, and its view.
//
// window.counter holds the counter, so the headless check can read what the
// page knows.
import { Counter } from './clicks'
import { CounterView } from './view'
import './style.css'

const counter = new Counter()
new CounterView(document.getElementById('app'), counter)
;(window as unknown as { counter: Counter }).counter = counter
counter.start()
