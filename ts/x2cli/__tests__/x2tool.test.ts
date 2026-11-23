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
// Source: ts/x2cli/__tests__/x2tool.test.ts
//

// What the TypeScript x2read and x2write share with the C++ ones: the command
// line, the gateway names, the token, the dial options, the range of a read,
// and the lines a refusal and a connection print.  These are the Go tool's unit tests
// (go/internal/x2tool, go/cmd/gox2read) in TypeScript.  The cases at the end
// run tsx2write.ts and tsx2read.ts as programs against a gateway that the test
// serves on a loopback port, and check the dials they make and what x2write
// does when its connection is cut, with the lines lib_x2cli prints of the
// connection.
import { describe, it, expect } from 'vitest'
import { spawn } from 'node:child_process'
import { createServer, type AddressInfo, type Server, type Socket } from 'node:net'
import { fileURLToPath } from 'node:url'
import path from 'node:path'
import { chmodSync, mkdirSync, mkdtempSync, realpathSync, rmSync, symlinkSync, writeFileSync } from 'node:fs'
import { tmpdir } from 'node:os'
import { WebSocketServer, type WebSocket } from 'ws'
import * as x2 from '../../gen/x2_gen'
import * as ams from '../../gen/ams_gen'
import * as algo from '../../gen/algo_gen'
import { RawText, TAIL } from '../../lib_x2cli/client'
import {
  AddrText,
  ConnLog,
  ConnOptions,
  DoubleText,
  Parse,
  PrincipalToken,
  ProcIdText,
  ReadRange,
  RefusalLine,
  ResolveGw,
  ResolveShort,
  Token,
  InstanceGwQ,
  InstanceVarsIn,
  InstanceRefusedPath,
  Initdir,
  IntendedEnv,
  PathRefusal,
  RealPath,
  UnTime,
} from '../x2tool'

