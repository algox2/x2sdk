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
// Target: lib_parquet (lib) -- Writes Avro bodies to a Parquet file. Reads a Parquet file as JSON rows
// Exceptions: yes
// Source: cpp/lib_parquet/crypt.cpp -- Parquet modular encryption: modules, keys and the footer
//
// An encrypted file holds each part as a module: the 4-byte length of the rest, a
// 12-byte nonce, and the ciphertext, which AES-GCM follows with a 16-byte tag.
// - The AAD of a module is the file AAD (the AAD prefix and aad_file_unique), the module
//   type (lib_parquet.Module), and, but for the footer, the row group and column ordinals,
//   two bytes each; a data page and its header add the page ordinal.  A module moved to
//   another place in the file, or to another file, fails its tag.
// - AES_GCM_V1 seals every module with AES-GCM.  AES_GCM_CTR_V1 encrypts the page bodies
//   with AES-CTR, from the nonce and the counter 1, and seals the rest with AES-GCM.
// - A column is encrypted with the footer key or a key of its own.  The writer takes the
//   keys from Writeopt.key; the reader asks the caller's key hook (FDb.h_key) for each,
//   with the column's path and the key_metadata the file holds.
// - An encrypted footer is FileCryptoMetaData, plaintext, and the footer module, between
//   PARE magics.  A plaintext footer names the cipher, and ends with the nonce and the
//   AES-GCM tag of the footer under the footer key, a signature the reader checks when
//   the key hook gives the footer key.
// - The CRC of a page is of the bytes the file stores: the page module.

#include "include/algo.h"
#include "include/lib_crypto.h"
#include "include/lib_parquet.h"

// Whether ORD fits the two bytes of an ordinal in a module AAD.
static bool OrdinalQ(i64 ord) {
    return ord >= 0 && ord <= INT16_MAX;
}

// Append ORD to OUT as two bytes, little-endian.
static void PutOrdinal(algo::cstring &out, i32 ord) {
    out << char(ord & 0xff) << char((ord >> 8) & 0xff);
}

// Return the AAD of a module of type MODULE (the file header says what it holds).
static tempstr ModuleAad(lib_parquet::Crypt &crypt, u8 module, i32 rg, i32 col, i32 page) {
    tempstr ret;
    ret << crypt.aad << char(module);
    if (module != lib_parquet_Module_value_footer) {
        PutOrdinal(ret, rg);
        PutOrdinal(ret, col);
    }
    if (module == lib_parquet_Module_value_datapage || module == lib_parquet_Module_value_datahead) {
        PutOrdinal(ret, page);
    }
    return ret;
}

// Whether a module of type MODULE is AES-CTR in CRYPT: a page body of AES_GCM_CTR_V1.
static bool CtrQ(lib_parquet::Crypt &crypt, u8 module) {
    return crypt.ctr && (module == lib_parquet_Module_value_datapage || module == lib_parquet_Module_value_dictpage);
}

// Return the AES-CTR counter block of NONCE: the nonce, then the counter 1 in four bytes.
static tempstr CtrIv(algo::strptr nonce) {
    tempstr ret;
    ret << nonce << char(0) << char(0) << char(0) << char(1);
    return ret;
}

// Append to OUT the module of PLAIN, of type MODULE, row group RG, column COL and page
// PAGE, under KEY: its length, a fresh nonce, and the ciphertext, AES-CTR or AES-GCM by
// the cipher of CRYPT.  A writer with an ordinal past two bytes, or a libcrypto failure,
// throws.
void lib_parquet::SealModule(lib_parquet::Crypt &crypt, algo::strptr key, u8 module, i32 rg, i32 col, i32 page, algo::memptr plain, algo::ByteAry &out) {
    vrfy(OrdinalQ(rg) && OrdinalQ(col) && OrdinalQ(page), tempstr() << "lib_parquet.ordinal  rg:" << rg << "  col:" << col << "  page:" << page
         << "  comment:\"an encrypted file holds at most 32768 row groups, columns and pages of a chunk\"");
    algo::cstring nonce;
    bool ok = lib_crypto::RandomBytes(12, nonce);
    algo::cstring sealed(nonce);
    if (ok && CtrQ(crypt, module)) {
        ok = lib_crypto::AesCtr(key, CtrIv(nonce), algo::memptr_ToStrptr(plain), sealed);
    } else if (ok) {
        ok = lib_crypto::AesGcmEncrypt(key, nonce, ModuleAad(crypt, module, rg, col, page), algo::memptr_ToStrptr(plain), sealed);
    }
    vrfy(ok, "lib_parquet.seal  comment:\"libcrypto does not encrypt a module\"");
    algo::EncodeLEU32(out, u32(ch_N(sealed)));
    ary_Addary(out, algo::strptr_ToMemptr(sealed));
}

