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
// Target: napix2 (so) -- Node-API addon: an X2 client built on lib_x2cli, run from libuv
// Exceptions: yes
// Source: ts/napix2/index.mjs
//
// The package @algox2/x2: the napix2 addon, which is lib_x2cli loaded into Node,
// and the conveniences a program reaches for over it.  load() loads the addon once
// per process; records() iterates a Reader's records; publishAll() publishes an
// iterable and waits for room as a Node stream's writer does.  The types are in
// index.d.mts.

import process from "node:process";
import path from "node:path";
import { fileURLToPath } from "node:url";

let addon = null;
let addonFile = null;

// Return the napix2 addon, loaded once per process.  ADDON_FILE names the addon file;
// without it, the NAPIX2 environment variable, else lib/napix2.so two directories
// above this file, where the SDK and the build tree place it.
export function load(addon_file) {
    if (!addon) {
        const file = addon_file !== undefined ? addon_file
            : process.env.NAPIX2 !== undefined ? process.env.NAPIX2
            // a path built at run time, which a bundler (Next.js) takes for no asset
            : path.resolve(path.dirname(fileURLToPath(import.meta.url)), "../../lib/napix2.so");
        const mod = { exports: {} };
        process.dlopen(mod, file);
        addon = mod.exports;
        addonFile = path.resolve(file);
    }
    return addon;
}

// Return the file load() loaded the addon from, or null before it.
export function loadedFile() {
    return addonFile;
}

// Yield each record READER delivers, in order, until a range read ends.  TIMEOUT,
// in seconds, bounds each wait for a batch; when it passes, the iteration ends with
// an Error, so a caller tells a quiet stream from an ended one.
export async function* records(reader, timeout) {
    for (;;) {
        const batch = await reader.next(timeout);
        if (batch === null) {
            return;
        }
        if (batch === false) {
            throw new Error(`napix2.reader: no record arrived within ${timeout} seconds`);
        }
        yield* batch;
    }
}

// Publish each item of ITEMS, a sync or async iterable of strings or Uint8Arrays,
// with WRITER's publish, and wait for ready() whenever publish says the writer and
// the out-buffers are full.  Return the number published.
export async function publishAll(writer, items) {
    let n = 0;
    for await (const item of items) {
        if (!writer.publish(item)) {
            await writer.ready();
        }
        n++;
    }
    return n;
}
