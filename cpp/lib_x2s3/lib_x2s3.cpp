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
// one.  Configuration is the fields on _db.  The asynchronous upload of an object
// is in upload.cpp.

#include "include/algo.h"
#include "include/lib_cred.h"
#include "include/lib_json.h"
#include "include/lib_x2s3.h"

// True when PATH, joined under a directory, stays under it: relative, with no ..
// segment.
static bool RelPathQ(algo::strptr path) {
    tempstr padded;
    padded << "/" << path << "/";
    return !algo::StartsWithQ(path, "/") && algo::FindStr(padded, "/../") < 0;
}

// Settle the configuration on _db: a key prefix ending in a slash, defaults for
// whatever the tool left unset, and the keys of _db.credfile, a file under the home
// directory with VAR=value lines that set AWS_ACCESS_KEY_ID and AWS_SECRET_ACCESS_KEY.
// With no credfile, each send signs with the keys the environment holds then.  A
// credfile is the key of a process on a node, which the inventory installs.  Call
// once, after the copy.  Return false, after an error line naming the file, when the credfile
// leaves the home directory, is missing, sets no key pair, or sets AWS_SESSION_TOKEN, which a
// file never holds.
bool lib_x2s3::Init() {
    if (ch_N(lib_x2s3::_db.s3_prefix) > 0 && !algo::EndsWithQ(lib_x2s3::_db.s3_prefix, "/")) {
        lib_x2s3::_db.s3_prefix << "/";
    }
    if (lib_x2s3::_db.list_page <= 0) {
        lib_x2s3::_db.list_page = 1000;
    }
    if (lib_x2s3::_db.retry_max <= 0) {
        lib_x2s3::_db.retry_max = 1;
    }
    bool ret = true;
    if (lib_x2s3::_db.credfile != "" && !RelPathQ(lib_x2s3::_db.credfile)) {
        prerr("lib_x2s3.credfile_path"
              <<Keyval("credfile",lib_x2s3::_db.credfile)
              <<Keyval("comment","name the credential file relative to the home directory, with no .. segment"));
        ret = false;
    } else if (lib_x2s3::_db.credfile != "") {
        tempstr path(DirFileJoin(getenv(algo_lib::dev_envvar_HOME), lib_x2s3::_db.credfile));
        tempstr text;
        if (algo::FileQ(path)) {
            text << algo::FileToString(path);
        }
        lib_x2s3::_db.access_key = lib_cred::EvalVar(text, algo_lib::dev_envvar_AWS_ACCESS_KEY_ID);
        lib_x2s3::_db.secret_key = lib_cred::EvalVar(text, algo_lib::dev_envvar_AWS_SECRET_ACCESS_KEY);
        // a file holds a long-lived key alone: a session token is the session of
        // another login
        bool tokenq = lib_cred::EvalVar(text, algo_lib::dev_envvar_AWS_SESSION_TOKEN) != "";
        ret = lib_x2s3::_db.access_key != "" && lib_x2s3::_db.secret_key != "" && !tokenq;
        if (tokenq) {
            prerr("lib_x2s3.credfile_token"
                  <<Keyval("path",path)
                  <<Keyval("comment","the file sets AWS_SESSION_TOKEN; a credential file holds a long-lived key, never a session"));
        } else if (!ret) {
            prerr("lib_x2s3.credfile"
                  <<Keyval("path",path)
                  <<Keyval("comment","the file is missing or sets no AWS_ACCESS_KEY_ID and AWS_SECRET_ACCESS_KEY"));
        }
    }
    return ret;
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
// empty KEY addresses the bucket itself, as a listing asks.  Each segment of KEY is
// percent-encoded, since a stream name may hold ? or #, which would start the query or
// the fragment and send the request to another object.
static tempstr Url(algo::strptr key) {
    tempstr ret;
    ret << (lib_x2s3::_db.s3_tls ? "https://" : "http://") << lib_x2s3::Host() << "/" << lib_x2s3::_db.bucket;
    if (key != "") {
        ind_beg(algo::Sep_curs, seg, key, '/') {
            ret << "/" << algo::UrlEncode(seg);
        }ind_end;
    }
    return ret;
}

// Checksum header for a PUT body, so a corrupted upload fails outright instead of
// answering 200.  The CRC-32 is IEEE 802.3's: algo::CRC32Step is CRC32C where the
// hardware has it, a different polynomial that S3 rejects.
static tempstr ChecksumHeader(algo::strptr body) {
    u32 crc_be = htobe32(algo::CRC32IEEEOf(algo::strptr_ToMemptr(body)));
    tempstr crc_b64;
    algo::strptr_PrintBase64(algo::strptr((char*)&crc_be, 4), crc_b64);
    tempstr ret;
    ret << "x-amz-checksum-crc32: " << crc_b64;
    return ret;
}

// Set REQ up for METHOD on KEY with QUERY appended: the address, with _db.s3_connect as
// the host:port the exchange dials when set, and the keys of the credfile, or with none
// the keys the environment holds now.  The body must already be in place, since a PUT
// and a DeleteObjects POST, whose body S3 requires to carry a checksum, are checksummed
// over it; a complete-multipart POST is not, since S3 reads that header as the checksum
// of the whole object.
void lib_x2s3::Setup(lib_curl::FRequest &req, algo::strptr method, algo::strptr key, algo::strptr query) {
    bool envq = lib_x2s3::_db.credfile == "";
    req.method = method;
    req.url = tempstr() << Url(key) << query;
    req.connect = lib_x2s3::_db.s3_connect;
    req.aws_sigv4 = tempstr() << "aws:amz:" << lib_x2s3::_db.region << ":s3";
    req.username = envq ? tempstr(getenv(algo_lib::dev_envvar_AWS_ACCESS_KEY_ID)) : tempstr(lib_x2s3::_db.access_key);
    req.password = envq ? tempstr(getenv(algo_lib::dev_envvar_AWS_SECRET_ACCESS_KEY)) : tempstr(lib_x2s3::_db.secret_key);
    lib_curl::headers_RemoveAll(req);
    tempstr session_token(envq ? tempstr(getenv(algo_lib::dev_envvar_AWS_SESSION_TOKEN)) : tempstr());
    if (session_token != "") {
        lib_curl::headers_Alloc(req) = tempstr() << "X-Amz-Security-Token: " << session_token;
    }
    if (method == "PUT" || (method == "POST" && query == "?delete")) {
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
            int delay_msec = int(1000.0 * lib_x2s3::RetryDelay(attempt));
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

// The manifest key of the stream whose key prefix is PREFIX: the one spelling of it.
static tempstr PrefixManifestKey(algo::strptr prefix) {
    tempstr ret;
    ret << prefix << "manifest.json";
    return ret;
}

// S3 key for STREAM_NAME's manifest.
algo::tempstr lib_x2s3::ManifestKey(algo::strptr stream_name) {
    return PrefixManifestKey(lib_x2s3::StreamKeyPrefix(stream_name));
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

// Append code point CP to OUT as UTF-8.
static void PrintUtf8(u32 cp, algo::cstring &out) {
    if (cp < 0x80) {
        out << char(cp);
    } else if (cp < 0x800) {
        out << char(0xc0 | (cp >> 6)) << char(0x80 | (cp & 0x3f));
    } else if (cp < 0x10000) {
        out << char(0xe0 | (cp >> 12)) << char(0x80 | ((cp >> 6) & 0x3f)) << char(0x80 | (cp & 0x3f));
    } else {
        out << char(0xf0 | (cp >> 18)) << char(0x80 | ((cp >> 12) & 0x3f)) << char(0x80 | ((cp >> 6) & 0x3f)) << char(0x80 | (cp & 0x3f));
    }
}

// Code point the XML entity NAME (the text between '&' and ';') stands for: one of the
// five named entities, or a decimal or hex character reference.  0 when NAME is neither.
static u32 XmlEntityCode(algo::strptr name) {
    u32 ret = 0;
    if (name == "amp") {
        ret = '&';
    } else if (name == "lt") {
        ret = '<';
    } else if (name == "gt") {
        ret = '>';
    } else if (name == "quot") {
        ret = '"';
    } else if (name == "apos") {
        ret = '\'';
    } else if (ch_N(name) > 1 && name[0] == '#') {
        bool hex = name[1] == 'x' || name[1] == 'X';
        algo::strptr digits = algo::ch_RestFrom(name, hex ? 2 : 1);
        bool ok = ch_N(digits) > 0 && ch_N(digits) <= 6;
        u32 code = 0;
        for (int i = 0; i < ch_N(digits) && ok; i++) {
            u8 digit = 0;
            ok = hex ? algo::ParseHex1(digits[i], digit) : algo_lib::DigitCharQ(digits[i]);
            code = code * (hex ? 16 : 10) + (hex ? digit : u32(digits[i] - '0'));
        }
        ret = ok && code <= 0x10ffff ? code : 0;
    }
    return ret;
}

// Append IN to OUT with each XML entity replaced by the character it stands for, as
// UTF-8.  An '&' that starts no entity passes through.
static void XmlUnescape(algo::strptr in, algo::cstring &out) {
    int i = 0;
    while (i < ch_N(in)) {
        algo::strptr rest = algo::ch_RestFrom(in, i);
        // an entity name takes at most 8 characters (#x10ffff), so the search stops there
        int semi = in[i] == '&' ? algo::FindChar(algo::ch_FirstN(rest, 10), ';') : -1;
        u32 cp = semi > 1 ? XmlEntityCode(algo::ch_GetRegion(rest, 1, semi - 1)) : 0;
        if (cp > 0) {
            PrintUtf8(cp, out);
            i += semi + 1;
        } else {
            out << in[i];
            i++;
        }
    }
}

// Text between <TAG> and </TAG> in BODY, XML-unescaped, empty when the tag is absent.
// A listing sends each key escaped (minio writes ' as &#39;), and the escaped text
// names another object.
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
            XmlUnescape(algo::ch_FirstN(rest, end), ret);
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

// True when KEY is an object of the stream whose key prefix is PREFIX: the prefix, the
// twenty-digit seq, a '.' and an extension with no '-' or '/'.  A listing by prefix also
// returns the objects of a stream whose name extends this one's (/a and /a-b), and
// those keys hold more between the prefix and the seq.
static bool StreamObjectQ(algo::strptr prefix, algo::strptr key) {
    algo::strptr rest = algo::StartsWithQ(key, prefix) ? algo::ch_RestFrom(key, ch_N(prefix)) : algo::strptr();
    bool ret = ch_N(rest) > 21 && rest[20] == '.';
    for (int i = 0; i < 20 && ret; i++) {
        ret = algo_lib::DigitCharQ(rest[i]);
    }
    algo::strptr ext = algo::ch_RestFrom(rest, 21);
    return ret && algo::FindChar(ext, '-') == -1 && algo::FindChar(ext, '/') == -1;
}

// True when KEY is in the scope PREFIX and STREAMQ name: under STREAMQ, an object or the
// manifest of the stream whose key prefix is PREFIX, which leaves out a stream whose name
// extends this one's; else any key that starts with PREFIX.
bool lib_x2s3::KeyInQ(algo::strptr prefix, algo::strptr key, bool streamq) {
    bool ret = algo::StartsWithQ(key, prefix);
    if (streamq) {
        ret = StreamObjectQ(prefix, key) || key == PrefixManifestKey(prefix);
    }
    return ret;
}

// Take the next <TAG>...</TAG> item out of REST into OUT_ITEM, and move REST past it.
// Return false when REST holds no whole item more.
static bool TakeItemMaybe(algo::strptr &rest, algo::strptr tag, algo::strptr &out_item) {
    tempstr open;
    open << "<" << tag << ">";
    tempstr close;
    close << "</" << tag << ">";
    int beg = algo::FindStr(rest, open);
    algo::strptr tail = beg < 0 ? algo::strptr() : algo::ch_RestFrom(rest, beg + ch_N(open));
    int end = beg < 0 ? -1 : algo::FindStr(tail, close);
    bool ret = end >= 0;
    if (ret) {
        out_item = algo::ch_FirstN(tail, end);
        rest = algo::ch_RestFrom(tail, end + ch_N(close));
    }
    return ret;
}

// Remember the object KEY, NBYTE bytes written at MODIFIED, on _db.object, when KEY is
// in the scope PREFIX and STREAMQ name (KeyInQ).  Under STREAMQ an object of the stream
// goes into the heap too, which puts it in seq order; the manifest stays out of it.
static void AddObject(algo::strptr prefix, algo::strptr key, i64 nbyte, algo::strptr modified, bool streamq) {
    i64 start_seq = StreamObjectQ(prefix, key) ? lib_x2s3::BatchKeySeq(key) : -1;
    if (lib_x2s3::KeyInQ(prefix, key, streamq)) {
        lib_x2s3::FObject &object = lib_x2s3::object_Alloc();
        object.key = key;
        object.start_seq = start_seq;
        object.nbyte = nbyte;
        object.modified = modified;
        if (streamq && start_seq >= 0) {
            lib_x2s3::bh_object_Insert(object);
        }
    }
}

// Read one page of a bucket listing: append each object under PREFIX that it names to
// _db.object, as AddObject takes it under STREAMQ, and hand back the continuation
// token when more remain.
static void ReadListPage(algo::strptr prefix, algo::strptr body, algo::tempstr &out_token, bool streamq) {
    algo::strptr rest = body;
    algo::strptr item;
    while (TakeItemMaybe(rest, "Contents", item)) {
        i64 nbyte = 0;
        (void)i64_ReadStrptrMaybe(nbyte, lib_x2s3::XmlValue(item, "Size"));
        AddObject(prefix, lib_x2s3::XmlValue(item, "Key"), nbyte, lib_x2s3::XmlValue(item, "LastModified"), streamq);
    }
    if (lib_x2s3::XmlValue(body, "IsTruncated") == "true") {
        out_token = lib_x2s3::XmlValue(body, "NextContinuationToken");
    }
}

// Name each object under PREFIX out of the archive's directory, as AddObject takes it
// under STREAMQ.  A key is the path of a file under the directory, so the walk starts at
// the key directory of PREFIX and goes down every directory a key under PREFIX can be
// in; a queue of key directories bounds it without recursion.
static bool ListDir(algo::strptr prefix, bool streamq) {
    // a key names a path under the directory: an absolute prefix or a .. segment
    // would walk, and -del delete, outside it
    if (!RelPathQ(prefix)) {
        prerr("lib_x2s3.dir_escape"
              <<Keyval("prefix",prefix)
              <<Keyval("dir",lib_x2s3::_db.dir)
              <<Keyval("comment","a prefix under -dir is relative and has no .. segment"));
        return false;
    }
    algo::StringAry keydir;
    ary_Alloc(keydir) = algo::GetDirName(prefix);
    for (int i = 0; i < ary_N(keydir); i++) {
        tempstr pattern = DirFileJoin(DirFileJoin(lib_x2s3::_db.dir, ary_qFind(keydir, i)), "*");
        ind_beg(algo::Dir_curs, entry, pattern) {
            tempstr key = DirFileJoin(ary_qFind(keydir, i), entry.filename);
            if (entry.is_dir) {
                key << "/";
                if (algo::StartsWithQ(key, prefix) || algo::StartsWithQ(prefix, key)) {
                    ary_Alloc(keydir) = key;
                }
            } else if (algo::StartsWithQ(key, prefix)) {
                AddObject(prefix, key, i64(entry.size), tempstr() << entry.mtime, streamq);
            }
        }ind_end;
    }
    return algo::DirectoryQ(lib_x2s3::_db.dir);
}

// Name each object under PREFIX out of the bucket, as AddObject takes it under STREAMQ,
// and answer whether the whole listing was read.  S3 hands back one page and a token for
// the next, so every page is asked for until no token comes back.
static bool ListBucket(algo::strptr prefix, bool streamq) {
    tempstr token;
    bool ok = true;
    bool done = false;
    while (!done) {
        tempstr query;
        // a key prefix holds the stream's slashes and a continuation token is base64
        query << "?list-type=2&max-keys=" << lib_x2s3::_db.list_page << "&prefix=" << algo::UrlEncode(prefix);
        if (token != "") {
            query << "&continuation-token=" << algo::UrlEncode(token);
        }
        u16 code = 0;
        tempstr body;
        ok = lib_x2s3::Request("GET", "", query, "", code, body);
        token = "";
        if (ok) {
            ReadListPage(prefix, body, token, streamq);
        }
        done = !ok || token == "";
    }
    return ok;
}

// Fill _db.object with each object under PREFIX, as AddObject takes it under STREAMQ,
// out of the directory or the bucket, and answer whether the whole listing was read.
static bool ListKeys(algo::strptr prefix, bool streamq) {
    lib_x2s3::object_RemoveAll();
    bool ret = false;
    if (ch_N(lib_x2s3::_db.dir) > 0) {
        ret = ListDir(prefix, streamq);
    } else {
        ret = ListBucket(prefix, streamq);
    }
    return ret;
}

// Fill _db.object with the objects and the manifest of STREAM_NAME, and answer whether
// the whole listing was read.  A bucket answers in key order and a readdir in none, so
// a read walks _db.bh_object, which holds the objects alone.
bool lib_x2s3::ListStream(algo::strptr stream_name) {
    return ListKeys(lib_x2s3::StreamKeyPrefix(stream_name), true);
}

// Fill _db.object with every object whose key is in the scope PREFIX and STREAMQ name
// (KeyInQ), and answer whether the whole listing was read.  A bucket names them in key
// order, a directory in no order.
bool lib_x2s3::ListPrefix(algo::strptr prefix, bool streamq) {
    return ListKeys(prefix, streamq);
}

// Delete the objects of _db.object from BEG to END, at most 1000, in one DeleteObjects
// request, and add each one S3 reports deleted to IO_NDELETED.  Return true when S3
// took the request and reported no key it could not delete; each such key gets an
// error line.
static bool DeletePage(i64 beg, i64 end, i64 &io_ndeleted) {
    tempstr body;
    body << "<Delete><Quiet>false</Quiet>";
    for (i64 i = beg; i < end; i++) {
        body << "<Object><Key>";
        algo::strptr_PrintXml(lib_x2s3::object_qFind(u64(i)).key, body, false);
        body << "</Key></Object>";
    }
    body << "</Delete>";
    u16 code = 0;
    tempstr resp;
    bool ok = lib_x2s3::Request("POST", "", "?delete", body, code, resp);
    algo::strptr rest = resp;
    algo::strptr item;
    while (ok && TakeItemMaybe(rest, "Deleted", item)) {
        io_ndeleted++;
    }
    rest = resp;
    while (TakeItemMaybe(rest, "Error", item)) {
        prerr("lib_x2s3.delete_failed"
              <<Keyval("key",lib_x2s3::XmlValue(item, "Key"))
              <<Keyval("code",lib_x2s3::XmlValue(item, "Code"))
              <<Keyval("comment",lib_x2s3::XmlValue(item, "Message")));
        ok = false;
    }
    if (code < 200 || code >= 300) {
        prerr("lib_x2s3.delete_refused"
              <<Keyval("bucket",lib_x2s3::_db.bucket)
              <<Keyval("code",code)
              <<Keyval("body",resp)
              <<Keyval("comment","the bucket refused DeleteObjects; the keys need s3:DeleteObject"));
    }
    return ok;
}

// Delete every object of _db.object, which a listing filled: out of the bucket in
// DeleteObjects requests of up to 1000 keys, or out of the directory one file at a time.
// OUT_NDELETED counts the objects that went away.  Return true when every one did.
bool lib_x2s3::DeleteObjects(i64 &out_ndeleted) {
    out_ndeleted = 0;
    bool ret = true;
    bool dirq = ch_N(lib_x2s3::_db.dir) > 0;
    // S3 takes at most 1000 keys in one DeleteObjects request
    i64 page = 1000;
    for (i64 beg = 0; beg < lib_x2s3::object_N(); beg += page) {
        i64 end = i64_Min(beg + page, lib_x2s3::object_N());
        if (dirq) {
            for (i64 i = beg; i < end; i++) {
                tempstr path = DirFileJoin(lib_x2s3::_db.dir, lib_x2s3::object_qFind(u64(i)).key);
                bool gone = algo::DeleteFile(path);
                out_ndeleted += gone ? 1 : 0;
                ret = ret && gone;
            }
        } else {
            bool ok = DeletePage(beg, end, out_ndeleted);
            ret = ret && ok;
        }
    }
    return ret;
}

// Query of the page of the bucket's unfinished uploads from KEY_MARKER and ID_MARKER,
// the markers the previous page handed back; empty markers ask for the first page.
// The query names no prefix: minio applies a prefix only when it is a whole key, so
// ReadUploadPage keeps the keys in scope.
algo::tempstr lib_x2s3::UploadListQuery(algo::strptr key_marker, algo::strptr id_marker) {
    tempstr ret;
    ret << "?uploads&max-uploads=" << lib_x2s3::_db.list_page;
    if (key_marker != "") {
        ret << "&key-marker=" << algo::UrlEncode(key_marker) << "&upload-id-marker=" << algo::UrlEncode(id_marker);
    }
    return ret;
}

// Read BODY, one page of an upload listing, onto _db.pending, each upload whose key is
// in the scope PREFIX and STREAMQ name (KeyInQ).  IO_KEY_MARKER and IO_ID_MARKER name
// the page BODY answers, and come back naming the next page, empty after the last.
// Return false, after lib_x2s3.list_loop, when a truncated page names its own markers
// as the next, which would list the same page forever.
bool lib_x2s3::ReadUploadPage(algo::strptr body, algo::strptr prefix, bool streamq, algo::tempstr &io_key_marker, algo::tempstr &io_id_marker) {
    tempstr key_marker;
    tempstr id_marker;
    algo::strptr rest = body;
    algo::strptr item;
    while (TakeItemMaybe(rest, "Upload", item)) {
        if (lib_x2s3::KeyInQ(prefix, lib_x2s3::XmlValue(item, "Key"), streamq)) {
            lib_x2s3::FPending &pending = lib_x2s3::pending_Alloc();
            pending.key = lib_x2s3::XmlValue(item, "Key");
            pending.upload_id = lib_x2s3::XmlValue(item, "UploadId");
            (void)algo::UnTime_ReadStrptrMaybe(pending.initiated, lib_x2s3::XmlValue(item, "Initiated"));
        }
    }
    if (lib_x2s3::XmlValue(body, "IsTruncated") == "true") {
        key_marker = lib_x2s3::XmlValue(body, "NextKeyMarker");
        id_marker = lib_x2s3::XmlValue(body, "NextUploadIdMarker");
    }
    bool ret = key_marker == "" || key_marker != io_key_marker || id_marker != io_id_marker;
    if (!ret) {
        prerr("lib_x2s3.list_loop"
              <<Keyval("key_marker",key_marker)
              <<Keyval("comment","S3 named the same page next; the listing stops short"));
        key_marker = "";
        id_marker = "";
    }
    io_key_marker = key_marker;
    io_id_marker = id_marker;
    return ret;
}

// Fill _db.pending with every unfinished multipart upload whose key is in the scope
// PREFIX and STREAMQ name (KeyInQ), and answer whether the whole listing was read.  A writer that died, or whose abort
// failed, leaves its upload there, and its parts cost storage until an abort.  A
// directory holds no unfinished upload.
bool lib_x2s3::ListUploads(algo::strptr prefix, bool streamq) {
    lib_x2s3::pending_RemoveAll();
    bool ok = true;
    bool done = ch_N(lib_x2s3::_db.dir) > 0;
    tempstr key_marker;
    tempstr id_marker;
    while (!done) {
        u16 code = 0;
        tempstr body;
        ok = lib_x2s3::Request("GET", "", lib_x2s3::UploadListQuery(key_marker, id_marker), "", code, body);
        ok = ok && lib_x2s3::ReadUploadPage(body, prefix, streamq, key_marker, id_marker);
        done = !ok || key_marker == "";
    }
    return ok;
}

// True when PENDING began before BEFORE, so no writer running since BEFORE owns it.
static bool StaleQ(lib_x2s3::FPending &pending, algo::UnTime before) {
    return pending.initiated < before;
}

// Hand each upload of _db.pending that began before BEFORE to the upload machine,
// which aborts it with its backoff and its bounded retries (UploadForget), and return
// how many it took.  The caller runs its steps until _db.zd_upload_all is empty; each
// abort that leaves the upload at S3 counts in _db.n_abort_failed.
i64 lib_x2s3::AbortUploads(algo::UnTime before) {
    i64 ret = 0;
    ind_beg(lib_x2s3::_db_pending_curs, pending, lib_x2s3::_db) if (StaleQ(pending, before)) {
        lib_x2s3::UploadForget(pending.key, pending.upload_id);
        ret++;
    }ind_end;
    return ret;
}
