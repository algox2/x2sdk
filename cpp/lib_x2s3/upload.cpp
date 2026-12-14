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
// Source: cpp/lib_x2s3/upload.cpp
//
// An upload (FUpload) writes one object to one key, asynchronously.  The owner
// writes bytes, or rows of a lib_parquet file, into the part the upload fills; a
// part that reaches _db.part_nbyte goes to S3 as one part of a multipart upload,
// and closing the upload sends the rest and completes it.  An upload that closes
// with one part and no multipart upload begun sends that part as one PUT.
// Nothing is on disk behind an upload, so a slow bucket costs memory: HeldNbyte
// sums it.
// The steps of this file give each upload its next request, read off the
// upload, so a retry needs no state to resume from.  A failed request backs off
// and goes again, unless S3 refused it for good.  An upload settles once its
// object is at its key (landed), S3 says the multipart upload can no longer be
// assembled (lost), or S3 refuses a request that a retry does not change
// (refused); the done step then calls its done hook.  An upload that no owner
// wants any more (settled, or aborted by its owner) and that began a multipart
// upload which did not land aborts that multipart upload before it is freed, so
// its parts leave the bucket.

#include "include/algo.h"
#include "include/lib_gzip.h"
#include "include/lib_parquet.h"
#include "include/lib_x2s3.h"

// Seconds to wait after the attempt indexed NFAIL failed: a delay that doubles
// with each failure up to _db.retry_cap_sec, spread at random over its upper half
// so that callers backing off together do not return at the same moment.
double lib_x2s3::RetryDelay(i64 nfail) {
    double cap = double_Min(lib_x2s3::_db.retry_cap_sec, double(i64(1) << i32_Min(i32(nfail), 10)));
    return 0.5*cap + algo::double_WeakRandom(0.5*cap);
}

// Value of RESP's header line named NAME, without the name or the colon, or
// empty when the response carried no such header.
static tempstr RespHeader(lib_curl::FResponse &resp, algo::strptr name) {
    tempstr ret;
    ind_beg(lib_curl::FResponse_headers_curs, header, resp) {
        if (algo::StartsWithQ(header, tempstr() << name << ":", false)) {
            ret = algo::Trimmed(algo::ch_RestFrom(header, ch_N(name) + 1));
        }
    }ind_end;
    return ret;
}

// True when CALL came back as an S3 success.  The body is checked too, because a
// complete-multipart request can answer 200 and report failure in the body.
bool lib_x2s3::CallOkQ(lib_curl::FCall &call) {
    return call.err == "" && call.resp.code >= 200 && call.resp.code < 300 && lib_x2s3::XmlValue(call.resp.body, "Code") == "";
}

// True when S3's error CODE says a multipart upload can no longer be assembled.
// Keyed on the code, which other failures do not share.
static bool UploadLostQ(bool ok, algo::strptr code) {
    return !ok && (code == "NoSuchUpload" || code == "InvalidPart");
}

// True when S3 refused CALL for good: an HTTP 4xx answer that a retry does not
// change, such as a 403 for wrong keys or a 404 NoSuchBucket.  408 and 429, and
// S3's RequestTimeout (a 400 for a body that came too slowly), ask for a retry;
// so does a request that got no answer.  CODE is S3's error code from the body.
// A lost multipart upload is classified first (UploadLostQ).
static bool RefusedQ(lib_curl::FCall &call, algo::strptr code) {
    int status = call.resp.code;
    return call.err == "" && status >= 400 && status < 500 && status != 408 && status != 429
        && code != "RequestTimeout";
}

// True while UPLOAD has a request outstanding at S3.  Only that answer may
// decide what happens to the upload next.
bool lib_x2s3::UploadInflightQ(lib_x2s3::FUpload &upload) {
    return upload.upstate == lib_x2s3::UploadState(lib_x2s3_UploadState_value_inflight);
}

// True once UPLOAD's outcome is settled: it takes no further request and waits
// for the done step.
static bool UploadDoneQ(lib_x2s3::FUpload &upload) {
    return upload.upstate >= lib_x2s3::UploadState(lib_x2s3_UploadState_value_land);
}