// Replace BYTES, a part of column COL of FILE in row group RG, with its module of type
// MODULE and page ordinal PAGE under the column's key (SealModule).  A column with no key
// keeps BYTES as they are.
void lib_parquet::StoreModule(lib_parquet::FFile &file, lib_parquet::Col &col, u8 module, i32 rg, i32 page, algo::ByteAry &bytes) {
    if (ch_N(col.key) > 0) {
        algo::ByteAry plain;
        algo::TSwap(plain, bytes);
        lib_parquet::SealModule(file.crypt, col.key, module, rg, i32(col_rowid_Get(file, col)), page, ary_Getary(plain), bytes);
    }
}

// Take a module from the front of BUF, decrypt it under KEY as SealModule sealed it, and
// append the plaintext to OUT.  Return false, with BUF and OUT as they were, for an
// ordinal past two bytes, a length past BUF, or a tag that fails: a wrong key, a wrong
// AAD prefix, a module moved, or damaged data.  An AES-CTR body has no tag; damage to it
// shows as a page that does not decode.
bool lib_parquet::OpenModule(lib_parquet::Crypt &crypt, algo::strptr key, u8 module, i32 rg, i32 col, i32 page, algo::memptr &buf, algo::ByteAry &out) {
    algo::memptr rest = buf;
    u32 len = 0;
    bool ok = OrdinalQ(rg) && OrdinalQ(col) && OrdinalQ(page);
    ok = ok && algo::DecodeLEU32(rest, len);
    ok = ok && len >= 12 && i64(len) <= i64(rest.n_elems);
    algo::strptr body = ok ? algo::strptr((char*)rest.elems, len) : algo::strptr();
    algo::strptr nonce = ok ? algo::strptr(body.elems, 12) : algo::strptr();
    algo::cstring plain;
    if (ok && CtrQ(crypt, module)) {
        ok = lib_crypto::AesCtr(key, CtrIv(nonce), algo::RestFrom(body, 12), plain);
    } else if (ok) {
        ok = lib_crypto::AesGcmDecrypt(key, nonce, ModuleAad(crypt, module, rg, col, page), algo::RestFrom(body, 12), plain);
    }
    if (ok) {
        ary_Addary(out, algo::strptr_ToMemptr(plain));
        buf = algo::RestFrom(rest, len);
    }
    return ok;
}

// Return the key of Writeopt.key whose path is PATH, or NULL.
static lib_parquet::Pqkey *FindKey(lib_parquet::Writeopt &opt, algo::strptr path) {
    lib_parquet::Pqkey *ret = NULL;
    ind_beg(lib_parquet::Writeopt_key_curs, key, opt) {
        if (!ret && key.path == path) {
            ret = &key;
        }
    }ind_end;
    return ret;
}

// Return the cipher parameters of ALG: of AES_GCM_CTR_V1 or AES_GCM_V1, or NULL for a
// cipher with no member set.
static parquet::AesGcm *AlgParam(parquet::EncryptionAlgorithm &alg) {
    return parquet::aes_gcm_ctr_v1_PresentQ(alg) ? &alg.aes_gcm_ctr_v1
        : parquet::aes_gcm_v1_PresentQ(alg) ? &alg.aes_gcm_v1 : NULL;
}

