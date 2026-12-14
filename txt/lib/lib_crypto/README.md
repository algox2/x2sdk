## lib_crypto - Hash, random, HMAC, KDF, AES-GCM and RSA calls on OpenSSL libcrypto
<a href="#lib_crypto"></a>
lib_crypto holds the calls into OpenSSL's libcrypto that tools share, so a tool
that needs a digest, random bytes or a signature links this library and writes no
libcrypto call of its own.  A hash is named as OpenSSL names it:
`sha1`, `sha256`, `sha512`, `md5`.  An unknown name answers false and writes
nothing.  Each function reports failure in its return value and prints
nothing, so the caller reports it in its own terms.

| function                         | description |
| -------------------------------- | ----------- |
| `RandomBytes`                    | n bytes from the system random source |
| `Digest`, `DigestFile`           | the digest of a string, or of a file read in 64 KiB pieces |
| `Hmac`, `Pbkdf2`                 | HMAC, and PBKDF2-HMAC with as many bytes as the digest |
| `Scrypt`                         | scrypt at the cost, block size and parallelism given |
| `AesGcmSeal`, `AesGcmOpen`       | AES-256-GCM as nonce, ciphertext and tag |
| `AesGcmEncrypt`, `AesGcmDecrypt` | AES-GCM of a 16, 24 or 32-byte key, a given nonce and AAD |
| `AesCtr`                         | AES-CTR from a given counter block, both directions |
| `AesKeyQ`                        | whether a key has an AES length |
| `SameQ`                          | a compare whose time does not show where two strings differ |
| `RsaRaw`                         | textbook RSA with no padding scheme, as a device's login page computes it |
| `SignRs256`                      | the RS256 signature of a JWT under a PEM private key |

- TLS (libssl) stays with the servers and clients that open TLS connections.
  The streaming SHA-1 of `include/sha.h`, which the toolchain uses,
  stays in algo_lib.
- credd links lib_crypto, so it ships in the openacr package.
- Base64url is in algo_lib (`algo::strptr_PrintBase64Url`,
  `algo::strptr_ReadBase64Url`), since it is an encoding.
- The unit tests `lib_crypto.%` check each function against a published vector
  or against the openssl CLI.
