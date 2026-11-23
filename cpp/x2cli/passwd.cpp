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
// Target: x2cli (exe) -- X2 command-line client
// Exceptions: yes
// Source: cpp/x2cli/passwd.cpp
//
// `passwd [<user>]` asks for a new password at the terminal, hashes it here, and
// becomes `user -update -passhash:<hash>`.  The password never leaves this process,
// because a command's text is published to /sys/cmd, which every principal can read.
// For that reason there is no -password option, which would put it in argv.
// The hash is a `crypt` SHA-512 hash under a fresh salt, as x2db.userpass stores
// it.  It resists replay but not offline attack on a memorable password, so the
// platform's own tools present a token.

#include "include/algo.h"
#include "include/x2cli.h"
#include "include/lib_x2prot.h"
#include <crypt.h>
#include <unistd.h>
#include "include/lib_crypto.h"

// A fresh salt in the form crypt() reads for SHA-512 at the store's cost
// (lib_x2prot::PasshashHead), then sixteen characters from the system random source.
static void PasswdSalt(algo::cstring &out) {
    algo::strptr alphabet("./0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz");
    algo::cstring raw;
    out = lib_x2prot::PasshashHead();
    if (lib_crypto::RandomBytes(16, raw)) {
        for (int i = 0; i < ch_N(raw); i++) {
            out << alphabet.elems[u8(raw.ch_elems[i]) % u8(alphabet.n_elems)];
        }
    }
    out << "$";
}

// Ask for a password at the terminal with echo off, leaving it in OUT.  Return
// false when stdin is no terminal, since stdin is x2cli's command source.
static bool PasswdPrompt(algo::strptr prompt, algo::cstring &out) {
    return algo_lib::ReadMasked(prompt, out);
}

// Append to CMDLINE the -scram option for PASSWORD under MECH: a fresh salt, the
// default iteration count and the two derived keys, all base64.  Return false on a
// failed derivation, leaving CMDLINE as it was.
static bool PasswdScram(algo::strptr mech, algo::strptr password, algo::cstring &cmdline) {
    algo::cstring salt;
    int saltlen = lib_x2prot::ScramSaltLen();
    i32 iterations = lib_x2prot::ScramIterationDflt();
    algo::cstring salt_b64;
    algo::cstring stored;
    algo::cstring server;
    bool ok = lib_crypto::RandomBytes(saltlen, salt);
    if (ok) {
        ok = lib_x2prot::ScramCredential(mech, password, salt, iterations, stored, server);
    }
    if (ok) {
        algo::strptr_PrintBase64(salt, salt_b64);
        cmdline << Keyval("-scram", tempstr() << mech << "," << iterations << "," << salt_b64 << "," << stored << "," << server);
    }
    return ok;
}

// Hash PASSWORD as x2db.userpass stores it, into OUT_HASH.  Return false when
// crypt refuses the salt.
static bool PasswdHash(algo::strptr password, algo::cstring &out_hash) {
    algo::cstring salt;
    PasswdSalt(salt);
    algo::cstring zpass(password);
    struct crypt_data data;
    algo::ZeroBytes(data);
    char *hashed = crypt_r(Zeroterm(zpass), Zeroterm(salt), &data);
    bool ok = hashed != NULL && ch_N(algo::strptr(hashed)) > 0;
    out_hash = "";
    if (ok) {
        out_hash = hashed;
    }
    return ok;
}

// Rewrite CMDLINE, a `passwd [<user>]` line, into the user command that records
// the new password, prompting and hashing here.  CMDLINE is emptied on failure;
// the original line never travels.  USER names whose password changes.
void x2cli::PasswdRewrite(algo::strptr user, algo::cstring &cmdline) {
    {
        algo::strptr target = ch_N(user) > 0 ? user : x2cli::GetCurUser();
        algo::cstring first;
        algo::cstring again;
        algo::cstring hash;
        // A password is its owner's to change, and another user's only for a principal with
        // write on /sys/cap/user, which the office enforces.  Skip the prompt for the
        // pre-login identity, which holds no capability.
        bool unauthenticated = x2cli::GetCurUser() == "anon";
        bool got = false;
        if (unauthenticated) {
            prerr("x2cli.passwd_denied" << Keyval("user", target)
                  << Keyval("comment", "a password is your own to change, or an administrator's to change for you"));
        } else {
            got = PasswdPrompt(tempstr() << "New password for " << target << ": ", first);
        }
        if (unauthenticated) {
            // already refused
        } else if (!got) {
            prerr("x2cli.passwd_no_tty" << Keyval("comment", "passwd must ask at a terminal"));
        } else if (!ch_N(first)) {
            prerr("x2cli.passwd_empty" << Keyval("user", target));
        } else if (!PasswdPrompt("Retype new password: ", again)) {
            prerr("x2cli.passwd_no_tty" << Keyval("comment", "passwd must ask at a terminal"));
        } else if (first != again) {
            prerr("x2cli.passwd_mismatch" << Keyval("user", target));
        } else if (!PasswdHash(first, hash)) {
            prerr("x2cli.passwd_crypt_failed" << Keyval("user", target));
        } else {
            // one password, every mechanism: the crypt hash answers PLAIN and the derived keys
            // answer SCRAM
            cmdline = tempstr() << "user " << strptr_ToSsimWord(target) << " -update" << Keyval("-passhash", hash);
            bool scram_ok = true;
            ind_beg(algo::Word_curs, mech, lib_x2prot::ScramMechList()) {
                if (scram_ok) {
                    scram_ok = PasswdScram(mech, first, cmdline);
                }
            }ind_end;
            if (!scram_ok) {
                prerr("x2cli.passwd_scram_failed" << Keyval("user", target));
                cmdline = "";
            }
        }
        if (FindStr(cmdline, "-passhash:") < 0) {
            cmdline = "";
        }
    }
}