// Set up the encryption of FILE from its Writeopt.  With a member of Writeopt.encrypt
// set, every column is encrypted with the key of its dotted path in Writeopt.key, or
// else with the footer key (the key of the empty path), and the file AAD is the AAD
// prefix and 8 random bytes, which the footer holds as aad_file_unique.  ERR names keys
// with no cipher, an encrypted file with no footer key, a key of a length AES has not,
// a path no column has, a path given twice, and an encrypted file of more columns than
// the two bytes of an AAD ordinal count.
void lib_parquet::SetWriteCrypt(lib_parquet::FFile &file, algo::cstring &err) {
    lib_parquet::Writeopt &opt = file.opt;
    parquet::AesGcm *param = AlgParam(opt.encrypt);
    file.crypt.on = param != NULL;
    file.crypt.ctr = parquet::aes_gcm_ctr_v1_PresentQ(opt.encrypt);
    if (!param && lib_parquet::key_N(opt) > 0) {
        algo::SetIfEmpty(err, "keys are given with no cipher; set a member of Writeopt.encrypt");
    }
    ind_beg(lib_parquet::Writeopt_key_curs, key, opt) {
        tempstr name(ch_N(key.path) > 0 ? tempstr() << "column " << key.path : tempstr() << "the footer");
        if (!lib_crypto::AesKeyQ(key.key)) {
            algo::SetIfEmpty(err, tempstr() << "the key of " << name << " has " << ch_N(key.key) << " bytes; an AES key has 16, 24 or 32");
        }
        if (FindKey(opt, key.path) != &key) {
            algo::SetIfEmpty(err, tempstr() << "the key of " << name << " is given twice");
        }
    }ind_end;
    lib_parquet::Pqkey *footer = FindKey(opt, "");
    if (param && !footer) {
        algo::SetIfEmpty(err, "an encrypted file needs a footer key: a Writeopt.key with an empty path");
    }
    if (param && col_N(file) > INT16_MAX + 1) {
        algo::SetIfEmpty(err, tempstr() << "an encrypted file has at most " << INT16_MAX + 1 << " columns; the schema has " << col_N(file));
    }
    if (param && footer) {
        file.crypt.footkey = footer->key;
        ind_beg(lib_parquet::file_col_curs, col, file) {
            lib_parquet::Pqkey *own = FindKey(opt, lib_parquet::ColPath(col));
            col.key = own ? own->key : footer->key;
            col.keymeta = own ? algo::strptr(own->key_metadata) : algo::strptr();
            col.ownkey = own != NULL;
        }ind_end;
        ind_beg(lib_parquet::Writeopt_key_curs, key, opt) {
            bool found = ch_N(key.path) == 0;
            ind_beg(lib_parquet::file_col_curs, col, file) {
                found = found || lib_parquet::ColPath(col) == key.path;
            }ind_end;
            if (!found) {
                algo::SetIfEmpty(err, tempstr() << "key column " << key.path << " is no column path of the schema");
            }
        }ind_end;
        algo::cstring unique;
        if (!lib_crypto::RandomBytes(8, unique)) {
            algo::SetIfEmpty(err, "libcrypto gives no random bytes for aad_file_unique");
        }
        parquet::aad_file_unique_Set(*param, algo::ByteAry());
        ary_Addary(param->aad_file_unique, algo::strptr_ToMemptr(unique));
        file.crypt.aad = algo::memptr_ToStrptr(ary_Getary(param->aad_prefix));
        file.crypt.aad << unique;
    }
}

