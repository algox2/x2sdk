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
// Source: ts/x2cli/__tests__/msgrange.test.ts
//

// The tests of the stream address in ts/lib_x2cli/lib_x2prot.ts, the TypeScript
// port of lib_x2prot.
// The first four groups replay, case for case, the C++ unit tests
// lib_x2prot.KeyAddr, lib_x2prot.KeyAddrRange and lib_x2prot.KeyHistWindow in
// cpp/atf_unit/lib_x2prot.cpp, and lib_x2cli.MsgrangeParse in
// cpp/atf_unit/lib_x2cli.cpp.  A key here is UTF-8 text, so a 0xff byte of a
// C++ case is U+10FFFF.  The groups after them test the rest of what the
// TypeScript callers ask of the module.
import { describe, it, expect } from 'vitest'
import * as x2 from '../../gen/x2_gen'
import {
  SplitStreamSpec,
  KeyDecodeMaybe,
  KeyEncode,
  KeyPrefixEnd,
  KeyRangePrefix,
  SplitKeyAddr,
  KeyAddrStr,
  MakeKeyAddr,
  KeyAddrRange,
  Msgrange_ParseStr,
  Msgrange_Resolve,
  KeyFollowQ,
  KeyHistWindowMaybe,
  OpenbegQ,
  SymbolicQ,
} from '../../lib_x2cli/lib_x2prot'

const B = (n: number | bigint) => BigInt(n)
const Y = (b: boolean) => (b ? 'Y' : 'N')
const S = x2.Seqexpr_symbol_Enum
const INT64_MAX = (BigInt(1) << BigInt(63)) - BigInt(1)

// The address SPEC split by SplitKeyAddr, printed as the C++ test prints it:
// ok, name, range and the key part.
function KeyAddrResult(spec: string): string {
  const { ok, name, range, keyspec: k } = SplitKeyAddr(spec)
  return (
    `ok:${Y(ok)} name:${name} range:${range} keyed:${Y(k.keyed)} index:${k.index} beg:${k.beg}` +
    ` prefix:${Y(k.prefix)} end:${k.end} range:${Y(k.range)}`
  )
}

// The address SPEC split by SplitKeyAddr, which must split, as vrfy_ demands
// in the C++ test.
function Split(spec: string) {
  const ret = SplitKeyAddr(spec)
  expect(ret.ok, spec).toBe(true)
  return ret
}

