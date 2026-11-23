// Copyright (C) 2025-2026 AlgoX2 Corp
// Copyright (C) 2023-2024 AlgoRND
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
// Target: algo_lib (lib) -- Support library for all executables
// Exceptions: NO
// Source: cpp/lib/algo/base64.cpp -- base64 encoding
//

#include "include/algo.h"

// The base64 alphabet, indexed by the 6-bit group it stands for.
static const char alpha64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

// print base64-encoded string
void algo::strptr_PrintBase64(strptr str, cstring &out) {
    ch_Reserve(out,(ch_N(str)+2)/3*4);
    const u8 *ip = (const u8*)str.elems;
    char *op = out.ch_elems + out.ch_n;
    i64 nwhole = ch_N(str) / 3;
    for (i64 i = 0; i < nwhole; i++) {
        u32 quantum = (u32(ip[0])<<16) | (u32(ip[1])<<8) | u32(ip[2]);
        ip += 3;
        op[0] = alpha64[(quantum>>18) & 0x3f];
        op[1] = alpha64[(quantum>>12) & 0x3f];
        op[2] = alpha64[(quantum>>6) & 0x3f];
        op[3] = alpha64[quantum & 0x3f];
        op += 4;
    }
    i64 ntail = ch_N(str) - nwhole*3;
    if (ntail > 0) {
        u32 quantum = u32(ip[0])<<16;
        if (ntail == 2) {
            quantum |= u32(ip[1])<<8;
        }
        op[0] = alpha64[(quantum>>18) & 0x3f];
        op[1] = alpha64[(quantum>>12) & 0x3f];
        op[2] = ntail == 2 ? alpha64[(quantum>>6) & 0x3f] : '=';
        op[3] = '=';
        op += 4;
    }
    out.ch_n = op - out.ch_elems;
}

// Append the bytes STR encodes to OUT.  False when STR holds a character outside the alphabet,
// which is skipped like padding.
bool algo::strptr_ReadBase64(strptr str, cstring &out) {
    bool ret = true;
    u32 quantum = 0;
    int nbit = 0;
    ch_Reserve(out, ch_N(str)/4*3 + 3);
    for (i64 i = 0; i < ch_N(str); i++) {
        char c = str[i];
        if (c != '=') {
            const char *pos = c == 0 ? NULL : strchr(alpha64, c);
            if (!pos) {
                ret = false;
            } else {
                quantum = (quantum<<6) | u32(pos - alpha64);
                nbit += 6;
                if (nbit >= 8) {
                    nbit -= 8;
                    out << char((quantum >> nbit) & 0xff);
                }
            }
        }
    }
    return ret;
}

// Append STR to OUT in base64url (RFC 4648 section 5): the base64 alphabet with -
// and _ in place of + and /, and no padding, so the value stands unescaped in a
// url, a query string or a part of a JWT.
void algo::strptr_PrintBase64Url(strptr str, cstring &out) {
    cstring base64;
    algo::strptr_PrintBase64(str, base64);
    for (i64 i = 0; i < ch_N(base64); i++) {
        char c = base64.ch_elems[i];
        if (c != '=') {
            out << (c == '+' ? '-' : c == '/' ? '_' : c);
        }
    }
}

// Append the bytes STR, base64url text, encodes to OUT: - and _ read as + and /,
// and padding may be present or absent.  The text ends at the first '=', so the
// bytes after padding decode to nothing, as an HTTP2-Settings header reads.  False
// when the text holds a character outside the alphabet, as strptr_ReadBase64 says.
bool algo::strptr_ReadBase64Url(strptr str, cstring &out) {
    cstring base64;
    bool ret = true;
    bool pad = false;
    for (i64 i = 0; i < ch_N(str); i++) {
        char c = str[i];
        pad = pad || c == '=';
        ret = ret && (pad || (c != '+' && c != '/'));
        if (!pad) {
            base64 << (c == '-' ? '+' : c == '_' ? '/' : c);
        }
    }
    bool read = algo::strptr_ReadBase64(base64, out);
    return ret && read;
}
