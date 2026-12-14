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
// scrypt, AES-GCM and AES-CTR, a constant-time compare, raw RSA and RS256 signatures.  A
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
#include <openssl/core_names.h>
#include <openssl/param_build.h>
#include <openssl/params.h>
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

// Free the keyed context of HMAC and wipe the key it holds, so the key stays in memory
// only while the context is keyed with it.
void lib_crypto::ctx_Cleanup(lib_crypto::FHmac &hmac) {
    if (hmac.ctx) {
        EVP_MAC_CTX_free(hmac.ctx);
        hmac.ctx = NULL;
    }
    OPENSSL_cleanse(hmac.key.ch_elems, ch_N(hmac.key));
    hmac.key = "";
    hmac.hash = "";
}

// Key a new context of HMAC for HASH and KEY, in place of the one it holds.  Return false
// on a libcrypto failure, leaving HMAC with no context.
static bool HmacRekey(lib_crypto::FHmac &hmac, strptr hash, strptr key) {
    ctx_Cleanup(hmac);
    EVP_MAC *mac = EVP_MAC_fetch(NULL, "HMAC", NULL);
    hmac.ctx = mac ? EVP_MAC_CTX_new(mac) : NULL;
    if (mac) {
        EVP_MAC_free(mac);
    }
    tempstr name(hash);
    OSSL_PARAM params[2];
    params[0] = OSSL_PARAM_construct_utf8_string("digest", Zeroterm(name), 0);
    params[1] = OSSL_PARAM_construct_end();
    // a NULL key would mean the key already set, so an empty key points at a byte
    u8 empty = 0;
    bool ok = hmac.ctx != NULL;
    ok = ok && EVP_MAC_init(hmac.ctx, key.n_elems > 0 ? (const u8*)key.elems : &empty, size_t(key.n_elems), params) == 1;
    if (ok) {
        hmac.hash = hash;
        hmac.key = key;
    } else {
        ctx_Cleanup(hmac);
    }
    return ok;
}