// Split stream addresses with SplitKeyAddr, and print them back with
// KeyAddrStr:
// 1. Split addresses with a key, a prefix, a key range, a declared index, a
//    position range ahead of the key part and a history window after it.
// 2. Check that a bracket holds one key up to its first `]`, so `..`, `@` and
//    `:` inside it belong to the key.
// 3. Check that a bracket ending in `%` and an empty bracket are prefixes, and
//    that `%` and two hex digits decode to one byte, a zero byte included.
// 4. Check that an unclosed bracket, junk after the last bracket, a bad escape
//    and a prefix around `..` are malformed.
// 5. Check that KeyAddrStr encodes `%`, `]` and control bytes, closes a prefix
//    with `%`, and writes the prefix of every key as `[]`.
// 6. Check that KeyFollowQ holds for the window `..` and for no other.
describe('lib_x2prot.KeyAddr', () => {
  it('splits each address', () => {
    const cases: [string, string][] = [
      ['/public/kv', 'ok:Y name:/public/kv range: keyed:N index: beg: prefix:N end: range:N'],
      ['/public/kv@5..9', 'ok:Y name:/public/kv range:5..9 keyed:N index: beg: prefix:N end: range:N'],
      ['/public/kv[orders:1]', 'ok:Y name:/public/kv range: keyed:Y index: beg:orders:1 prefix:N end: range:N'],
      ['/public/kv[]', 'ok:Y name:/public/kv range: keyed:Y index: beg: prefix:Y end: range:N'],
      ['/public/kv[a..x]..[b]', 'ok:Y name:/public/kv range: keyed:Y index: beg:a..x prefix:N end:b range:Y'],
      ['/public/kv[a]..', 'ok:Y name:/public/kv range: keyed:Y index: beg:a prefix:N end: range:Y'],
      ['/public/kv[]..[b]', 'ok:Y name:/public/kv range: keyed:Y index: beg: prefix:N end:b range:Y'],
      ['/fraud/tx:card[5]..[9]', 'ok:Y name:/fraud/tx range: keyed:Y index:card beg:5 prefix:N end:9 range:Y'],
      [
        '/sys/cmd[x2db.acl:/cut@all]',
        'ok:Y name:/sys/cmd range: keyed:Y index: beg:x2db.acl:/cut@all prefix:N end: range:N',
      ],
      [
        '/sys/cmd@..eof[x2db.path:]',
        'ok:Y name:/sys/cmd range:..eof keyed:Y index: beg:x2db.path: prefix:N end: range:N',
      ],
      ['/public/kv[a', 'ok:N name:/public/kv range: keyed:N index: beg: prefix:N end: range:N'],
      ['/public/kv[a]x', 'ok:N name:/public/kv range: keyed:Y index: beg:a prefix:N end: range:N'],
      ['/public/kv[a]..[b]x', 'ok:N name:/public/kv range: keyed:Y index: beg:a prefix:N end: range:Y'],
      ['/fraud/tx:card', 'ok:N name:/fraud/tx range: keyed:N index:card beg: prefix:N end: range:N'],
      ['/x:[a]', 'ok:N name:/x range: keyed:N index: beg: prefix:N end: range:N'],
      ['/sys/cmd[x2db.%]', 'ok:Y name:/sys/cmd range: keyed:Y index: beg:x2db. prefix:Y end: range:N'],
      [
        '/sys/cmd:kv[x2db.x2node:%]',
        'ok:Y name:/sys/cmd range: keyed:Y index:kv beg:x2db.x2node: prefix:Y end: range:N',
      ],
      ['/public/kv[%]', 'ok:Y name:/public/kv range: keyed:Y index: beg: prefix:Y end: range:N'],
      ['/public/kv[a%25b]', 'ok:Y name:/public/kv range: keyed:Y index: beg:a%b prefix:N end: range:N'],
      ['/public/kv[a%5Db]', 'ok:Y name:/public/kv range: keyed:Y index: beg:a]b prefix:N end: range:N'],
      ['/public/kv[a%5db%]', 'ok:Y name:/public/kv range: keyed:Y index: beg:a]b prefix:Y end: range:N'],
      ['/public/kv[a%5]', 'ok:N name:/public/kv range: keyed:Y index: beg:a prefix:N end: range:N'],
      ['/public/kv[a%zz]', 'ok:N name:/public/kv range: keyed:Y index: beg:a prefix:N end: range:N'],
      ['/public/kv[a%]..[b]', 'ok:N name:/public/kv range: keyed:Y index: beg:a prefix:Y end: range:Y'],
      ['/public/kv[a]..[b%]', 'ok:N name:/public/kv range: keyed:Y index: beg:a prefix:N end:b range:Y'],
    ]
    for (const [spec, want] of cases) {
      expect(KeyAddrResult(spec), spec).toBe(want)
    }
  })

  it('prints each address back', () => {
    let addr = Split('/fraud/tx:card[5]..[9]')
    expect(KeyAddrStr(addr.name, addr.keyspec)).toBe('/fraud/tx:card[5]..[9]')
    // an @ after one key names positions of that key's history
    addr = Split('/public/kv[a@b]@-10..')
    expect([addr.keyspec.hist, addr.keyspec.histrange, addr.keyspec.beg]).toEqual([true, '-10..', 'a@b'])
    expect(KeyAddrStr(addr.name, addr.keyspec)).toBe('/public/kv[a@b]@-10..')
    // and after an id of a named index, positions of that id's records
    addr = Split('/public/users:all[5]@-3..')
    expect([addr.keyspec.hist, addr.keyspec.index, addr.keyspec.beg, addr.keyspec.histrange]).toEqual([
      true,
      'all',
      '5',
      '-3..',
    ])
    expect(KeyAddrStr(addr.name, addr.keyspec)).toBe('/public/users:all[5]@-3..')
    expect(KeyAddrResult('/public/users:all[5]..[9]@-3..')).toBe(
      'ok:N name:/public/users range: keyed:Y index:all beg:5 prefix:N end: range:Y'
    )
    // a prefix takes a history window too, and prints back with its %
    addr = Split('/sys/cmd[x2db.x2node:%]@-1..')
    expect([addr.keyspec.hist, addr.keyspec.prefix]).toEqual([true, true])
    expect(KeyAddrStr(addr.name, addr.keyspec)).toBe('/sys/cmd[x2db.x2node:%]@-1..')
    addr = Split('/public/kv[%]')
    expect(KeyAddrStr(addr.name, addr.keyspec)).toBe('/public/kv[]')
    addr = Split('/public/kv[a%25b%5D]..[c%5d]')
    expect(KeyAddrStr(addr.name, addr.keyspec)).toBe('/public/kv[a%25b%5D]..[c%5D]')
    const keyspec = Split('/public/kv').keyspec
    keyspec.keyed = true
    keyspec.beg = 'a\x01b'
    expect(KeyAddrStr('/public/kv', keyspec)).toBe('/public/kv[a%01b]')
    // a binary key, zero bytes included, decodes whole and prints back
    addr = Split('/public/kv[%00%01%00%0Eg%00]')
    expect(addr.keyspec.beg).toBe('\0\x01\0\x0eg\0')
    expect(addr.keyspec.beg.length).toBe(6)
    expect(KeyAddrStr('/public/kv', addr.keyspec)).toBe('/public/kv[%00%01%00%0Eg%00]')
  })

  it('follows a key at the window .. alone', () => {
    // the window .. follows; every other window, and none, reads once
    expect(KeyFollowQ(Split('/sys/cmd[x2db.x2node:%]@..').keyspec)).toBe(true)
    expect(KeyFollowQ(Split('/public/kv[a]@..').keyspec)).toBe(true)
    expect(KeyFollowQ(Split('/public/kv[a]@-1..').keyspec)).toBe(false)
    expect(KeyFollowQ(Split('/public/kv[a]@..eof').keyspec)).toBe(false)
    expect(KeyFollowQ(Split('/public/kv[a]@').keyspec)).toBe(false)
    expect(KeyFollowQ(Split('/public/kv[a]').keyspec)).toBe(false)
  })
})