// Mark each column chunk of FILE's footer with its key (crypto_metadata), and seal its
// ColumnMetaData into encrypted_column_metadata where the footer must not show it: a
// column with a key of its own, and every column under a plaintext footer.  An encrypted
// footer then drops the meta_data of a column with a key of its own; a plaintext footer
// keeps it, but for its statistics.
void lib_parquet::SealChunkMeta(lib_parquet::FFile &file) {
    for (i32 rg = 0; file.crypt.on && rg < parquet::row_groups_N(file.meta); rg++) {
        parquet::RowGroup &group = parquet::row_groups_qFind(file.meta, rg);
        for (i32 c = 0; c < parquet::columns_N(group); c++) {
            parquet::ColumnChunk &cc = parquet::columns_qFind(group, c);
            lib_parquet::Col &col = lib_parquet::col_qFind(file, c);
            parquet::ColumnCryptoMetaData &cm = cc.crypto_metadata;
            if (col.ownkey) {
                parquet::EncryptionWithColumnKey &ck = cm.encryption_with_column_key;
                parquet::path_in_schema_Setary(ck, parquet::path_in_schema_Getary(cc.meta_data));
                if (ch_N(col.keymeta) > 0) {
                    ary_Addary(ck.key_metadata, algo::strptr_ToMemptr(col.keymeta));
                    parquet::key_metadata_SetPresent(ck);
                }
                parquet::encryption_with_column_key_SetPresent(cm);
            } else {
                parquet::encryption_with_footer_key_SetPresent(cm);
            }
            parquet::crypto_metadata_SetPresent(cc);
            if (col.ownkey || file.opt.plainfooter) {
                algo::ByteAry plain;
                parquet::ColumnMetaData_ThriftEncode(cc.meta_data, plain);
                lib_parquet::SealModule(file.crypt, col.key, lib_parquet_Module_value_colmeta, rg, c, 0, ary_Getary(plain), cc.encrypted_column_metadata);
                parquet::encrypted_column_metadata_SetPresent(cc);
                if (file.opt.plainfooter) {
                    parquet::pmask_qClearBit(cc.meta_data, parquet::statistics_Present_GetBit(cc.meta_data));
                    parquet::pmask_qClearBit(cc.meta_data, parquet::size_statistics_Present_GetBit(cc.meta_data));
                } else {
                    parquet::pmask_qClearBit(cc, parquet::meta_data_Present_GetBit(cc));
                }
            }
        }
    }
}

// Return the magic at both ends of FILE: PARE for an encrypted footer, else PAR1.
algo::strptr lib_parquet::Magic(lib_parquet::FFile &file) {
    return file.crypt.on && !file.opt.plainfooter ? "PARE" : "PAR1";
}

// Write the footer of FILE onto OUT, and end the file with the length of the footer and
// the magic.  A plaintext file's footer is FileMetaData.  An encrypted footer is
// FileCryptoMetaData, with the cipher and the footer key's metadata, then the footer
// module.  A plaintext footer of an encrypted file names the cipher and the metadata of
// the footer key, and ends with its signature: a fresh nonce and the AES-GCM tag of the
// footer under the footer key.  A file whose reader supplies the AAD prefix holds none.
void lib_parquet::WriteFooter(lib_parquet::FFile &file, algo::cstring &out) {
    parquet::EncryptionAlgorithm alg = file.opt.encrypt;
    parquet::AesGcm *param = AlgParam(alg);
    if (param && param->supply_aad_prefix) {
        parquet::pmask_qClearBit(*param, parquet::aad_prefix_Present_GetBit(*param));
    } else if (param && ary_N(param->aad_prefix) > 0) {
        parquet::aad_prefix_SetPresent(*param);
    }
    lib_parquet::Pqkey *footer = param ? FindKey(file.opt, "") : NULL;
    algo::memptr keymeta = footer ? algo::strptr_ToMemptr(footer->key_metadata) : algo::memptr();
    algo::ByteAry tail;
    if (param && !file.opt.plainfooter) {
        parquet::FileCryptoMetaData fcm;
        fcm.encryption_algorithm = alg;
        if (keymeta.n_elems > 0) {
            ary_Addary(fcm.key_metadata, keymeta);
            parquet::key_metadata_SetPresent(fcm);
        }
        parquet::FileCryptoMetaData_ThriftEncode(fcm, tail);
        algo::ByteAry plain;
        parquet::FileMetaData_ThriftEncode(file.meta, plain);
        lib_parquet::SealModule(file.crypt, file.crypt.footkey, lib_parquet_Module_value_footer, 0, 0, 0, ary_Getary(plain), tail);
    } else {
        if (param) {
            parquet::encryption_algorithm_Set(file.meta, alg);
            if (keymeta.n_elems > 0) {
                ary_Addary(file.meta.footer_signing_key_metadata, keymeta);
                parquet::footer_signing_key_metadata_SetPresent(file.meta);
            }
        }
        parquet::FileMetaData_ThriftEncode(file.meta, tail);
        if (param) {
            algo::cstring nonce;
            algo::cstring sealed;
            bool ok = lib_crypto::RandomBytes(12, nonce);
            ok = ok && lib_crypto::AesGcmEncrypt(file.crypt.footkey, nonce, ModuleAad(file.crypt, lib_parquet_Module_value_footer, 0, 0, 0)
                                                 , algo::memptr_ToStrptr(ary_Getary(tail)), sealed);
            vrfy(ok, "lib_parquet.seal  comment:\"libcrypto does not sign the footer\"");
            ary_Addary(tail, algo::strptr_ToMemptr(nonce));
            ary_Addary(tail, algo::strptr_ToMemptr(algo::ch_RestFrom(sealed, ch_N(sealed) - 16)));
        }
    }
    lib_parquet::AppendBytes(out, tail);
    algo::ByteAry len;
    algo::EncodeLEU32(len, u32(ary_N(tail)));
    lib_parquet::AppendBytes(out, len);
    out << lib_parquet::Magic(file);
    file.offset += ary_N(tail) + 8;
}