// The part UPLOAD is filling: its last part, unless the upload has none or
// that part is already sealed.
static lib_x2s3::FPart &FillPart(lib_x2s3::FUpload &upload) {
    lib_x2s3::FPart *ret = zd_part_Last(upload);
    if (!ret || ret->sealed) {
        ret = &lib_x2s3::part_Alloc();
        ret->partnum = zd_part_N(upload) + 1;
        ret->p_upload = &upload;
        ret->c_call = &lib_curl::call_Alloc();
        lib_x2s3::part_XrefMaybe(*ret);
    }
    return *ret;
}

// The bytes PART holds.  They live in the request that will carry them, so a
// part is never copied to be sent.
static algo::cstring &PartBody(lib_x2s3::FPart &part) {
    return part.c_call->req.body;
}

// UPLOAD's oldest part that is ready to go and has not landed, or NULL.  Landed
// is this process's own record of the answer, so a part whose bytes are released
// is never selected again.  O(parts of UPLOAD).
static lib_x2s3::FPart *UnsentPart(lib_x2s3::FUpload &upload) {
    lib_x2s3::FPart *ret = NULL;
    ind_beg(lib_x2s3::upload_zd_part_curs, part, upload) if (!ret && part.sealed && !part.landed) {
        ret = &part;
    }ind_end;
    return ret;
}

// Release PART's request, and with it the bytes it carried.
static void DropPartBody(lib_x2s3::FPart &part) {
    if (part.c_call) {
        lib_curl::call_Delete(*part.c_call);
        part.c_call = NULL;
    }
}

// Release what UPLOAD holds for its object: its parts' bytes, its compressor and
// its Parquet file.  amc does not delete them with the record.
static void DropObject(lib_x2s3::FUpload &upload) {
    ind_beg(lib_x2s3::upload_zd_part_curs, part, upload) {
        DropPartBody(part);
    }ind_end;
    lib_gzip::GzipAbort(upload.gzip);
    if (upload.c_pqfile) {
        lib_parquet::file_Delete(*upload.c_pqfile);
        upload.c_pqfile = NULL;
    }
}

// Free UPLOAD and everything it holds: its object (DropObject) and its request.
static void UploadFree(lib_x2s3::FUpload &upload) {
    DropObject(upload);
    if (upload.c_call) {
        lib_curl::call_Delete(*upload.c_call);
        upload.c_call = NULL;
    }
    lib_x2s3::upload_Delete(upload);
}

// Restamp UPLOAD's state from its own facts.  This is the one place a
// classification is written, and the state decides whether the upload is due.  A
// held upload stays idle, whatever it holds.  An aborted upload always has work:
// the abort of its multipart upload.
static void UploadEval(lib_x2s3::FUpload &upload) {
    if (!lib_x2s3::UploadInflightQ(upload) && !UploadDoneQ(upload)) {
        bool work = upload.abort || UnsentPart(upload) || upload.closed;
        lib_x2s3::UploadState state(lib_x2s3_UploadState_value_idle);
        if (!upload.hold && algo_lib::_db.clock < upload.next_time) {
            state = lib_x2s3::UploadState(lib_x2s3_UploadState_value_backoff);
        } else if (!upload.hold && work) {
            state = lib_x2s3::UploadState(lib_x2s3_UploadState_value_ready);
        }
        lib_x2s3::upstate_Set(upload, state);
    }
}

// UPLOAD has no owner any more.  Free it, unless it began a multipart upload that
// did not land: then drop its object and let the ready step abort that multipart
// upload (StartAbort), whose answer frees it.  Call only with no request in
// flight.
static void UploadRelease(lib_x2s3::FUpload &upload) {
    if (upload.upload_id == "" || upload.landed) {
        UploadFree(upload);
    } else {
        DropObject(upload);
        upload.abort = true;
        upload.hold = false;
        upload.nattempt = 0;
        upload.next_time = algo::SchedTime();
        lib_x2s3::upstate_Set(upload, lib_x2s3::UploadState(lib_x2s3_UploadState_value_idle));
        UploadEval(upload);
    }
}

// Bytes of the rows UPLOAD's Parquet file holds in its column buffers, which no
// row group holds yet; 0 with no file.
static i64 HeldRowNbyte(lib_x2s3::FUpload &upload) {
    return upload.c_pqfile ? lib_parquet::ByteN(*upload.c_pqfile) : 0;
}