// The key range a reader asks for at the address SPEC, printed as the C++ test
// prints it: beg:<key> end:<key> range:<bool>, with a zero in the end key shown
// as \0.
function KeyAddrRangeResult(spec: string): string {
  const keyspec = Split(spec).keyspec
  KeyAddrRange(keyspec)
  return `beg:${keyspec.beg} end:${keyspec.end.replace(/\0/g, '\\0')} range:${Y(keyspec.range)}`
}

// Turn key addresses into the key ranges a reader asks for, and check that:
// 1. One key is a range whose two ends are that key, for a declared index's id
//    as for a key string, since only the committer knows which rule the index
//    reads it by.
// 2. A prefix is the range from the prefix to the first key past it, and the
//    empty prefix the open range of every key.
// 3. A key's history, an id's or a prefix's included, stays a history read.
// 4. KeyPrefixEnd drops trailing U+10FFFF, and a prefix of U+10FFFF alone has
//    an open end.
// 5. KeyRangePrefix gives back the prefix of a prefix read's range, the common
//    prefix of a range inside one prefix, and the empty prefix for a range
//    whose keys share none or whose end is open.
describe('lib_x2prot.KeyAddrRange', () => {
  it('turns each address into a key range', () => {
    expect(KeyAddrRangeResult('/fraud/tx:card[5]')).toBe('beg:5 end:5 range:Y')
    expect(KeyAddrRangeResult('/fraud/tx:card[]')).toBe('beg: end: range:Y')
    expect(KeyAddrRangeResult('/fraud/tx:card[5]..[9]')).toBe('beg:5 end:9 range:Y')
    expect(KeyAddrRangeResult('/public/kv[]')).toBe('beg: end: range:Y')
    expect(KeyAddrRangeResult('/public/kv[a]')).toBe('beg:a end:a range:Y')
    expect(KeyAddrRangeResult('/public/kv[a]..[m]')).toBe('beg:a end:m range:Y')
    expect(KeyAddrRangeResult('/public/kv[a]@-2..')).toBe('beg:a end: range:N')
    expect(KeyAddrRangeResult('/fraud/tx:card[5]@-2..')).toBe('beg:5 end: range:N')
    expect(KeyAddrRangeResult('/public/kv[ab%]')).toBe('beg:ab end:ac range:Y')
    expect(KeyAddrRangeResult('/public/kv[%]')).toBe('beg: end: range:Y')
    expect(KeyAddrRangeResult('/public/kv[ab%]@-1..')).toBe('beg:ab end: range:N')
  })

  it('ends a prefix past every key it starts', () => {
    expect(KeyPrefixEnd('a\u{10ffff}\u{10ffff}')).toBe('b')
    expect(KeyPrefixEnd('\u{10ffff}')).toBe('')
    expect(KeyPrefixEnd('')).toBe('')
  })

  it('names a key range by the longest prefix that covers it', () => {
    expect(KeyRangePrefix('user/', 'user0')).toBe('user/')
    expect(KeyRangePrefix('x2db.token:', KeyPrefixEnd('x2db.token:'))).toBe('x2db.token:')
    expect(KeyRangePrefix('user/1', 'user/5')).toBe('user/')
    expect(KeyRangePrefix('ab\u{10ffff}', 'ac')).toBe('ab\u{10ffff}')
    expect(KeyRangePrefix('a', 'm')).toBe('')
    expect(KeyRangePrefix('user/', '')).toBe('')
    expect(KeyRangePrefix('', '')).toBe('')
  })
})

