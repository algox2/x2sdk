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
// Source: ts/samp_fleet/vite.config.ts
//

// The page dials the gateway on its own origin, at /.well-known/x2, as x2ui
// does.  In dev this server relays that path to the gateway's HTTP port, which
// FLEET_GW names as host:port, or else the first http gateway that
// `bin/x2cfg -p` prints for the instance X2INITDIR names.  A built bundle is
// served by whatever relays the same path, x2ui's nginx under /demo/fleet/
// among them, so every URL in it is relative.
import { defineConfig } from 'vite'
import { spawnSync } from 'node:child_process'
import path from 'node:path'

const ROOT = path.resolve(__dirname, '../..')

// The gateway to relay to, as http://host:port, or null when none is known.
function Gateway(): string | null {
  let ret: string | null = process.env.FLEET_GW ? `http://${process.env.FLEET_GW}` : null
  if (ret === null) {
    const res = spawnSync('bin/x2cfg', ['-p'], { cwd: ROOT, encoding: 'utf-8' })
    const vars = new Map<string, string>()
    for (const line of (res.status === 0 ? res.stdout : '').split('\n')) {
      const m = /^([a-z0-9_]+)=(.*)$/.exec(line)
      if (m) {
        vars.set(m[1], m[2])
      }
    }
    const port = [...vars.keys()].map((k) => /^http(\d+)port$/.exec(k)).find(Boolean)
    if (port) {
      const ip = vars.get(`http${port[1]}netctrlip`) || vars.get(`http${port[1]}ip`) || '127.0.0.1'
      ret = `http://${ip}:${vars.get(port[0])}`
    }
  }
  return ret
}

export default defineConfig(({ command }) => {
  const gw = command === 'serve' ? Gateway() : null
  if (command === 'serve') {
    console.log(gw ? `samp_fleet: relaying /.well-known/x2 to ${gw}` : 'samp_fleet: no gateway; set FLEET_GW=host:port or X2INITDIR')
  }
  return {
    base: './',
    server: {
      strictPort: true,
      host: '127.0.0.1',
      port: Number(process.env.FLEET_PORT ?? 5189),
      fs: { allow: [path.resolve(__dirname, '..')] },
      proxy: gw ? { '/.well-known/x2': { target: gw, ws: true, changeOrigin: true } } : undefined,
    },
    build: { target: 'esnext' },
  }
})