describe('x2tool', () => {
  // Parse a command line with a flag, a value, a repeated -stream and a
  // positional argument, and check each; check that an option the tool does not
  // name is refused, and that the diagnostic options are taken.
  it('parses the amc command line', () => {
    const c = Parse(['-q', '-gw:0,1', '-stream:/a', '-stream:/b', '/c', '-verbose'], ['q', 'gw', 'stream'])
    expect(c.bool('q')).toBe(true)
    expect(c.str('gw', '')).toBe('0,1')
    expect(c.list('stream')).toEqual(['/a', '/b'])
    expect(c.pos).toEqual(['/c'])
    expect(c.int('conn_max_retry', 6)).toBe(6)
    expect(() => Parse(['-schema:lazy'], ['gw'])).toThrow()
  })

  // Read the dial options from command lines that leave them out and that give
  // them, and check that the defaults are the C++ tools' (6 passes, 10 seconds,
  // 10 seconds), that the backoff and the timeout come back in milliseconds,
  // and that a value off the option's type is refused.
  it('reads the dial options', () => {
    const known = ['conn_max_retry', 'conn_backoff', 'conn_timeout']
    expect(ConnOptions(Parse([], known))).toEqual({ maxRetry: 6, backoff: 10000, timeout: 10000 })
    expect(ConnOptions(Parse(['-conn_max_retry:0', '-conn_backoff:0', '-conn_timeout:0'], known))).toEqual({ maxRetry: 0, backoff: 0, timeout: 0 })
    expect(ConnOptions(Parse(['-conn_max_retry:3', '-conn_backoff:0.25', '-conn_timeout:2.5'], known))).toEqual({ maxRetry: 3, backoff: 250, timeout: 2500 })
    expect(ConnOptions(Parse(['-conn_backoff:1e1'], known))).toEqual({ maxRetry: 6, backoff: 10000, timeout: 10000 })
    for (const bad of ['-conn_max_retry:-1', '-conn_max_retry:4294967296', '-conn_max_retry:1.5', '-conn_backoff:x', '-conn_backoff:-1', '-conn_timeout:-1', '-conn_timeout:x']) {
      expect(() => ConnOptions(Parse([bad], known)), bad).toThrow()
    }
  })

  // Print doubles, times and proc ids, and check each against what the C++
  // code prints: a double as printf %g does, a local time with its fraction of
  // a second and without one, the times around two clock changes, and a proc id
  // with a named process type and with type 0.
  it('prints values as the C++ code does', () => {
    const doubles: [number, string][] = [
      [0, '0'], [6.7e-7, '6.7e-07'], [1234.5678, '1234.57'], [123456, '123456'], [1234567, '1.23457e+06'], [0.0001, '0.0001'],
      [1.234e-5, '1.234e-05'], [100, '100'], [2.5, '2.5'], [1e21, '1e+21'], [9.9999996, '10'],
    ]
    expect(doubles.map(([v]) => DoubleText(v))).toEqual(doubles.map(([, want]) => want))
    const ms = 1792940867618
    const d = new Date(ms)
    const p = (n: number) => String(n).padStart(2, '0')
    const whole = `${d.getFullYear()}-${p(d.getMonth() + 1)}-${p(d.getDate())}T${p(d.getHours())}:${p(d.getMinutes())}:47`
    const off = -d.getTimezoneOffset()
    const zone = `${off < 0 ? '-' : '+'}${p(Math.floor(Math.abs(off) / 60))}:${p(Math.abs(off) % 60)}`
    expect(UnTime(ms)).toBe(whole + '.618' + zone)
    expect(UnTime(ms - 618)).toBe(whole + zone)
    expect(UnTime(0)).toBe('')
    // every time carries the offset in force, as algo::UnTime_Print prints it,
    // both passes of 01:30 on the night the clocks go back included
    const tz = process.env.TZ
    process.env.TZ = 'America/New_York'
    try {
      const first = 1793511000000
      expect([first - 3600000, first, first + 3600000, first + 7200000, 1772955000000].map(UnTime)).toEqual([
        '2026-11-01T00:30:00-04:00', '2026-11-01T01:30:00-04:00', '2026-11-01T01:30:00-05:00', '2026-11-01T02:30:00-05:00',
        '2026-03-08T03:30:00-04:00',
      ])
    } finally {
      if (tz === undefined) {
        delete process.env.TZ
      } else {
        process.env.TZ = tz
      }
    }
    const id = new ams.ProcId()
    id.proctype = ams.ProctypeEnum.x2read
    id.nodeidx = 2
    id.procidx = 3
    expect([ProcIdText(id), ProcIdText(new ams.ProcId())]).toEqual(['x2read-2-3', '-0-0'])
  })

  // Resolve gateway names that need no instance, and check that a host:port
  // comes back as given, that a policy word names no gateway and | joins
  // gateways, and that a node index takes the host:port whenever x2cfg prints
  // its ip, even an empty one; check that a gateway serving a socket file alone
  // is refused, since the TypeScript client dials TCP alone.
  it('resolves gateways', () => {
    expect(ResolveGw('127.0.0.1:8850', 'random')).toEqual(['127.0.0.1:8850'])
    expect(ResolveGw('home,127.0.0.1:2|127.0.0.1:3,127.0.0.1:1', 'random')).toEqual(['127.0.0.1:2', '127.0.0.1:3', '127.0.0.1:1'])
    const vars = new Map([['x200ip', '10.0.0.1'], ['x200port', '8850'], ['x2l10path', 'temp/x.sock'], ['x220ip', ''], ['x220port', '13001']])
    expect(ResolveShort('0', vars)).toBe('10.0.0.1:8850')
    expect(ResolveShort('2', vars)).toBe(':13001')
    // the ext plane's address comes first, as lib_x2cli's for the C++ tools
    const plane = new Map([['x240ip', '10.0.0.4'], ['x240netextip', '192.0.2.4'], ['x240port', '8854']])
    expect(ResolveShort('4', plane)).toBe('192.0.2.4:8854')
    expect(() => ResolveShort('1', vars)).toThrow()
  })

  // Read an instance's files without x2cfg, and check what the tool takes from
  // them:
  // 1. Write an instance with x2env env1, x2 gateway 0-1 and a token for alice.
  // 2. Check that the port vars hold x2env, the gateway's port and initdir.
  // 3. Check that the token vars hold alice's token.
  // 4. Read a directory with no instance, and then one whose var.ssim is a
  //    directory, and check that each reads no var.
  it('reads the instance files', () => {
    const dir = mkdtempSync(path.join(tmpdir(), 'tsx2tool-inst-'))
    mkdirSync(path.join(dir, 'data/atfdb'), { recursive: true })
    writeFileSync(path.join(dir, 'data/atfdb/var.ssim'), "atfdb.var  var:x2env  value:env1\natfdb.var  var:x201ip  value:''\natfdb.var  var:x201port  value:10002\n")
    writeFileSync(path.join(dir, 'data/atfdb/token.ssim'), 'x2db.token  user:alice  token:t0ken\n')
    let vars = InstanceVarsIn(dir, false)
    expect([vars.get('x2env'), vars.get('x201port'), vars.get('initdir')]).toEqual(['env1', '10002', dir])
    expect(vars.has('x2token_alice')).toBe(false)
    vars = InstanceVarsIn(dir, true)
    expect(vars.get('x2token_alice')).toBe('t0ken')
    expect(InstanceVarsIn(path.join(dir, 'none'), true).size).toBe(0)
    // a var.ssim that can not be read, here a directory, reads as no file
    mkdirSync(path.join(dir, 'unreadable/data/atfdb/var.ssim'), { recursive: true })
    expect(InstanceVarsIn(path.join(dir, 'unreadable'), true).size).toBe(0)
    rmSync(dir, { recursive: true })
  })

  // Pick a principal's token from the instance's variables and from a token
  // file, and check that the instance's token wins on its own cluster, that
  // the file's row must name the principal and the cluster, and that an
  // unnamed instance gives no token of its own; then check that -token wins,
  // that X2TOKEN stands in for an unnamed principal, and that a principal with
  // an address-named gateway and no -env or X2ENV names no cluster, so no
  // stored token goes out (noenv).
  it('picks the token', () => {
    const home = 'x2db.token  token:fromhome  user:root  hash:""  env:dev1\n'
      + 'x2db.token  token:other  user:root  hash:""  env:prod\n'
      + 'x2db.token  token:"a b"  user:bob  env:dev1\n'
    const vars = new Map([['x2env', 'dev1'], ['x2token_root', 'frominst']])
    expect(PrincipalToken('root', 'dev1', vars, home)).toBe('frominst')
    expect(PrincipalToken('root', 'prod', vars, home)).toBe('other')
    expect(PrincipalToken('bob', 'dev1', vars, home)).toBe('a b')
    expect(PrincipalToken('carol', 'dev1', vars, home)).toBe('')
    expect(PrincipalToken('root', '', new Map([['x2token_root', 'frominst']]), home)).toBe('')
    const saved = process.env.X2TOKEN
    process.env.X2TOKEN = 'fromenv'
    try {
      const known = ['gw', 'token', 'user', 'r']
      expect(Token(Parse(['-token:outright', '-r'], known), 'random')).toEqual({ token: 'outright', env: '', noenv: false })
      expect(Token(Parse([], known), 'random').token).toBe('fromenv')
      expect(Token(Parse(['-r', '-gw:127.0.0.1:1'], known), 'random')).toEqual({ token: '', env: '', noenv: true })
      expect(Token(Parse(['-user:bob', '-gw:0,127.0.0.1:1'], known), 'random')).toEqual({ token: '', env: '', noenv: true })
    } finally {
      if (saved === undefined) {
        delete process.env.X2TOKEN
      } else {
        process.env.X2TOKEN = saved
      }
    }
    const gwvars = new Map([['x200port', '10002'], ['x200ip', ''], ['x201port', '10012'], ['x201ip', '10.0.0.5'], ['x2l00path', '/run/x2/gw.sock']])
    expect(InstanceGwQ('random', gwvars)).toBe(true)
    expect(InstanceGwQ('0,1-2', gwvars)).toBe(true)
    expect(InstanceGwQ('0,h:1', gwvars)).toBe(false)
    // an address the port vars name is the instance's, as in C++
    expect(InstanceGwQ(':10002', gwvars)).toBe(true)
    expect(InstanceGwQ('127.0.0.1:10002|localhost:10002', gwvars)).toBe(true)
    expect(InstanceGwQ('10.0.0.5:10012', gwvars)).toBe(true)
    // a policy word joined by | is an address, which keeps the stored token home, and the dial
    // list reads each element and term trimmed, as the gate does (GwTerms, lib_x2cli InstallGwList)
    expect(InstanceGwQ('random|0', gwvars)).toBe(false)
    expect(InstanceGwQ(' 0 , 1 ', gwvars)).toBe(true)
    expect(ResolveGw('random|127.0.0.1:2, 127.0.0.1:3 ', 'random')).toEqual(['random', '127.0.0.1:2', '127.0.0.1:3'])
    // the loopback at a remote gateway's port, and one gateway's host with another's port, reach
    // no gateway of the instance
    expect(InstanceGwQ('localhost:10012', gwvars)).toBe(false)
    expect(InstanceGwQ(':10012', gwvars)).toBe(false)
    expect(InstanceGwQ('10.0.0.5:10002', gwvars)).toBe(false)
    // an empty element names nothing, and an element is read trimmed
    expect(InstanceGwQ('0,', gwvars)).toBe(true)
    expect(InstanceGwQ('0, 1', gwvars)).toBe(true)
    expect(InstanceGwQ('/run/x2/gw.sock', gwvars)).toBe(true)
    expect(InstanceGwQ('203.0.113.5:10002', gwvars)).toBe(false)
    expect(InstanceGwQ('127.0.0.1:10003', gwvars)).toBe(false)
  })

  // Judge instance directories that other accounts may or may not write, as
  // lib_x2cli's GetInitdir judges them (InstanceRefusedPath):
  // 1. Make an instance below a fresh directory and check that it passes.
  // 2. Check that the instance directory o+w is refused, as itself.
  // 3. Check that its parent o+w is refused, as the parent.
  // 4. Check that a sticky parent o+w passes above an entry the user owns.
  // 5. Check that a var.ssim o+w is refused, as the file.
  // 6. Link an own directory's entry data to a data directory under a
  //    world-writable parent, and check that the parent is refused.  Link
  //    another own directory's data to the link cur in that parent, cur
  //    leading to an own release, and check that the parent is refused: the
  //    directory holding an intermediate link is judged.  Check that RealPath
  //    follows a link before the ".." after it, as realpath(3) does.
  // 7. Point temp/x2dir at a link to an own instance, and check that Initdir
  //    returns the resolved path.
  // 8. Make temp a link to a directory under a world-writable parent, holding
  //    a pointer to the own instance, and check that Initdir refuses: temp is
  //    judged where it leads.
  // 9. Check that the instance directory g+w is refused, as itself: this tool
  //    reads no POSIX ACL, so it admits no group write bit.
  it('refuses an instance another account may write', () => {
    const base = realpathSync(mkdtempSync(path.join(tmpdir(), 'tsx2tool-own-')))
    const inst = path.join(base, 'inst')
    mkdirSync(path.join(inst, 'data/atfdb'), { recursive: true, mode: 0o755 })
    for (const dir of [inst, path.join(inst, 'data'), path.join(inst, 'data/atfdb')]) {
      chmodSync(dir, 0o755)
    }
    const varfile = path.join(inst, 'data/atfdb/var.ssim')
    writeFileSync(varfile, 'atfdb.var  var:x2env  value:env1\n')
    chmodSync(varfile, 0o644)
    try {
      expect(InstanceRefusedPath(inst)).toBe('')
      chmodSync(inst, 0o777)
      expect(InstanceRefusedPath(inst)).toBe(inst)
      expect(PathRefusal(inst)).toContain('chmod g-w,o-w')
      chmodSync(inst, 0o775)
      expect(InstanceRefusedPath(inst)).toBe(inst)
      chmodSync(inst, 0o755)
      chmodSync(base, 0o777)
      expect(InstanceRefusedPath(inst)).toBe(base)
      chmodSync(base, 0o1777)
      expect(InstanceRefusedPath(inst)).toBe('')
      chmodSync(base, 0o700)
      chmodSync(varfile, 0o666)
      expect(InstanceRefusedPath(inst)).toBe(varfile)
      chmodSync(varfile, 0o644)
      const open = path.join(base, 'open')
      mkdirSync(path.join(open, 'inst2/data/atfdb'), { recursive: true })
      for (const dir of ['inst2', 'inst2/data', 'inst2/data/atfdb']) {
        chmodSync(path.join(open, dir), 0o755)
      }
      chmodSync(open, 0o777)
      const linked = path.join(base, 'linked')
      mkdirSync(linked, { mode: 0o755 })
      chmodSync(linked, 0o755)
      symlinkSync(path.join(open, 'inst2/data'), path.join(linked, 'data'))
      expect(InstanceRefusedPath(linked)).toBe(open)
      const rel = path.join(base, 'rel')
      mkdirSync(path.join(rel, 'data/atfdb'), { recursive: true })
      for (const dir of ['', 'data', 'data/atfdb']) {
        chmodSync(path.join(rel, dir), 0o755)
      }
      symlinkSync(path.join(rel, 'data'), path.join(open, 'cur'))
      const chained = path.join(base, 'chained')
      mkdirSync(chained, { mode: 0o755 })
      chmodSync(chained, 0o755)
      symlinkSync(path.join(open, 'cur'), path.join(chained, 'data'))
      expect(InstanceRefusedPath(chained)).toBe(open)
      // a link target holding the byte 0xff, no UTF-8, names an entry Node
      // reads otherwise than the kernel, so the link itself is refused; a file
      // system that takes only UTF-8 names (APFS) refuses the name with EILSEQ,
      // so no path holds it and the case does not arise
      const ff = Buffer.concat([Buffer.from(base), Buffer.from([0x2f, 0xff])])
      let ffmade = true
      try {
        symlinkSync(path.join(open, 'inst2'), ff)
      } catch (err) {
        if ((err as NodeJS.ErrnoException).code !== 'EILSEQ') {
          throw err
        }
        ffmade = false
      }
      if (ffmade) {
        const bytelinked = path.join(base, 'bytelinked')
        mkdirSync(bytelinked, { mode: 0o755 })
        chmodSync(bytelinked, 0o755)
        symlinkSync(Buffer.concat([ff, Buffer.from('/data')]), path.join(bytelinked, 'data'))
        expect(InstanceRefusedPath(bytelinked)).toBe(path.join(bytelinked, 'data'))
      }
      // a link target that starts with a byte-order mark names the entry whose name starts
      // with it, here a link to the world-writable parent, beside an own directory named
      // without it: the walk follows the mark as the kernel does and refuses the parent
      const bomlinked = path.join(base, 'bomlinked')
      mkdirSync(path.join(bomlinked, 'open/inst2/data/atfdb'), { recursive: true, mode: 0o755 })
      for (const dir of ['', 'open', 'open/inst2', 'open/inst2/data', 'open/inst2/data/atfdb']) {
        chmodSync(path.join(bomlinked, dir), 0o755)
      }
      symlinkSync(open, path.join(bomlinked, '\uFEFFopen'))
      symlinkSync(Buffer.from('\uFEFFopen/inst2/data'), path.join(bomlinked, 'data'))
      expect(InstanceRefusedPath(bomlinked)).toBe(open)
      expect(RealPath(`${open}/cur/..`)).toBe(rel)
      chmodSync(open, 0o755)
      symlinkSync(inst, path.join(base, 'vialink'))
      const ptr = path.join(base, 'ptr')
      mkdirSync(path.join(ptr, 'temp'), { recursive: true })
      chmodSync(ptr, 0o755)
      chmodSync(path.join(ptr, 'temp'), 0o755)
      writeFileSync(path.join(ptr, 'temp/x2dir'), path.join(base, 'vialink') + '\n')
      chmodSync(path.join(ptr, 'temp/x2dir'), 0o644)
      const tmpopen = path.join(base, 'tmpopen')
      mkdirSync(path.join(tmpopen, 'temp'), { recursive: true })
      chmodSync(path.join(tmpopen, 'temp'), 0o755)
      writeFileSync(path.join(tmpopen, 'temp/x2dir'), inst + '\n')
      chmodSync(path.join(tmpopen, 'temp/x2dir'), 0o644)
      chmodSync(tmpopen, 0o777)
      const tmplink = path.join(base, 'tmplink')
      mkdirSync(tmplink)
      chmodSync(tmplink, 0o755)
      symlinkSync(path.join(tmpopen, 'temp'), path.join(tmplink, 'temp'))
      const cwd = process.cwd()
      const saved = process.env.X2INITDIR
      delete process.env.X2INITDIR
      process.chdir(ptr)
      try {
        expect(Initdir()).toBe(inst)
        process.chdir(tmplink)
        const stderr = process.stderr.write
        process.stderr.write = () => true
        try {
          expect(Initdir()).toBe('')
        } finally {
          process.stderr.write = stderr
        }
        chmodSync(tmpopen, 0o755)
      } finally {
        process.chdir(cwd)
        if (saved !== undefined) {
          process.env.X2INITDIR = saved
        }
      }
    } finally {
      chmodSync(base, 0o700)
      rmSync(base, { recursive: true })
    }
  })

  // Pick a principal's token by the cluster the operator means (IntendedEnv),
  // as lib_x2cli picks it:
  // 1. Name an instance of cluster dev1 by X2INITDIR, holding root's token,
  //    and a token file holding root's token on prod.
  // 2. Check that a short -gw takes the instance's token, for dev1.
  // 3. Check that X2ENV, and then -env, of prod take the token file's prod row.
  // 4. Check that an address -gw names no cluster, so no stored token goes
  //    out, and that X2ENV, and then -env, of prod name one there.
  // 5. Drop x2env from the instance, and check that a short -gw with no X2ENV
  //    names no cluster either (noenv), though the token file holds a row
  //    with an empty env.
  it('selects the token by the intended cluster', () => {
    const dir = realpathSync(mkdtempSync(path.join(tmpdir(), 'tsx2tool-env-')))
    mkdirSync(path.join(dir, 'inst/data/atfdb'), { recursive: true })
    mkdirSync(path.join(dir, 'home/.x2'), { recursive: true })
    const varfile = path.join(dir, 'inst/data/atfdb/var.ssim')
    writeFileSync(varfile, 'atfdb.var  var:x2env  value:dev1\natfdb.var  var:x200ip  value:""\natfdb.var  var:x200port  value:10002\n')
    writeFileSync(path.join(dir, 'inst/data/atfdb/token.ssim'), 'x2db.token  user:root  token:frominst\n')
    writeFileSync(path.join(dir, 'home/.x2/token.ssim'), 'x2db.token  user:root  token:homeprod  env:prod\nx2db.token  user:root  token:homenone  env:""\n')
    const saved = { X2INITDIR: process.env.X2INITDIR, X2ENV: process.env.X2ENV, HOME: process.env.HOME }
    process.env.X2INITDIR = path.join(dir, 'inst')
    process.env.HOME = path.join(dir, 'home')
    delete process.env.X2ENV
    const known = ['gw', 'token', 'user', 'r', 'env']
    try {
      expect(Token(Parse(['-r', '-gw:0'], known), 'random')).toEqual({ token: 'frominst', env: 'dev1', noenv: false })
      process.env.X2ENV = 'prod'
      expect(Token(Parse(['-r', '-gw:0'], known), 'random')).toEqual({ token: 'homeprod', env: 'prod', noenv: false })
      delete process.env.X2ENV
      expect(Token(Parse(['-r', '-gw:0', '-env:prod'], known), 'random')).toEqual({ token: 'homeprod', env: 'prod', noenv: false })
      expect(IntendedEnv(Parse(['-gw:203.0.113.5:10002'], known), '203.0.113.5:10002')).toBe('')
      expect(IntendedEnv(Parse(['-gw:127.0.0.1:10002'], known), '127.0.0.1:10002')).toBe('dev1')
      expect(Token(Parse(['-r', '-gw:203.0.113.5:10002'], known), 'random')).toEqual({ token: '', env: '', noenv: true })
      process.env.X2ENV = 'prod'
      expect(Token(Parse(['-r', '-gw:203.0.113.5:10002'], known), 'random')).toEqual({ token: 'homeprod', env: 'prod', noenv: false })
      delete process.env.X2ENV
      expect(Token(Parse(['-r', '-gw:203.0.113.5:10002', '-env:prod'], known), 'random')).toEqual({ token: 'homeprod', env: 'prod', noenv: false })
      writeFileSync(varfile, 'atfdb.var  var:x200ip  value:""\natfdb.var  var:x200port  value:10002\n')
      expect(Token(Parse(['-r', '-gw:0'], known), 'random')).toEqual({ token: '', env: '', noenv: true })
    } finally {
      for (const [k, v] of Object.entries(saved)) {
        if (v === undefined) {
          delete process.env[k]
        } else {
          process.env[k] = v
        }
      }
      rmSync(dir, { recursive: true })
    }
  })

  // Resolve every position range form the x2read README defines against an
  // open that answered start 0 and eof 30, and check the read each comes back
  // as; resolve the forms that leave the left endpoint out against an open that
  // answered start 3; then check that each form off the grammar is refused.
  it('resolves the range of a read', () => {
    const cases: [string | null, bigint, bigint, bigint][] = [
      ['7', 0n, 7n, 8n], ['0..2', 0n, 0n, 2n], ['..5', 0n, 0n, 5n], ['1..eof', 0n, 1n, 30n],
      ['..eof', 0n, 0n, 30n], ['..', 0n, 0n, TAIL], ['3..', 0n, 3n, TAIL], ['3..inf', 0n, 3n, TAIL],
      ['eof..', 0n, 30n, TAIL], ['eof..eof+4', 0n, 30n, 34n], ['-5..eof', 0n, 25n, 30n],
      ['-20..-10', 0n, 10n, 20n], ['1..eof+3', 0n, 1n, 33n], ['eof-1', 0n, 29n, 30n],
      ['5+2..eof-2', 0n, 7n, 28n], ['-50..eof', 0n, 0n, 30n], ['..5', 3n, 3n, 5n], ['..', 3n, 3n, TAIL],
      [null, 3n, 3n, TAIL],
    ]
    for (const [text, start, beg, end] of cases) {
      expect(ReadRange(text, start, 30n), String(text)).toEqual([beg, end])
    }
    for (const text of ['', 'eof+10-5', 'x..y', 'inf+3', '5..eof+', 'eof+x', '1..2..3']) {
      expect(ReadRange(text, 0n, 30n), text).toBeNull()
    }
  })

  // Print the line of each refusal the gateway sends, and check that a rejected
  // record and a gateway error print on stderr and a stream closed under the
  // tool on stdout, each as the C++ tool prints it, with a reason's name as C++
  // spells it; check that a write role the gateway closed prints as the close,
  // that a refused write reopen and a refused sync print as the gateway's
  // error, and that an event that carries no refusal prints nothing.
  it('prints the C++ refusal lines', () => {
    const sid = new x2.StreamId()
    sid.part = 2
    sid.stream = 5
    expect(RefusalLine('x2write', { kind: 'rejected', rid: null, sid: sid.value, beg: 7n, reason: x2.ReasonEnum.Message_too_large }))
      .toEqual({ line: 'x2write.reject  stream_id:2.5  seq:7  reason:"Message too large"  comment:"publish rejected; not recoverable"', stdout: false })
    expect(RefusalLine('x2write', { kind: 'closed', sid: sid.value, reason: x2.ClosereasonEnum.partclose }))
      .toEqual({ line: 'x2write.stream_closed  stream_id:2.5  reason:partclose', stdout: true })
    expect(RefusalLine('x2read', { kind: 'gwerror', rid: 1n, sid: null, reason: x2.ReasonEnum.Unauthorized, text: 'no' }))
      .toEqual({ line: 'x2read.gw_error  reason:Unauthorized  text:no', stdout: false })
    expect(RefusalLine('x2write', { kind: 'writeend', rid: 1n, sid: sid.value, why: 1, closereason: x2.ClosereasonEnum.revoked, reason: 0, text: '' }))
      .toEqual({ line: 'x2write.stream_closed  stream_id:2.5  reason:revoked', stdout: true })
    expect(RefusalLine('x2write', { kind: 'writeend', rid: 1n, sid: sid.value, why: 2, closereason: 0, reason: x2.ReasonEnum.Unauthorized, text: 'no' }))
      .toEqual({ line: 'x2write.gw_error  reason:Unauthorized  text:no', stdout: false })
    expect(RefusalLine('x2write', { kind: 'syncend', sid: sid.value, eof: 0n, why: 1, reason: x2.ReasonEnum.Unauthorized, text: 'no' }))
      .toEqual({ line: 'x2write.gw_error  reason:Unauthorized  text:no', stdout: false })
    expect(RefusalLine('x2write', { kind: 'syncend', sid: sid.value, eof: 9n, why: 0, reason: 0, text: '' })).toBeNull()
    expect(RefusalLine('x2read', { kind: 'disconnected', addr: '', error: '' })).toBeNull()
  })

  // Name gateways as the Client's events name them, and check that each prints
  // as lib_x2cli prints the address it dialed: the scheme and the path go, and
  // an empty host prints as 0.0.0.0.
  it('prints a gateway as lib_x2cli does', () => {
    expect(AddrText('tcp://127.0.0.1:8850')).toBe('127.0.0.1:8850')
    expect(AddrText('tcp://:8850')).toBe('0.0.0.0:8850')
    expect(AddrText('ws://h:80/.well-known/x2')).toBe('h:80')
    expect(AddrText('h:80')).toBe('h:80')
  })

  // Hand a ConnLog the events of a run, with -q and without, and check the
  // lines it prints: connected for each login after the first, disconnected
  // for a lost connection until the tool leaves, and connect_error for a
  // client that ended after a failed dial, whatever -q says.
  it('prints the connection lines of a C++ tool', () => {
    const lines: string[] = []
    const write = process.stderr.write
    process.stderr.write = ((chunk: string) => lines.push(chunk.trimEnd()) > 0) as typeof process.stderr.write
    try {
      for (const quiet of [false, true]) {
        const log = new ConnLog('x2read', quiet)
        const login = { kind: 'authok', user: 'u', clustername: 'c', acklevel: 1, hbtimeout: 10, addr: 'tcp://:7' } as const
        log.event(login)
        log.event({ kind: 'disconnected', addr: 'tcp://:7', error: 'Connection reset by peer' })
        log.event(login)
        log.event({ kind: 'ended', reason: x2.ReasonEnum.Gateway_unreachable, addr: 'tcp://h:9', error: 'Connection refused', dial: true })
      }
    } finally {
      process.stderr.write = write
    }
    expect(lines).toEqual([
      'x2read.disconnected  gw:0.0.0.0:7  err:"Connection reset by peer"',
      'x2read.connected  gw:0.0.0.0:7  path:""',
      'x2read.connect_error  gw:h:9  path:""  err:"Connection refused"',
      'x2read.connect_error  gw:h:9  path:""  err:"Connection refused"',
    ])
  })
})

