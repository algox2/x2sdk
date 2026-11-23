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
// Source: cpp/lib_crypto/lib_crypto.cpp
//

// The libcrypto calls that tools share: random bytes, digests, HMAC, PBKDF2,
// scrypt, AES-256-GCM, a constant-time compare, raw RSA and RS256 signatures.  A
// new hand-written use of libcrypto goes here; TLS (libssl) stays with its users.  A hash is named as OpenSSL names it (sha1, sha256,
// sha512, md5); an unknown name is an answer of false or nothing, never a default.
// A function reports failure in its return value and prints nothing, so a caller
// in a no-throw file reports it in its own terms.  TLS (libssl) and the streaming
// SHA-1 of include/sha.h, which the toolchain uses, are elsewhere.  credd links
// this library, so it ships in the openacr package.

#include "include/algo.h"
#include "include/lib_crypto.h"
#include <openssl/bio.h>
#include <openssl/bn.h>
#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <openssl/pem.h>
#include <openssl/rand.h>

// -----------------------------------------------------------------------------

// Return the digest HASH names, or NULL for a name this build does not know.
static const EVP_MD *FindDigest(strptr hash) {
    const EVP_MD *ret = NULL;
    if (hash == "sha1") {
        ret = EVP_sha1();
    } else if (hash == "sha256") {
        ret = EVP_sha256();
    } else if (hash == "sha512") {
        ret = EVP_sha512();
    } else if (hash == "md5") {
        ret = EVP_md5();
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Whether HASH names a digest this library computes: sha1, sha256, sha512, md5.
bool lib_crypto::HashQ(strptr hash) {
    return FindDigest(hash) != NULL;
}

// -----------------------------------------------------------------------------

// Return the length in bytes of a digest of HASH; 0 for an unknown name.
int lib_crypto::GetDigestLen(strptr hash) {
    const EVP_MD *md = FindDigest(hash);
    return md ? EVP_MD_size(md) : 0;
}

// -----------------------------------------------------------------------------

// Fill OUT with N bytes from the system random source.  Return false, with OUT
// empty, when the source fails or N is negative.
bool lib_crypto::RandomBytes(int n, algo::cstring &out) {
    out = "";
    bool ok = n >= 0;
    if (ok && n > 0) {
        algo::aryptr<char> buf = ch_AllocN(out, n);
        ok = RAND_bytes((unsigned char*)buf.elems, n) == 1;
    }
    if (!ok) {
        out = "";
    }
    return ok;
}

// -----------------------------------------------------------------------------

// Append the digest of DATA under HASH to OUT.  Return false, appending nothing,
// for an unknown HASH or a libcrypto failure.
bool lib_crypto::Digest(strptr hash, strptr data, algo::cstring &out) {
    const EVP_MD *md = FindDigest(hash);
    u8 dig[EVP_MAX_MD_SIZE];
    unsigned int n = 0;
    bool ok = md != NULL;
    if (ok) {
        ok = EVP_Digest(data.elems, data.n_elems, dig, &n, md, NULL) == 1;
    }
    if (ok) {
        out << strptr((char*)dig, int(n));
    }
    return ok;
}

// -----------------------------------------------------------------------------

// Append the digest under HASH of the file PATH to OUT, read in pieces of 64 KiB,
// since a file may be gigabytes.  Return false, appending nothing, for an unknown
// HASH, a file that does not open, or one that does not read to its end.
bool lib_crypto::DigestFile(strptr hash, strptr path, algo::cstring &out) {
    const EVP_MD *md = FindDigest(hash);
    algo_lib::FFildes in;
    in.fd = md ? algo::OpenRead(path, algo::FileFlags()) : algo::Fildes();
    EVP_MD_CTX *ctx = ValidQ(in.fd) ? EVP_MD_CTX_new() : NULL;
    bool ok = ctx != NULL;
    if (ok) {
        ok = EVP_DigestInit_ex(ctx, md, NULL) == 1;
    }
    algo::ByteAry bytes;
    algo::aryptr<u8> buf = ary_AllocN(bytes, 1 << 16);
    ssize_t n = ok ? read(in.fd.value, buf.elems, buf.n_elems) : -1;
    while (ok && n > 0) {
        ok = EVP_DigestUpdate(ctx, buf.elems, size_t(n)) == 1;
        n = read(in.fd.value, buf.elems, buf.n_elems);
    }
    ok = ok && n == 0;
    u8 dig[EVP_MAX_MD_SIZE];
    unsigned int ndig = 0;
    if (ok) {
        ok = EVP_DigestFinal_ex(ctx, dig, &ndig) == 1;
    }
    if (ctx) {
        EVP_MD_CTX_free(ctx);
    }
    if (ok) {
        out << strptr((char*)dig, int(ndig));
    }
    return ok;
}

// -----------------------------------------------------------------------------

// Append HMAC(KEY, DATA) under HASH to OUT.  Return false, appending nothing, for
// an unknown HASH or a libcrypto failure.
bool lib_crypto::Hmac(strptr hash, strptr key, strptr data, algo::cstring &out) {
    const EVP_MD *md = FindDigest(hash);
    u8 mac[EVP_MAX_MD_SIZE];
    unsigned int n = 0;
    bool ok = md != NULL;
    if (ok) {
        ok = HMAC(md, key.elems, key.n_elems, (const u8*)data.elems, data.n_elems, mac, &n) != NULL;
    }
    if (ok) {
        out << strptr((char*)mac, int(n));
    }
    return ok;
}

// -----------------------------------------------------------------------------

// Fill OUT with PBKDF2-HMAC under HASH of PASSWORD and SALT, ITERATIONS rounds,
// as many bytes as a digest of HASH.  Return false, with OUT empty, for an unknown
// HASH, ITERATIONS below one, or a libcrypto failure.
bool lib_crypto::Pbkdf2(strptr hash, strptr password, strptr salt, i32 iterations, algo::cstring &out) {
    const EVP_MD *md = FindDigest(hash);
    out = "";
    bool ok = md != NULL && iterations > 0;
    if (ok) {
        algo::aryptr<char> key = ch_AllocN(out, EVP_MD_size(md));
        ok = PKCS5_PBKDF2_HMAC(password.elems, password.n_elems, (const u8*)salt.elems, salt.n_elems
                               , iterations, md, key.n_elems, (u8*)key.elems) == 1;
    }
    if (!ok) {
        out = "";
    }
    return ok;
}

// -----------------------------------------------------------------------------

// Fill OUT with LEN bytes of scrypt of PASSWORD and SALT, at cost N, block size
// R and parallelism P, with at most MAXMEM bytes of memory.  Return false, with
// OUT empty, when libcrypto refuses the parameters or fails.
bool lib_crypto::Scrypt(strptr password, strptr salt, u64 n, u64 r, u64 p, u64 maxmem, int len, algo::cstring &out) {
    out = "";
    bool ok = len > 0;
    if (ok) {
        algo::aryptr<char> key = ch_AllocN(out, len);
        ok = EVP_PBE_scrypt(password.elems, password.n_elems, (const u8*)salt.elems, salt.n_elems
                            , n, r, p, maxmem, (u8*)key.elems, len) == 1;
    }
    if (!ok) {
        out = "";
    }
    return ok;
}

// -----------------------------------------------------------------------------

// Seal PLAIN under the 32-byte KEY with AES-256-GCM, and fill OUT with a fresh
// 12-byte nonce, the ciphertext and the 16-byte tag.  Return false, with OUT
// empty, on a wrong KEY length or a libcrypto failure.
bool lib_crypto::AesGcmSeal(strptr key, strptr plain, algo::cstring &out) {
    out = "";
    algo::cstring nonce;
    bool ok = elems_N(key) == 32;
    if (ok) {
        ok = lib_crypto::RandomBytes(12, nonce);
    }
    EVP_CIPHER_CTX *ctx = ok ? EVP_CIPHER_CTX_new() : NULL;
    ok = ok && ctx != NULL;
    if (ok) {
        ok = EVP_EncryptInit_ex(ctx, EVP_aes_256_gcm(), NULL, (const u8*)key.elems, (const u8*)nonce.ch_elems) == 1;
    }
    out << nonce;
    int nout = 0;
    if (ok) {
        algo::aryptr<char> ct = ch_AllocN(out, elems_N(plain));
        ok = EVP_EncryptUpdate(ctx, (u8*)ct.elems, &nout, (const u8*)plain.elems, elems_N(plain)) == 1;
        ok = ok && nout == elems_N(plain);
    }
    u8 tail[16];
    if (ok) {
        ok = EVP_EncryptFinal_ex(ctx, tail, &nout) == 1 && nout == 0;
    }
    if (ok) {
        ok = EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_GET_TAG, 16, tail) == 1;
    }
    if (ctx) {
        EVP_CIPHER_CTX_free(ctx);
    }
    if (ok) {
        out << strptr((char*)tail, 16);
    } else {
        out = "";
    }
    return ok;
}

// -----------------------------------------------------------------------------

// Open SEALED, a value AesGcmSeal made, under the 32-byte KEY into OUT.  Return
// false, with OUT empty, on a value shorter than nonce and tag, a wrong KEY
// length, or a tag that fails, which is what a wrong key or damaged data looks like.
bool lib_crypto::AesGcmOpen(strptr key, strptr sealed, algo::cstring &out) {
    out = "";
    bool ok = elems_N(key) == 32 && elems_N(sealed) >= 28;
    EVP_CIPHER_CTX *ctx = ok ? EVP_CIPHER_CTX_new() : NULL;
    ok = ok && ctx != NULL;
    if (ok) {
        ok = EVP_DecryptInit_ex(ctx, EVP_aes_256_gcm(), NULL, (const u8*)key.elems, (const u8*)sealed.elems) == 1;
    }
    int nct = ok ? elems_N(sealed) - 28 : 0;
    int nout = 0;
    if (ok) {
        algo::aryptr<char> plain = ch_AllocN(out, nct);
        ok = EVP_DecryptUpdate(ctx, (u8*)plain.elems, &nout, (const u8*)sealed.elems + 12, nct) == 1;
        ok = ok && nout == nct;
    }
    if (ok) {
        ok = EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_TAG, 16, (void*)(sealed.elems + 12 + nct)) == 1;
    }
    u8 tail[16];
    if (ok) {
        ok = EVP_DecryptFinal_ex(ctx, tail, &nout) == 1;
    }
    if (ctx) {
        EVP_CIPHER_CTX_free(ctx);
    }
    if (!ok) {
        out = "";
    }
    return ok;
}

