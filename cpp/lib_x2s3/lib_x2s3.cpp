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
// Target: lib_x2s3 (lib) -- S3 archive: key naming, manifest, object listing and requests
// Exceptions: yes
// Source: cpp/lib_x2s3/lib_x2s3.cpp
//
// An x2 archive in an S3 bucket is, per stream, one manifest object and a run of
// batch objects.  This library defines that layout: key naming, the manifest, the
// listing and the requests.  x2s3 writes an archive through it and x2s3read reads
// one.  Configuration is the fields on _db.

#include "include/algo.h"
#include "include/lib_json.h"
#include "include/lib_x2s3.h"

// Settle the configuration on _db: a key prefix ending in a slash, and defaults
// for whatever the tool left unset.  Call once, after the copy.
void lib_x2s3::Init() {
    if (ch_N(lib_x2s3::_db.s3_prefix) > 0 && !algo::EndsWithQ(lib_x2s3::_db.s3_prefix, "/")) {
        lib_x2s3::_db.s3_prefix << "/";
    }
    if (lib_x2s3::_db.list_page <= 0) {
        lib_x2s3::_db.list_page = 1000;
    }
    if (lib_x2s3::_db.retry_max <= 0) {
        lib_x2s3::_db.retry_max = 1;
    }
}

// S3 host:port: the endpoint override when set, the region's AWS host otherwise.
algo::tempstr lib_x2s3::Host() {
    tempstr ret(lib_x2s3::_db.s3_endpoint);
    if (ret == "") {
        ret << "s3." << lib_x2s3::_db.region << ".amazonaws.com";
    }
    return ret;
}

// Path-style URL for KEY, so a plain endpoint needs no bucket-subdomain DNS.  An
// empty KEY addresses the bucket itself, as a listing asks.
static tempstr Url(algo::strptr key) {
    tempstr ret;
    ret << (lib_x2s3::_db.s3_tls ? "https://" : "http://") << lib_x2s3::Host() << "/" << lib_x2s3::_db.bucket;
    if (key != "") {
        ret << "/" << key;
    }
    return ret;
}

// IEEE 802.3 CRC-32 of BODY.  algo::CRC32Step is CRC32C where the hardware has
// it, a different polynomial that S3 rejects.
static u32 Crc32(algo::strptr body) {
    return ~algo::CRC32IEEE(0xFFFFFFFF, (const u8*)body.elems, ch_N(body));
}

// Checksum header for a PUT body, so a corrupted upload fails outright instead of
// answering 200.
static tempstr ChecksumHeader(algo::strptr body) {
    u32 crc_be = htobe32(Crc32(body));
    tempstr crc_b64;
    algo::strptr_PrintBase64(algo::strptr((char*)&crc_be, 4), crc_b64);
    tempstr ret;
    ret << "x-amz-checksum-crc32: " << crc_b64;
    return ret;
}

// Set REQ up for METHOD on KEY with QUERY appended.  The body must already be in
// place, since a PUT is checksummed over it.
void lib_x2s3::Setup(lib_curl::FRequest &req, algo::strptr method, algo::strptr key, algo::strptr query) {
    req.method = method;
    req.url = tempstr() << Url(key) << query;
    req.aws_sigv4 = tempstr() << "aws:amz:" << lib_x2s3::_db.region << ":s3";
    req.username = tempstr(getenv(algo_lib::dev_envvar_AWS_ACCESS_KEY_ID));
    req.password = tempstr(getenv(algo_lib::dev_envvar_AWS_SECRET_ACCESS_KEY));
    lib_curl::headers_RemoveAll(req);
    tempstr session_token(getenv(algo_lib::dev_envvar_AWS_SESSION_TOKEN));
    if (session_token != "") {
        lib_curl::headers_Alloc(req) = tempstr() << "X-Amz-Security-Token: " << session_token;
    }
    if (method == "PUT") {
        lib_curl::headers_Alloc(req) = ChecksumHeader(req.body);
    }
}