// Grow UPLOAD's stored size by what PART and the held rows gained since BEFORE,
// their sum at the last accounting, and seal PART once it holds _db.part_nbyte.
// A part is sealed only once no earlier part waits to go up, so a slow bucket
// grows the part being filled and does not multiply parts.  Then classify the
// upload again.
static void UploadGrow(lib_x2s3::FUpload &upload, lib_x2s3::FPart &part, i64 before) {
    upload.held_nbyte = HeldRowNbyte(upload);
    upload.nbyte += ch_N(PartBody(part)) + upload.held_nbyte - before;
    if (ch_N(PartBody(part)) >= lib_x2s3::_db.part_nbyte && !UnsentPart(upload)) {
        part.sealed = true;
    }
    UploadEval(upload);
}

// Open an upload of the object at KEY.  It goes as one PUT when it closes before
// it begins a multipart upload, else as a multipart upload.  Before the first
// write the caller may begin a compressor (UploadGzip), give it a Parquet file
// (UploadParquet), hold it (UploadHold) and set its done hook.
lib_x2s3::FUpload &lib_x2s3::UploadOpen(algo::strptr key) {
    lib_x2s3::FUpload &ret = lib_x2s3::upload_Alloc();
    ret.key = key;
    lib_x2s3::upload_XrefMaybe(ret);
    return ret;
}

// Compress what UploadWrite takes into UPLOAD's object with gzip at LEVEL.
void lib_x2s3::UploadGzip(lib_x2s3::FUpload &upload, int level) {
    lib_gzip::GzipBegin(upload.gzip, level);
}

// Make FILE, a lib_parquet file the caller opened, UPLOAD's object.  The upload
// owns FILE from here and frees it; the caller adds rows to it through the
// upload (UploadAddRowMaybe, or UploadRowBegin and UploadRowEnd).
void lib_x2s3::UploadParquet(lib_x2s3::FUpload &upload, lib_parquet::FFile &file) {
    upload.c_pqfile = &file;
    upload.held_nbyte = HeldRowNbyte(upload);
}

// Append BYTES to UPLOAD's object, through its compressor when one is begun.
void lib_x2s3::UploadWrite(lib_x2s3::FUpload &upload, algo::strptr bytes) {
    lib_x2s3::FPart &part = FillPart(upload);
    i64 before = ch_N(PartBody(part)) + upload.held_nbyte;
    if (upload.gzip.zs) {
        lib_gzip::GzipWrite(upload.gzip, bytes, PartBody(part));
    } else {
        PartBody(part) << bytes;
    }
    UploadGrow(upload, part, before);
}

// Account for the row the upload just added to UPLOAD's Parquet file, kept or
// cut: the stored size counts held rows at the size of the column buffers, and
// once those hold _db.group_nbyte they go onto the filling part as one row group,
// so the file holds at most a row group and one row in memory.  A part holds
// whole row groups, so a row group larger than _db.part_nbyte makes a larger
// part.
static void UploadRowsAdded(lib_x2s3::FUpload &upload) {
    lib_x2s3::FPart &part = FillPart(upload);
    i64 before = ch_N(PartBody(part)) + upload.held_nbyte;
    if (HeldRowNbyte(upload) >= lib_x2s3::_db.group_nbyte) {
        lib_parquet::WriteGroup(*upload.c_pqfile, PartBody(part));
    }
    UploadGrow(upload, part, before);
}

// Shred BODY, the Avro binary of one record, into UPLOAD's Parquet file as one
// row (lib_parquet::AddRow), and account for it (UploadRowsAdded).  Return whether
// the row was kept; ERR says why not.
bool lib_x2s3::UploadAddRowMaybe(lib_x2s3::FUpload &upload, algo::memptr body, algo::cstring &err) {
    bool ret = lib_parquet::AddRow(*upload.c_pqfile, body, err);
    UploadRowsAdded(upload);
    return ret;
}

// Begin a row of UPLOAD's Parquet file whose values the caller sends as the
// events of W (lib_parquet::RowBegin).  UploadRowEnd ends it.
void lib_x2s3::UploadRowBegin(lib_x2s3::FUpload &upload, lib_avro::Walk &w) {
    lib_parquet::RowBegin(*upload.c_pqfile, w);
}

