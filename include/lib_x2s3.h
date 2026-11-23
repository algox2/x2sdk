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
// Header: include/lib_x2s3.h
//
// Setup hands a request to lib_curl, so its type is part of this interface.

#include "include/lib_curl.h"
#include "include/gen/lib_x2s3_gen.h"
#include "include/gen/lib_x2s3_gen.inl.h"

namespace lib_x2s3 { // update-hdr
    // Dear human:
    //     Text from here to the closing curly brace was produced by scanning
    //     source files. Editing this text is futile.
    //     To refresh the contents of this section, run 'update-hdr'.
    //     To convert this section to a hand-written section, remove the word 'update-hdr' from namespace line.

    // -------------------------------------------------------------------
    // cpp/lib_x2s3/lib_x2s3.cpp
    //

    // Settle the configuration on _db: a key prefix ending in a slash, and defaults
    // for whatever the tool left unset.  Call once, after the copy.
    void Init();

    // S3 host:port: the endpoint override when set, the region's AWS host otherwise.
    algo::tempstr Host();

    // Set REQ up for METHOD on KEY with QUERY appended.  The body must already be in
    // place, since a PUT is checksummed over it.
    void Setup(lib_curl::FRequest &req, algo::strptr method, algo::strptr key, algo::strptr query);

    // One synchronous S3 request, retrying a transport failure or a 429/5xx with
    // jittered backoff; other 4xx return at once.  OUT_CODE and OUT_BODY are the last
    // attempt's.
    bool Request(algo::strptr method, algo::strptr key, algo::strptr query, algo::strptr body, u16 &out_code, algo::tempstr &out_body);

    // Key prefix every object of STREAM_NAME shares, and nothing else does.
    algo::tempstr StreamKeyPrefix(algo::strptr stream_name);

    // S3 key for STREAM_NAME's manifest.
    algo::tempstr ManifestKey(algo::strptr stream_name);

    // S3 key for STREAM_NAME's object starting at START_SEQ, in the format EXT names.
    // The seq is padded to twenty digits, making S3's key order seq order.
    algo::tempstr BatchKey(algo::strptr stream_name, i64 start_seq, algo::strptr ext);

    // Stream seq the object KEY starts at, or -1 when KEY names no object.  The
    // padded seq tells an object from the manifest beside it.
    i64 BatchKeySeq(algo::strptr key);

    // The manifest body: resume position, the last exported record's position on both
    // axes, and the record format FORMAT names.
    algo::tempstr ManifestBody(i64 next_seq, i64 last_seq, i64 last_part_seq, algo::strptr format);

    // Text between <TAG> and </TAG> in BODY, empty when the tag is absent.
    algo::tempstr XmlValue(algo::strptr body, algo::strptr tag);

    // Read STREAM_NAME's manifest into MANIFEST, synchronously.  MANIFEST.ok says the
    // archive could be consulted, MANIFEST.found that the manifest is there; the other
    // fields mean something only if both are true.
    void ReadManifest(algo::strptr stream_name, lib_x2s3::Manifest &manifest);

    // Fetch the object KEY names into OUT_BODY.  It arrives whole and costs its size
    // in memory while the caller holds it.
    bool GetObject(algo::strptr key, algo::tempstr &out_body);

    // Fill _db.object with every object of STREAM_NAME, and answer whether the whole
    // listing was read.  A bucket answers in key order and a readdir in none, so a
    // read walks _db.bh_object.
    bool ListStream(algo::strptr stream_name);
}
