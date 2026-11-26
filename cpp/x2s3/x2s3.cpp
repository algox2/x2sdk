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
// Target: x2s3 (exe) -- X2 - S3 export client
// Exceptions: yes
// Source: cpp/x2s3/x2s3.cpp
//
// x2s3 opens every -stream entry and turns each matched stream's records into
// S3 objects, checkpointing its position in a per-stream manifest.  -format
// picks what a record becomes: a line of jsonl, or the x2.Txnmsg itself, which
// makes an object replayable.  The gateway connection lives in lib_x2cli, the
// archive's layout and requests in lib_x2s3.
// An object is a multipart upload with nothing on disk behind it, so a slow
// bucket costs memory.  On reaching its budget x2s3 stops reading its gateway
// connection until the objects it holds have landed.

#include "include/algo.h"
#include "include/lib_gzip.h"
#include "include/lib_json.h"
#include "include/lib_x2cli.h"
#include "include/lib_x2s3.h"
#include "include/x2s3.h"

// Dispatch MSG to the x2s3.In table; the unused CTX is dropped.
static void MsgCb(int& /*ctx*/, ams::MsgHeader &msg) {
    x2s3::In_DispatchVoid(msg);
}

// Bytes in MB megabytes.  Every size x2s3 takes is in megabytes, as x2 states
// a memory or storage budget everywhere else.
static i64 NbyteFromMb(i64 mb) {
    return mb * 1000000;
}

// Seconds to wait after the attempt indexed NFAIL failed.  The delay grows with
// each failure up to a cap, and is spread at random so that callers backing off
// together do not return at the same moment.
static double RetryDelay(i64 nfail) {
    double cap = double_Min(x2s3::_db.cmdline.retry_cap_sec, double(i64(1) << i32_Min(i32(nfail), 10)));
    return 0.5*cap + algo::double_WeakRandom(0.5*cap);
}

// Next outbound request id, monotonic within this process.
x2::RequestId x2s3::NextRequestId() {
    x2::RequestId ret = _db.next_request_id;
    _db.next_request_id.value++;
    return ret;
}

// Send the message buffer to the gateway and say whether the bytes went.  A
// caller that ignores the answer marks a request the gateway was never asked for.
static bool SendMsgbuf() {
    lib_x2cli::FConn *conn = lib_x2cli::_db.cur_conn;
    bool ret = conn != NULL && conn->connected && !lib_x2cli::cd_conn_eof_InLlistQ(*conn);
    if (ret) {
        ret = out_WriteAll(*conn, x2s3::_db.msgbuf.ary_elems, x2s3::_db.msgbuf.ary_n);
        lib_x2cli::ConnRoomSync(*conn);
    }
    return ret;
}

// Ask the gateway to open NAME, which may match many streams; it answers once
// per match.  An ask that does not go out needs no report: the tick asks again,
// and a reconnect asks for every entry.
static void SendOpenStreamOne(algo::strptr name) {
    x2::UGOpenStreamMsg &msg = *x2s3::UGOpenStreamMsg_FmtByteAry(x2s3::_db.msgbuf, x2s3::NextRequestId(), x2::Openmode(x2_Openmode_read), 'A', name);
    verblog("out "<<msg);
    SendMsgbuf();
}

// Send one UGOpenStreamMsg per -stream entry.  Runs at every authentication and on
// a slow tick, because the gateway resolves a pattern when the open executes and
// keeps no subscription to it.
static void SendOpenStream() {
    ind_beg(command::x2s3_stream_curs, name, x2s3::_db.cmdline) {
        SendOpenStreamOne(name);
    }ind_end;
}

// Name of the configured record format: the object's file extension, and the
// format recorded in each stream's manifest.
static tempstr FormatExt() {
    tempstr ret;
    command::format_Print(x2s3::_db.cmdline, ret);
    return ret;
}

// S3 key extension for an object: the schema extension, plus ".gz" when
// -compress is on.  The manifest's format names the record schema alone, so
// toggling -compress never trips a format-mismatch skip.
static tempstr BatchKeyExt() {
    tempstr ret(FormatExt());
    if (x2s3::_db.cmdline.compress) {
        ret << ".gz";
    }
    return ret;
}

// Hand this run's S3 configuration to lib_x2s3, before the first request.
static void S3Config() {
    lib_x2s3::_db.bucket = x2s3::_db.cmdline.bucket;
    lib_x2s3::_db.region = x2s3::_db.cmdline.region;
    lib_x2s3::_db.s3_endpoint = x2s3::_db.cmdline.s3_endpoint;
    lib_x2s3::_db.s3_prefix = x2s3::_db.cmdline.s3_prefix;
    lib_x2s3::_db.s3_tls = x2s3::_db.cmdline.s3_tls;
    lib_x2s3::_db.retry_max = x2s3::_db.cmdline.retry_max;
    lib_x2s3::_db.retry_cap_sec = x2s3::_db.cmdline.retry_cap_sec;
    lib_x2s3::Init();
}

