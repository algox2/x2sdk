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
// Target: lib_x2prot (lib) -- Library containing all X2 protocols
// Exceptions: yes
// Source: cpp/lib_x2prot/fabric.cpp
//
// The fabric cookie: 8 random bytes per cluster that every fabric datagram carries
// (DgMsg.cookie), so a receiver drops one from a sender that never read the cookie:
// a jailed userproc or a byoj container on a node, or a process of another cluster
// on a shared fabric.  The cookie travels in clear, so a host that reads fabric
// traffic learns it.  It lives in <initdir>/fabric.cookie, 16 hex digits, mode 0600,
// readable by the cluster account alone.  The functions live here because x2fs and
// x2ctl mint it, lib_x2net reads it, and atf_x2 stamps test datagrams with it.
//

#include "include/algo.h"
#include "include/lib_x2prot.h"

#include "include/lib_crypto.h"
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>

// Return the path of the fabric cookie of the instance in INITDIR.
tempstr lib_x2prot::FabricCookiePath(algo::strptr initdir) {
    return algo::DirFileJoin(initdir, "fabric.cookie");
}

// Write COOKIE to PATH, replacing any cookie there.  The cookie goes to PATH.tmp, created
// at mode 0600 whatever a file before it had, synced, and then renamed over PATH, so PATH
// holds the old cookie or the new one, never a readable or a partial file.  Return false,
// with errno set, when a write fails.
static bool FabricCookieWrite(algo::strptr path, u64 cookie) {
    bool ok = true;
    tempstr tmp(tempstr() << path << ".tmp");
    (void)unlink(Zeroterm(tmp));
    int fd = open(Zeroterm(tmp), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    if (fd >= 0) {
        tempstr text;
        u64_PrintHex(cookie, text, 16, false, false);
        text << "\n";
        ok = write(fd, text.ch_elems, ch_N(text)) == ch_N(text);
        ok = ok && fsync(fd) == 0;
        ok = close(fd) == 0 && ok;
        ok = ok && rename(Zeroterm(tmp), Zeroterm(tempstr(path))) == 0;
    } else {
        ok = false;
    }
    return ok;
}

// Write a fresh random fabric cookie to PATH, replacing any cookie there
// (FabricCookieWrite).  Return false, with errno set, when the random source or a write
// fails.  A cookie is never 0, which reads as no cookie.
bool lib_x2prot::FabricCookieMint(algo::strptr path) {
    u64 cookie = 0;
    bool ok = true;
    while (ok && cookie == 0) {
        algo::cstring raw;
        ok = lib_crypto::RandomBytes(sizeof(cookie), raw);
        if (ok) {
            memcpy(&cookie, raw.ch_elems, sizeof(cookie));
        }
    }
    return ok && FabricCookieWrite(path, cookie);
}

// Return whether the cookie file at PATH is readable by its owner alone: a regular
// file that grants its group and others nothing.  A copied cookie that keeps a wider
// mode fails, so the copy gets its mode before any process trusts it.
bool lib_x2prot::FabricCookiePrivateQ(algo::strptr path) {
    struct stat st;
    return stat(Zeroterm(tempstr(path)), &st) == 0 && S_ISREG(st.st_mode) && (st.st_mode & 077) == 0;
}

// Read the fabric cookie at PATH into COOKIE.  Return false when the file is missing
// or holds no cookie: anything but 16 hex digits, or zero.
bool lib_x2prot::FabricCookieRead(algo::strptr path, u64 &cookie) {
    algo::cstring text(algo::FileToString(path, algo::FileFlags()));
    algo::strptr hex = algo::Trimmed(text);
    cookie = 0;
    bool ok = ch_N(hex) == 16;
    for (int i = 0; ok && i < 16; i++) {
        u8 digit = 0;
        ok = algo::ParseHex1(u8(hex.elems[i]), digit) != 0;
        cookie = (cookie << 4) | u64(digit);
    }
    return ok && cookie != 0;
}