// Map each window of a key's history onto the newest LASTN entries, or the
// whole history, from START on and before END, and check that every form a
// reader can place maps onto those three, and that one whose end only the
// history's own eof could place is refused.
describe('lib_x2prot.KeyHistWindow', () => {
  it('maps each window the reader can place, and refuses the others', () => {
    const win = (lastn: number, start: number, end: number) => {
      return { ok: true, lastn: B(lastn), start: B(start), end: B(end) }
    }
    expect(KeyHistWindowMaybe('')).toEqual(win(0, 0, 0))
    expect(KeyHistWindowMaybe('3')).toEqual(win(0, 3, 4))
    expect(KeyHistWindowMaybe('1..3')).toEqual(win(0, 1, 3))
    expect(KeyHistWindowMaybe('2..')).toEqual(win(0, 2, 0))
    expect(KeyHistWindowMaybe('-10..')).toEqual(win(10, 0, 0))
    expect(KeyHistWindowMaybe('eof-1')).toEqual(win(1, 0, 0))
    expect(KeyHistWindowMaybe('eof-5..eof-2').ok).toBe(false)
    expect(KeyHistWindowMaybe('eof-3')).toMatchObject({ ok: false, lastn: B(0) })
    expect(KeyHistWindowMaybe('..3')).toEqual(win(0, 0, 3))
    expect(KeyHistWindowMaybe('..0').ok).toBe(false)
    expect(KeyHistWindowMaybe('2..0').ok).toBe(false)
    expect(KeyHistWindowMaybe('5..3').ok).toBe(false)
    expect(KeyHistWindowMaybe('eof-2147483648..')).toEqual(win(2147483648, 0, 0))
    // a refused window leaves lastn 0
    expect(KeyHistWindowMaybe('eof+3..')).toEqual({ ok: false, lastn: B(0), start: B(0), end: B(0) })
    expect(KeyHistWindowMaybe('9223372036854775807+5')).toMatchObject({ ok: true, start: INT64_MAX, end: INT64_MAX })
    expect(KeyHistWindowMaybe('3x').ok).toBe(false)
  })
})

