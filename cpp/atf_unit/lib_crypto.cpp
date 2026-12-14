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
// Target: atf_unit (exe) -- Unit tests (see unittest table)
// Exceptions: yes
// Source: cpp/atf_unit/lib_crypto.cpp
//

#include "include/algo.h"
#include "include/atf_unit.h"
#include "include/lib_crypto.h"

// Return STR as lowercase hex.
static tempstr ToHex(strptr str) {
    tempstr ret;
    for (int i = 0; i < elems_N(str); i++) {
        u8 c = u8(str.elems[i]);
        ret << "0123456789abcdef"[c >> 4] << "0123456789abcdef"[c & 15];
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Hash "abc" under each hash and check the published values, then hash a file.
// 1. Check that sha256, sha1 and md5 of "abc" are the FIPS 180 and RFC 1321 values.
// 2. Check that sha512 of "abc" starts with its FIPS 180 value and is 64 bytes.
// 3. Check that an unknown hash, or a name in the wrong case, answers false and appends nothing.
// 4. Check that DigestFile of a file holding "abc" gives the sha256 of step 1.
// 5. Check that DigestFile of a missing file answers false and appends nothing.
void atf_unit::unittest_lib_crypto_Digest() {
    algo::cstring out;
    vrfy_(lib_crypto::Digest("sha256", "abc", out));
    TESTCMP(ToHex(out), strptr("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));
    out = "";
    vrfy_(lib_crypto::Digest("sha1", "abc", out));
    TESTCMP(ToHex(out), strptr("a9993e364706816aba3e25717850c26c9cd0d89d"));
    out = "";
    vrfy_(lib_crypto::Digest("md5", "abc", out));
    TESTCMP(ToHex(out), strptr("900150983cd24fb0d6963f7d28e17f72"));
    out = "";
    vrfy_(lib_crypto::Digest("sha512", "abc", out));
    TESTCMP(ToHex(ch_FirstN(out, 8)), strptr("ddaf35a193617aba"));
    TESTCMP(lib_crypto::GetDigestLen("sha512"), 64);
    out = "";
    vrfy_(!lib_crypto::Digest("sha3", "abc", out));
    TESTCMP(ch_N(out), 0);
    vrfy_(!lib_crypto::HashQ("SHA256"));
    tempstr path(tempstr() << "temp/atf_unit.lib_crypto.digest." << getpid());
    algo::StringToFile("abc", path);
    out = "";
    vrfy_(lib_crypto::DigestFile("sha256", path, out));
    TESTCMP(ToHex(out), strptr("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));
    out = "";
    vrfy_(!lib_crypto::DigestFile("sha256", tempstr() << path << ".missing", out));
    TESTCMP(ch_N(out), 0);
}

// -----------------------------------------------------------------------------

// Derive keys with HMAC, PBKDF2 and scrypt and check the published vectors.
// 1. Check that HMAC-SHA-256 gives RFC 4231 test case 2.
// 2. Check that PBKDF2-HMAC-SHA-256 of password and salt at one round gives its published value.
// 3. Check that Pbkdf2 refuses zero rounds, with OUT empty, and an unknown hash.
// 4. Check that scrypt with an empty password and salt, N 16, r 1, p 1 gives RFC 7914's first vector.
void atf_unit::unittest_lib_crypto_Hmac() {
    algo::cstring out;
    vrfy_(lib_crypto::Hmac("sha256", "Jefe", "what do ya want for nothing?", out));
    TESTCMP(ToHex(out), strptr("5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843"));
    vrfy_(lib_crypto::Pbkdf2("sha256", "password", "salt", 1, out));
    TESTCMP(ToHex(out), strptr("120fb6cffcf8b32c43e7225256c4f837a86548c92ccc35480805987cb70be17b"));
    vrfy_(!lib_crypto::Pbkdf2("sha256", "password", "salt", 0, out));
    TESTCMP(ch_N(out), 0);
    vrfy_(!lib_crypto::Pbkdf2("nohash", "password", "salt", 1, out));
    vrfy_(lib_crypto::Scrypt("", "", 16, 1, 1, 64*1024*1024, 64, out));
    TESTCMP(ToHex(out), strptr("77d6576238657b203b19ca42c18a0497f16b4844e3074ae8dfdffa3fede21442"
                               "fcd0069ded0948f8326a753a0fc81f17e8d3e0fb2e0d3628cf35e20c38d18906"));
}

// -----------------------------------------------------------------------------

// Seal a text with AES-256-GCM, open it, and open values that must fail.
// 1. Check that the sealed value is nonce, ciphertext and tag long and opens to the text.
// 2. Check that a changed ciphertext byte opens to false, with OUT empty.
// 3. Check that a key of another value or length, and a value shorter than nonce and tag, open to false.
// 4. Check that a seal under a short key answers false, with OUT empty.
void atf_unit::unittest_lib_crypto_AesGcm() {
    tempstr key("0123456789abcdef0123456789abcdef");
    algo::cstring sealed;
    vrfy_(lib_crypto::AesGcmSeal(key, "the secret", sealed));
    TESTCMP(ch_N(sealed), 12 + 10 + 16);
    algo::cstring plain;
    vrfy_(lib_crypto::AesGcmOpen(key, sealed, plain));
    TESTCMP(plain, strptr("the secret"));
    algo::cstring changed(sealed);
    changed.ch_elems[14] ^= 1;
    vrfy_(!lib_crypto::AesGcmOpen(key, changed, plain));
    TESTCMP(ch_N(plain), 0);
    vrfy_(!lib_crypto::AesGcmOpen("0123456789abcdef0123456789abcdeX", sealed, plain));
    vrfy_(!lib_crypto::AesGcmOpen("short", sealed, plain));
    vrfy_(!lib_crypto::AesGcmOpen(key, ch_FirstN(sealed, 27), plain));
    vrfy_(!lib_crypto::AesGcmSeal("short", "x", sealed));
    TESTCMP(ch_N(sealed), 0);
}

// -----------------------------------------------------------------------------

// Return the bytes of HEX, two lowercase hex digits each.
static tempstr FromHex(strptr hex) {
    tempstr ret;
    for (int i = 0; i + 1 < elems_N(hex); i += 2) {
        u8 hi = 0;
        u8 lo = 0;
        vrfy_(algo::ParseHex1(u8(hex.elems[i]), hi) && algo::ParseHex1(u8(hex.elems[i + 1]), lo));
        ret << char(hi * 16 + lo);
    }
    return ret;
}

// Encrypt the published vectors of AES-GCM with AAD and of AES-CTR, and decrypt them
// back.
// 1. Check that AesGcmEncrypt of test case 4 of the GCM specification (AES-128, a
//    60-byte plaintext, 20 bytes of AAD) gives its ciphertext and tag, appended to what
//    OUT held.
// 2. Check that AesGcmDecrypt opens them to the plaintext, and that another AAD, or a
//    changed tag, opens to false with OUT as it was.
// 3. Check that AesCtr of the first block of the CTR-AES128 vector of NIST SP 800-38A
//    gives its ciphertext, and of the ciphertext the plaintext.
// 4. Check that a key of 20 bytes, a nonce of 11 and a counter block of 15 answer false,
//    and that AesKeyQ is true for 16, 24 and 32 bytes only.
void atf_unit::unittest_lib_crypto_AesVector() {
    tempstr key(FromHex("feffe9928665731c6d6a8f9467308308"));
    tempstr nonce(FromHex("cafebabefacedbaddecaf888"));
    tempstr aad(FromHex("feedfacedeadbeeffeedfacedeadbeefabaddad2"));
    tempstr plain(FromHex("d9313225f88406e5a55909c5aff5269a86a7a9531534f7da2e4c303d8a318a72"
                          "1c3c0c95956809532fcf0e2449a6b525b16aedf5aa0de657ba637b39"));
    algo::cstring sealed("x");
    vrfy_(lib_crypto::AesGcmEncrypt(key, nonce, aad, plain, sealed));
    TESTCMP(ToHex(sealed), strptr("78" "42831ec2217774244b7221b784d0d49ce3aa212f2c02a4e035c17e2329aca12e"
                                  "21d514b25466931c7d8f6a5aac84aa051ba30b396a0aac973d58e091"
                                  "5bc94fbc3221a5db94fae95ae7121a47"));
    algo::cstring opened;
    vrfy_(lib_crypto::AesGcmDecrypt(key, nonce, aad, algo::ch_RestFrom(sealed, 1), opened));
    TESTCMP(ToHex(opened), ToHex(plain));
    algo::cstring kept("y");
    vrfy_(!lib_crypto::AesGcmDecrypt(key, nonce, "other", algo::ch_RestFrom(sealed, 1), kept));
    TESTCMP(kept, strptr("y"));
    algo::cstring changed(sealed);
    changed.ch_elems[ch_N(changed) - 1] ^= 1;
    vrfy_(!lib_crypto::AesGcmDecrypt(key, nonce, aad, algo::ch_RestFrom(changed, 1), kept));
    TESTCMP(kept, strptr("y"));
    tempstr ctrkey(FromHex("2b7e151628aed2a6abf7158809cf4f3c"));
    tempstr iv(FromHex("f0f1f2f3f4f5f6f7f8f9fafbfcfdfeff"));
    algo::cstring ct;
    vrfy_(lib_crypto::AesCtr(ctrkey, iv, FromHex("6bc1bee22e409f96e93d7e117393172a"), ct));
    TESTCMP(ToHex(ct), strptr("874d6191b620e3261bef6864990db6ce"));
    algo::cstring back;
    vrfy_(lib_crypto::AesCtr(ctrkey, iv, ct, back));
    TESTCMP(ToHex(back), strptr("6bc1bee22e409f96e93d7e117393172a"));
    algo::cstring none;
    vrfy_(!lib_crypto::AesGcmEncrypt("01234567890123456789", nonce, aad, plain, none));
    vrfy_(!lib_crypto::AesGcmEncrypt(key, "01234567890", aad, plain, none));
    vrfy_(!lib_crypto::AesCtr(ctrkey, "012345678901234", plain, none));
    TESTCMP(ch_N(none), 0);
    TESTCMP(tempstr() << lib_crypto::AesKeyQ(key) << lib_crypto::AesKeyQ("012345678901234567890123")
            << lib_crypto::AesKeyQ("01234567890123456789012345678901") << lib_crypto::AesKeyQ("01234567890123456789"), strptr("YYYN"));
}

// -----------------------------------------------------------------------------

// Compare strings with SameQ.
// 1. Check that equal strings, and two empty strings, are the same.
// 2. Check that strings of one length that differ in the first or the last byte differ.
// 3. Check that a string and its prefix differ, in either order.
void atf_unit::unittest_lib_crypto_SameQ() {
    vrfy_(lib_crypto::SameQ("abcdef", "abcdef"));
    vrfy_(lib_crypto::SameQ("", ""));
    vrfy_(!lib_crypto::SameQ("abcdef", "Abcdef"));
    vrfy_(!lib_crypto::SameQ("abcdef", "abcdeF"));
    vrfy_(!lib_crypto::SameQ("abc", "abcdef"));
    vrfy_(!lib_crypto::SameQ("abcdef", "abc"));
}

// -----------------------------------------------------------------------------


// Encrypt with raw RSA and sign with RS256, and check values from other tools.
// 1. Check that RsaRaw of "hi", zero-padded to a 32-bit modulus, gives Python's pow.
// 2. Check that RsaRaw refuses a text longer than the modulus and a modulus of bad hex, with OUT empty.
// 3. Check that SignRs256 of "header.claims" under test/crt/rs256.key, a 1024-bit key made
// for this test alone, gives the signature openssl dgst -sha256 -sign gave.
// 4. Check that SignRs256 refuses a PEM with no key, with OUT empty and the reason in ERR.
// 5. Check that SignRs256 refuses test/crt/rs256enc.key, the same key under a
// passphrase, as no key, with no prompt, since a prompt blocks an unattended caller.
// 6. Check that SignRs256 refuses test/crt/ec256.key, a P-256 key, as other than RSA.
void atf_unit::unittest_lib_crypto_Rsa() {
    algo::cstring out;
    vrfy_(lib_crypto::RsaRaw("hi", "C3A5D1F7", "10001", out));
    TESTCMP(out, strptr("16f6a91b"));
    vrfy_(!lib_crypto::RsaRaw("hello", "C3A5D1F7", "10001", out));
    vrfy_(!lib_crypto::RsaRaw("hi", "C3A5D1FZ", "10001", out));
    TESTCMP(ch_N(out), 0);
    algo::cstring sig;
    algo::cstring err;
    algo::cstring pem(algo::FileToString("test/crt/rs256.key"));
    vrfy_(lib_crypto::SignRs256(pem, "header.claims", sig, err));
    algo::cstring sig_b64;
    algo::strptr_PrintBase64(sig, sig_b64);
    TESTCMP(sig_b64, strptr("J6CU2LMf/6aWAU/WAHhnYRxtQsudaDOKiW8cz92Gbu46mEWASkMSmwn/vsAn3nXS0QH3ihwnp3uoG5WRLWqPCm//"
                            "stH6h7pLGIMGXmBT7b/XhPWENAH825I/Hl95F3byOA6zpobLUtW8U83wmaL9bSUpqd7qwTemhc61Y50i+lY="));
    vrfy_(!lib_crypto::SignRs256("no key here", "header.claims", sig, err));
    TESTCMP(ch_N(sig), 0);
    TESTCMP(err, strptr("the PEM holds no private key"));
    vrfy_(!lib_crypto::SignRs256(algo::FileToString("test/crt/rs256enc.key"), "header.claims", sig, err));
    TESTCMP(err, strptr("the PEM holds no private key"));
    vrfy_(!lib_crypto::SignRs256(algo::FileToString("test/crt/ec256.key"), "header.claims", sig, err));
    TESTCMP(ch_N(sig), 0);
    TESTCMP(err, strptr("the PEM holds a key other than RSA, which RS256 needs"));
}
