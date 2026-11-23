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
// Source: ts/samp_agg/src/chart.ts
//
// The dashboard's two charts, drawn in SVG at the width of their card.
//
// A trend draws one line per series over a row of time buckets.  Its last
// bucket is still filling, so the segment that reaches it is dashed, as an
// analytics tool draws an incomplete period.  Pointing at the chart shows the
// values of the bucket under the pointer.  A bar chart draws one horizontal
// bar per row, with its value in a label at the bar's end.

const SVGNS = 'http://www.w3.org/2000/svg'

// Make the SVG element TAG with ATTRS, holding TEXT.
function Svg(tag: string, attrs: Record<string, string | number> = {}, text = ''): SVGElement {
  const ret = document.createElementNS(SVGNS, tag)
  for (const [k, v] of Object.entries(attrs)) {
    ret.setAttribute(k, String(v))
  }
  ret.textContent = text
  return ret
}

// The ticks of an axis from 0 that reaches at least MAX: about five round steps.
function Ticks(max: number): number[] {
  const top = Math.max(max, 4)
  const raw = top / 5
  const mag = 10 ** Math.floor(Math.log10(raw))
  const step = [1, 2, 2.5, 5, 10].map((m) => m * mag).find((s) => s >= raw) ?? raw
  const ret: number[] = []
  for (let v = 0; v <= top + step * 0.001; v += step) {
    ret.push(Math.round(v * 100) / 100)
  }
  if (ret[ret.length - 1] < top) {
    ret.push(ret[ret.length - 1] + step)
  }
  return ret
}

// One line of a trend: its NAME, its COLOR, and a value per bucket.
export interface Series {
  name: string
  color: string
  values: number[]
}

// Draw a trend in BOX: the SERIES over buckets named by LABELS, the last of
// which is still filling.  HEIGHT is the chart's height in pixels.  Pointing
// at the chart shows a tooltip in TIP.
export function DrawTrend(box: HTMLElement, tip: HTMLElement, labels: string[], series: Series[], height = 260) {
  const width = Math.max(240, box.clientWidth)
  const pad = { l: 40, r: 14, t: 12, b: 58 }
  const max = Math.max(0, ...series.flatMap((s) => s.values))
  const ticks = Ticks(max)
  const top = ticks[ticks.length - 1]
  const n = labels.length
  const x = (i: number) => pad.l + (n <= 1 ? 0 : (i * (width - pad.l - pad.r)) / (n - 1))
  const y = (v: number) => pad.t + (height - pad.t - pad.b) * (1 - v / top)
  const svg = Svg('svg', { width, height, viewBox: `0 0 ${width} ${height}`, class: 'chart' })
  for (const t of ticks) {
    svg.append(Svg('line', { x1: pad.l, x2: width - pad.r, y1: y(t), y2: y(t), class: 'gridline' }))
    svg.append(Svg('text', { x: pad.l - 8, y: y(t) + 4, class: 'ytick' }, String(t)))
  }
  const every = Math.max(1, Math.ceil(n / Math.max(2, Math.floor((width - pad.l) / 64))))
  for (let i = 0; i < n; i++) {
    if ((n - 1 - i) % every === 0) {
      svg.append(Svg('line', { x1: x(i), x2: x(i), y1: height - pad.b, y2: height - pad.b + 4, class: 'xmark' }))
      svg.append(Svg('text', { x: x(i), y: height - pad.b + 16, class: 'xtick', transform: `rotate(-35 ${x(i)} ${height - pad.b + 16})` }, labels[i]))
    }
  }
  for (const s of series) {
    const done = s.values.slice(0, -1).map((v, i) => `${x(i).toFixed(1)},${y(v).toFixed(1)}`)
    if (done.length > 0) {
      svg.append(Svg('polyline', { points: done.join(' '), class: 'line', stroke: s.color }))
    }
    if (n >= 2) {
      const a = s.values[n - 2]
      const b = s.values[n - 1]
      svg.append(Svg('line', { x1: x(n - 2), y1: y(a), x2: x(n - 1), y2: y(b), class: 'line open', stroke: s.color }))
    }
  }
  const cursor = Svg('line', { x1: 0, x2: 0, y1: pad.t, y2: height - pad.b, class: 'cursor' })
  cursor.style.display = 'none'
  svg.append(cursor)
  svg.addEventListener('mousemove', (ev) => {
    const r = svg.getBoundingClientRect()
    const i = Math.max(0, Math.min(n - 1, Math.round(((ev.clientX - r.left - pad.l) / (width - pad.l - pad.r)) * (n - 1))))
    cursor.setAttribute('x1', String(x(i)))
    cursor.setAttribute('x2', String(x(i)))
    cursor.style.display = ''
    tip.replaceChildren()
    const head = document.createElement('div')
    head.className = 'tiphead'
    head.textContent = i === n - 1 ? `${labels[i]} · open window` : labels[i]
    tip.append(head)
    for (const s of series) {
      const row = document.createElement('div')
      row.className = 'tiprow'
      const dot = document.createElement('i')
      dot.style.background = s.color
      const name = document.createElement('span')
      name.textContent = s.name
      const v = document.createElement('b')
      v.textContent = String(s.values[i])
      row.append(dot, name, v)
      tip.append(row)
    }
    tip.style.display = 'block'
    const left = x(i) + 14 + 180 > width ? x(i) - 194 : x(i) + 14
    tip.style.transform = `translate(${left}px, ${pad.t}px)`
  })
  svg.addEventListener('mouseleave', () => {
    cursor.style.display = 'none'
    tip.style.display = 'none'
  })
  box.replaceChildren(svg)
}

// One bar: its NAME, its COLOR and its VALUE.
export interface Bar {
  name: string
  color: string
  value: number
}

// Draw BARS in BOX, one row each, scaled so the largest fills the row.
export function DrawBars(box: HTMLElement, bars: Bar[]) {
  const max = Math.max(1, ...bars.map((b) => b.value))
  box.replaceChildren(
    ...bars.map((b) => {
      const row = document.createElement('div')
      row.className = 'barrow'
      const name = document.createElement('span')
      name.className = 'barname'
      name.textContent = b.name
      const track = document.createElement('div')
      track.className = 'bartrack'
      const fill = document.createElement('div')
      fill.className = 'barfill'
      fill.style.width = `${((b.value / max) * 100).toFixed(1)}%`
      fill.style.background = b.color
      const value = document.createElement('span')
      value.className = 'barvalue'
      value.textContent = String(b.value)
      value.style.background = b.color
      value.style.left = fill.style.width
      // a long bar holds its value at its end; a short one shows it just past the end
      value.classList.toggle('inside', b.value / max > 0.25)
      track.append(fill, value)
      row.append(name, track)
      return row
    }),
  )
}