const PKG = fileURLToPath(new URL('..', import.meta.url))
const TSX = path.join(PKG, 'node_modules', '.bin', 'tsx')

// Encode MSG with ENC into a frame.
function Enc<T>(enc: (view: DataView, offset: number, msg: T) => number, msg: T, cap = 4096): Uint8Array {
  const buf = new Uint8Array(cap)
  const n = enc(new DataView(buf.buffer), 0, msg)
  return buf.subarray(0, n)
}

// A stream id at partition 0, stream STREAM, with lane LANE, or no lane.
function Sid(lane?: number, stream = 1): x2.StreamId {
  const ret = new x2.StreamId()
  ret.part = 0
  ret.stream = stream
  if (lane !== undefined) {
    ret.lane = lane
  }
  return ret
}

// A gateway on a loopback port that holds one stream for the tool under test,
// and more streams that a read may open (MORE).  It answers a login, an open, a
// sync and a fetch as a gateway does, and gives a writer lane 3.  A publish at the stream's eof lands, and a publish at another seqno
// is dropped.  LOG holds what the gateway did, in order: each open it answered,
// with the eof (open eof:N), each record that landed (hold TEXT) and the publish
// it lost (lose SEQ).  DIAL holds the time of each connection it took, in
// milliseconds.
class TestGw {
  server: Server = createServer((sock) => this.take(sock))
  wss: WebSocketServer | null = null // the WebSocket server, when the gateway listens for one
  port = 0
  records: string[] = []
  log: string[] = []
  dial: number[] = []
  conns: Socket[] = []
  // the first connection ends once the stream holds this many records
  cutAt = -1
  // the first connection loses a publish at this seqno or above, and ends there
  loseAt = -1
  // every connection ends as soon as the gateway takes it
  dead = false
  // more streams that a read may open, by name: an open of the Kth name reads
  // stream K+2, and a fetch of it reads its records
  more = new Map<string, string[]>()
  // the fetches the gateway holds open: each one's connection, request id and
  // stream, the records of that stream, the next position it owes and the end
  // of its range
  fetches: { sock: Socket; rid: x2.RequestId; sid: x2.StreamId; recs: string[]; next: number; end: bigint }[] = []