// End the row UploadRowBegin began in UPLOAD's Parquet file (lib_parquet::RowEnd)
// and account for it (UploadRowsAdded).  Return whether the row was kept; WHY
// says why not.
bool lib_x2s3::UploadRowEnd(lib_x2s3::FUpload &upload, algo::cstring &why) {
    bool ret = lib_parquet::RowEnd(*upload.c_pqfile, why);
    UploadRowsAdded(upload);
    return ret;
}

// Write the end of UPLOAD's object into the filling part: the rows its Parquet
// file holds and the footer, after the key-value pairs the caller added
// (lib_parquet::AddKv), then the trailer of its compressor.  A Parquet file that
// took no row writes nothing.  The file is freed.
static void UploadFinish(lib_x2s3::FUpload &upload) {
    lib_parquet::FFile *pqfile = upload.c_pqfile;
    bool rows = pqfile && pqfile->meta.num_rows + pqfile->nrow > 0;
    if (rows || upload.gzip.zs) {
        lib_x2s3::FPart &part = FillPart(upload);
        i64 before = ch_N(PartBody(part)) + upload.held_nbyte;
        if (rows) {
            lib_parquet::WriteGroup(*pqfile, PartBody(part));
            lib_parquet::FileClose(*pqfile, PartBody(part));
        }
        if (upload.gzip.zs) {
            lib_gzip::GzipEnd(upload.gzip, PartBody(part));
        }
        upload.nbyte += ch_N(PartBody(part)) - before;
    }
    if (pqfile) {
        lib_parquet::file_Delete(*pqfile);
        upload.c_pqfile = NULL;
    }
    upload.held_nbyte = 0;
}

// Stop writing UPLOAD: write the end of its object (UploadFinish) and seal the
// filling part, dropping it when empty.  Return whether the upload holds an
// object; one that holds no byte is freed here, sends nothing and calls no hook.
// cpp.cqs: the command frees an empty upload, so only the command can answer.
bool lib_x2s3::UploadClose(lib_x2s3::FUpload &upload) {
    upload.closed = true;
    UploadFinish(upload);
    lib_x2s3::FPart *part = zd_part_Last(upload);
    if (part && !part->sealed && ch_N(PartBody(*part)) > 0) {
        part->sealed = true;
    } else if (part && !part->sealed) {
        DropPartBody(*part);
        lib_x2s3::part_Delete(*part);
    }
    bool ret = zd_part_N(upload) > 0;
    if (ret) {
        UploadEval(upload);
    } else {
        UploadFree(upload);
    }
    return ret;
}

// Let go of UPLOAD: the owner no longer wants its object, and its done hook is
// never called.  An upload with a request outstanding is released by the
// answer; a multipart upload it began is aborted at S3 (UploadRelease).  The
// owner drops its pointer to UPLOAD here.
void lib_x2s3::UploadAbort(lib_x2s3::FUpload &upload) {
    if (lib_x2s3::UploadInflightQ(upload)) {
        upload.abort = true;
    } else {
        UploadRelease(upload);
    }
}

// Abort the multipart upload UPLOAD_ID at KEY, which a writer that is gone left at
// S3: an upload record with no owner and no object goes through the same abort as a
// released one (UploadRelease), with its backoff and its bounded retries.
void lib_x2s3::UploadForget(algo::strptr key, algo::strptr upload_id) {
    lib_x2s3::FUpload &upload = lib_x2s3::UploadOpen(key);
    upload.upload_id = upload_id;
    UploadRelease(upload);
}

// Keep UPLOAD from S3 while HOLD is set, or let it go: an owner orders its
// uploads this way.  A held upload goes on taking writes.
void lib_x2s3::UploadHold(lib_x2s3::FUpload &upload, bool hold) {
    upload.hold = hold;
    UploadEval(upload);
}

// The bytes UPLOAD is holding in memory: the body of each of its requests that
// still exists, and the column buffers of its Parquet file, with the room they
// keep for the next rows.
i64 lib_x2s3::UploadHeldNbyte(lib_x2s3::FUpload &upload) {
    i64 ret = upload.c_call ? ch_N(upload.c_call->req.body) : 0;
    ret += upload.c_pqfile ? lib_parquet::CapN(*upload.c_pqfile) : 0;
    ind_beg(lib_x2s3::upload_zd_part_curs, part, upload) {
        if (part.c_call) {
            ret += ch_N(part.c_call->req.body);
        }
    }ind_end;
    return ret;
}

