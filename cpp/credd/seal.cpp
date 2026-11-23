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
// Target: credd (exe) -- Hold a session's credentials unlocked in memory and hand them to the tools that authenticate
// Exceptions: yes
// Source: cpp/credd/seal.cpp
//
// The cryptography: a key derived from the master password with scrypt, and a
// secret sealed under it with AES-256-GCM as base64 of nonce, ciphertext and tag.

#include "include/algo.h"
#include "include/credd.h"
#include "include/lib_crypto.h"

// Derive the 32-byte master key from PASSWORD and SALT with scrypt (N=2^15, r=8,
// p=1).  False, with OUT_KEY empty, when libcrypto refuses.
bool credd::DeriveKey(algo::strptr password, algo::strptr salt, algo::cstring &out_key) {
    return lib_crypto::Scrypt(password, salt, 32*1024, 8, 1, 64*1024*1024, 32, out_key);
}

// Seal PLAIN under the 32-byte KEY into OUT as base64 of a fresh 12-byte nonce,
// the ciphertext and the 16-byte tag.  False on a wrong KEY length or a libcrypto
// failure.
bool credd::Seal(algo::strptr key, algo::strptr plain, algo::cstring &out) {
    out = "";
    algo::cstring raw;
    bool ok = lib_crypto::AesGcmSeal(key, plain, raw);
    if (ok) {
        algo::strptr_PrintBase64(raw, out);
    }
    return ok;
}

// Open SEALED, a value Seal produced, under KEY into OUT.  False, with OUT empty,
// on bad base64, a short value, a wrong KEY length, or a tag that fails, which is
// what a wrong key or a damaged record looks like.
bool credd::Unseal(algo::strptr key, algo::strptr sealed, algo::cstring &out) {
    out = "";
    algo::cstring raw;
    bool ok = algo::strptr_ReadBase64(sealed, raw);
    if (ok) {
        ok = lib_crypto::AesGcmOpen(key, raw, out);
    }
    return ok;
}