// Check that the endpoint E is SYMBOL, BASE and OFF.
function ChkExpr(e: x2.Seqexpr, symbol: number, base: number | bigint, off: number) {
  expect({ symbol: e.symbol, base: e.base, off: e.off }).toEqual({ symbol, base: B(base), off })
}

// The range IN parsed by Msgrange_ParseStr, which must parse.
function Parse(input: string): x2.Msgrange {
  const parse = Msgrange_ParseStr(input)
  expect(parse.ok, input).toBe(true)
  return parse.msgrange
}

// Check that the range IN resolves to [WANT_BEG, WANT_END) against EOF, as an
// ordinary open resolves it: one that states no start position, so its
// OPEN_BEG is zero.
function ChkResolve(input: string, eof: number | bigint, wantBeg: number | bigint, wantEnd: number | bigint) {
  expect(Msgrange_Resolve(Parse(input), B(eof), B(0)), input).toEqual({ beg: B(wantBeg), end: B(wantEnd) })
}

// Check that the range IN resolves to [WANT_BEG, WANT_END) as a reference open
// resolves it: the open answered OPEN_BEG for this stream, which is where a
// range that states no left endpoint of its own begins.
function ChkResolveOpen(input: string, eof: number, openBeg: number, wantBeg: number, wantEnd: number | bigint) {
  expect(Msgrange_Resolve(Parse(input), B(eof), B(openBeg)), input).toEqual({ beg: B(wantBeg), end: B(wantEnd) })
}