// One synchronous attempt.  A transport failure throws, so a return leaves only
// the HTTP status to judge.
static void Attempt(algo::strptr method, algo::strptr key, algo::strptr query, algo::strptr body, u16 &out_code, tempstr &out_body) {
    lib_curl::FRequest req;
    req.body = body;
    lib_x2s3::Setup(req, method, key, query);
    lib_curl::FResponse resp;
    lib_curl::Curl(req, resp);
    out_code = resp.code;
    out_body = resp.body;
}

// One synchronous S3 request, retrying a transport failure or a 429/5xx with
// jittered backoff; other 4xx return at once.  OUT_CODE and OUT_BODY are the last
// attempt's.
bool lib_x2s3::Request(algo::strptr method, algo::strptr key, algo::strptr query, algo::strptr body, u16 &out_code, algo::tempstr &out_body) {
    bool done = false;
    bool ok = false;
    out_code = 0;
    out_body = "";
    for (i32 attempt = 0; !done; attempt++) {
        bool transport_ok = true;
        tempstr err;
        try {
            Attempt(method, key, query, body, out_code, out_body);
        } catch (algo_lib::ErrorX &x) {
            transport_ok = false;
            err = x.str;
        }
        ok = transport_ok && out_code >= 200 && out_code < 300;
        bool retryable = !transport_ok || out_code == 429 || out_code >= 500;
        bool exhausted = attempt + 1 >= lib_x2s3::_db.retry_max;
        done = ok || !retryable || exhausted;
        if (!done) {
            double cap = double_Min(lib_x2s3::_db.retry_cap_sec, double(1 << i32_Min(attempt, 10)));
            int delay_msec = int(1000.0 * (0.5*cap + algo::double_WeakRandom(0.5*cap)));
            prlog("lib_x2s3.retry"
                  <<Keyval("method",method)
                  <<Keyval("bucket",lib_x2s3::_db.bucket)
                  <<Keyval("key",key)
                  <<Keyval("attempt",attempt+1)
                  <<Keyval("code",out_code)
                  <<Keyval("err",err)
                  <<Keyval("delay_msec",delay_msec)
                  );
            algo::SleepMsec(delay_msec);
        }
    }
    return ok;
}

// Key prefix every object of STREAM_NAME shares, and nothing else does.
algo::tempstr lib_x2s3::StreamKeyPrefix(algo::strptr stream_name) {
    tempstr ret;
    ret << lib_x2s3::_db.s3_prefix << ch_RestFrom(stream_name, 1) << "-";
    return ret;
}

// S3 key for STREAM_NAME's manifest.
algo::tempstr lib_x2s3::ManifestKey(algo::strptr stream_name) {
    tempstr ret;
    ret << lib_x2s3::StreamKeyPrefix(stream_name) << "manifest.json";
    return ret;
}

// S3 key for STREAM_NAME's object starting at START_SEQ, in the format EXT names.
// The seq is padded to twenty digits, making S3's key order seq order.
algo::tempstr lib_x2s3::BatchKey(algo::strptr stream_name, i64 start_seq, algo::strptr ext) {
    tempstr seqstr;
    algo::i64_PrintPadLeft(start_seq, seqstr, 20);
    tempstr ret;
    ret << lib_x2s3::StreamKeyPrefix(stream_name) << seqstr << "." << ext;
    return ret;
}

// Stream seq the object KEY starts at, or -1 when KEY names no object.  The
// padded seq tells an object from the manifest beside it.
i64 lib_x2s3::BatchKeySeq(algo::strptr key) {
    i64 ret = -1;
    algo::strptr digits = algo::Pathcomp(key, "-RR.LL");
    u64 seq = 0;
    bool okq = ch_N(digits) == 20;
    okq = okq && u64_ReadStrptrMaybe(seq, digits);
    if (okq) {
        ret = i64(seq);
    }
    return ret;
}