  // Listen on a loopback port and return the gateway.
  async listen(): Promise<TestGw> {
    await new Promise<void>((resolve) => this.server.listen(0, '127.0.0.1', resolve))
    this.port = (this.server.address() as AddressInfo).port
    return this
  }

  // Listen for WebSocket connections on a loopback port, as a gateway's HTTP
  // port takes them, and return the gateway.  Each message a connection
  // brings is bytes of its frames, and each answer goes back as one message.
  async listenWs(): Promise<TestGw> {
    const wss = new WebSocketServer({ host: '127.0.0.1', port: 0 })
    await new Promise<void>((resolve) => wss.on('listening', () => resolve()))
    this.wss = wss
    this.port = (wss.address() as AddressInfo).port
    wss.on('connection', (ws) => this.take(WsSocket(ws)))
    return this
  }

  // The gateway's address, as -gw names it.
  addr(): string {
    return `127.0.0.1:${this.port}`
  }

  // End every connection and stop listening.
  close() {
    for (const sock of this.conns) {
      sock.destroy()
    }
    this.server.close()
    this.wss?.close()
  }

  // Take connection SOCK: cut the bytes it brings into frames and answer each.
  take(sock: Socket) {
    const first = this.dial.length === 0
    this.dial.push(Date.now())
    this.conns.push(sock)
    sock.on('error', () => {})
    let buf = Buffer.alloc(0)
    sock.on('data', (data: Buffer) => {
      buf = Buffer.concat([buf, data])
      while (!sock.destroyed && buf.length >= 8 && buf.length >= buf.readUInt32LE(4)) {
        const n = Math.max(buf.readUInt32LE(4), 8)
        this.frame(sock, first, new DataView(buf.buffer, buf.byteOffset, n))
        buf = buf.subarray(n)
      }
    })
    if (this.dead) {
      sock.destroy()
    }
  }