// -----------------------------------------------------------------------------

// Whether A and B are equal, in time that does not depend on where they first
// differ: the bytes of the shorter length are compared with CRYPTO_memcmp even when
// the lengths differ, and the two results combine with no branch, so a token hash,
// a crypt output or a SCRAM proof is judged in the same time whatever was offered.
bool lib_crypto::SameQ(strptr a, strptr b) {
    i64 n = i64_Min(elems_N(a), elems_N(b));
    int bytes_differ = n > 0 ? CRYPTO_memcmp(a.elems, b.elems, size_t(n)) : 0;
    return (elems_N(a) == elems_N(b)) & (bytes_differ == 0);
}

// -----------------------------------------------------------------------------

// Raise TEXT, zero-padded on the right to the length of the modulus, to the
// power E_HEX modulo N_HEX, both hex, and fill OUT with the result as lowercase
// hex: textbook RSA with no padding scheme, as a device's login page computes
// it.  Return false, with OUT empty, on bad hex, a TEXT longer than the modulus,
// or a libcrypto failure.
bool lib_crypto::RsaRaw(strptr text, strptr n_hex, strptr e_hex, algo::cstring &out) {
    out = "";
    BIGNUM *n = NULL;
    BIGNUM *e = NULL;
    BIGNUM *m = NULL;
    BIGNUM *c = BN_new();
    BN_CTX *ctx = BN_CTX_new();
    bool ok = c != NULL && ctx != NULL;
    if (ok) {
        ok = BN_hex2bn(&n, Zeroterm(tempstr(n_hex))) == elems_N(n_hex) && elems_N(n_hex) > 0;
    }
    if (ok) {
        ok = BN_hex2bn(&e, Zeroterm(tempstr(e_hex))) == elems_N(e_hex) && elems_N(e_hex) > 0;
    }
    int keylen = ok ? (BN_num_bits(n) + 7) / 8 : 0;
    ok = ok && elems_N(text) <= keylen;
    tempstr padded(text);
    for (int i = ch_N(padded); ok && i < keylen; i++) {
        padded << '\0';
    }
    if (ok) {
        m = BN_bin2bn((const u8*)padded.ch_elems, ch_N(padded), NULL);
        ok = m != NULL;
    }
    if (ok) {
        ok = BN_mod_exp(c, m, e, n, ctx) == 1;
    }
    char *hex = ok ? BN_bn2hex(c) : NULL;
    if (hex) {
        out << hex;
        MakeLower(out);
        OPENSSL_free(hex);
    }
    ok = ok && hex != NULL;
    BN_CTX_free(ctx);
    BN_free(c);
    BN_free(m);
    BN_free(e);
    BN_free(n);
    return ok;
}

