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
// Source: cpp/lib_x2prot/scram.cpp
//
// A SCRAM credential (RFC 5802) is what a server keeps so a client can prove it
// knows a password the server never holds.  From the password, a salt and an
// iteration count the client computes SaltedPassword = PBKDF2(password, salt,
// iterations), then ClientKey = HMAC(SaltedPassword, "Client Key") and ServerKey =
// HMAC(SaltedPassword, "Server Key"); the server keeps StoredKey = H(ClientKey)
// beside ServerKey.  Neither stored key is the password or replays as one, so the
// credential can travel /sys/cmd as x2db.scramcred, as a token's hash does.
// The derivation lives here because x2cli's passwd and the gateway's login both
// run it and must agree.  The two mechanisms differ in their digest alone, and
// every function takes the mechanism's name, so no caller holds a digest.

#include "include/algo.h"
#include "include/lib_x2prot.h"
#include "include/lib_crypto.h"

// The hash mechanism MECH names, as lib_crypto names it: sha256 for SCRAM-SHA-256,
// sha512 for SCRAM-SHA-512, empty for any other name.
static algo::strptr ScramDigest(algo::strptr mech) {
    algo::strptr ret;
    if (mech == "SCRAM-SHA-256") {
        ret = "sha256";
    } else if (mech == "SCRAM-SHA-512") {
        ret = "sha512";
    }
    return ret;
}

// The SCRAM mechanisms this build speaks, space-separated, in handshake order;
// the one place the names are spelled for a list.
algo::strptr lib_x2prot::ScramMechList() {
    return "SCRAM-SHA-256 SCRAM-SHA-512";
}

// True when MECH names a SCRAM mechanism this build speaks.
bool lib_x2prot::ScramMechQ(algo::strptr mech) {
    return ScramDigest(mech) != "";
}

// Return the head of every password hash the store admits and `x2cli passwd` mints: SHA-512
// crypt at one cluster-wide cost of 50000 rounds, ten times glibc's default.  One cost for
// every hash keeps a login's time the same whether or not its account exists, since the
// gateway hashes a missing account's password against a fixed hash of the same cost.
algo::strptr lib_x2prot::PasshashHead() {
    return "$6$rounds=50000$";
}

// The default iteration count of a credential: Kafka's, which every Kafka client
// accepts.
i32 lib_x2prot::ScramIterationDflt() {
    return 4096;
}

// Bytes of salt a credential is stretched with.
int lib_x2prot::ScramSaltLen() {
    return 16;
}

// True when keys A and B are equal, judged in time that depends on their length
// alone, so a mismatch reveals nothing about where the proof diverged.
bool lib_x2prot::ScramKeyEqualQ(algo::strptr a, algo::strptr b) {
    return lib_crypto::SameQ(a, b);
}

// Append HMAC(KEY, DATA) under MECH's digest to OUT; nothing for an unknown
// mechanism.
void lib_x2prot::ScramHmac(algo::strptr mech, algo::strptr key, algo::strptr data, algo::cstring &out) {
    (void)lib_crypto::Hmac(ScramDigest(mech), key, data, out);
}

// Append H(DATA), the plain digest of MECH, to OUT; nothing for an unknown
// mechanism.
void lib_x2prot::ScramHash(algo::strptr mech, algo::strptr data, algo::cstring &out) {
    (void)lib_crypto::Digest(ScramDigest(mech), data, out);
}

// Derive the two keys a server keeps for SALTED_PASSWORD under MECH, as raw bytes:
// StoredKey = H(HMAC(SaltedPassword, "Client Key")) into STORED_KEY and
// ServerKey = HMAC(SaltedPassword, "Server Key") into SERVER_KEY.
void lib_x2prot::ScramKeyDerive(algo::strptr mech, algo::strptr salted_password, algo::cstring &stored_key, algo::cstring &server_key) {
    algo::cstring client_key;
    lib_x2prot::ScramHmac(mech, salted_password, "Client Key", client_key);
    lib_x2prot::ScramHash(mech, client_key, stored_key);
    lib_x2prot::ScramHmac(mech, salted_password, "Server Key", server_key);
}

// The credential for PASSWORD under MECH, stretched with SALT (raw bytes) for
// ITERATIONS rounds: STORED_KEY and SERVER_KEY as base64, the form the
// x2db.scramcred row carries.  False for an unknown mechanism or an iteration
// count below one.  x2cli's passwd runs this at the terminal, so the password
// stays on the machine it was typed on.
bool lib_x2prot::ScramCredential(algo::strptr mech, algo::strptr password, algo::strptr salt, i32 iterations, algo::cstring &stored_key, algo::cstring &server_key) {
    algo::cstring salted;
    bool ok = lib_crypto::Pbkdf2(ScramDigest(mech), password, salt, iterations, salted);
    if (ok) {
        algo::cstring stored;
        algo::cstring server;
        lib_x2prot::ScramKeyDerive(mech, salted, stored, server);
        algo::strptr_PrintBase64(stored, stored_key);
        algo::strptr_PrintBase64(server, server_key);
    }
    return ok;
}

// The x2db.scramcred key of USER's credential under MECH: `<user>/<mech>`.
algo::tempstr lib_x2prot::ScramcredKey(algo::strptr user, algo::strptr mech) {
    return algo::tempstr() << user << "/" << mech;
}