// Parse and resolve a position range in every form of its grammar
// (txt/exe/x2read/README.md), and check what each one names:
// 1. Parse every production, and check each endpoint's symbol, base and offset.
// 2. Check that malformed text is refused: a bare operator, junk, an offset on
//    inf, a character after a number, a sign the grammar has no place for, a
//    hex form, a space, a base past INT64_MAX and an offset past the range of
//    an i32.
// 3. Resolve ranges against an eof, and check that a negative position clamps
//    to 0 and a sum past the i64 range holds at INT64_MAX.
// 4. Resolve against the position a reference open answered, and check that it
//    starts a range with no left endpoint of its own.
describe('lib_x2cli.MsgrangeParse', () => {
  it('parses every production', () => {
    // the empty range is the whole stream, [open, eof): its left endpoint is
    // unstated, so the open that matched the stream supplies it
    let r = Parse('')
    expect([r.single, r.follow]).toEqual([false, false])
    ChkExpr(r.beg, S.open, 0, 0)
    ChkExpr(r.end, S.eof, 0, 0)
    // single @N
    r = Parse('10')
    expect(r.single).toBe(true)
    ChkExpr(r.beg, S.abs, 10, 0)
    // single @-5 is eof-5
    r = Parse('-5')
    expect(r.single).toBe(true)
    ChkExpr(r.beg, S.eof, 0, -5)
    // single @eof
    r = Parse('eof')
    expect(r.single).toBe(true)
    ChkExpr(r.beg, S.eof, 0, 0)
    // single @eof+10
    ChkExpr(Parse('eof+10').beg, S.eof, 0, 10)
    // single @100-5, the one message at 95
    ChkExpr(Parse('100-5').beg, S.abs, 100, -5)
    // A..B
    r = Parse('10..20')
    expect([r.single, r.follow]).toEqual([false, false])
    ChkExpr(r.beg, S.abs, 10, 0)
    ChkExpr(r.end, S.abs, 20, 0)
    // A.. is a follow
    r = Parse('100..')
    expect(r.follow).toBe(true)
    ChkExpr(r.beg, S.abs, 100, 0)
    ChkExpr(r.end, S.inf, 0, 0)
    // A..inf is A..
    expect(Parse('100..inf').follow).toBe(true)
    // ..B, its left endpoint unstated
    r = Parse('..20')
    expect(r.follow).toBe(false)
    ChkExpr(r.beg, S.open, 0, 0)
    ChkExpr(r.end, S.abs, 20, 0)
    // .. is [open, inf), a follow
    r = Parse('..')
    expect(r.follow).toBe(true)
    ChkExpr(r.beg, S.open, 0, 0)
    // eof..
    r = Parse('eof..')
    expect(r.follow).toBe(true)
    ChkExpr(r.beg, S.eof, 0, 0)
    // -20..-10
    r = Parse('-20..-10')
    ChkExpr(r.beg, S.eof, 0, -20)
    ChkExpr(r.end, S.eof, 0, -10)
    // 10..eof+10, the two kinds mixed
    r = Parse('10..eof+10')
    ChkExpr(r.beg, S.abs, 10, 0)
    ChkExpr(r.end, S.eof, 0, 10)
  })

  it('refuses the malformed forms', () => {
    // a bare @, inf with an offset, junk, and an offset operator with no
    // digits after it
    for (const input of ['@', 'inf+1', 'abc', '10..abc', '0-', '0+', 'eof-', '0-..10']) {
      expect(Msgrange_ParseStr(input).ok, input).toBe(false)
    }
    // a number is decimal digits alone
    for (const input of ['1x', '1..2..3', 'eof+10-5', '-', '..-', '--5', '+5', 'eof++5', '0x10', ' 5', '5 ']) {
      expect(Msgrange_ParseStr(input).ok, input).toBe(false)
    }
  })

  it('reads a base up to INT64_MAX and an offset in the range of an i32', () => {
    ChkExpr(Parse('9223372036854775807').beg, S.abs, INT64_MAX, 0)
    expect(Msgrange_ParseStr('9223372036854775808').ok).toBe(false)
    expect(Msgrange_ParseStr('99999999999999999999').ok).toBe(false)
    ChkExpr(Parse('eof-2147483648').beg, S.eof, 0, -2147483648)
    ChkExpr(Parse('-2147483648').beg, S.eof, 0, -2147483648)
    expect(Msgrange_ParseStr('-2147483649').ok).toBe(false)
    ChkExpr(Parse('eof+2147483647').beg, S.eof, 0, 2147483647)
    expect(Msgrange_ParseStr('eof+2147483648').ok).toBe(false)
    expect(Msgrange_ParseStr('eof-4294967297').ok).toBe(false)
  })

  it('resolves against an ordinary open', () => {
    ChkResolve('', 100, 0, 100)
    ChkResolve('0..10', 100, 0, 10)
    ChkResolve('eof', 100, 100, 101)
    ChkResolve('-10', 100, 90, 91)
    ChkResolve('-10..eof', 100, 90, 100)
    ChkResolve('-20..-10', 100, 80, 90)
    ChkResolve('10..eof+10', 100, 10, 110)
    ChkResolve('100..', 50, 100, INT64_MAX)
    ChkResolve('100..inf', 50, 100, INT64_MAX)
    ChkResolve('..50', 100, 0, 50)
    // -100 with eof 5 is -95, which clamps to 0
    ChkResolve('-100', 5, 0, 1)
    // a sum past the i64 range holds at INT64_MAX
    ChkResolve('inf', 100, INT64_MAX, INT64_MAX)
    ChkResolve('9223372036854775807', 100, INT64_MAX, INT64_MAX)
    ChkResolve('9223372036854775807+5', 100, INT64_MAX, INT64_MAX)
    ChkResolve('eof+2147483647', INT64_MAX - B(1), INT64_MAX, INT64_MAX)
  })

  // A reference open answers a position per stream, and a range with no left
  // endpoint of its own begins there, which is how `x2read /cut/x/cut^` resumes
  // at the checkpoint.  A stated left endpoint is the reader's own decision and
  // wins over the position the open offered, in either direction.
  it('resolves against a reference open', () => {
    ChkResolveOpen('', 100, 40, 40, 100)
    ChkResolveOpen('..', 100, 40, 40, INT64_MAX)
    ChkResolveOpen('..90', 100, 40, 40, 90)
    ChkResolveOpen('10..', 100, 40, 10, INT64_MAX)
    ChkResolveOpen('60..', 100, 40, 60, INT64_MAX)
    ChkResolveOpen('eof..', 100, 40, 100, INT64_MAX)
    ChkResolveOpen('50', 100, 40, 50, 51)
  })
})