  // Answer frame VIEW, which came on connection SOCK; FIRST says SOCK is the
  // first connection the gateway took.
  frame(sock: Socket, first: boolean, view: DataView) {
    const type = view.getUint32(0, true)
    const eof = BigInt(this.records.length)
    if (type === x2.x2_Msgtype.UGConnectMsg) {
      const m = x2.UGConnectMsg_Decode(view, 0)
      sock.write(Enc(x2.GUConnectMsg_Encode, new x2.GUConnectMsg(m.heartbeat, 10, m.signature, m.protover, new algo.Uuid())))
    } else if (type === x2.x2_Msgtype.UGAuthMsg) {
      sock.write(Enc(x2.GUAuthMsg_Encode, new x2.GUAuthMsg(new x2.AuthStatus(x2.AuthStatusEnum.success), '', '', 'anon')))
    } else if (type === x2.x2_Msgtype.UGOpenStreamMsg) {
      const m = x2.UGOpenStreamMsg_Decode(view, 0)
      const k = m.mode.value === x2.OpenmodeEnum.read ? [...this.more.keys()].indexOf(m.name) : -1
      const sid = k >= 0 ? Sid(undefined, k + 2) : m.mode.value === x2.OpenmodeEnum.read ? Sid() : Sid(3)
      const at = k >= 0 ? BigInt(this.more.get(m.name)!.length) : eof
      this.log.push(k >= 0 ? `open ${m.name} eof:${at}` : `open eof:${at}`)
      sock.write(Enc(x2.GUOpenStreamResponseMsg_Encode, new x2.GUOpenStreamResponseMsg(m.request_id, sid, at, 0n, 0n, true, new ams.ProcId(), new ams.ProcId(), m.name)))
      sock.write(Enc(x2.GUEndRequestMsg_Encode, new x2.GUEndRequestMsg(m.request_id)))
    } else if (type === x2.x2_Msgtype.Seqmsg) {
      const m = x2.Seqmsg_Decode(view, 0)
      if (first && this.loseAt >= 0 && m.seq >= BigInt(this.loseAt)) {
        this.log.push(`lose ${m.seq}`)
        sock.destroy()
      } else if (m.seq === eof) {
        this.records.push(RawText(m.payload) ?? '?')
        this.log.push(`hold ${this.records.at(-1)}`)
        if (first && this.records.length === this.cutAt) {
          sock.destroy()
        }
      }
    } else if (type === x2.x2_Msgtype.UGSyncMsg) {
      sock.write(Enc(x2.GUSyncMsg_Encode, new x2.GUSyncMsg(Sid(), eof)))
    } else if (type === x2.x2_Msgtype.UGFetchMsg) {
      const m = x2.UGFetchMsg_Decode(view, 0)
      const stream = Number(m.stream_id.stream)
      const recs = stream === 1 ? this.records : [...this.more.values()][stream - 2]
      this.fetches.push({ sock, rid: m.request_id, sid: m.stream_id, recs, next: Number(m.beg_seq), end: m.end_seq })
      this.serve()
    }
  }