// The bytes every upload is holding between them, including the uploads no owner
// wants that still have a request to make.  O(uploads + parts).
i64 lib_x2s3::HeldNbyte() {
    i64 ret = 0;
    ind_beg(lib_x2s3::_db_zd_upload_all_curs, upload, lib_x2s3::_db) {
        ret += lib_x2s3::UploadHeldNbyte(upload);
    }ind_end;
    return ret;
}

// Back UPLOAD off after the request STEP names failed, and say why.
static void UploadFail(lib_x2s3::FUpload &upload, algo::strptr step, lib_curl::FCall &call) {
    upload.nattempt += 1;
    double delay = lib_x2s3::RetryDelay(upload.nattempt);
    upload.next_time = algo_lib::_db.clock + algo::ToSchedTime(delay);
    prerr("lib_x2s3.s3_failed"
          <<Keyval("step",step)
          <<Keyval("key",upload.key)
          <<Keyval("code",call.resp.code)
          <<Keyval("err",call.err)
          <<Keyval("body",call.resp.body)
          <<Keyval("nattempt",upload.nattempt)
          <<Keyval("retry_sec",delay)
          );
}

// Record a failed answer to CALL, the request STEP names for UPLOAD, while CALL
// still exists: a request S3 REFUSED for good is logged as refused, and any other
// failure that is not LOST backs off (UploadFail).  A success records nothing.
static void UploadNoteFail(lib_x2s3::FUpload &upload, algo::strptr step, lib_curl::FCall &call, bool ok, bool lost, bool refused) {
    if (refused) {
        prerr("lib_x2s3.upload_refused"
              <<Keyval("step",step)
              <<Keyval("key",upload.key)
              <<Keyval("code",call.resp.code)
              <<Keyval("body",call.resp.body)
              <<Keyval("comment","a retry does not change this answer; the owner hears the upload refused")
              );
    } else if (!ok && !lost) {
        UploadFail(upload, step, call);
    }
}

// What follows any S3 answer for UPLOAD, whatever request STEP names: release it
// if its owner let it go, settle it as lost if S3 cannot assemble it (CODE says
// why), as refused if S3 REFUSED the request for good, as landed when LANDED,
// otherwise classify it again.
static void UploadAnswered(lib_x2s3::FUpload &upload, bool landed, bool lost, bool refused, algo::strptr step, algo::strptr code) {
    if (upload.abort) {
        UploadRelease(upload);
    } else if (lost) {
        prerr("lib_x2s3.upload_lost"
              <<Keyval("key",upload.key)
              <<Keyval("step",step)
              <<Keyval("code",code)
              );
        lib_x2s3::upstate_Set(upload, lib_x2s3::UploadState(lib_x2s3_UploadState_value_lost));
    } else if (refused) {
        lib_x2s3::upstate_Set(upload, lib_x2s3::UploadState(lib_x2s3_UploadState_value_refused));
    } else if (landed) {
        upload.landed = true;
        lib_x2s3::upstate_Set(upload, lib_x2s3::UploadState(lib_x2s3_UploadState_value_land));
    } else {
        lib_x2s3::upstate_Set(upload, lib_x2s3::UploadState(lib_x2s3_UploadState_value_idle));
        UploadEval(upload);
    }
}

// The create-multipart answer: S3's id for the object being assembled.
static void OnInit(lib_x2s3::FUpload &upload, lib_curl::FCall &call) {
    bool ok = lib_x2s3::CallOkQ(call);
    tempstr code(lib_x2s3::XmlValue(call.resp.body, "Code"));
    bool refused = !ok && RefusedQ(call, code);
    if (ok) {
        upload.upload_id = lib_x2s3::XmlValue(call.resp.body, "UploadId");
        upload.nattempt = 0;
        verblog("lib_x2s3.upload_init"
                <<Keyval("key",upload.key)
                );
    }
    UploadNoteFail(upload, "init", call, ok, false, refused);
    lib_curl::call_Delete(call);
    upload.c_call = NULL;
    UploadAnswered(upload, false, false, refused, "init", code);
}