// The manifest body: resume position, the last exported record's position on both
// axes, and the record format FORMAT names.
algo::tempstr lib_x2s3::ManifestBody(i64 next_seq, i64 last_seq, i64 last_part_seq, algo::strptr format) {
    lib_json::FNode &root = lib_json::NewObjectNode(NULL);
    lib_json::NewNumberNode(&root, "next_seq", tempstr()<<next_seq);
    lib_json::NewNumberNode(&root, "last_seq", tempstr()<<last_seq);
    lib_json::NewNumberNode(&root, "last_part_seq", tempstr()<<last_part_seq);
    lib_json::NewStringNode(&root, "format", format);
    return lib_json::JsonSerializeDelete(root);
}

// Text between <TAG> and </TAG> in BODY, empty when the tag is absent.
algo::tempstr lib_x2s3::XmlValue(algo::strptr body, algo::strptr tag) {
    tempstr ret;
    tempstr open;
    open << "<" << tag << ">";
    tempstr close;
    close << "</" << tag << ">";
    int beg = algo::FindStr(body, open);
    if (beg >= 0) {
        algo::strptr rest = algo::ch_RestFrom(body, beg + ch_N(open));
        int end = algo::FindStr(rest, close);
        if (end >= 0) {
            ret = algo::ch_FirstN(rest, end);
        }
    }
    return ret;
}

// Path of the object KEY names, when the archive is in a directory.  A key is an
// object's name under the archive's root and so its path under the directory, and
// a directory mirrored off a bucket reads as it stands.
static tempstr ObjectPath(algo::strptr key) {
    return DirFileJoin(lib_x2s3::_db.dir, key);
}

// Append the bytes of the file PATH names to OUT.  It maps the file, since
// FileToString stops at the NUL a gzip header carries.
static bool ReadFileWhole(algo::strptr path, algo::cstring &out) {
    algo_lib::MmapFile file;
    bool ret = algo::FileObjectExistsQ(path);
    ret = ret && MmapFile_Load(file, path);
    if (ret) {
        out << file.text;
    }
    return ret;
}

// Read STREAM_NAME's manifest into MANIFEST, synchronously.  MANIFEST.ok says the
// archive could be consulted, MANIFEST.found that the manifest is there; the other
// fields mean something only if both are true.
void lib_x2s3::ReadManifest(algo::strptr stream_name, lib_x2s3::Manifest &manifest) {
    lib_x2s3::Manifest_Init(manifest);
    tempstr key = lib_x2s3::ManifestKey(stream_name);
    tempstr body;
    if (ch_N(lib_x2s3::_db.dir) > 0) {
        manifest.ok = algo::DirectoryQ(lib_x2s3::_db.dir);
        manifest.found = manifest.ok && ReadFileWhole(ObjectPath(key), body);
    } else {
        u16 code = 0;
        bool got = lib_x2s3::Request("GET", key, "", "", code, body);
        manifest.ok = got || code == 404;
        manifest.found = got;
    }
    if (manifest.found) {
        lib_json::FParser parser;
        lib_json::JsonParse(parser, body);
        if (parser.root_node) {
            i64_ReadStrptrMaybe(manifest.next_seq, strptr_Get(parser.root_node, "next_seq"));
            i64_ReadStrptrMaybe(manifest.last_seq, strptr_Get(parser.root_node, "last_seq"));
            i64_ReadStrptrMaybe(manifest.last_part_seq, strptr_Get(parser.root_node, "last_part_seq"));
            manifest.format = strptr_Get(parser.root_node, "format");
        }
    }
}

// Fetch the object KEY names into OUT_BODY.  It arrives whole and costs its size
// in memory while the caller holds it.
bool lib_x2s3::GetObject(algo::strptr key, algo::tempstr &out_body) {
    bool ret = false;
    if (ch_N(lib_x2s3::_db.dir) > 0) {
        ret = ReadFileWhole(ObjectPath(key), out_body);
    } else {
        u16 code = 0;
        ret = lib_x2s3::Request("GET", key, "", "", code, out_body);
    }
    return ret;
}