  // Send each open fetch every record it is owed, one message each, and end it
  // once it reaches the end of its range.
  serve() {
    for (const f of this.fetches) {
      for (; BigInt(f.next) < f.end && f.next < f.recs.length; f.next++) {
        const raw = Enc(x2.RawMsg_Encode, new x2.RawMsg(new TextEncoder().encode(f.recs[f.next])))
        const pos = BigInt(f.next)
        f.sock.write(Enc(x2.Txnmsg_Encode, new x2.Txnmsg(f.sid, pos, pos, 0xffffffffffffffffn, 0, 0, new algo.UnTime(), new algo.UnTime(), 1, raw)))
      }
      if (BigInt(f.next) >= f.end) {
        f.sock.write(Enc(x2.GUEndRequestMsg_Encode, new x2.GUEndRequestMsg(f.rid)))
      }
    }
    this.fetches = this.fetches.filter((f) => BigInt(f.next) < f.end)
  }
}

// The fields of every report.x2read line of TEXT, by name in their order.
function Reports(text: string): Map<string, string>[] {
  const ret: Map<string, string>[] = []
  for (const line of lines(text)) {
    const parts = line.split('  ')
    if (parts[0] === 'report.x2read') {
      ret.push(new Map(parts.slice(1).map((f) => [f.slice(0, f.indexOf(':')), f.slice(f.indexOf(':') + 1)])))
    }
  }
  return ret
}

// The WebSocket WS as the socket that TestGw.take reads: its messages as data,
// a write as one message, and destroy() as the end of the connection.
function WsSocket(ws: WebSocket): Socket {
  const ret = {
    on(event: string, fn: (data: Buffer) => void) {
      ws.on(event === 'data' ? 'message' : event, (data: Buffer) => fn(Buffer.from(data)))
      return ret
    },
    write(data: Uint8Array) {
      ws.send(data)
      return true
    },
    destroy() {
      ws.terminate()
    },
    get destroyed() {
      return ws.readyState !== ws.OPEN
    },
  }
  return ret as unknown as Socket
}

// Everything a run of a tool shows.
interface Run {
  code: number | null
  stdout: string[]
  stderr: string[]
}

// One input line, or a line held back until WHEN holds.
type Input = string | { when: () => boolean; line: string }

const sleep = (ms: number) => new Promise((resolve) => setTimeout(resolve, ms))

const lines = (text: string) => text.split('\n').filter((line) => line !== '')

// Run TOOL, a program of this package, with ARGS.  Write INPUT to its stdin one
// line at a time, close stdin, and resolve once the tool exits.  A run still
// going after 15 seconds is killed with its process group.
async function RunTool(tool: string, args: string[], input: Input[] = []): Promise<Run> {
  const child = spawn(TSX, [path.join(PKG, tool), ...args], { cwd: PKG, stdio: ['pipe', 'pipe', 'pipe'], detached: true })
  let stdout = ''
  let stderr = ''
  let done = false
  child.stdout.on('data', (data: Buffer) => (stdout += data.toString()))
  child.stderr.on('data', (data: Buffer) => (stderr += data.toString()))
  // a tool that exits before reading all its input breaks the pipe
  child.stdin.on('error', () => {})
  const limit = setTimeout(() => process.kill(-child.pid!, 'SIGKILL'), 15000)
  const exit = new Promise<number | null>((resolve) =>
    child.on('close', (code) => {
      done = true
      clearTimeout(limit)
      resolve(code)
    })
  )
  for (const item of input) {
    if (typeof item === 'string') {
      child.stdin.write(item + '\n')
    } else {
      while (!done && !item.when()) {
        await sleep(20)
      }
      child.stdin.write(item.line + '\n')
    }
  }
  child.stdin.end()
  const code = await exit
  return { code, stdout: lines(stdout), stderr: lines(stderr) }
}

