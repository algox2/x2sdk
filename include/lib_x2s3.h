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

    // Settle the configuration on _db: a key prefix ending in a slash, defaults for
    // whatever the tool left unset, and the keys of _db.credfile, a file under the home
    // directory with VAR=value lines that set AWS_ACCESS_KEY_ID and AWS_SECRET_ACCESS_KEY.
    // With no credfile, each send signs with the keys the environment holds then.  A
    // credfile is the key of a process on a node, which the inventory installs.  Call
    // once, after the copy.  Return false, after an error line naming the file, when the credfile
    // leaves the home directory, is missing, sets no key pair, or sets AWS_SESSION_TOKEN, which a
    // file never holds.
    bool Init();

    // S3 host:port: the endpoint override when set, the region's AWS host otherwise.
    algo::tempstr Host();

    // Set REQ up for METHOD on KEY with QUERY appended: the address, with _db.s3_connect as
    // the host:port the exchange dials when set, and the keys of the credfile, or with none
    // the keys the environment holds now.  The body must already be in place, since a PUT
    // and a DeleteObjects POST, whose body S3 requires to carry a checksum, are checksummed
    // over it; a complete-multipart POST is not, since S3 reads that header as the checksum
    // of the whole object.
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

    // Text between <TAG> and </TAG> in BODY, XML-unescaped, empty when the tag is absent.
    // A listing sends each key escaped (minio writes ' as &#39;), and the escaped text
    // names another object.
    algo::tempstr XmlValue(algo::strptr body, algo::strptr tag);

    // Read STREAM_NAME's manifest into MANIFEST, synchronously.  MANIFEST.ok says the
    // archive could be consulted, MANIFEST.found that the manifest is there; the other
    // fields mean something only if both are true.
    void ReadManifest(algo::strptr stream_name, lib_x2s3::Manifest &manifest);

    // Fetch the object KEY names into OUT_BODY.  It arrives whole and costs its size
    // in memory while the caller holds it.
    bool GetObject(algo::strptr key, algo::tempstr &out_body);

    // True when KEY is in the scope PREFIX and STREAMQ name: under STREAMQ, an object or the
    // manifest of the stream whose key prefix is PREFIX, which leaves out a stream whose name
    // extends this one's; else any key that starts with PREFIX.
    bool KeyInQ(algo::strptr prefix, algo::strptr key, bool streamq);

    // Fill _db.object with the objects and the manifest of STREAM_NAME, and answer whether
    // the whole listing was read.  A bucket answers in key order and a readdir in none, so
    // a read walks _db.bh_object, which holds the objects alone.
    bool ListStream(algo::strptr stream_name);

    // Fill _db.object with every object whose key is in the scope PREFIX and STREAMQ name
    // (KeyInQ), and answer whether the whole listing was read.  A bucket names them in key
    // order, a directory in no order.
    bool ListPrefix(algo::strptr prefix, bool streamq);

    // Delete every object of _db.object, which a listing filled: out of the bucket in
    // DeleteObjects requests of up to 1000 keys, or out of the directory one file at a time.
    // OUT_NDELETED counts the objects that went away.  Return true when every one did.
    bool DeleteObjects(i64 &out_ndeleted);

    // Query of the page of the bucket's unfinished uploads from KEY_MARKER and ID_MARKER,
    // the markers the previous page handed back; empty markers ask for the first page.
    // The query names no prefix: minio applies a prefix only when it is a whole key, so
    // ReadUploadPage keeps the keys in scope.
    algo::tempstr UploadListQuery(algo::strptr key_marker, algo::strptr id_marker);

    // Read BODY, one page of an upload listing, onto _db.pending, each upload whose key is
    // in the scope PREFIX and STREAMQ name (KeyInQ).  IO_KEY_MARKER and IO_ID_MARKER name
    // the page BODY answers, and come back naming the next page, empty after the last.
    // Return false, after lib_x2s3.list_loop, when a truncated page names its own markers
    // as the next, which would list the same page forever.
    bool ReadUploadPage(algo::strptr body, algo::strptr prefix, bool streamq, algo::tempstr &io_key_marker, algo::tempstr &io_id_marker);

    // Fill _db.pending with every unfinished multipart upload whose key is in the scope
    // PREFIX and STREAMQ name (KeyInQ), and answer whether the whole listing was read.  A writer that died, or whose abort
    // failed, leaves its upload there, and its parts cost storage until an abort.  A
    // directory holds no unfinished upload.
    bool ListUploads(algo::strptr prefix, bool streamq);

    // Hand each upload of _db.pending that began before BEFORE to the upload machine,
    // which aborts it with its backoff and its bounded retries (UploadForget), and return
    // how many it took.  The caller runs its steps until _db.zd_upload_all is empty; each
    // abort that leaves the upload at S3 counts in _db.n_abort_failed.
    i64 AbortUploads(algo::UnTime before);

    // -------------------------------------------------------------------
    // cpp/lib_x2s3/upload.cpp
    //

    // Seconds to wait after the attempt indexed NFAIL failed: a delay that doubles
    // with each failure up to _db.retry_cap_sec, spread at random over its upper half
    // so that callers backing off together do not return at the same moment.
    double RetryDelay(i64 nfail);

    // True when CALL came back as an S3 success.  The body is checked too, because a
    // complete-multipart request can answer 200 and report failure in the body.
    bool CallOkQ(lib_curl::FCall &call);

    // True while UPLOAD has a request outstanding at S3.  Only that answer may
    // decide what happens to the upload next.
    bool UploadInflightQ(lib_x2s3::FUpload &upload);

    // Open an upload of the object at KEY.  It goes as one PUT when it closes before
    // it begins a multipart upload, else as a multipart upload.  Before the first
    // write the caller may begin a compressor (UploadGzip), give it a Parquet file
    // (UploadParquet), hold it (UploadHold) and set its done hook.
    lib_x2s3::FUpload &UploadOpen(algo::strptr key);

    // Compress what UploadWrite takes into UPLOAD's object with gzip at LEVEL.
    void UploadGzip(lib_x2s3::FUpload &upload, int level);

    // Make FILE, a lib_parquet file the caller opened, UPLOAD's object.  The upload
    // owns FILE from here and frees it; the caller adds rows to it through the
    // upload (UploadAddRowMaybe, or UploadRowBegin and UploadRowEnd).
    void UploadParquet(lib_x2s3::FUpload &upload, lib_parquet::FFile &file);

    // Append BYTES to UPLOAD's object, through its compressor when one is begun.
    void UploadWrite(lib_x2s3::FUpload &upload, algo::strptr bytes);

    // Shred BODY, the Avro binary of one record, into UPLOAD's Parquet file as one
    // row (lib_parquet::AddRow), and account for it (UploadRowsAdded).  Return whether
    // the row was kept; ERR says why not.
    bool UploadAddRowMaybe(lib_x2s3::FUpload &upload, algo::memptr body, algo::cstring &err);

    // Begin a row of UPLOAD's Parquet file whose values the caller sends as the
    // events of W (lib_parquet::RowBegin).  UploadRowEnd ends it.
    void UploadRowBegin(lib_x2s3::FUpload &upload, lib_avro::Walk &w);

    // End the row UploadRowBegin began in UPLOAD's Parquet file (lib_parquet::RowEnd)
    // and account for it (UploadRowsAdded).  Return whether the row was kept; WHY
    // says why not.
    bool UploadRowEnd(lib_x2s3::FUpload &upload, algo::cstring &why);

    // Stop writing UPLOAD: write the end of its object (UploadFinish) and seal the
    // filling part, dropping it when empty.  Return whether the upload holds an
    // object; one that holds no byte is freed here, sends nothing and calls no hook.
    // cpp.cqs: the command frees an empty upload, so only the command can answer.
    bool UploadClose(lib_x2s3::FUpload &upload);

    // Let go of UPLOAD: the owner no longer wants its object, and its done hook is
    // never called.  An upload with a request outstanding is released by the
    // answer; a multipart upload it began is aborted at S3 (UploadRelease).  The
    // owner drops its pointer to UPLOAD here.
    void UploadAbort(lib_x2s3::FUpload &upload);

    // Abort the multipart upload UPLOAD_ID at KEY, which a writer that is gone left at
    // S3: an upload record with no owner and no object goes through the same abort as a
    // released one (UploadRelease), with its backoff and its bounded retries.
    void UploadForget(algo::strptr key, algo::strptr upload_id);

    // Keep UPLOAD from S3 while HOLD is set, or let it go: an owner orders its
    // uploads this way.  A held upload goes on taking writes.
    void UploadHold(lib_x2s3::FUpload &upload, bool hold);

    // The bytes UPLOAD is holding in memory: the body of each of its requests that
    // still exists, and the column buffers of its Parquet file, with the room they
    // keep for the next rows.
    i64 UploadHeldNbyte(lib_x2s3::FUpload &upload);

    // The bytes every upload is holding between them, including the uploads no owner
    // wants that still have a request to make.  O(uploads + parts).
    i64 HeldNbyte();

    // Inline step, every pass while zd_upload_ready holds an upload, which
    // UploadEval inserts (upstate ready): give each upload its next request, read
    // off the upload.  Every branch sends something and makes the upload inflight,
    // so none comes back due twice in one pass.  An upload no owner wants sends its
    // abort.  A closed upload with one part and no upload id sends that part as one
    // PUT; otherwise a part waits for an upload id, and a multipart upload with no
    // part to send is closed and complete.  O(parts of the upload) per upload.
    //     (user-implemented function, prototype is in amc-generated header)
    // void zd_upload_ready_Step(); // dmmeta.fstep:lib_x2s3.FDb.zd_upload_ready

    // TimeHookOnce step, at the next_time of the first upload of bh_upload_retry,
    // which UploadEval inserts (upstate backoff): the delay has passed, so classify
    // the upload again.
    // void bh_upload_retry_Step(); // dmmeta.fstep:lib_x2s3.FDb.bh_upload_retry

    // Inline step, every pass while zd_upload_done holds an upload, which an answer
    // inserts (upstate land, lost or refused): tell each settled upload's owner the
    // outcome through its done hook, then release the upload (UploadRelease).  The
    // hook runs here, between steps, never inside an answer.
    // void zd_upload_done_Step(); // dmmeta.fstep:lib_x2s3.FDb.zd_upload_done
}