describe('SplitStreamSpec', () => {
  it('splits name@range on the first @', () => {
    expect(SplitStreamSpec('/public/a@10..20')).toEqual({ name: '/public/a', range: '10..20' })
  })
  it('returns empty range when no @', () => {
    expect(SplitStreamSpec('/sys/cmd')).toEqual({ name: '/sys/cmd', range: '' })
  })
  it('treats a trailing @ as empty range', () => {
    expect(SplitStreamSpec('/x@')).toEqual({ name: '/x', range: '' })
  })
})

// A key is UTF-8 text: decode escapes to bytes and read the bytes as UTF-8,
// encode each character as its UTF-8 bytes, and order keys by their code
// points.
describe('a key as UTF-8 text', () => {
  it('decodes escaped bytes as UTF-8', () => {
    expect(KeyDecodeMaybe('%C3%A9')).toEqual({ ok: true, key: 'é', prefix: false })
    expect(KeyDecodeMaybe('a%FFb').key).toBe('a�b')
    expect(KeyDecodeMaybe('%EF%BB%BFa').key).toBe('﻿a')
    expect(KeyDecodeMaybe('\u{1f600}%').key).toBe('\u{1f600}')
  })
  it('encodes control characters, % and ], and leaves the rest', () => {
    expect(KeyEncode('a\u0001b')).toBe('a%01b')
    expect(KeyEncode('%]\u007fé')).toBe('%25%5D%7Fé')
  })
  it('raises the last code point past the surrogates', () => {
    expect(KeyPrefixEnd('ab')).toBe('ac')
    expect(KeyPrefixEnd('퟿')).toBe('')
    expect(KeyPrefixEnd('a\u{1f600}')).toBe('a\u{1f601}')
  })
  it('compares keys by their code points', () => {
    // U+FFFF is one code unit and sorts before U+10000, which is two
    expect(KeyRangePrefix('a￿', 'a\u{10000}')).toBe('a￿')
  })
})

// The address of a stream's keys that MakeKeyAddr writes: one key or a prefix,
// read once or followed.
describe('MakeKeyAddr', () => {
  it('writes one key or a prefix, read once or followed', () => {
    expect(MakeKeyAddr('/sys/cmd', 'x2db.x2node:', true, true)).toBe('/sys/cmd[x2db.x2node:%]@..')
    expect(MakeKeyAddr('/public/kv', 'a]b', false, false)).toBe('/public/kv[a%5Db]')
    expect(MakeKeyAddr('/public/kv', '', true, false)).toBe('/public/kv[]')
    expect(KeyFollowQ(Split(MakeKeyAddr('/public/kv', 'a', false, true)).keyspec)).toBe(true)
  })
})