// The answer to PART, sent as a part of a multipart upload, or as the whole
// object in one PUT when the upload has no upload id: the etag that names the
// part in the completed object.  Its bytes are released here, being the largest
// thing an upload holds, and the h_release hook hears of it.
static void OnPart(lib_x2s3::FPart &part, lib_curl::FCall &call) {
    lib_x2s3::FUpload &upload = *part.p_upload;
    bool ok = lib_x2s3::CallOkQ(call);
    tempstr code(lib_x2s3::XmlValue(call.resp.body, "Code"));
    bool lost = UploadLostQ(ok, code);
    bool refused = !ok && !lost && RefusedQ(call, code);
    bool put = upload.upload_id == "";
    algo::strptr step = put ? "put" : "part";
    UploadNoteFail(upload, step, call, ok, lost, refused);
    if (ok) {
        part.etag = RespHeader(call.resp, "ETag");
        part.landed = true;
        upload.nattempt = 0;
        verblog("lib_x2s3.part"
                <<Keyval("key",upload.key)
                <<Keyval("partnum",part.partnum)
                );
        DropPartBody(part);
    }
    UploadAnswered(upload, ok && put, lost, refused, step, code);
    if (ok) {
        lib_x2s3::h_release_Call();
    }
}

// The complete-multipart answer: the object is now visible at its key.
static void OnComplete(lib_x2s3::FUpload &upload, lib_curl::FCall &call) {
    bool ok = lib_x2s3::CallOkQ(call);
    tempstr code(lib_x2s3::XmlValue(call.resp.body, "Code"));
    bool lost = UploadLostQ(ok, code);
    bool refused = !ok && !lost && RefusedQ(call, code);
    UploadNoteFail(upload, "complete", call, ok, lost, refused);
    lib_curl::call_Delete(call);
    upload.c_call = NULL;
    UploadAnswered(upload, ok, lost, refused, "complete", code);
}

// The abort-multipart answer for UPLOAD, which no owner wants.  The upload is
// freed once S3 holds no multipart upload under its id (a success or
// NoSuchUpload), once S3 refuses the abort for good, or once _db.retry_max
// attempts are spent; any other failure backs off and tries again.  An abort
// that ends with the multipart upload still at S3 leaves its parts in the bucket
// until the next x2s3 start, x2s3read -abort or a lifecycle rule of the bucket
// removes them, and says so.
static void OnAbort(lib_x2s3::FUpload &upload, lib_curl::FCall &call) {
    bool ok = lib_x2s3::CallOkQ(call);
    tempstr code(lib_x2s3::XmlValue(call.resp.body, "Code"));
    bool gone = ok || code == "NoSuchUpload";
    bool refused = !gone && RefusedQ(call, code);
    bool spent = upload.nattempt + 1 >= lib_x2s3::_db.retry_max;
    bool end = gone || refused || spent;
    if (end && !gone) {
        lib_x2s3::_db.n_abort_failed++;
        prerr("lib_x2s3.abort_failed"
              <<Keyval("key",upload.key)
              <<Keyval("code",call.resp.code)
              <<Keyval("err",call.err)
              <<Keyval("body",call.resp.body)
              <<Keyval("nattempt",upload.nattempt + 1)
              <<Keyval("comment","the parts stay in the bucket; x2s3read -abort removes them")
              );
    } else if (!end) {
        UploadFail(upload, "abort", call);
    }
    lib_curl::call_Delete(call);
    upload.c_call = NULL;
    if (end) {
        verblog("lib_x2s3.upload_abort"
                <<Keyval("key",upload.key)
                <<Keyval("gone",gone)
                );
        UploadFree(upload);
    } else {
        lib_x2s3::upstate_Set(upload, lib_x2s3::UploadState(lib_x2s3_UploadState_value_idle));
        UploadEval(upload);
    }
}

// Ask S3 for an upload id to assemble UPLOAD's object under.
static void StartInit(lib_x2s3::FUpload &upload) {
    lib_curl::FCall &call = lib_curl::call_Alloc();
    upload.c_call = &call;
    lib_x2s3::Setup(call.req, "POST", upload.key, "?uploads");
    lib_curl::done_Set2(call, upload, OnInit);
    lib_x2s3::upstate_Set(upload, lib_x2s3::UploadState(lib_x2s3_UploadState_value_inflight));
    lib_curl::CurlBegin(call);
}