// -----------------------------------------------------------------------------

// Fill OUT with the RS256 signature of DATA, the RSASSA-PKCS1-v1_5 signature of
// its SHA-256, under the private key PEM, as a JWT signs its header and claims.
// Return false, with OUT empty and the reason in ERR, on a PEM that holds no
// readable private key, a key other than RSA, or a libcrypto failure.  An
// encrypted PEM reads as no key: the empty passphrase is given, so libcrypto never
// prompts on the terminal.  No message carries the key.
bool lib_crypto::SignRs256(strptr pem, strptr data, algo::cstring &out, algo::cstring &err) {
    out = "";
    BIO *bio = BIO_new_mem_buf(pem.elems, pem.n_elems);
    EVP_PKEY *pkey = bio ? PEM_read_bio_PrivateKey(bio, NULL, NULL, (void*)"") : NULL;
    bool rsa = pkey && EVP_PKEY_base_id(pkey) == EVP_PKEY_RSA;
    EVP_MD_CTX *ctx = rsa ? EVP_MD_CTX_new() : NULL;
    bool ok = ctx != NULL;
    if (!pkey) {
        err = "the PEM holds no private key";
    } else if (!rsa) {
        err = "the PEM holds a key other than RSA, which RS256 needs";
    }
    if (ok) {
        ok = EVP_DigestSignInit(ctx, NULL, EVP_sha256(), NULL, pkey) == 1;
    }
    if (ok) {
        ok = EVP_DigestSignUpdate(ctx, data.elems, data.n_elems) == 1;
    }
    size_t len = 0;
    if (ok) {
        ok = EVP_DigestSignFinal(ctx, NULL, &len) == 1;
    }
    if (ok) {
        algo::aryptr<char> sig = ch_AllocN(out, i64(len));
        ok = EVP_DigestSignFinal(ctx, (u8*)sig.elems, &len) == 1;
        out.ch_n = int(len);
    }
    if (rsa && !ok) {
        err = "libcrypto refused to sign";
    }
    if (!ok) {
        out = "";
    }
    EVP_MD_CTX_free(ctx);
    EVP_PKEY_free(pkey);
    BIO_free(bio);
    return ok;
}
