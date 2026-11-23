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
// Source: ts/samp_synth/src/icons.ts
//

// The page's icons, as SVG markup on a 24-unit grid, drawn with round caps and
// joins in the current text color.
const Svg = (body: string) =>
  `<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round">${body}</svg>`

export const ICON = {
  play: Svg('<path d="M7 5.8v12.4a1.2 1.2 0 0 0 1.8 1l9.6-6.2a1.2 1.2 0 0 0 0-2l-9.6-6.2a1.2 1.2 0 0 0-1.8 1z" fill="currentColor"/>'),
  stop: Svg('<rect x="6.5" y="6.5" width="11" height="11" rx="2.5" fill="currentColor"/>'),
  live: Svg('<path d="M5 6.5l5.5 5.5L5 17.5M12.5 6.5L18 12l-5.5 5.5"/>'),
  fork: Svg('<circle cx="6.5" cy="5.5" r="2"/><circle cx="6.5" cy="18.5" r="2"/><circle cx="17.5" cy="5.5" r="2"/><path d="M6.5 7.5v9M17.5 7.5c0 5.5-11 3.5-11 9"/>'),
  reset: Svg('<path d="M4.5 12a7.5 7.5 0 1 0 2.2-5.3"/><path d="M4.5 4.5v4h4"/>'),
  kick: Svg('<circle cx="12" cy="12" r="8"/><circle cx="12" cy="12" r="2.5" fill="currentColor"/>'),
  snare: Svg('<ellipse cx="12" cy="8" rx="8" ry="3"/><path d="M4 8v7.5c0 1.7 3.6 3 8 3s8-1.3 8-3V8"/>'),
  hat: Svg('<path d="M12 3.5v3M12 13v7.5"/><ellipse cx="12" cy="8.5" rx="8.5" ry="2"/><ellipse cx="12" cy="12" rx="8.5" ry="2"/>'),
  sawLow: Svg('<path d="M3 17l9-10v10l9-10v10"/>'),
  sawHigh: Svg('<path d="M3 15l4.5-6v6l4.5-6v6l4.5-6v6l4.5-6v6"/>'),
}