// Run tsx2read on stream addresses that it refuses before it dials, and check
// that each run exits 1 with the line that names the address:
// 1. Read a malformed key address, and check for `bad key address`.
// 2. Read a key address, and check that the tool sends it to the C++ x2read.
// 3. Read an address whose position range does not parse, and check for
//    `bad range`.
describe.concurrent('tsx2read refuses an address it does not read', () => {
  for (const [spec, line] of [
    ['/public/kv[a', 'x2read.error "bad key address /public/kv[a"'],
    ['/public/kv[a]', 'x2read.error "key address /public/kv[a]: read it with the C++ x2read"'],
    ['/public/kv@x..y', 'x2read.error "bad range x..y"'],
  ]) {
    it(spec, async () => {
      const r = await RunTool('tsx2read.ts', ['-gw:127.0.0.1:1', '-q', spec])
      expect([r.code, r.stdout, r.stderr]).toEqual([1, [], [line]])
    }, 20000)
  }
})

describe.concurrent('tsx2write and tsx2read against a gateway the test serves', () => {
  // Run each tool against a gateway that ends every connection it takes, named
  // twice, with one pass to retry and a backoff of 1.5 seconds, and check that
  // the tool dials each entry once per pass, two passes in all, before any
  // login, that the second pass waits out the backoff, and that the tool then
  // exits 1 and prints nothing under -q, as the C++ tool does.
  for (const [tool, name, args] of [
    ['tsx2write.ts', 'x2write', ['-q', '-printacks:N', '/t']],
    ['tsx2read.ts', 'x2read', ['-q', '/t']],
  ] as const) {
    it(`${name} spends the retry budget and the backoff before the first login`, async () => {
      const gw = await new TestGw().listen()
      gw.dead = true
      try {
        const r = await RunTool(tool, [`-gw:${gw.addr()},${gw.addr()}`, '-conn_max_retry:1', '-conn_backoff:1.5', ...args])
        expect(r).toEqual({ code: 1, stdout: [], stderr: [] })
        expect(gw.dial.length).toBe(4)
        expect(gw.dial[2] - gw.dial[0]).toBeGreaterThanOrEqual(1350)
      } finally {
        gw.close()
      }
    }, 20000)
  }

  // Run each tool against a loopback port nothing listens on, with no pass to
  // retry, and check that it prints lib_x2cli's connect_error line for the
  // refused dial, although -q is given, and nothing else, and exits 1, as the
  // C++ tool does.
  for (const [tool, name, args] of [
    ['tsx2write.ts', 'x2write', ['-q', '-printacks:N', '/t']],
    ['tsx2read.ts', 'x2read', ['-q', '/t']],
  ] as const) {
    it(`${name} prints connect_error when its last dial is refused`, async () => {
      const r = await RunTool(tool, ['-gw:127.0.0.1:1', '-conn_max_retry:0', ...args])
      expect(r).toEqual({
        code: 1,
        stdout: [],
        stderr: [`${name}.connect_error  gw:127.0.0.1:1  path:""  err:"Connection refused"`],
      })
    }, 20000)
  }

  // Run x2write against a gateway that ends every connection, named twice,
  // with no pass to retry, and check that it dials each entry once and exits 1.
  it('x2write with no retry dials each gateway once', async () => {
    const gw = await new TestGw().listen()
    gw.dead = true
    try {
      const r = await RunTool('tsx2write.ts', [`-gw:${gw.addr()},${gw.addr()}`, '-conn_max_retry:0', '-q', '-printacks:N', '/t'])
      expect(r.code).toBe(1)
      expect(gw.dial.length).toBe(2)
    } finally {
      gw.close()
    }
  }, 20000)

  // Resume a lane writer whose stream holds every record it published, and
  // check that it says the resume is unverified and publishes on:
  // 1. Write a record, which lands, and end the connection once it lands.
  // 2. Wait until the gateway answers the reopen, and write a second record.
  // 3. Check that the reopen answered eof 1, that x2write printed
  //    x2write.resume_unverified with held:1 and sent:1, that the second record
  //    landed at seqno 1, and that x2write exited 0.
  it('x2write resumes a lane at the eof of its reopen and says the resume is unverified', async () => {
    const gw = await new TestGw().listen()
    gw.cutAt = 1
    try {
      const r = await RunTool('tsx2write.ts', [`-gw:${gw.addr()}`, '-conn_backoff:0', '-q', '-printacks:N', '/t'], [
        'a',
        { when: () => gw.log.includes('open eof:1'), line: 'b' },
      ])
      expect(r).toEqual({
        code: 0,
        stdout: [],
        stderr: ['x2write.resume_unverified  name:/t  held:1  sent:1  comment:"a lane eof counts every writer, so this resume cannot confirm the stream is whole"'],
      })
      expect(gw.log).toEqual(['open eof:0', 'hold a', 'open eof:1', 'hold b'])
    } finally {
      gw.close()
    }
  }, 20000)

  // Write a record through a gateway named as a ws:// URL, and check that the
  // record lands over the WebSocket and that x2write exits 0.
  it('x2write writes over a ws:// gateway', async () => {
    const gw = await new TestGw().listenWs()
    try {
      const r = await RunTool('tsx2write.ts', [`-gw:ws://${gw.addr()}/`, '-q', '-printacks:N', '/t'], ['a'])
      expect(r).toEqual({ code: 0, stdout: [], stderr: [] })
      expect(gw.log).toEqual(['open eof:0', 'hold a'])
    } finally {
      gw.close()
    }
  }, 20000)

  // Cut a writer's connection without -q, and check that it prints
  // lib_x2cli's lines for the cut and the new connection:
  // 1. Write a record, which lands, and end the connection once it lands.
  // 2. Wait until the gateway answers the reopen, and write a second record.
  // 3. Check that x2write printed x2write.disconnected for the cut, with no
  //    error, then x2write.connected for the second connection, then
  //    x2write.resume_unverified, and that it exited 0.
  it('x2write prints the connection lines of a cut without -q', async () => {
    const gw = await new TestGw().listen()
    gw.cutAt = 1
    try {
      const r = await RunTool('tsx2write.ts', [`-gw:${gw.addr()}`, '-conn_backoff:0', '-printacks:N', '/t'], [
        'a',
        { when: () => gw.log.includes('open eof:1'), line: 'b' },
      ])
      expect(r.code).toBe(0)
      expect(r.stderr.map((line) => line.split('  ')[0])).toEqual([
        'x2write.disconnected',
        'x2write.connected',
        'x2write.resume_unverified',
      ])
      expect(r.stderr.slice(0, 2)).toEqual([
        `x2write.disconnected  gw:${gw.addr()}  err:""`,
        `x2write.connected  gw:${gw.addr()}  path:""`,
      ])
    } finally {
      gw.close()
    }
  }, 20000)

  // Cut a lane writer's connection after the gateway lost a record it
  // published, and check that the writer reports the gap:
  // 1. Write two records; the first lands, and the gateway loses the second and
  //    ends the connection.
  // 2. Check that the reopen answered eof 1, that x2write printed x2write.gap
  //    with held:1, sent:2 and nrecord:1, that it published nothing again, and
  //    that it exited 1.
  it('x2write exits on a gap when its reopen answers an eof below what it sent', async () => {
    const gw = await new TestGw().listen()
    gw.loseAt = 1
    try {
      const r = await RunTool('tsx2write.ts', [`-gw:${gw.addr()}`, '-conn_backoff:0', '-q', '-printacks:N', '/t'], ['a', 'b'])
      expect(r).toEqual({
        code: 1,
        stdout: [],
        stderr: ['x2write.gap  name:/t  held:1  sent:2  nrecord:1  comment:"records published into the outage reached no sequencer"'],
      })
      expect(gw.log).toEqual(['open eof:0', 'hold a', 'lose 1', 'open eof:1'])
    } finally {
      gw.close()
    }
  }, 20000)

  // Read with -progress, and check that the reports print at the interval with
  // the C++ x2read's fields, and that the final one counts the whole run:
  // 1. Hold records a to c, and read @..5 with -progress:0.05, so the read
  //    waits past the eof for two more.
  // 2. Wait for two progress reports with tot_msgs:3, and check that the
  //    second one's msg_sec is 0, since no message came in its interval.
  // 3. Hold d and e, and send them to the open fetch, and check that the tool
  //    exits 0.
  // 4. Check that every report carries the C++ fields in their order and names
  //    the read, and that elapsed never falls.
  // 5. Check that the final report counts 5 messages, one login and no lost
  //    connection, and that its msg_sec runs over the whole run.
  it('x2read prints progress reports at the interval and a final one over the whole run', async () => {
    const gw = await new TestGw().listen()
    gw.records.push('a', 'b', 'c')
    try {
      const args = [path.join(PKG, 'tsx2read.ts'), `-gw:${gw.addr()}`, '-q', '-format:none', '-progress:0.05', '/t@..5']
      const child = spawn(TSX, args, { cwd: PKG, stdio: ['ignore', 'pipe', 'pipe'], detached: true })
      let stdout = ''
      child.stdout.on('data', (data: Buffer) => (stdout += data.toString()))
      const limit = setTimeout(() => process.kill(-child.pid!, 'SIGKILL'), 15000)
      const exit = new Promise<number | null>((resolve) =>
        child.on('close', (code) => {
          clearTimeout(limit)
          resolve(code)
        })
      )
      const at3 = () => Reports(stdout).filter((r) => r.get('tot_msgs') === '3')
      for (let i = 0; i < 500 && at3().length < 2; i++) {
        await sleep(20)
      }
      expect(at3().length, stdout).toBeGreaterThanOrEqual(2)
      expect(at3()[1].get('msg_sec')).toBe('0')
      gw.records.push('d', 'e')
      gw.serve()
      expect(await exit).toBe(0)
      const reps = Reports(stdout)
      let prev = 0
      for (const rep of reps) {
        expect([...rep.keys()]).toEqual(['id', 'stream', 'gw', 'msg_sec', 'mb_sec', 'tot_bytes', 'tot_msgs', 'elapsed', 'time', 'n_connect', 'n_disconnect'])
        expect([rep.get('id'), rep.get('stream'), rep.get('gw')]).toEqual(['x2write-0-0', '/t@..5', gw.addr()])
        expect(Number(rep.get('elapsed'))).toBeGreaterThanOrEqual(prev)
        prev = Number(rep.get('elapsed'))
      }
      const last = reps[reps.length - 1]
      expect([last.get('tot_msgs'), last.get('n_connect'), last.get('n_disconnect')]).toEqual(['5', '1', '0'])
      expect(Math.abs(Number(last.get('msg_sec')) * prev - 5)).toBeLessThan(0.01)
    } finally {
      gw.close()
    }
  }, 20000)

  // Read two streams in one run, and check that each read takes its own range
  // and that the run ends once both ranges are read:
  // 1. Hold a to f on /t and g to j on /t/b.
  // 2. Read /t@..6 and /t/b@1..eof with -report.
  // 3. Check that the tool exits 0 and printed a to f and h to j once each.
  // 4. Check that the report counts the 9 messages and names both streams as
  //    the command line does.
  it('x2read reads several streams in one run', async () => {
    const gw = await new TestGw().listen()
    gw.records.push('a', 'b', 'c', 'd', 'e', 'f')
    gw.more.set('/t/b', ['g', 'h', 'i', 'j'])
    try {
      const r = await RunTool('tsx2read.ts', [`-gw:${gw.addr()}`, '-q', '-report', '/t@..6', '/t/b@1..eof'])
      expect(r.code).toBe(0)
      expect(r.stdout.filter((line) => !line.startsWith('report.x2read')).sort()).toEqual(['a', 'b', 'c', 'd', 'e', 'f', 'h', 'i', 'j'])
      const reps = Reports(r.stdout.join('\n'))
      expect(reps.length).toBe(1)
      expect([reps[0].get('tot_msgs'), reps[0].get('stream')]).toEqual(['9', '/t@..6,/t/b@1..eof'])
    } finally {
      gw.close()
    }
  }, 20000)

  // Send SIGTERM to a read that follows the tail, and check that it exits 0 and
  // prints the final report, as the C++ x2read does:
  // 1. Hold a to c, and read /t with -progress:0.05 and -format:none.
  // 2. Wait for a progress report with tot_msgs:3, and send the tool SIGTERM.
  // 3. Check that the tool exits 0, and that its last report counts the 3
  //    messages.
  it('x2read ends at SIGTERM with the final report', async () => {
    const gw = await new TestGw().listen()
    gw.records.push('a', 'b', 'c')
    try {
      const args = [path.join(PKG, 'tsx2read.ts'), `-gw:${gw.addr()}`, '-format:none', '-progress:0.05', '/t']
      const child = spawn(TSX, args, { cwd: PKG, stdio: ['ignore', 'pipe', 'pipe'], detached: true })
      let stdout = ''
      child.stdout.on('data', (data: Buffer) => (stdout += data.toString()))
      const limit = setTimeout(() => process.kill(-child.pid!, 'SIGKILL'), 15000)
      const exit = new Promise<number | null>((resolve) =>
        child.on('close', (code) => {
          clearTimeout(limit)
          resolve(code)
        })
      )
      const at3 = () => Reports(stdout).some((rep) => rep.get('tot_msgs') === '3')
      for (let i = 0; i < 500 && !at3(); i++) {
        await sleep(20)
      }
      expect(at3(), stdout).toBe(true)
      child.kill('SIGTERM')
      expect(await exit).toBe(0)
      const reps = Reports(stdout)
      expect(reps[reps.length - 1].get('tot_msgs')).toBe('3')
    } finally {
      gw.close()
    }
  }, 20000)
})
