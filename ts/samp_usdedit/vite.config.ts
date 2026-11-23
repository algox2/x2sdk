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
// Source: ts/samp_usdedit/vite.config.ts
//

import { defineConfig } from 'vite'
import path from 'node:path'

// The viewer imports the wire layer and the generated codecs from beside this
// package, and serves the geometry that py/samp_usdedit/export.py wrote as static
// files.  The geometry derives from the scene that py/samp_usdedit/factory.py
// writes, so it lives under temp/ unless $USDEDIT_WEB names another place.
// Every URL of a built bundle is relative, so x2ui's nginx serves the page and its
// geometry at /demo/usdedit/, and the page dials the gateway on that origin.
export default defineConfig({
  base: './',
  resolve: {
    alias: {
      '@lib': path.resolve(__dirname, '../lib_x2cli/index.ts'),
      '@gen': path.resolve(__dirname, '../gen'),
    },
  },
  publicDir: process.env.USDEDIT_WEB ?? path.resolve(__dirname, '../../temp/samp_usdedit/web'),
  server: {
    strictPort: true,
    host: '127.0.0.1',
    port: Number(process.env.USDEDIT_PORT ?? 5180),
    fs: { allow: [path.resolve(__dirname, '..')] },
    // the page reaches the gateway's WebSocket and REST through this server, so a browser needs this one port
    proxy: {
      '/.well-known/x2': { target: process.env.USDEDIT_GW ?? 'http://127.0.0.1:10003', ws: true },
      '/api/': { target: process.env.USDEDIT_GW ?? 'http://127.0.0.1:10003' },
    },
  },
})