// Fill CRYPT from ALG, the cipher a file names: whether page bodies are AES-CTR, the
// footer key the key hook gives for KEYMETA, and the file AAD, from the AAD prefix of the
// file, or else of the key hook.  Return false with ERR for a cipher with no member set,
// a footer key of a length AES has not, or a file whose reader supplies the AAD prefix
// when the key hook gives none.
static bool ReadAlg(parquet::EncryptionAlgorithm &alg, algo::memptr keymeta, lib_parquet::Crypt &crypt, algo::cstring &err) {
    parquet::AesGcm *param = AlgParam(alg);
    lib_parquet::Keyctx ctx;
    ctx.key_metadata = algo::memptr_ToStrptr(keymeta);
    lib_parquet::h_key_Call(ctx);
    crypt.on = true;
    crypt.ctr = parquet::aes_gcm_ctr_v1_PresentQ(alg);
    crypt.footkey = ctx.key;
    bool stored = param && parquet::aad_prefix_PresentQ(*param);
    bool ok = param != NULL;
    if (!ok) {
        algo::SetIfEmpty(err, "the file names a cipher other than AES_GCM_V1 and AES_GCM_CTR_V1");
    } else if (ch_N(ctx.key) > 0 && !lib_crypto::AesKeyQ(ctx.key)) {
        ok = false;
        algo::SetIfEmpty(err, tempstr() << "the footer key has " << ch_N(ctx.key) << " bytes; an AES key has 16, 24 or 32");
    } else if (!stored && param->supply_aad_prefix && ch_N(ctx.aad_prefix) == 0) {
        ok = false;
        algo::SetIfEmpty(err, "the file needs the AAD prefix from its reader; the key hook gives none (Keyctx.aad_prefix)");
    }
    if (ok) {
        crypt.aad = stored ? algo::memptr_ToStrptr(ary_Getary(param->aad_prefix)) : algo::strptr(ctx.aad_prefix);
        crypt.aad << algo::memptr_ToStrptr(ary_Getary(param->aad_file_unique));
    }
    return ok;
}