// Append IN to OUT percent-encoded.  A key prefix holds the stream's slashes and a
// continuation token is base64, so both need it.
static void PrintUrlEnc(algo::strptr in, algo::cstring &out) {
    frep_(i, ch_N(in)) {
        char c = in[i];
        bool plainq = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~';
        if (plainq) {
            out << c;
        } else {
            out << "%";
            algo::u64_PrintHex(u8(c), out, 2, false, true);
        }
    }
}

// Remember the object KEY names, skipping a key that names no object, such as the
// manifest a listing returns beside them.  The row lands in the pool and in the
// heap, and the heap puts it in seq order.
static void AddObject(algo::strptr key) {
    i64 start_seq = lib_x2s3::BatchKeySeq(key);
    if (start_seq >= 0) {
        lib_x2s3::FObject &object = lib_x2s3::object_Alloc();
        object.key = key;
        object.start_seq = start_seq;
        lib_x2s3::bh_object_Insert(object);
    }
}

// Read one page of a bucket listing: append every object it names to _db.object,
// and hand back the continuation token when more remain.
static void ReadListPage(algo::strptr body, algo::tempstr &out_token) {
    algo::strptr open("<Contents>");
    algo::strptr close("</Contents>");
    algo::strptr rest = body;
    bool done = false;
    while (!done) {
        int beg = algo::FindStr(rest, open);
        algo::strptr tail = beg < 0 ? algo::strptr() : algo::ch_RestFrom(rest, beg + ch_N(open));
        int end = beg < 0 ? -1 : algo::FindStr(tail, close);
        if (end >= 0) {
            algo::strptr item = algo::ch_FirstN(tail, end);
            AddObject(lib_x2s3::XmlValue(item, "Key"));
            rest = algo::ch_RestFrom(tail, end + ch_N(close));
        }
        done = end < 0;
    }
    if (lib_x2s3::XmlValue(body, "IsTruncated") == "true") {
        out_token = lib_x2s3::XmlValue(body, "NextContinuationToken");
    }
}

// Name every object of the stream PREFIX belongs to, out of the archive's
// directory.  The glob is the key prefix with a star after it, the selection a
// bucket listing makes, and the entry's name rebuilt against the prefix's
// directory is the key.
static bool ListDir(algo::strptr prefix) {
    tempstr pattern = DirFileJoin(lib_x2s3::_db.dir, prefix);
    pattern << "*";
    tempstr keydir(algo::GetDirName(prefix));
    ind_beg(algo::Dir_curs, entry, pattern) {
        if (!entry.is_dir) {
            AddObject(DirFileJoin(keydir, entry.filename));
        }
    }ind_end;
    return algo::DirectoryQ(lib_x2s3::_db.dir);
}

// Name every object of the stream PREFIX belongs to, out of the bucket, and answer
// whether the whole listing was read.  S3 hands back one page and a token for the
// next, so every page is asked for until no token comes back.
static bool ListBucket(algo::strptr prefix) {
    tempstr token;
    bool ok = true;
    bool done = false;
    while (!done) {
        tempstr query;
        query << "?list-type=2&max-keys=" << lib_x2s3::_db.list_page << "&prefix=";
        PrintUrlEnc(prefix, query);
        if (token != "") {
            query << "&continuation-token=";
            PrintUrlEnc(token, query);
        }
        u16 code = 0;
        tempstr body;
        ok = lib_x2s3::Request("GET", "", query, "", code, body);
        token = "";
        if (ok) {
            ReadListPage(body, token);
        }
        done = !ok || token == "";
    }
    return ok;
}

// Fill _db.object with every object of STREAM_NAME, and answer whether the whole
// listing was read.  A bucket answers in key order and a readdir in none, so a
// read walks _db.bh_object.
bool lib_x2s3::ListStream(algo::strptr stream_name) {
    lib_x2s3::object_RemoveAll();
    tempstr prefix = lib_x2s3::StreamKeyPrefix(stream_name);
    bool ret = false;
    if (ch_N(lib_x2s3::_db.dir) > 0) {
        ret = ListDir(prefix);
    } else {
        ret = ListBucket(prefix);
    }
    return ret;
}
