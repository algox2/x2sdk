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
// Target: tslib_x2cli (custom) -- The TypeScript client of X2: the x2cli library, its loop, its tools and its tests
// Source: ts/x2cli/vitest.config.ts
//

import { defineConfig } from 'vitest/config'
import path from 'node:path'

// The SDK's own suite: the x2cli library of lib_x2cli, called with the
// gateway's frames, and tsx2read and tsx2write against a gateway that a test
// serves on a loopback port.  It needs nothing but Node and this package's
// install.  atf_comp runs it as x2.X2cliUnit, passing the atf reporter on the
// command line, so `pnpm test` keeps vitest's default output for a
// contributor.
export default defineConfig({
  test: {
    environment: 'node',
    include: ['__tests__/**/*.test.ts'],
    testTimeout: 10000,
    // A fixed worker count keeps the suite inside a container's task limit
    // (ts/x2ui/vitest.config.ts).
    maxWorkers: 16,
    // Coverage is off by default; `vitest run --coverage` enables it, and the
    // coverage cijob's ts_cov citest runs it so (ts/x2ui/vitest.config.ts).
    coverage: {
      provider: 'v8',
      reportsDirectory: '../../temp/cov',
      clean: false,
      // The report names its files from the repo root, ts/lib_x2cli/index.ts,
      // since a path out of this package through `..` maps to no repository
      // file in the MR coverage view.
      reporter: [
        'text-summary',
        ['cobertura', { file: 'cobertura-x2cli.xml', projectRoot: path.resolve(__dirname, '../..') }],
      ],
      // The tools run in child processes, outside V8's view, so the report
      // covers lib_x2cli, the port of lib_x2prot included.
      allowExternal: true,
      include: [path.resolve(__dirname, '../lib_x2cli') + '/**'],
    },
  },
})