// Decode FOOTER, the bytes before the length and the magic at the end of a file, into
// META, and its encryption into CRYPT.  PARE says the footer is encrypted: it is
// FileCryptoMetaData, then the footer module, which opens under the footer key.  A
// plaintext footer that names a cipher has its signature after it, which must match when
// the key hook gives the footer key; with no footer key, the reader reads the plaintext
// columns only.
bool lib_parquet::DecodeFooter(algo::memptr footer, bool pare, parquet::FileMetaData &meta, lib_parquet::Crypt &crypt, algo::cstring &err) {
    algo::memptr buf = footer;
    bool ok = true;
    if (pare) {
        parquet::FileCryptoMetaData fcm;
        ok = parquet::FileCryptoMetaData_ThriftDecode(fcm, buf);
        if (!ok) {
            algo::SetIfEmpty(err, "the FileCryptoMetaData of the encrypted footer does not parse");
        }
        ok = ok && ReadAlg(fcm.encryption_algorithm, ary_Getary(fcm.key_metadata), crypt, err);
        if (ok && ch_N(crypt.footkey) == 0) {
            ok = false;
            algo::SetIfEmpty(err, "the footer is encrypted; the key hook (lib_parquet::h_key) gives no footer key");
        }
        algo::ByteAry plain;
        ok = ok && lib_parquet::OpenModule(crypt, crypt.footkey, lib_parquet_Module_value_footer, 0, 0, 0, buf, plain);
        if (!ok) {
            algo::SetIfEmpty(err, "the footer does not decrypt: a wrong footer key or AAD prefix, or damaged data");
        }
        algo::memptr pbuf = ary_Getary(plain);
        ok = ok && parquet::FileMetaData_ThriftDecode(meta, pbuf);
        if (!ok) {
            algo::SetIfEmpty(err, "the footer does not parse");
        }
    } else {
        ok = parquet::FileMetaData_ThriftDecode(meta, buf);
        if (!ok) {
            algo::SetIfEmpty(err, "the footer does not parse");
        }
        if (ok && parquet::encryption_algorithm_PresentQ(meta)) {
            ok = ReadAlg(meta.encryption_algorithm, ary_Getary(meta.footer_signing_key_metadata), crypt, err);
        }
        if (ok && crypt.on && ch_N(crypt.footkey) > 0) {
            algo::strptr sig = algo::memptr_ToStrptr(buf);
            algo::strptr signedpart((char*)footer.elems, i32(footer.n_elems - buf.n_elems));
            algo::cstring sealed;
            ok = elems_N(sig) == 28;
            ok = ok && lib_crypto::AesGcmEncrypt(crypt.footkey, algo::strptr(sig.elems, 12), ModuleAad(crypt, lib_parquet_Module_value_footer, 0, 0, 0), signedpart, sealed);
            ok = ok && lib_crypto::SameQ(algo::ch_RestFrom(sealed, ch_N(sealed) - 16), algo::RestFrom(sig, 12));
            if (!ok) {
                algo::SetIfEmpty(err, "the plaintext footer does not match its signature: a wrong footer key, or a changed footer");
            }
        }
    }
    return ok;
}

// Find the key of chunk CC, column COLIDX of row group RG of FILE, into KEY: empty for a
// plaintext chunk, else the footer key, or the key the key hook gives for the column's
// path and key_metadata.  Then open its encrypted_column_metadata, if any, into
// meta_data.  Return false with ERR for an encrypted chunk with no key, a key of a length
// AES has not, or metadata that does not decrypt.
bool lib_parquet::ChunkKey(lib_parquet::FFile &file, parquet::ColumnChunk &cc, i64 colidx, i32 rg, algo::cstring &key, algo::cstring &err) {
    key = "";
    bool ok = true;
    if (parquet::crypto_metadata_PresentQ(cc)) {
        parquet::ColumnCryptoMetaData &cm = cc.crypto_metadata;
        algo::cstring path(lib_parquet::ColPath(lib_parquet::col_qFind(file, colidx)));
        if (parquet::encryption_with_column_key_PresentQ(cm)) {
            lib_parquet::Keyctx ctx;
            ctx.path = path;
            ctx.key_metadata = algo::memptr_ToStrptr(ary_Getary(cm.encryption_with_column_key.key_metadata));
            lib_parquet::h_key_Call(ctx);
            key = ctx.key;
        } else {
            key = file.crypt.footkey;
        }
        ok = lib_crypto::AesKeyQ(key);
        if (!ok && ch_N(key) == 0) {
            algo::SetIfEmpty(err, tempstr() << "column " << path << " is encrypted; the key hook (lib_parquet::h_key) gives no key for it");
        } else if (!ok) {
            algo::SetIfEmpty(err, tempstr() << "the key of column " << path << " has " << ch_N(key) << " bytes; an AES key has 16, 24 or 32");
        }
        if (ok && parquet::encrypted_column_metadata_PresentQ(cc)) {
            algo::memptr buf = ary_Getary(cc.encrypted_column_metadata);
            algo::ByteAry plain;
            ok = lib_parquet::OpenModule(file.crypt, key, lib_parquet_Module_value_colmeta, rg, i32(colidx), 0, buf, plain);
            algo::memptr pbuf = ary_Getary(plain);
            parquet::ColumnMetaData meta;
            ok = ok && parquet::ColumnMetaData_ThriftDecode(meta, pbuf);
            if (ok) {
                cc.meta_data = meta;
                parquet::meta_data_SetPresent(cc);
            } else {
                algo::SetIfEmpty(err, tempstr() << "the metadata of column " << path << " does not decrypt: a wrong key, or damaged data");
            }
        }
    }
    return ok;
}