// Send PART of UPLOAD: a part of the multipart upload once it has an upload id,
// otherwise the whole object as one PUT.  Its request is the record it has been
// filling all along, so this only has to say where the bytes go.
static void StartPart(lib_x2s3::FUpload &upload, lib_x2s3::FPart &part) {
    lib_curl::FCall &call = *part.c_call;
    tempstr query;
    if (upload.upload_id != "") {
        query << "?partNumber=" << part.partnum << "&uploadId=" << algo::UrlEncode(upload.upload_id);
    }
    lib_x2s3::Setup(call.req, "PUT", upload.key, query);
    lib_curl::done_Set2(call, part, OnPart);
    lib_x2s3::upstate_Set(upload, lib_x2s3::UploadState(lib_x2s3_UploadState_value_inflight));
    lib_curl::CurlBegin(call);
}

// Tell S3 to assemble UPLOAD's parts into the object.  The list is built from
// the part records, so a part that never landed is never left out silently.
static void StartComplete(lib_x2s3::FUpload &upload) {
    lib_curl::FCall &call = lib_curl::call_Alloc();
    upload.c_call = &call;
    tempstr body;
    body << "<CompleteMultipartUpload>";
    ind_beg(lib_x2s3::upload_zd_part_curs, part, upload) {
        body << "<Part><PartNumber>" << part.partnum << "</PartNumber><ETag>" << part.etag << "</ETag></Part>";
    }ind_end;
    body << "</CompleteMultipartUpload>";
    call.req.body = body;
    tempstr query;
    query << "?uploadId=" << algo::UrlEncode(upload.upload_id);
    lib_x2s3::Setup(call.req, "POST", upload.key, query);
    lib_curl::done_Set2(call, upload, OnComplete);
    lib_x2s3::upstate_Set(upload, lib_x2s3::UploadState(lib_x2s3_UploadState_value_inflight));
    lib_curl::CurlBegin(call);
}

// Tell S3 to drop UPLOAD's multipart upload and the parts it holds.
static void StartAbort(lib_x2s3::FUpload &upload) {
    lib_curl::FCall &call = lib_curl::call_Alloc();
    upload.c_call = &call;
    tempstr query;
    query << "?uploadId=" << algo::UrlEncode(upload.upload_id);
    lib_x2s3::Setup(call.req, "DELETE", upload.key, query);
    lib_curl::done_Set2(call, upload, OnAbort);
    lib_x2s3::upstate_Set(upload, lib_x2s3::UploadState(lib_x2s3_UploadState_value_inflight));
    lib_curl::CurlBegin(call);
}

// Inline step, every pass while zd_upload_ready holds an upload, which
// UploadEval inserts (upstate ready): give each upload its next request, read
// off the upload.  Every branch sends something and makes the upload inflight,
// so none comes back due twice in one pass.  An upload no owner wants sends its
// abort.  A closed upload with one part and no upload id sends that part as one
// PUT; otherwise a part waits for an upload id, and a multipart upload with no
// part to send is closed and complete.  O(parts of the upload) per upload.
void lib_x2s3::zd_upload_ready_Step() {
    int todo = zd_upload_ready_N();
    while (todo-- > 0) {
        lib_x2s3::FUpload &upload = *zd_upload_ready_First();
        lib_x2s3::FPart *part = UnsentPart(upload);
        bool put = upload.closed && zd_part_N(upload) == 1;
        if (upload.abort) {
            StartAbort(upload);
        } else if (part && (upload.upload_id != "" || put)) {
            StartPart(upload, *part);
        } else if (part) {
            StartInit(upload);
        } else {
            StartComplete(upload);
        }
    }
}

// TimeHookOnce step, at the next_time of the first upload of bh_upload_retry,
// which UploadEval inserts (upstate backoff): the delay has passed, so classify
// the upload again.
void lib_x2s3::bh_upload_retry_Step() {
    UploadEval(*bh_upload_retry_First());
}

// Inline step, every pass while zd_upload_done holds an upload, which an answer
// inserts (upstate land, lost or refused): tell each settled upload's owner the
// outcome through its done hook, then release the upload (UploadRelease).  The
// hook runs here, between steps, never inside an answer.
void lib_x2s3::zd_upload_done_Step() {
    lib_x2s3::FUpload *upload = zd_upload_done_First();
    while (upload) {
        lib_x2s3::done_Call(*upload, *upload);
        UploadRelease(*upload);
        upload = zd_upload_done_First();
    }
}