// The ranges the streams widget's own buttons and its readers write. A range
// that resolves to more rows than it names, or that reads as a follow, is what
// puts the live head and tail on screen in place of the messages asked for.
describe('the ranges a stream is read by', () => {
  const EOF = BigInt(2201)
  const resolve = (input: string, eof: bigint) => Msgrange_Resolve(Parse(input), eof, B(0))

  it('gives exactly the count an eof-relative range names', () => {
    const ten = resolve('eof-10..eof', EOF)
    expect(ten.end - ten.beg).toBe(BigInt(10))
    const hundred = resolve('eof-100..eof', EOF)
    expect(hundred.end - hundred.beg).toBe(BigInt(100))
    expect(resolve('0..100', EOF)).toEqual({ beg: BigInt(0), end: BigInt(100) })
  })

  it('names a bounded range, not a follow, whenever the end is the eof', () => {
    expect(Parse('eof-10..eof').follow).toBe(false)
    expect(Parse('eof-100..eof').follow).toBe(false)
    expect(Parse('-100..eof').follow).toBe(false)
    // An open end is the one that follows.
    expect(Parse('eof-10..').follow).toBe(true)
  })

  it('keeps the count as the stream grows, since it is read off the eof', () => {
    for (const eof of [BigInt(10), BigInt(2201), BigInt(1000000)]) {
      const r = resolve('eof-10..eof', eof)
      expect(r.end - r.beg).toBe(BigInt(10))
      expect(r.end).toBe(eof)
    }
  })
})

// The seq of the one message the address SPEC names, against EOF.
const at = (spec: string, eof: bigint) => Msgrange_Resolve(Parse(spec), eof, B(0)).beg

describe('a single message address', () => {
  it('names one message when it is an absolute seq', () => {
    expect(Parse('42').single).toBe(true)
    expect(at('42', BigInt(1000))).toBe(BigInt(42))
  })

  it('names one message when it counts back from the end', () => {
    expect(Parse('eof-1').single).toBe(true)
    expect(at('eof-1', BigInt(1000))).toBe(BigInt(999))
  })

  it('follows the end as the stream grows', () => {
    expect(at('eof-1', BigInt(10))).toBe(BigInt(9))
    expect(at('eof-1', BigInt(11))).toBe(BigInt(10))
  })

  it('never resolves below the start of the stream', () => {
    expect(at('eof-5', BigInt(2))).toBe(BigInt(0))
  })
})

describe('whether an address can go stale', () => {
  it('says so for one the stream end decides', () => {
    expect(SymbolicQ(Parse('eof-1'))).toBe(true)
    expect(SymbolicQ(Parse('eof-100..eof'))).toBe(true)
  })

  it('says not for an absolute seq, which means one message forever', () => {
    expect(SymbolicQ(Parse('42'))).toBe(false)
    expect(SymbolicQ(Parse('10..20'))).toBe(false)
  })

  it('says not for a range whose start is the open, which a display opens at zero', () => {
    expect(SymbolicQ(Parse('..20'))).toBe(false)
  })

  it('says so for a follow, whose end is open', () => {
    expect(SymbolicQ(Parse('10..'))).toBe(true)
  })
})

// An absent start and an explicit 0 resolve to the same seq against an
// ordinary open, so the text, or the open symbol it parses to, says which one
// the reader typed.
describe('whether a range states its start', () => {
  it('says not for an empty range, a bare follow, or a range opening on ..', () => {
    expect(OpenbegQ('')).toBe(true)
    expect(OpenbegQ('  ')).toBe(true)
    expect(OpenbegQ('..')).toBe(true)
    expect(OpenbegQ('..20')).toBe(true)
    expect(OpenbegQ(' ..eof')).toBe(true)
  })

  it('says so for any range that names a left endpoint, 0 among them', () => {
    expect(OpenbegQ('0..')).toBe(false)
    expect(OpenbegQ('0..20')).toBe(false)
    expect(OpenbegQ('eof-5..')).toBe(false)
    expect(OpenbegQ('42')).toBe(false)
  })
})
