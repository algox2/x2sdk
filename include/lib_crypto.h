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
// Target: lib_crypto (lib) -- Hash, random, HMAC, KDF, AES-GCM and RSA calls on OpenSSL libcrypto
// Exceptions: yes
// Header: include/lib_crypto.h
//

#include "include/gen/lib_crypto_gen.h"
#include "include/gen/lib_crypto_gen.inl.h"

namespace lib_crypto { // update-hdr
    // Dear human:
    //     Text from here to the closing curly brace was produced by scanning
    //     source files. Editing this text is futile.
    //     To refresh the contents of this section, run 'update-hdr'.
    //     To convert this section to a hand-written section, remove the word 'update-hdr' from namespace line.

    // -------------------------------------------------------------------
    // cpp/lib_crypto/lib_crypto.cpp
    //

    // Whether HASH names a digest this library computes: sha1, sha256, sha512, md5.
    bool HashQ(strptr hash);

    // Return the length in bytes of a digest of HASH; 0 for an unknown name.
    int GetDigestLen(strptr hash);

    // Fill OUT with N bytes from the system random source.  Return false, with OUT
    // empty, when the source fails or N is negative.
    bool RandomBytes(int n, algo::cstring &out);

    // Append the digest of DATA under HASH to OUT.  Return false, appending nothing,
    // for an unknown HASH or a libcrypto failure.
    bool Digest(strptr hash, strptr data, algo::cstring &out);

    // Append the digest under HASH of the file PATH to OUT, read in pieces of 64 KiB,
    // since a file may be gigabytes.  Return false, appending nothing, for an unknown
    // HASH, a file that does not open, or one that does not read to its end.
    bool DigestFile(strptr hash, strptr path, algo::cstring &out);

    // Free the keyed context of HMAC and wipe the key it holds, so the key stays in memory
    // only while the context is keyed with it.
    //     (user-implemented function, prototype is in amc-generated header)
    // void ctx_Cleanup(lib_crypto::FHmac &hmac); // dmmeta.ffunc:lib_crypto.FHmac.ctx.Cleanup

    // Append HMAC(KEY, DATA) under HASH to OUT.  Return false, appending nothing, for
    // an unknown HASH or a libcrypto failure.  The context stays keyed (FDb.hmac): a call
    // with the hash and key of the last call restarts it from the key it holds, and skips
    // the algorithm fetch and the key setup, which cost several times the MAC of a short
    // DATA; another hash or key keys it again.
    bool Hmac(strptr hash, strptr key, strptr data, algo::cstring &out);

    // Fill OUT with PBKDF2-HMAC under HASH of PASSWORD and SALT, ITERATIONS rounds,
    // as many bytes as a digest of HASH.  Return false, with OUT empty, for an unknown
    // HASH, ITERATIONS below one, or a libcrypto failure.
    bool Pbkdf2(strptr hash, strptr password, strptr salt, i32 iterations, algo::cstring &out);

    // Fill OUT with LEN bytes of scrypt of PASSWORD and SALT, at cost N, block size
    // R and parallelism P, with at most MAXMEM bytes of memory.  Return false, with
    // OUT empty, when libcrypto refuses the parameters or fails.
    bool Scrypt(strptr password, strptr salt, u64 n, u64 r, u64 p, u64 maxmem, int len, algo::cstring &out);

    // Whether KEY is an AES key: 16, 24 or 32 bytes.
    bool AesKeyQ(strptr key);

    // Encrypt PLAIN under KEY (16, 24 or 32 bytes) with AES-GCM, the 12-byte NONCE and the
    // additional data AAD, and append the ciphertext and the 16-byte tag to OUT.  Return
    // false, with OUT as it was, on a wrong KEY or NONCE length or a libcrypto failure.
    // The caller gives each nonce once per key.
    bool AesGcmEncrypt(strptr key, strptr nonce, strptr aad, strptr plain, algo::cstring &out);

    // Decrypt SEALED, a ciphertext and its 16-byte tag, under KEY (16, 24 or 32 bytes) with
    // AES-GCM, the 12-byte NONCE and the additional data AAD, and append the plaintext to
    // OUT.  Return false, with OUT as it was, on a wrong KEY or NONCE length, a SEALED
    // shorter than the tag, or a tag that fails, which is what a wrong key, a wrong AAD or
    // damaged data looks like.
    bool AesGcmDecrypt(strptr key, strptr nonce, strptr aad, strptr sealed, algo::cstring &out);

    // Encrypt or decrypt IN under KEY (16, 24 or 32 bytes) with AES-CTR from the 16-byte
    // counter block IV, and append the result to OUT; the two directions are one function.
    // Return false, with OUT as it was, on a wrong KEY or IV length or a libcrypto failure.
    bool AesCtr(strptr key, strptr iv, strptr in, algo::cstring &out);

    // Seal PLAIN under the 32-byte KEY with AES-256-GCM, and fill OUT with a fresh
    // 12-byte nonce, the ciphertext and the 16-byte tag (AesGcmEncrypt, with no additional
    // data).  Return false, with OUT empty, on a wrong KEY length or a libcrypto failure.
    bool AesGcmSeal(strptr key, strptr plain, algo::cstring &out);

    // Open SEALED, a value AesGcmSeal made, under the 32-byte KEY into OUT.  Return
    // false, with OUT empty, on a value shorter than nonce and tag, a wrong KEY
    // length, or a tag that fails, which is what a wrong key or damaged data looks like.
    bool AesGcmOpen(strptr key, strptr sealed, algo::cstring &out);

    // Whether A and B are equal, in time that does not depend on where they first
    // differ: the bytes of the shorter length are compared with CRYPTO_memcmp even when
    // the lengths differ, and the two results combine with no branch, so a token hash,
    // a crypt output or a SCRAM proof is judged in the same time whatever was offered.
    bool SameQ(strptr a, strptr b);

    // Raise TEXT, zero-padded on the right to the length of the modulus, to the
    // power E_HEX modulo N_HEX, both hex, and fill OUT with the result as lowercase
    // hex: textbook RSA with no padding scheme, as a device's login page computes
    // it.  Return false, with OUT empty, on bad hex, a TEXT longer than the modulus,
    // or a libcrypto failure.
    bool RsaRaw(strptr text, strptr n_hex, strptr e_hex, algo::cstring &out);

    // Fill OUT with the RS256 signature of DATA, the RSASSA-PKCS1-v1_5 signature of
    // its SHA-256, under the private key PEM, as a JWT signs its header and claims.
    // Return false, with OUT empty and the reason in ERR, on a PEM that holds no
    // readable private key, a key other than RSA, or a libcrypto failure.  An
    // encrypted PEM reads as no key: the empty passphrase is given, so libcrypto never
    // prompts on the terminal.  No message carries the key.
    bool SignRs256(strptr pem, strptr data, algo::cstring &out, algo::cstring &err);

    // True when SIG is the RS256 signature of DATA, the RSASSA-PKCS1-v1_5 signature of its
    // SHA-256, under the RSA public key whose modulus is N and public exponent is E, each a
    // big-endian unsigned integer as a JWK's `n` and `e` decode to.  False on a bad signature,
    // a modulus under 2048 bits, an empty exponent, or a libcrypto failure.
    bool Rs256SignatureQ(strptr n, strptr e, strptr data, strptr sig);
}