// Append HMAC(KEY, DATA) under HASH to OUT.  Return false, appending nothing, for
// an unknown HASH or a libcrypto failure.  The context stays keyed (FDb.hmac): a call
// with the hash and key of the last call restarts it from the key it holds, and skips
// the algorithm fetch and the key setup, which cost several times the MAC of a short
// DATA; another hash or key keys it again.
bool lib_crypto::Hmac(strptr hash, strptr key, strptr data, algo::cstring &out) {
    lib_crypto::FHmac &hmac = lib_crypto::_db.hmac;
    bool ok = FindDigest(hash) != NULL;
    bool keyed = ok && hmac.ctx != NULL && hmac.hash == hash && lib_crypto::SameQ(hmac.key, key);
    if (keyed) {
        ok = EVP_MAC_init(hmac.ctx, NULL, 0, NULL) == 1;
    } else if (ok) {
        ok = HmacRekey(hmac, hash, key);
    }
    u8 mac[EVP_MAX_MD_SIZE];
    size_t n = 0;
    ok = ok && EVP_MAC_update(hmac.ctx, (const u8*)data.elems, size_t(data.n_elems)) == 1;
    ok = ok && EVP_MAC_final(hmac.ctx, mac, &n, sizeof(mac)) == 1;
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

// Return the AES cipher of MODE ("gcm" or "ctr") for a key of N bytes (16, 24 or
// 32), or NULL for another length.
static const EVP_CIPHER *AesCipher(strptr mode, int n) {
    const EVP_CIPHER *ret = NULL;
    bool gcm = mode == "gcm";
    if (n == 16) {
        ret = gcm ? EVP_aes_128_gcm() : EVP_aes_128_ctr();
    } else if (n == 24) {
        ret = gcm ? EVP_aes_192_gcm() : EVP_aes_192_ctr();
    } else if (n == 32) {
        ret = gcm ? EVP_aes_256_gcm() : EVP_aes_256_ctr();
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Whether KEY is an AES key: 16, 24 or 32 bytes.
bool lib_crypto::AesKeyQ(strptr key) {
    return AesCipher("gcm", elems_N(key)) != NULL;
}

// -----------------------------------------------------------------------------

// Run CIPHER (AesCipher) over IN under KEY and the nonce or counter block IV, encrypting
// when ENC is set and decrypting when not, with the additional data AAD of a GCM cipher,
// and append the result to OUT.  A decryption checks the 16-byte TAG it is given; an
// encryption with GETTAG set appends the 16-byte tag after the result.  Return false,
// with OUT as it was, on a NULL CIPHER, a libcrypto failure or a tag that fails.
static bool AesRun(const EVP_CIPHER *cipher, bool enc, strptr key, strptr iv, strptr aad, strptr in, strptr tag, bool gettag, algo::cstring &out) {
    i32 n0 = ch_N(out);
    EVP_CIPHER_CTX *ctx = cipher ? EVP_CIPHER_CTX_new() : NULL;
    int nout = 0;
    bool ok = ctx && EVP_CipherInit_ex(ctx, cipher, NULL, (const u8*)key.elems, (const u8*)iv.elems, enc ? 1 : 0) == 1;
    ok = ok && (elems_N(aad) == 0 || EVP_CipherUpdate(ctx, NULL, &nout, (const u8*)aad.elems, elems_N(aad)) == 1);
    if (ok) {
        algo::aryptr<char> res = ch_AllocN(out, elems_N(in));
        ok = EVP_CipherUpdate(ctx, (u8*)res.elems, &nout, (const u8*)in.elems, elems_N(in)) == 1 && nout == elems_N(in);
    }
    ok = ok && (elems_N(tag) == 0 || EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_TAG, 16, (void*)tag.elems) == 1);
    u8 tail[16];
    ok = ok && EVP_CipherFinal_ex(ctx, tail, &nout) == 1 && nout == 0;
    ok = ok && (!gettag || EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_GET_TAG, 16, tail) == 1);
    if (ctx) {
        EVP_CIPHER_CTX_free(ctx);
    }
    if (ok && gettag) {
        out << strptr((char*)tail, 16);
    }
    if (!ok) {
        out.ch_n = n0;
    }
    return ok;
}

// -----------------------------------------------------------------------------

// Encrypt PLAIN under KEY (16, 24 or 32 bytes) with AES-GCM, the 12-byte NONCE and the
// additional data AAD, and append the ciphertext and the 16-byte tag to OUT.  Return
// false, with OUT as it was, on a wrong KEY or NONCE length or a libcrypto failure.
// The caller gives each nonce once per key.
bool lib_crypto::AesGcmEncrypt(strptr key, strptr nonce, strptr aad, strptr plain, algo::cstring &out) {
    return elems_N(nonce) == 12 && AesRun(AesCipher("gcm", elems_N(key)), true, key, nonce, aad, plain, strptr(), true, out);
}

// -----------------------------------------------------------------------------

// Decrypt SEALED, a ciphertext and its 16-byte tag, under KEY (16, 24 or 32 bytes) with
// AES-GCM, the 12-byte NONCE and the additional data AAD, and append the plaintext to
// OUT.  Return false, with OUT as it was, on a wrong KEY or NONCE length, a SEALED
// shorter than the tag, or a tag that fails, which is what a wrong key, a wrong AAD or
// damaged data looks like.
bool lib_crypto::AesGcmDecrypt(strptr key, strptr nonce, strptr aad, strptr sealed, algo::cstring &out) {
    int nct = elems_N(sealed) - 16;
    return elems_N(nonce) == 12 && nct >= 0
        && AesRun(AesCipher("gcm", elems_N(key)), false, key, nonce, aad, algo::FirstN(sealed, nct), algo::RestFrom(sealed, nct), false, out);
}

// -----------------------------------------------------------------------------

// Encrypt or decrypt IN under KEY (16, 24 or 32 bytes) with AES-CTR from the 16-byte
// counter block IV, and append the result to OUT; the two directions are one function.
// Return false, with OUT as it was, on a wrong KEY or IV length or a libcrypto failure.
bool lib_crypto::AesCtr(strptr key, strptr iv, strptr in, algo::cstring &out) {
    return elems_N(iv) == 16 && AesRun(AesCipher("ctr", elems_N(key)), true, key, iv, strptr(), in, strptr(), false, out);
}

// -----------------------------------------------------------------------------

// Seal PLAIN under the 32-byte KEY with AES-256-GCM, and fill OUT with a fresh
// 12-byte nonce, the ciphertext and the 16-byte tag (AesGcmEncrypt, with no additional
// data).  Return false, with OUT empty, on a wrong KEY length or a libcrypto failure.
bool lib_crypto::AesGcmSeal(strptr key, strptr plain, algo::cstring &out) {
    algo::cstring nonce;
    out = "";
    bool ok = elems_N(key) == 32 && lib_crypto::RandomBytes(12, nonce);
    if (ok) {
        out << nonce;
    }
    ok = ok && lib_crypto::AesGcmEncrypt(key, nonce, strptr(), plain, out);
    if (!ok) {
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
    ok = ok && lib_crypto::AesGcmDecrypt(key, strptr(sealed.elems, 12), strptr(), algo::RestFrom(sealed, 12), out);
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

// -----------------------------------------------------------------------------

// True when SIG is the RS256 signature of DATA, the RSASSA-PKCS1-v1_5 signature of its
// SHA-256, under the RSA public key whose modulus is N and public exponent is E, each a
// big-endian unsigned integer as a JWK's `n` and `e` decode to.  False on a bad signature,
// a modulus under 2048 bits, an empty exponent, or a libcrypto failure.
bool lib_crypto::Rs256SignatureQ(strptr n, strptr e, strptr data, strptr sig) {
    BIGNUM *bn_n = BN_bin2bn((const u8*)n.elems, n.n_elems, NULL);
    BIGNUM *bn_e = BN_bin2bn((const u8*)e.elems, e.n_elems, NULL);
    bool ok = bn_n && bn_e && BN_num_bits(bn_n) >= 2048 && !BN_is_zero(bn_e);
    OSSL_PARAM_BLD *bld = ok ? OSSL_PARAM_BLD_new() : NULL;
    ok = bld != NULL;
    ok = ok && OSSL_PARAM_BLD_push_BN(bld, OSSL_PKEY_PARAM_RSA_N, bn_n) == 1;
    ok = ok && OSSL_PARAM_BLD_push_BN(bld, OSSL_PKEY_PARAM_RSA_E, bn_e) == 1;
    OSSL_PARAM *params = ok ? OSSL_PARAM_BLD_to_param(bld) : NULL;
    EVP_PKEY_CTX *kctx = params ? EVP_PKEY_CTX_new_from_name(NULL, "RSA", NULL) : NULL;
    EVP_PKEY *pkey = NULL;
    ok = kctx != NULL;
    ok = ok && EVP_PKEY_fromdata_init(kctx) == 1;
    ok = ok && EVP_PKEY_fromdata(kctx, &pkey, EVP_PKEY_PUBLIC_KEY, params) == 1;
    EVP_MD_CTX *ctx = ok ? EVP_MD_CTX_new() : NULL;
    ok = ctx != NULL;
    ok = ok && EVP_DigestVerifyInit(ctx, NULL, EVP_sha256(), NULL, pkey) == 1;
    ok = ok && EVP_DigestVerify(ctx, (const u8*)sig.elems, size_t(sig.n_elems), (const u8*)data.elems, size_t(data.n_elems)) == 1;
    EVP_MD_CTX_free(ctx);
    EVP_PKEY_free(pkey);
    EVP_PKEY_CTX_free(kctx);
    OSSL_PARAM_free(params);
    OSSL_PARAM_BLD_free(bld);
    BN_free(bn_e);
    BN_free(bn_n);
    return ok;
}