// Read a stream's resume position out of BODY, the manifest object's JSON, and
// say whether the manifest can be used: it has to parse, and the record format
// it names has to be the one being written.  A body that does not parse is
// evidence of damage, not of an unexported stream, so it fails and never resolves
// to the beginning of the stream.  A value the manifest omits leaves that out
// param alone.
static bool ManifestParse(algo::strptr body, i64 &out_next_seq, i64 &out_last_part_seq) {
    bool ret = false;
    lib_json::FParser parser;
    lib_json::JsonParse(parser, body);
    if (parser.root_node) {
        i64_ReadStrptrMaybe(out_next_seq, strptr_Get(parser.root_node, "next_seq"));
        i64_ReadStrptrMaybe(out_last_part_seq, strptr_Get(parser.root_node, "last_part_seq"));
        tempstr prior_format(strptr_Get(parser.root_node, "format"));
        ret = prior_format == FormatExt();
    }
    return ret;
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
static bool CallOkQ(lib_curl::FCall &call) {
    return call.err == "" && call.resp.code >= 200 && call.resp.code < 300 && lib_x2s3::XmlValue(call.resp.body, "Code") == "";
}

// True when S3's error CODE says this upload can no longer be assembled.  Keyed
// on the code, which other failures do not share.
static bool UploadLostQ(bool ok, algo::strptr code) {
    return !ok && (code == "NoSuchUpload" || code == "InvalidPart");
}

// The part UPLOAD is filling: its last part, unless the object has none or
// that part is already sealed.
static x2s3::FPart &FillPart(x2s3::FUpload &upload) {
    x2s3::FPart *ret = zd_part_Last(upload);
    if (!ret || ret->sealed) {
        ret = &x2s3::part_Alloc();
        ret->partnum = zd_part_N(upload) + 1;
        ret->p_upload = &upload;
        ret->c_call = &lib_curl::call_Alloc();
        x2s3::part_XrefMaybe(*ret);
    }
    return *ret;
}

// The bytes PART holds.  They live in the request that will carry them, so a
// part is never copied to be sent.
static algo::cstring &PartBody(x2s3::FPart &part) {
    return part.c_call->req.body;
}

// UPLOAD's oldest part that is ready to go and has not landed, or NULL.  Landed
// is this process's own record of the answer, so a part whose bytes are released
// is never selected again.
static x2s3::FPart *UnsentPart(x2s3::FUpload &upload) {
    x2s3::FPart *ret = NULL;
    ind_beg(x2s3::upload_zd_part_curs, part, upload) if (!ret && part.sealed && !part.landed) {
        ret = &part;
    }ind_end;
    return ret;
}

// Release PART's request, and with it the bytes it carried.
static void DropPartBody(x2s3::FPart &part) {
    if (part.c_call) {
        lib_curl::call_Delete(*part.c_call);
        part.c_call = NULL;
    }
}

// Forget UPLOAD and everything it holds.  Its parts' bytes and its compressor
// are released here because amc does not delete them with the record.
static void DropUpload(x2s3::FUpload &upload) {
    ind_beg(x2s3::upload_zd_part_curs, part, upload) {
        DropPartBody(part);
    }ind_end;
    if (upload.c_call) {
        lib_curl::call_Delete(*upload.c_call);
        upload.c_call = NULL;
    }
    lib_gzip::GzipAbort(upload.gzip);
    x2s3::upload_Delete(upload);
}

// Stop filling UPLOAD: close the compressor out into the part it was writing
// and make that part sendable.  An empty last part is dropped.
static void SealUpload(x2s3::FUpload &upload) {
    upload.sealed = true;
    if (upload.gzip.zs) {
        x2s3::FPart &part = FillPart(upload);
        i64 before = ch_N(PartBody(part));
        lib_gzip::GzipEnd(upload.gzip, PartBody(part));
        upload.nbyte += ch_N(PartBody(part)) - before;
    }
    x2s3::FPart *part = zd_part_Last(upload);
    if (part && !part->sealed) {
        if (ch_N(PartBody(*part)) > 0) {
            part->sealed = true;
        } else {
            DropPartBody(*part);
            x2s3::part_Delete(*part);
        }
    }
}

// Back UPLOAD off after a failed request and say why.  An object is never
// given up on: an outage costs memory, and dropping it would cost the records.
static void UploadFail(x2s3::FUpload &upload, algo::strptr step, lib_curl::FCall &call) {
    upload.nattempt += 1;
    double delay = RetryDelay(upload.nattempt);
    upload.next_time = algo_lib::_db.clock + algo::ToSchedTime(delay);
    prerr("x2s3.s3_failed"
          <<Keyval("stream",upload.p_fetch->name)
          <<Keyval("step",step)
          <<Keyval("key",upload.key)
          <<Keyval("code",call.resp.code)
          <<Keyval("err",call.err)
          <<Keyval("body",call.resp.body)
          <<Keyval("nattempt",upload.nattempt)
          <<Keyval("retry_sec",delay)
          );
}

// True while UPLOAD has a request outstanding at S3.  Only that answer may
// decide what happens to the object next.
static bool UploadInflightQ(x2s3::FUpload &upload) {
    return upload.upstate == x2s3::UploadState(x2s3_UploadState_value_inflight);
}

// Put FETCH back at BEG_SEQ and let go of everything it has built, since all of
// it lies past that position and will be read again.  An object with a request
// outstanding is only unlinked, and its answer frees it.  This is the only step
// that moves a stream's position backwards, because moving it without letting go
// would append the re-read records to an object that already holds them.
static void FetchRewind(x2s3::FFetch &fetch, i64 beg_seq) {
    x2s3::FUpload *upload = zd_upload_RemoveFirst(fetch);
    while (upload) {
        if (UploadInflightQ(*upload)) {
            upload->abandon = true;
            x2s3::_db.trace.n_object_abandon++;
        } else {
            DropUpload(*upload);
        }
        upload = zd_upload_RemoveFirst(fetch);
    }
    fetch.expect_seq = beg_seq;
}

// Park FETCH in STATE until DELAY has passed.  Re-parking in the state it
// already holds is not a transition, so the deadline is moved in place.
static void FetchWait(x2s3::FFetch &fetch, x2s3::FetchState state, double delay) {
    fetch.next_time = algo_lib::_db.clock + algo::ToSchedTime(delay);
    if (fetch.state == state) {
        x2s3::bh_fetch_retry_Reheap(fetch);
    } else {
        x2s3::state_Set(fetch, state);
    }
}

// Ask the gateway for FETCH's records and say whether the ask went out.  It
// carries the stream's own request id, so it replaces that stream's delivery
// and states no right end: x2s3 follows.
// Where to start is read off the fetch, because a caller's copy of the position
// goes stale and asking from it would take the stream back without letting go of
// the objects built since.  Going back is FetchRewind's.
static bool SendFetch(x2s3::FFetch &fetch) {
    x2::FetchFlags flags;
    x2::acklevel_Set(flags, u8(x2s3::_db.cmdline.acklevel));
    x2::UGFetchMsg &msg_out = *x2s3::UGFetchMsg_FmtByteAry(x2s3::_db.msgbuf, fetch.fetch_request_id, fetch.stream_id, u64(fetch.expect_seq), u64(INT64_MAX), ams::ProcId(), flags);
    verblog("out "<<msg_out);
    bool ret = SendMsgbuf();
    if (ret) {
        x2s3::state_Set(fetch, x2s3::FetchState(x2s3_FetchState_value_inprogress));
    }
    return ret;
}

// Ask the gateway for FETCH's records, now that its open is acked and its read
// position is settled.  With no connection the stream parks until the reconnect
// asks again.
static void FetchIssue(x2s3::FFetch &fetch) {
    if (!SendFetch(fetch)) {
        FetchWait(fetch, x2s3::FetchState(x2s3_FetchState_value_backoff), RetryDelay(1));
    }
}

// The manifest answer, and with it the position FETCH resumes from: it says
// where the last run stopped, or that there was none.  Any other outcome leaves
// the position unknown, and a stream with an unknown position must not be read,
// because it would lay objects over what the archive holds.  A transient failure
// is retried a bounded number of times, after which the stream is skipped.
static void OnManifestRead(x2s3::FFetch &fetch, lib_curl::FCall &call) {
    bool ok = CallOkQ(call);
    u16 code = call.resp.code;
    tempstr err(call.err);
    bool absent = !ok && code == 404;
    bool retryable = !ok && !absent && (err != "" || code == 429 || code >= 500);
    bool spent = fetch.nattempt + 1 >= i64(x2s3::_db.cmdline.retry_max);
    bool format_ok = true;
    i64 next_seq = 0;
    i64 last_part_seq = 0;
    if (ok) {
        format_ok = ManifestParse(call.resp.body, next_seq, last_part_seq);
    }
    lib_curl::call_Delete(call);
    bool resolved = (ok || absent) && format_ok;
    bool retry = !resolved && retryable && !spent;
    if (resolved) {
        fetch.next_seq = next_seq;
        fetch.next_seq_known = true;
        fetch.last_part_seq = last_part_seq;
        // the manifest is the authority on where this stream resumes, so the
        // read position starts there and anything built past it is let go
        FetchRewind(fetch, next_seq);
        fetch.nattempt = 0;
        prlog("x2s3.stream_opened"
              <<Keyval("stream",fetch.name)
              <<Keyval("resume_seq",next_seq)
              <<Keyval("source","manifest")
              );
        // the archive reaches past the cluster's copy of the stream, and nothing
        // can put those records back
        if (next_seq > fetch.eof_seq) {
            x2s3::_db.trace.n_eof_rollback++;
            prerr("x2s3.eof_rollback"
                  <<Keyval("stream",fetch.name)
                  <<Keyval("exported_through",next_seq - 1)
                  <<Keyval("stream_eof",fetch.eof_seq)
                  <<Keyval("comment","the archive holds records the cluster no longer has; positions will be refilled with different records")
                  );
        }
        // asking needs the position and an open the gateway acked on this
        // connection; without the second the ask comes back refused
        if (fetch.open_acked) {
            FetchIssue(fetch);
        } else {
            FetchWait(fetch, x2s3::FetchState(x2s3_FetchState_value_opened), 30.0);
        }
    } else if (retry) {
        double delay = RetryDelay(fetch.nattempt);
        fetch.nattempt += 1;
        x2s3::_db.trace.n_manifest_retry++;
        prlog("x2s3.retry"
              <<Keyval("method","GET")
              <<Keyval("bucket",x2s3::_db.cmdline.bucket)
              <<Keyval("key",lib_x2s3::ManifestKey(fetch.name))
              <<Keyval("attempt",fetch.nattempt)
              <<Keyval("code",code)
              <<Keyval("err",err)
              <<Keyval("delay_msec",int(1000.0*delay))
              );
        FetchWait(fetch, x2s3::FetchState(x2s3_FetchState_value_backoff), delay);
    } else {
        if (!format_ok) {
            prerr("x2s3.format_mismatch"
                  <<Keyval("stream",fetch.name)
                  <<Keyval("comment","on-disk manifest format differs from -format; this stream will not be exported")
                  );
        } else {
            prerr("x2s3.manifest_unreachable"
                  <<Keyval("stream",fetch.name)
                  <<Keyval("code",code)
                  <<Keyval("err",err)
                  <<Keyval("comment","could not read this stream's S3 manifest after retries; this stream will not be exported")
                  );
        }
        FetchWait(fetch, x2s3::FetchState(x2s3_FetchState_value_skipped), 600.0);
    }
}

// Ask S3 for FETCH's manifest.  Returns at once; the stream waits for the answer
// and no other stream waits on it.
static void StartManifestRead(x2s3::FFetch &fetch) {
    lib_curl::FCall &call = lib_curl::call_Alloc();
    lib_x2s3::Setup(call.req, "GET", lib_x2s3::ManifestKey(fetch.name), "");
    lib_curl::done_Set2(call, fetch, OnManifestRead);
    x2s3::state_Set(fetch, x2s3::FetchState(x2s3_FetchState_value_manifest));
    lib_curl::CurlBegin(call);
}

// How long FETCH waits before re-reading itself.  The first re-read since the
// last landed object waits not at all, and each further one waits longer.
static double RecoveryDelay(x2s3::FFetch &fetch) {
    return fetch.nrecovery <= 1 ? 0.0 : RetryDelay(fetch.nrecovery - 1);
}


// The bytes UPLOAD is holding in memory: the body of each of its requests that
// still exists.
static i64 UploadHeldNbyte(x2s3::FUpload &upload) {
    i64 ret = upload.c_call ? ch_N(upload.c_call->req.body) : 0;
    ind_beg(x2s3::upload_zd_part_curs, part, upload) {
        if (part.c_call) {
            ret += ch_N(part.c_call->req.body);
        }
    }ind_end;
    return ret;
}

// The bytes every object is holding between them, the memory this process
// keeps.  It covers every live object, since one its stream has let go of still
// holds what it read.
static i64 TotalQueuedNbyte() {
    i64 ret = 0;
    ind_beg(x2s3::_db_zd_upload_all_curs, upload, x2s3::_db) {
        ret += UploadHeldNbyte(upload);
    }ind_end;
    return ret;
}

// Hold the intake once the objects waiting for S3 fill the memory budget, and
// release it well below that so one landing does not put it straight back over.
// Judged on the tick and wherever bytes are released, never per record, because
// the sum walks every object and part.  The budget is crossed by up to one tick of
// intake before the hold engages.
// The session is kept, because giving it up would turn this process's shortage of
// memory into work for the cluster.  An unread socket asks for nothing.
static void MemGate() {
    i64 quota = NbyteFromMb(x2s3::_db.cmdline.queue_mb_total);
    i64 queued = TotalQueuedNbyte();
    bool was_held = lib_x2cli::ReadHeldQ();
    bool hold = was_held;
    if (quota <= 0) {
        hold = false;
    } else if (queued >= quota) {
        hold = true;
    } else if (queued <= quota/2) {
        hold = false;
    }
    lib_x2cli::ReadPause(hold);
    if (hold != was_held) {
        prlog("x2s3.intake"
              <<Keyval("held",hold)
              <<Keyval("queued_bytes",queued)
              <<Keyval("queue_mb_total",x2s3::_db.cmdline.queue_mb_total)
              );
    }
}

// True once UPLOAD's outcome is settled: it takes no further request and is
// never classified again.
static bool UploadDoneQ(x2s3::FUpload &upload) {
    return upload.upstate >= x2s3::UploadState(x2s3_UploadState_value_land);
}

// True when UPLOAD is the oldest object its stream still holds.  Only the oldest
// talks to S3, so the stream's position moves only forward.
static bool UploadOldestQ(x2s3::FUpload &upload) {
    return fetch_zd_upload_InLlistQ(upload) && !fetch_zd_upload_Prev(upload);
}

// Restamp UPLOAD's state from its own facts.  This is the one place a
// classification is written, and the state decides whether the object is due.
static void UploadEval(x2s3::FUpload &upload) {
    if (!UploadInflightQ(upload) && !UploadDoneQ(upload)) {
        bool oldest = UploadOldestQ(upload);
        bool work = UnsentPart(upload) || upload.landed || upload.sealed;
        x2s3::UploadState state(x2s3_UploadState_value_idle);
        if (oldest && algo_lib::_db.clock < upload.next_time) {
            state = x2s3::UploadState(x2s3_UploadState_value_backoff);
        } else if (oldest && work) {
            state = x2s3::UploadState(x2s3_UploadState_value_ready);
        }
        x2s3::upstate_Set(upload, state);
    }
}

// UPLOAD's request has been answered, so it is no longer in flight and may be
// classified again.  An answer establishes leaving flight and nothing more.
static void UploadDone(x2s3::FUpload &upload) {
    x2s3::upstate_Set(upload, x2s3::UploadState(x2s3_UploadState_value_idle));
    UploadEval(upload);
}

// Let UPLOAD go and let the object behind it act, since that one becomes the
// oldest.  The successor is read first, because freeing UPLOAD unlinks it.
static void DropUploadGone(x2s3::FUpload &upload) {
    x2s3::FUpload *next = fetch_zd_upload_InLlistQ(upload) ? fetch_zd_upload_Next(upload) : NULL;
    DropUpload(upload);
    if (next) {
        UploadEval(*next);
    }
}

// Take FETCH back to the start of UPLOAD's chunk and have it read again.  UPLOAD
// is the oldest object its stream holds, so everything the stream has built lies
// at or past that point and goes with it.
static void RereadFetch(x2s3::FFetch &fetch, x2s3::FUpload &upload) {
    i64 start_seq = upload.start_seq;
    fetch.nrecovery += 1;
    x2s3::_db.trace.n_stream_recover++;
    prlog("x2s3.stream_recovery"
          <<Keyval("stream",fetch.name)
          <<Keyval("key",upload.key)
          <<Keyval("start_seq",start_seq)
          <<Keyval("nrecovery",fetch.nrecovery)
          <<Keyval("comment","this object cannot be assembled; reading its chunk again")
          );
    FetchRewind(fetch, start_seq);
    FetchWait(fetch, x2s3::FetchState(x2s3_FetchState_value_backoff), RecoveryDelay(fetch));
}

// Apply each finished object's outcome to its stream: advance past one that
// landed, free one nobody waits on, or read a lost one's chunk again.
void x2s3::zd_upload_done_Step() {
    x2s3::FUpload *upload = zd_upload_done_First();
    while (upload) {
        x2s3::FFetch &fetch = *upload->p_fetch;
        x2s3::UploadState upstate = upload->upstate;
        if (upstate == x2s3::UploadState(x2s3_UploadState_value_land)) {
            fetch.next_seq = upload->last_seq + 1;
            fetch.last_part_seq = upload->last_part_seq;
            // a landed object clears whatever the stream was re-reading against
            fetch.nrecovery = 0;
            _db.cut_dirty = true;
            DropUploadGone(*upload);
        } else if (upstate == x2s3::UploadState(x2s3_UploadState_value_drop)) {
            DropUploadGone(*upload);
        } else {
            RereadFetch(fetch, *upload);
        }
        upload = zd_upload_done_First();
    }
}

// The create-multipart answer: S3's id for the object being assembled.
static void OnInit(x2s3::FUpload &upload, lib_curl::FCall &call) {
    bool ok = CallOkQ(call);
    if (ok) {
        upload.upload_id = lib_x2s3::XmlValue(call.resp.body, "UploadId");
        upload.nattempt = 0;
        verblog("x2s3.object_init"
                <<Keyval("stream",upload.p_fetch->name)
                <<Keyval("key",upload.key)
                );
    } else {
        UploadFail(upload, "init", call);
    }
    lib_curl::call_Delete(call);
    upload.c_call = NULL;
    if (upload.abandon) {
        x2s3::upstate_Set(upload, x2s3::UploadState(x2s3_UploadState_value_drop));
    } else {
        UploadDone(upload);
    }
}

// What follows any S3 answer for UPLOAD, whatever request it answered: back off
// on a failure, give up on the object if nobody waits on it, declare it lost if
// S3 cannot assemble it, otherwise classify it again.  STEP names the request in
// the log.
static void UploadAnswered(x2s3::FUpload &upload, bool ok, algo::strptr code, algo::strptr step, lib_curl::FCall &call) {
    bool lost = UploadLostQ(ok, code);
    if (!ok && !lost) {
        UploadFail(upload, step, call);
    }
    if (upload.abandon) {
        x2s3::upstate_Set(upload, x2s3::UploadState(x2s3_UploadState_value_drop));
    } else if (lost) {
        prerr("x2s3.object_lost"
              <<Keyval("stream",upload.p_fetch->name)
              <<Keyval("key",upload.key)
              <<Keyval("step",step)
              <<Keyval("code",code)
              );
        x2s3::upstate_Set(upload, x2s3::UploadState(x2s3_UploadState_value_reread));
    } else {
        UploadDone(upload);
    }
}

// UPLOAD is now visible at its key, its parts assembled, and only the manifest
// still has to catch up with it.
static void UploadLanded(x2s3::FUpload &upload) {
    upload.landed = true;
    prlog("x2s3.upload"
          <<Keyval("stream",upload.p_fetch->name)
          <<Keyval("key",upload.key)
          <<Keyval("nrecord",upload.last_seq - upload.start_seq + 1)
          <<Keyval("nbyte",upload.nbyte)
          );
}

// The part answer: the etag that names this part in the completed object.  Its
// bytes are released here, being the largest thing this process holds.
static void OnPart(x2s3::FPart &part, lib_curl::FCall &call) {
    x2s3::FUpload &upload = *part.p_upload;
    bool ok = CallOkQ(call);
    tempstr code(lib_x2s3::XmlValue(call.resp.body, "Code"));
    if (ok) {
        part.etag = RespHeader(call.resp, "ETag");
        part.landed = true;
        upload.nattempt = 0;
        verblog("x2s3.part"
                <<Keyval("stream",upload.p_fetch->name)
                <<Keyval("key",upload.key)
                <<Keyval("partnum",part.partnum)
                );
    }
    // the answer does not free the object, so PART is still here to release
    UploadAnswered(upload, ok, code, "part", call);
    if (ok) {
        DropPartBody(part);
        MemGate();
    }
}

// The complete-multipart answer: the object is now visible at its key, and
// only the manifest still has to catch up with it.
static void OnComplete(x2s3::FUpload &upload, lib_curl::FCall &call) {
    bool ok = CallOkQ(call);
    tempstr code(lib_x2s3::XmlValue(call.resp.body, "Code"));
    bool lost = UploadLostQ(ok, code);
    if (ok) {
        UploadLanded(upload);
        upload.nattempt = 0;
    } else if (!lost) {
        UploadFail(upload, "complete", call);
    }
    lib_curl::call_Delete(call);
    upload.c_call = NULL;
    if (upload.abandon) {
        x2s3::upstate_Set(upload, x2s3::UploadState(x2s3_UploadState_value_drop));
    } else if (lost) {
        prerr("x2s3.object_lost"
              <<Keyval("stream",upload.p_fetch->name)
              <<Keyval("key",upload.key)
              <<Keyval("step","complete")
              <<Keyval("code",code)
              );
        x2s3::upstate_Set(upload, x2s3::UploadState(x2s3_UploadState_value_reread));
    } else {
        UploadDone(upload);
    }
}

// The manifest answer, and the end of the object.  The manifest is written only
// once the object is visible, so a crash before this leaves it at its prior
// value and a restart re-exports the same records to the same key.
static void OnManifest(x2s3::FUpload &upload, lib_curl::FCall &call) {
    bool ok = CallOkQ(call);
    // an abandoned object's stream is already going back to an older position,
    // so moving that position forward here would claim records it has not read
    bool abandon = upload.abandon;
    if (!ok && !abandon) {
        UploadFail(upload, "manifest", call);
    }
    lib_curl::call_Delete(call);
    upload.c_call = NULL;
    if (abandon) {
        x2s3::upstate_Set(upload, x2s3::UploadState(x2s3_UploadState_value_drop));
    } else if (ok) {
        x2s3::upstate_Set(upload, x2s3::UploadState(x2s3_UploadState_value_land));
    } else {
        UploadDone(upload);
    }
}

// Ask S3 for an upload id to assemble UPLOAD's object under.
static void StartInit(x2s3::FUpload &upload) {
    lib_curl::FCall &call = lib_curl::call_Alloc();
    upload.c_call = &call;
    lib_x2s3::Setup(call.req, "POST", upload.key, "?uploads");
    lib_curl::done_Set2(call, upload, OnInit);
    x2s3::upstate_Set(upload, x2s3::UploadState(x2s3_UploadState_value_inflight));
    lib_curl::CurlBegin(call);
}

// Send PART of UPLOAD.  Its request is the record it has been filling all
// along, so this only has to say where the bytes go.
static void StartPart(x2s3::FUpload &upload, x2s3::FPart &part) {
    lib_curl::FCall &call = *part.c_call;
    tempstr query;
    query << "?partNumber=" << part.partnum << "&uploadId=" << upload.upload_id;
    lib_x2s3::Setup(call.req, "PUT", upload.key, query);
    lib_curl::done_Set2(call, part, OnPart);
    x2s3::upstate_Set(upload, x2s3::UploadState(x2s3_UploadState_value_inflight));
    lib_curl::CurlBegin(call);
}

// Tell S3 to assemble UPLOAD's parts into the object.  The list is built from
// the part records, so a part that never landed is never left out silently.
static void StartComplete(x2s3::FUpload &upload) {
    lib_curl::FCall &call = lib_curl::call_Alloc();
    upload.c_call = &call;
    tempstr body;
    body << "<CompleteMultipartUpload>";
    ind_beg(x2s3::upload_zd_part_curs, part, upload) {
        body << "<Part><PartNumber>" << part.partnum << "</PartNumber><ETag>" << part.etag << "</ETag></Part>";
    }ind_end;
    body << "</CompleteMultipartUpload>";
    call.req.body = body;
    tempstr query;
    query << "?uploadId=" << upload.upload_id;
    lib_x2s3::Setup(call.req, "POST", upload.key, query);
    lib_curl::done_Set2(call, upload, OnComplete);
    x2s3::upstate_Set(upload, x2s3::UploadState(x2s3_UploadState_value_inflight));
    lib_curl::CurlBegin(call);
}

// Move the stream's resume position past UPLOAD's object.  The whole manifest
// is replaced, so the position is never seen half written.
static void StartManifest(x2s3::FUpload &upload) {
    lib_curl::FCall &call = lib_curl::call_Alloc();
    upload.c_call = &call;
    call.req.body = lib_x2s3::ManifestBody(upload.last_seq + 1, upload.last_seq, upload.last_part_seq, FormatExt());
    lib_x2s3::Setup(call.req, "PUT", lib_x2s3::ManifestKey(upload.p_fetch->name), "");
    lib_curl::done_Set2(call, upload, OnManifest);
    x2s3::upstate_Set(upload, x2s3::UploadState(x2s3_UploadState_value_inflight));
    lib_curl::CurlBegin(call);
}

// Give each object that may act its next request.  The request is read off the
// object, so a retry needs no state to resume from.  Every branch either sends
// something or gives up the object, so none comes back due twice in one pass.
void x2s3::zd_upload_ready_Step() {
    int todo = zd_upload_ready_N();
    while (todo-- > 0) {
        x2s3::FUpload &upload = *zd_upload_ready_First();
        x2s3::FPart *part = UnsentPart(upload);
        if (upload.sealed && zd_part_N(upload) == 0) {
            DropUploadGone(upload);
        } else if (upload.landed) {
            StartManifest(upload);
        } else if (part && upload.upload_id == "") {
            StartInit(upload);
        } else if (part) {
            StartPart(upload, *part);
        } else if (upload.sealed) {
            StartComplete(upload);
        }
    }
}

// A backed-off object's delay has passed, so let it be classified again.
void x2s3::bh_upload_retry_Step() {
    UploadEval(*bh_upload_retry_First());
}

// A waiting stream's deadline has passed, so it takes its next step, read off
// the stream.  Every branch must either end the wait or push the deadline
// forward, or the stream comes back due unchanged forever.
void x2s3::bh_fetch_retry_Step() {
    x2s3::FFetch &fetch = *bh_fetch_retry_First();
    x2s3::FetchState state = fetch.state;
    bool spent = fetch.nattempt + 1 >= i64(_db.cmdline.retry_max);
    if (state == x2s3::FetchState(x2s3_FetchState_value_opened) && spent) {
        // the stream may be gone; holding history for one that never answers
        // would cost every other stream, so it stops being held and keeps trying
        prerr("x2s3.open_unanswered"
              <<Keyval("stream",fetch.name)
              <<Keyval("nattempt",fetch.nattempt)
              <<Keyval("comment","the gateway answered no open for this stream; it is not exported and not held")
              );
        FetchWait(fetch, x2s3::FetchState(x2s3_FetchState_value_skipped), 600.0);
    } else if (state == x2s3::FetchState(x2s3_FetchState_value_opened)) {
        fetch.nattempt += 1;
        SendOpenStreamOne(fetch.name);
        FetchWait(fetch, x2s3::FetchState(x2s3_FetchState_value_opened), 30.0);
    } else if (state == x2s3::FetchState(x2s3_FetchState_value_skipped)) {
        fetch.nattempt = 0;
        StartManifestRead(fetch);
    } else if (!fetch.next_seq_known) {
        StartManifestRead(fetch);
    } else if (!fetch.open_acked) {
        // this session has not acked the stream's open yet, and asking without
        // it comes back refused; wait for the ack instead of spending a refusal
        FetchWait(fetch, x2s3::FetchState(x2s3_FetchState_value_opened), 30.0);
    } else {
        FetchIssue(fetch);
    }
}

// The object FETCH is filling, opening one at START_SEQ when the stream has
// none or its newest is already sealed.
static x2s3::FUpload &FillUpload(x2s3::FFetch &fetch, i64 start_seq) {
    x2s3::FUpload *ret = zd_upload_Last(fetch);
    if (!ret || ret->sealed) {
        ret = &x2s3::upload_Alloc();
        ret->p_fetch = &fetch;
        ret->start_seq = start_seq;
        ret->last_seq = start_seq;
        ret->key = lib_x2s3::BatchKey(fetch.name, start_seq, BatchKeyExt());
        ret->first_append = algo::CurrUnTime();
        if (x2s3::_db.cmdline.compress) {
            lib_gzip::GzipBegin(ret->gzip, x2s3::_db.cmdline.compress_level);
        }
        x2s3::upload_XrefMaybe(*ret);
        verblog("x2s3.object_open"
                <<Keyval("stream",fetch.name)
                <<Keyval("key",ret->key)
                );
    }
    return *ret;
}

// Append MSG to OUT as one jsonl line: SEQ, the record's two timestamps, the
// message type, and PAYLOAD base64-encoded with its framing intact, so a
// consumer that knows the client protocol reads the client type out of it.
static void FmtJsonl(x2::Txnmsg &msg, ams::MsgHeader &payload, i64 seq, algo::cstring &out) {
    algo::cstring type_str;
    type_Print(x2::Castbase(msg), type_str);
    algo::strptr body((char*)&payload, payload.length);
    out << "{\"schema_version\":1,\"seq\":" << seq
        << ",\"event_time\":" << msg.event_time.value
        << ",\"seq_time\":" << msg.seq_time.value
        << ",\"type\":";
    lib_json::JsonSerializeString(type_str, out);
    out << ",\"value\":\"";
    algo::strptr_PrintBase64(body, out);
    out << "\"}\n";
}

// Add MSG to UPLOAD in the configured -format, sealing the filling part once it
// is big enough to send.  SEQ is the record's position on the axis the caller's
// fetch names.  txnmsg needs no framing, because a record's length spans the whole
// record.  The switch has no default, so a format added to the schema fails to
// compile here until it says what a record becomes.
// The object's size is measured as stored, compressed if -compress is on, because
// that is what -batch_mb bounds.  A part is sealed only once no earlier part waits
// to go up, so a slow bucket grows the part being filled and does not multiply
// parts.
static void WriteRecord(x2s3::FUpload &upload, x2::Txnmsg &msg, i64 seq) {
    tempstr buf;
    algo::strptr record;
    i64 span = i64(lib_x2prot::TxnmsgSpan(msg));
    switch (command::format_GetEnum(x2s3::_db.cmdline)) {
    case command_x2s3_format_jsonl: {
        // one line per message the record carries, each at its own position
        i64 idx = 0;
        ind_beg(x2::Txnmsg_payload_curs, payload, msg) {
            FmtJsonl(msg, payload, seq + idx, buf);
            idx++;
        }ind_end;
        record = buf;
        break;
    }
    case command_x2s3_format_txnmsg:
        record = algo::strptr((char*)&msg, msg.length);
        break;
    }
    x2s3::FPart &part = FillPart(upload);
    i64 before = ch_N(PartBody(part));
    if (x2s3::_db.cmdline.compress) {
        lib_gzip::GzipWrite(upload.gzip, record, PartBody(part));
    } else {
        PartBody(part) << record;
    }
    upload.nbyte += ch_N(PartBody(part)) - before;
    upload.last_seq = seq + span - 1;
    upload.last_part_seq = i64(msg.part_seq.value) + span - 1;
    upload.last_append = algo::CurrUnTime();
    if (ch_N(PartBody(part)) >= NbyteFromMb(x2s3::_db.cmdline.part_mb) && !UnsentPart(upload)) {
        part.sealed = true;
    }
}

// True once UPLOAD has crossed the record-count or byte-size trigger; the two
// time triggers are BatchStaleQ's.
static bool BatchFullQ(x2s3::FUpload &upload) {
    i64 nrecord = upload.last_seq - upload.start_seq + 1;
    return nrecord >= x2s3::_db.cmdline.batch_n || upload.nbyte >= NbyteFromMb(x2s3::_db.cmdline.batch_mb);
}

// True once UPLOAD has aged past -batch_sec since its first record, or sat
// untouched for -idle_sec since its last.  -idle_sec:0 leaves that clock off.
static bool BatchStaleQ(x2s3::FUpload &upload, algo::UnTime now) {
    bool aged = algo::ToSecs(now - upload.first_append) >= x2s3::_db.cmdline.batch_sec;
    bool idle = x2s3::_db.cmdline.idle_sec > 0 && algo::ToSecs(now - upload.last_append) >= x2s3::_db.cmdline.idle_sec;
    return aged || idle;
}

// Seal every object that has gone stale.
static void RotateTimerStep() {
    algo::UnTime now = algo::CurrUnTime();
    ind_beg(x2s3::_db_zd_fetch_curs, fetch, x2s3::_db) {
        x2s3::FUpload *upload = zd_upload_Last(fetch);
        if (upload && !upload->sealed && BatchStaleQ(*upload, now)) {
            SealUpload(*upload);
            UploadEval(*upload);
        }
    }ind_end;
}

// Publish one cut over every stream this process holds.  The set is always full,
// because leaving a stream out frees the history it has not exported.  A skipped
// stream is deliberately not held; an unsettled one has no position to name, so
// nothing is published until it settles.
static bool SealCut() {
    bool ret = false;
    bool full = true;
    algo::ByteAry comp;
    ind_beg(x2s3::_db_zd_fetch_curs, fetch, x2s3::_db) {
        bool skipped = fetch.state == x2s3::FetchState(x2s3_FetchState_value_skipped);
        bool held = fetch.next_seq_known && !skipped;
        if (held) {
            x2::Cutcomp row(fetch.stream_id, algo::SeqType(fetch.next_seq), algo::SeqType(fetch.last_part_seq));
            ary_Addary(comp, algo::BytesOf(row));
        } else if (!skipped) {
            full = false;
        }
    }ind_end;
    algo::aryptr<x2::Cutcomp> rows((x2::Cutcomp*)comp.ary_elems, i32(comp.ary_n / sizeof(x2::Cutcomp)));
    if (full && rows.n_elems > 0) {
        x2s3::UGCutMsg_FmtByteAry(x2s3::_db.msgbuf, x2s3::NextRequestId(), x2s3::_db.cmdline.cut, strptr(), rows);
        ret = SendMsgbuf();
    }
    return ret;
}

// Recurring seal, at most once every -seal_sec, so /sys/cmd does not get one
// publish per confirmed object.
static void SealTimerStep() {
    if (x2s3::_db.cut_dirty && SealCut()) {
        x2s3::_db.cut_dirty = false;
    }
}

// Re-open the stream this error names.  A refused fetch is most often the
// gateway's own doing, so the stream needs its open acked again; its read
// position, hold and filling object stand.  A refusal that keeps coming escalates
// on its own, which is where giving up the hold becomes warranted.  An error
// naming no fetch belongs to an open or a cut, and both retry on their own.
void x2s3::In_GUErrorMsg(x2::GUErrorMsg &msg) {
    ind_beg(x2s3::_db_zd_fetch_curs, fetch, x2s3::_db) {
        if (fetch.fetch_request_id == msg.request_id) {
            fetch.nattempt += 1;
            _db.trace.n_stream_refused++;
            prerr("x2s3.stream_refused"
                  <<Keyval("stream",fetch.name)
                  <<Keyval("reason",msg.reason)
                  <<Keyval("nattempt",fetch.nattempt)
                  <<Keyval("comment","the gateway refused this stream's fetch; re-opening")
                  );
            FetchWait(fetch, x2s3::FetchState(x2s3_FetchState_value_opened), RetryDelay(fetch.nattempt));
        }
    }ind_end;
}

// Open the configured streams once the connection is authenticated, so that each
// resumes from the position it has read to.
static void AuthOkCb() {
    ind_beg(x2s3::_db_zd_fetch_curs, fetch, x2s3::_db) {
        fetch.open_acked = false;
        fetch.nattempt = 0;
        // a manifest read is with S3, not the gateway, and outlives the session
        if (fetch.state != x2s3::FetchState(x2s3_FetchState_value_manifest)) {
            FetchWait(fetch, x2s3::FetchState(x2s3_FetchState_value_opened), 30.0);
        }
    }ind_end;
    SendOpenStream();
}

// Resolve one matched stream's fetch window and get it reading: from its
// manifest the first time this process sees the stream, from the position it has
// read to afterwards.  A second answer for a stream already reading is ignored,
// so overlapping patterns never double-fetch.
void x2s3::In_GUOpenStreamResponseMsg(x2::GUOpenStreamResponseMsg &msg) {
    x2s3::FFetch &fetch = ind_fetch_GetOrCreate(msg.stream_id);
    bool reading = fetch.state == x2s3::FetchState(x2s3_FetchState_value_manifest);
    if (fetch.state == x2s3::FetchState(x2s3_FetchState_value_opened) || reading) {
        bool fresh = ch_N(fetch.name) == 0;
        fetch.name = name_Getary(msg);
        if (fresh) {
            fetch.fetch_request_id = x2s3::NextRequestId();
        }
        fetch.eof_seq = i64(msg.end_seq);
        fetch.open_acked = true;
        // a read already out settles this stream; a second would leak its call
        if (!reading) {
            if (fetch.next_seq_known) {
                FetchIssue(fetch);
            } else {
                StartManifestRead(fetch);
            }
        }
    }
}

// Take one record delivered by the gateway into its stream's current object,
// opening an object if the stream has none and sealing it once it crosses a
// batch trigger.  The record is used only when its stream is being read and its
// position is the one that stream expects next; any other record is counted and
// dropped.  One with no payload occupies its position without being written.
void x2s3::In_Txnmsg(x2::Txnmsg &msg) {
    // A stream id packs the stream, the partition that sequences it and the lane, so the
    // fetch we opened names one of them.
    x2s3::FFetch *fetch = ind_fetch_Find(x2::StreamOf(msg.stream_id));
    if (!fetch) {
        fetch = ind_fetch_Find(x2::PartOf(msg.stream_id));
    }
    if (!fetch) {
        fetch = ind_fetch_Find(x2::LaneOf(msg.stream_id));
    }
    if (fetch && fetch->state == x2s3::FetchState(x2s3_FetchState_value_inprogress)) {
        i64 seq = i64(lib_x2prot::StreamSeq(msg, fetch->stream_id).value);
        bool stale = seq < fetch->expect_seq;
        bool gap = seq > fetch->expect_seq;
        if (stale) {
            _db.trace.n_record_stale++;
        } else if (gap) {
            _db.trace.n_record_gap++;
        } else {
            i64 span = i64(lib_x2prot::TxnmsgSpan(msg));
            fetch->expect_seq = seq + span;
            if (x2::payload_N(msg) > 0) {
                verblog("x2s3.msg"
                        <<Keyval("stream",fetch->name)
                        <<Keyval("seq",seq)
                        <<Keyval("length",msg.length)
                        );
                // An object holds at most -batch_n positions, and a multi-message record can cross that
                // bound, so cut it there: the next object opens at the first message left over.
                i64 idx = 0;
                algo::ByteAry buf;
                while (idx < span) {
                    x2s3::FUpload &upload = FillUpload(*fetch, seq + idx);
                    i64 held = upload.nbyte > 0 ? upload.last_seq - upload.start_seq + 1 : 0;
                    i64 take = i64_Min(span - idx, i64_Max(x2s3::_db.cmdline.batch_n - held, 1));
                    x2::Txnmsg *part = take == span ? &msg : lib_x2prot::TxnmsgSlice(msg, u32(idx), u32(idx + take), buf);
                    WriteRecord(upload, *part, seq + idx);
                    if (BatchFullQ(upload)) {
                        SealUpload(upload);
                    }
                    UploadEval(upload);
                    idx += take;
                }
            }
        }
    }
}

// Handle SIGUSR1: exit MainLoop immediately; the manifest only advances past a
// confirmed upload, so nothing unconfirmed is lost.  SIGTERM and SIGINT are the
// platform's stop request and lib_x2 answers them for every process.
void x2s3::Sig(int signum) {
    prlog("x2s3.shutdown"
          <<Keyval("signal",signum)
          );
    algo_lib::ReqExitMainLoop();
}

void x2s3::Main() {
    S3Config();
    prlog("x2s3.s3_config"
          <<Keyval("host",lib_x2s3::Host())
          <<Keyval("bucket",_db.cmdline.bucket)
          <<Keyval("prefix",_db.cmdline.s3_prefix)
          <<Keyval("tls",_db.cmdline.s3_tls)
          <<Keyval("part_mb",_db.cmdline.part_mb)
          <<Keyval("compress",_db.cmdline.compress ? _db.cmdline.compress_level : 0)
          );
    vrfy(_db.cmdline.retry_cap_sec > 0.0, tempstr()<<"x2s3.retry_cap_too_small"
         <<Keyval("retry_cap_sec",_db.cmdline.retry_cap_sec)
         <<Keyval("comment","every delay is a fraction of this cap, so zero makes a retry spin instead of wait")
         );
    // S3 says a part is too small only at the end, once every part has gone up,
    // so the size is refused here instead -- before the first record.
    i64 min_part_nbyte = 5*1024*1024;
    vrfy(NbyteFromMb(_db.cmdline.part_mb) >= min_part_nbyte, tempstr()<<"x2s3.part_too_small"
         <<Keyval("part_mb",_db.cmdline.part_mb)
         <<Keyval("min_part_nbyte",min_part_nbyte)
         <<Keyval("comment","S3 refuses a non-final part under 5 MiB; use -part_mb:6 or more")
         );
    lib_x2cli::Init();
    bool shm = ch_N(_db.cmdline.proc) > 0;
    if (!shm) {
        lib_x2cli::_db.cmdline.tlsconf_name = _db.cmdline.tlsconf;
        lib_x2cli::InstallGwList(_db.cmdline.gw, lib_x2cli::TlsQ(_db.cmdline.tlsconf), "0-0", "ext");
    }
    lib_x2cli::SetCred(_db.cmdline.user, _db.cmdline.r, _db.cmdline.token);
    lib_x2cli::_db.cmdline.procname = "x2s3";
    lib_x2cli::_db.cmdline.interactive = true;
    lib_x2cli::_db.cmdline.conn_backoff = 5.0;
    lib_x2cli::_db.cmdline.error_policy = lib_x2cli::ErrorPolicy(lib_x2cli_ErrorPolicy_value_report);
    static int h_msg_ctx;
    lib_x2cli::h_msg_Set2(h_msg_ctx, MsgCb);
    lib_x2cli::h_auth_ok_Set0(AuthOkCb);
    lib_x2cli::BeginConnect(_db.cmdline.proc);
    hook_Set0(_db.th_rotate, RotateTimerStep);
    ThScheduleRecur(_db.th_rotate, algo::ToSchedTime(1.0));
    // Picks up streams created since the last ask that a -stream regex matches.
    hook_Set0(_db.th_open, SendOpenStream);
    ThScheduleRecur(_db.th_open, algo::ToSchedTime(600.0));
    // Backstop for the budget, which is otherwise judged wherever it changes.
    hook_Set0(_db.th_mem, MemGate);
    ThScheduleRecur(_db.th_mem, algo::ToSchedTime(1.0));
    // Empty -cut means this process holds no cut/hold reference at all.
    if (ch_N(_db.cmdline.cut) > 0) {
        vrfy(_db.cmdline.seal_sec > 0.0, tempstr()<<"x2s3.seal_sec_too_small"
             <<Keyval("seal_sec",_db.cmdline.seal_sec)
             <<Keyval("comment","a recurring hook with no delay never lets the process sleep")
             );
        hook_Set0(_db.th_seal, SealTimerStep);
        ThScheduleRecur(_db.th_seal, algo::ToSchedTime(_db.cmdline.seal_sec));
    }
    signal(SIGUSR1,Sig);
    x2s3::MainLoop();
}
