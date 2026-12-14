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
// picks what a record becomes: a line of jsonl, the x2.Txnmsg itself, which
// makes an object replayable, or a row of a Parquet file.  A Parquet object holds
// the Avro bodies of one payload schema (x2.AvroMsg), so a record naming another
// schema closes the object, and the schema loader of lib_x2cli parks a record until
// its schema has arrived.  The gateway connection lives in lib_x2cli, the
// archive's layout and requests in lib_x2s3.
// A batch (FBatch) is the run of a stream's records one object holds; its object
// is an upload of lib_x2s3, with nothing on disk behind it, so a slow bucket
// costs memory.  On reaching its budget x2s3 stops reading its gateway
// connection until the objects it holds have landed.  Only the oldest batch of a
// stream talks to S3, and the manifest moves past it once its object has landed.

#include "include/algo.h"
#include "include/lib_gzip.h"
#include "include/lib_avro.h"
#include "include/lib_json.h"
#include "include/lib_parquet.h"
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

// Return whether -format makes each object a Parquet file.
static bool ParquetQ() {
    return command::format_GetEnum(x2s3::_db.cmdline) == command_x2s3_format_parquet;
}

// S3 key extension for an object: the schema extension, plus ".gz" when
// -compress is on.  The manifest's format names the record schema alone, so
// toggling -compress never trips a format-mismatch skip.  A Parquet file
// compresses its pages inside, so its name says parquet alone.
static tempstr BatchKeyExt() {
    tempstr ret(FormatExt());
    if (x2s3::_db.cmdline.compress && !ParquetQ()) {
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
    lib_x2s3::_db.s3_connect = x2s3::_db.cmdline.s3_connect;
    lib_x2s3::_db.credfile = x2s3::_db.cmdline.credfile;
    lib_x2s3::_db.retry_max = x2s3::_db.cmdline.retry_max;
    lib_x2s3::_db.retry_cap_sec = x2s3::_db.cmdline.retry_cap_sec;
    lib_x2s3::_db.part_nbyte = NbyteFromMb(x2s3::_db.cmdline.part_mb);
    lib_x2s3::_db.group_nbyte = NbyteFromMb(x2s3::_db.cmdline.group_mb);
    vrfy(lib_x2s3::Init(), tempstr() << "x2s3.credfile" << Keyval("credfile", x2s3::_db.cmdline.credfile)
         << Keyval("comment", "name a file under the home directory that sets AWS_ACCESS_KEY_ID and AWS_SECRET_ACCESS_KEY"));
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

// Let go of BATCH and of its uploads.  An upload with a request outstanding is
// freed by its answer, which then goes nowhere (lib_x2s3::UploadAbort).
static void DropBatch(x2s3::FBatch &batch) {
    bool inflight = (batch.c_upload && lib_x2s3::UploadInflightQ(*batch.c_upload))
        || (batch.c_manifest && lib_x2s3::UploadInflightQ(*batch.c_manifest));
    if (inflight) {
        x2s3::_db.trace.n_object_abandon++;
    }
    if (batch.c_upload) {
        lib_x2s3::UploadAbort(*batch.c_upload);
        batch.c_upload = NULL;
    }
    if (batch.c_manifest) {
        lib_x2s3::UploadAbort(*batch.c_manifest);
        batch.c_manifest = NULL;
    }
    x2s3::batch_Delete(batch);
}

// Put FETCH back at BEG_SEQ and let go of every batch it has built, since all of
// it lies past that position and will be read again.  This is the only step
// that moves a stream's position backwards, because moving it without letting go
// would append the re-read records to an object that already holds them.
static void FetchRewind(x2s3::FFetch &fetch, i64 beg_seq) {
    x2s3::FBatch *batch = zd_batch_RemoveFirst(fetch);
    while (batch) {
        DropBatch(*batch);
        batch = zd_batch_RemoveFirst(fetch);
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
        FetchWait(fetch, x2s3::FetchState(x2s3_FetchState_value_backoff), lib_x2s3::RetryDelay(1));
    }
}

// Get FETCH reading once its position is settled and its sweep is over.  Asking
// needs an open the gateway acked on this connection; without one the ask comes
// back refused, so the stream waits for the open.
static void FetchResume(x2s3::FFetch &fetch) {
    if (fetch.open_acked) {
        FetchIssue(fetch);
    } else {
        FetchWait(fetch, x2s3::FetchState(x2s3_FetchState_value_opened), 30.0);
    }
}

// Hand the uploads of the start listing that are FETCH's own keys (KeyInQ) to
// lib_x2s3, which aborts each with its own retries, then get FETCH reading.  This
// process began no upload of the stream before the listing ended, so each one listed
// has no owner.  A stream takes its uploads once per process.
static void SweepTake(x2s3::FFetch &fetch) {
    tempstr prefix(lib_x2s3::StreamKeyPrefix(fetch.name));
    ind_beg(lib_x2s3::_db_pending_curs, pending, lib_x2s3::_db) if (!fetch.swept && lib_x2s3::KeyInQ(prefix, pending.key, true)) {
        x2s3::_db.trace.n_sweep_abort++;
        prlog("x2s3.sweep_abort"
              <<Keyval("stream",fetch.name)
              <<Keyval("key",pending.key)
              <<Keyval("initiated",pending.initiated));
        lib_x2s3::UploadForget(pending.key, pending.upload_id);
    }ind_end;
    fetch.swept = true;
    FetchResume(fetch);
}

// One page of the listing of the bucket's unfinished uploads under -s3_prefix, onto
// lib_x2s3's pending list; the next page follows.  After the last, or after a failed
// page, each stream waiting in state sweep takes its own (SweepTake).  A failed listing
// leaves the uploads it did not read for the next start or for x2s3read -abort.
static void OnSweepList(x2s3::FDb &db, lib_curl::FCall &call) {
    bool ok = lib_x2s3::CallOkQ(call);
    tempstr key_marker(db.sweep_key_marker);
    tempstr id_marker(db.sweep_id_marker);
    if (ok) {
        ok = lib_x2s3::ReadUploadPage(call.resp.body, lib_x2s3::_db.s3_prefix, false, key_marker, id_marker);
    } else {
        key_marker = "";
        prerr("x2s3.sweep_failed"
              <<Keyval("code",call.resp.code)
              <<Keyval("err",call.err)
              <<Keyval("comment","the uploads a past run left stay at S3; x2s3read -abort removes them"));
    }
    lib_curl::call_Delete(call);
    db.sweep_key_marker = key_marker;
    db.sweep_id_marker = id_marker;
    db.sweep_done = key_marker == "";
    if (!db.sweep_done) {
        x2s3::SweepPage();
    } else {
        ind_beg(x2s3::_db_zd_fetch_curs, fetch, x2s3::_db) if (fetch.state == x2s3::FetchState(x2s3_FetchState_value_sweep)) {
            SweepTake(fetch);
        }ind_end;
    }
}

// Ask S3 for the next page of the bucket's unfinished multipart uploads.  The query
// names no prefix (lib_x2s3::UploadListQuery), and one listing per process serves every
// stream, so a start costs the bucket's upload pages once.
void x2s3::SweepPage() {
    lib_curl::FCall &call = lib_curl::call_Alloc();
    lib_x2s3::Setup(call.req, "GET", "", lib_x2s3::UploadListQuery(x2s3::_db.sweep_key_marker, x2s3::_db.sweep_id_marker));
    lib_curl::done_Set2(call, x2s3::_db, OnSweepList);
    x2s3::_db.sweep_started = true;
    lib_curl::CurlBegin(call);
}

// Abort the uploads a past run left of FETCH, whose position is settled, before it
// reads: take them off the start listing once it has ended, else wait for it in state
// sweep, starting it when no stream has.  A directory archive holds no upload.
static void SweepJoin(x2s3::FFetch &fetch) {
    if (fetch.swept || ch_N(lib_x2s3::_db.dir) > 0) {
        FetchResume(fetch);
    } else if (x2s3::_db.sweep_done) {
        SweepTake(fetch);
    } else {
        x2s3::state_Set(fetch, x2s3::FetchState(x2s3_FetchState_value_sweep));
        if (!x2s3::_db.sweep_started) {
            x2s3::SweepPage();
        }
    }
}

// The manifest answer, and with it the position FETCH resumes from: it says
// where the last run stopped, or that there was none.  Any other outcome leaves
// the position unknown, and a stream with an unknown position must not be read,
// because it would lay objects over what the archive holds.  A transient failure
// is retried a bounded number of times, after which the stream is skipped.
static void OnManifestRead(x2s3::FFetch &fetch, lib_curl::FCall &call) {
    bool ok = lib_x2s3::CallOkQ(call);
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
        SweepJoin(fetch);
    } else if (retry) {
        double delay = lib_x2s3::RetryDelay(fetch.nattempt);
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

// True when every key FETCH exports under fits S3's 1024-byte key limit.  The
// manifest key and the batch key are the longest keys of a stream.
static bool KeysFitQ(x2s3::FFetch &fetch) {
    i32 nbyte = i32_Max(ch_N(lib_x2s3::ManifestKey(fetch.name)), ch_N(lib_x2s3::BatchKey(fetch.name, 0, BatchKeyExt())));
    return nbyte <= 1024;
}

// Ask S3 for FETCH's manifest.  Returns at once; the stream waits for the answer
// and no other stream waits on it.  A stream whose keys exceed S3's limit is
// skipped before any request, since S3 refuses each of its objects.
static void StartManifestRead(x2s3::FFetch &fetch) {
    if (!KeysFitQ(fetch)) {
        prerr("x2s3.key_too_long"
              <<Keyval("stream",fetch.name)
              <<Keyval("comment","this stream's S3 keys exceed 1024 bytes; this stream will not be exported")
              );
        FetchWait(fetch, x2s3::FetchState(x2s3_FetchState_value_skipped), 600.0);
    } else {
        lib_curl::FCall &call = lib_curl::call_Alloc();
        lib_x2s3::Setup(call.req, "GET", lib_x2s3::ManifestKey(fetch.name), "");
        lib_curl::done_Set2(call, fetch, OnManifestRead);
        x2s3::state_Set(fetch, x2s3::FetchState(x2s3_FetchState_value_manifest));
        lib_curl::CurlBegin(call);
    }
}

// How long FETCH waits before re-reading itself.  The first re-read since the
// last landed object waits not at all, and each further one waits longer.
static double RecoveryDelay(x2s3::FFetch &fetch) {
    return fetch.nrecovery <= 1 ? 0.0 : lib_x2s3::RetryDelay(fetch.nrecovery - 1);
}

// Hold the intake once the uploads waiting for S3 fill the memory budget, and
// release it well below that so one landing does not put it straight back over.
// Judged on the tick and whenever a landed part frees its bytes
// (lib_x2s3.FDb.h_release), never per record, because the sum walks every upload
// and part.  The budget is crossed by up to one tick of intake before the hold
// engages.
// The session is kept, because giving it up would turn this process's shortage of
// memory into work for the cluster.  An unread socket asks for nothing.
static void MemGate() {
    i64 quota = NbyteFromMb(x2s3::_db.cmdline.queue_mb_total);
    i64 queued = lib_x2s3::HeldNbyte();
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

// True when BATCH is the oldest batch its stream still holds.  Only the oldest
// talks to S3, so the stream's position moves only forward.
static bool BatchOldestQ(x2s3::FBatch &batch) {
    return fetch_zd_batch_InLlistQ(batch) && !fetch_zd_batch_Prev(batch);
}

// Take FETCH back to the start of BATCH's chunk and have it read again, after a
// delay that grows with each recovery in a row.  BATCH is the oldest its stream
// holds, so everything the stream has built lies at or past that point and goes
// with it.  UPLOAD, an upload of BATCH that settled other than landed, says why:
// lost, or refused by S3, which x2s3 counts and retries, since a fixed bucket
// policy or a created bucket ends the refusal with no restart.
static void RereadFetch(x2s3::FFetch &fetch, x2s3::FBatch &batch, lib_x2s3::FUpload &upload) {
    i64 start_seq = batch.start_seq;
    bool refused = upload.upstate == lib_x2s3::UploadState(lib_x2s3_UploadState_value_refused);
    fetch.nrecovery += 1;
    x2s3::_db.trace.n_stream_recover++;
    x2s3::_db.trace.n_upload_refused += refused;
    prlog("x2s3.stream_recovery"
          <<Keyval("stream",fetch.name)
          <<Keyval("key",upload.key)
          <<Keyval("start_seq",start_seq)
          <<Keyval("nrecovery",fetch.nrecovery)
          <<Keyval("comment",refused
                   ? "S3 refused this object (lib_x2s3.upload_refused says why); reading its chunk again"
                   : "this object cannot be assembled; reading its chunk again")
          );
    FetchRewind(fetch, start_seq);
    FetchWait(fetch, x2s3::FetchState(x2s3_FetchState_value_backoff), RecoveryDelay(fetch));
}

// The manifest PUT past BATCH has settled.  A landed manifest moves its stream
// past BATCH and lets BATCH go, so the batch after it becomes the oldest and
// acts.  The manifest is one small PUT, which S3 never loses; a refused one has
// BATCH's chunk read again (RereadFetch), and the object goes up again to the
// same key.
static void OnManifestDone(x2s3::FBatch &batch, lib_x2s3::FUpload &manifest) {
    x2s3::FFetch &fetch = *batch.p_fetch;
    batch.c_manifest = NULL;
    if (manifest.landed) {
        fetch.next_seq = batch.last_seq + 1;
        fetch.last_part_seq = batch.last_part_seq;
        // a landed object clears whatever the stream was re-reading against
        fetch.nrecovery = 0;
        x2s3::_db.cut_dirty = true;
        x2s3::FBatch *next = fetch_zd_batch_Next(batch);
        DropBatch(batch);
        if (next) {
            x2s3::BatchEval(*next);
        }
    } else {
        RereadFetch(fetch, batch, manifest);
    }
}

// Move the stream's resume position past BATCH with one PUT of the whole
// manifest, so the position is never seen half written.  It goes only once
// BATCH's object is at its key, so a crash before leaves the manifest at its
// prior value and a restart re-exports the same records to the same key.
static void StartManifest(x2s3::FBatch &batch) {
    lib_x2s3::FUpload &manifest = lib_x2s3::UploadOpen(lib_x2s3::ManifestKey(batch.p_fetch->name));
    lib_x2s3::done_Set2(manifest, batch, OnManifestDone);
    lib_x2s3::UploadWrite(manifest, lib_x2s3::ManifestBody(batch.last_seq + 1, batch.last_seq, batch.last_part_seq, FormatExt()));
    batch.c_manifest = &manifest;
    lib_x2s3::UploadClose(manifest);
}

// Let BATCH's object go to S3 once BATCH is the oldest of its stream, and start
// the manifest PUT past BATCH once its object is at its key, or BATCH sealed
// with none.  A batch whose upload is held goes on taking records.
void x2s3::BatchEval(x2s3::FBatch &batch) {
    bool oldest = BatchOldestQ(batch);
    if (batch.c_upload) {
        lib_x2s3::UploadHold(*batch.c_upload, !oldest);
    } else if (oldest && batch.sealed && !batch.c_manifest) {
        StartManifest(batch);
    }
}

// The upload of BATCH's object has settled.  A landed object lets the manifest
// catch up with it; a lost or refused one has its chunk read again.
static void OnObjectDone(x2s3::FBatch &batch, lib_x2s3::FUpload &upload) {
    batch.c_upload = NULL;
    if (upload.landed) {
        prlog("x2s3.upload"
              <<Keyval("stream",batch.p_fetch->name)
              <<Keyval("key",upload.key)
              <<Keyval("nrecord",batch.last_seq - batch.start_seq + 1)
              <<Keyval("nbyte",upload.nbyte)
              );
        x2s3::BatchEval(batch);
    } else {
        RereadFetch(*batch.p_fetch, batch, upload);
    }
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

// The batch FETCH is filling, opening one at START_SEQ when the stream has none
// or its newest is already sealed.  A new batch's object goes to S3 only once the
// batch is the oldest of its stream (BatchEval).
static x2s3::FBatch &FillBatch(x2s3::FFetch &fetch, i64 start_seq) {
    x2s3::FBatch *ret = zd_batch_Last(fetch);
    if (!ret || ret->sealed) {
        ret = &x2s3::batch_Alloc();
        ret->p_fetch = &fetch;
        ret->start_seq = start_seq;
        ret->last_seq = start_seq;
        ret->first_append = algo::CurrUnTime();
        ret->c_upload = &lib_x2s3::UploadOpen(lib_x2s3::BatchKey(fetch.name, start_seq, BatchKeyExt()));
        lib_x2s3::done_Set2(*ret->c_upload, *ret, OnObjectDone);
        if (x2s3::_db.cmdline.compress && !ParquetQ()) {
            lib_x2s3::UploadGzip(*ret->c_upload, x2s3::_db.cmdline.compress_level);
        }
        x2s3::batch_XrefMaybe(*ret);
        x2s3::BatchEval(*ret);
        verblog("x2s3.object_open"
                <<Keyval("stream",fetch.name)
                <<Keyval("key",ret->c_upload->key)
                );
    }
    return *ret;
}

// Stop filling BATCH and close its upload.  A Parquet object's footer key-value
// pairs hold the Avro schema (parquet.avro.schema, which lib_parquet::FileOpen
// adds) and name the stream, the first and last position, the schema id, and the
// count of payloads in that span left out (x2.n_skip, SkipRow), so the file
// itself shows a span with holes.  An object that holds nothing, as when every
// payload gave no row, is not written, and the manifest still moves past it.
static void SealBatch(x2s3::FBatch &batch) {
    lib_x2s3::FUpload &upload = *batch.c_upload;
    batch.sealed = true;
    if (upload.c_pqfile) {
        tempstr first_seq;
        tempstr last_seq;
        tempstr schema;
        tempstr nskip;
        first_seq << batch.start_seq;
        last_seq << batch.last_seq;
        schema << batch.schema;
        nskip << batch.nskip;
        lib_parquet::AddKv(*upload.c_pqfile, "x2.stream", batch.p_fetch->name);
        lib_parquet::AddKv(*upload.c_pqfile, "x2.first_seq", first_seq);
        lib_parquet::AddKv(*upload.c_pqfile, "x2.last_seq", last_seq);
        lib_parquet::AddKv(*upload.c_pqfile, "x2.schema", schema);
        lib_parquet::AddKv(*upload.c_pqfile, "x2.n_skip", nskip);
    }
    if (!lib_x2s3::UploadClose(upload)) {
        batch.c_upload = NULL;
    }
    x2s3::BatchEval(batch);
}

// Append MSG to OUT as one jsonl line: SEQ, the message's event time
// (x2::GetEventTime), the record's sequencing time, the message type, and PAYLOAD
// base64-encoded with its framing intact, so a consumer that knows the client
// protocol reads the client type out of it.
static void FmtJsonl(x2::Txnmsg &msg, ams::MsgHeader &payload, i64 seq, algo::cstring &out) {
    algo::cstring type_str;
    type_Print(x2::Castbase(msg), type_str);
    algo::strptr body((char*)&payload, payload.length);
    out << "{\"schema_version\":1,\"seq\":" << seq
        << ",\"event_time\":" << x2::GetEventTime(payload, msg.event_time).value
        << ",\"seq_time\":" << msg.seq_time.value
        << ",\"type\":";
    lib_json::JsonSerializeString(type_str, out);
    out << ",\"value\":\"";
    algo::strptr_PrintBase64(body, out);
    out << "\"}\n";
}

// Return the Avro message PAYLOAD carries under its wrappers (a key, an event
// time, headers), or NULL when it carries none: the message the schema loader asks
// about (lib_x2cli::OutermostMsg).
static x2::AvroMsg *PayloadAvro(ams::MsgHeader &payload) {
    return x2::AvroMsg_Castdown(lib_x2cli::OutermostMsg(payload));
}

// Count the payloads from the one CURS points at that one Parquet object takes
// together: up to the first Avro body naming another schema than the first body of the
// run.  SCHEMA gets that first body's schema, and stays empty for a run with no Avro
// body.  O(the run): the walk starts at CURS and stops at the run's end.
static i64 SchemaRunN(x2::Txnmsg_payload_curs curs, x2::SchemaId &schema) {
    i64 ret = 0;
    bool named = false;
    bool open = true;
    for (; open && x2::Txnmsg_payload_curs_ValidQ(curs); x2::Txnmsg_payload_curs_Next(curs)) {
        x2::AvroMsg *avro = PayloadAvro(x2::Txnmsg_payload_curs_Access(curs));
        if (avro && !named) {
            schema = avro->schema;
            named = true;
        }
        open = !(avro && avro->schema != schema);
        ret += open ? 1 : 0;
    }
    return ret;
}

// Return the judgment of payload schema SCHEMA: whether it is an Avro schema with a
// Parquet form, so its rows open a file; NULL while /sys/schema holds no Avro schema
// under the id.  The mapping runs once per schema, since a stream of small records of a
// schema with no form would otherwise build and free its nodes per record.  O(1)
// amortized; the table grows with the schemas the loader holds.
static x2s3::FParqform *ParqformJudge(x2::SchemaId schema) {
    lib_x2cli::FSchema *loaded = lib_x2cli::ind_schema_Find(schema);
    x2s3::FParqform *ret = x2s3::ind_parqform_Find(schema);
    if (!ret && loaded && loaded->c_avro) {
        cstring err;
        lib_parquet::FFile *file = lib_parquet::FileOpen(*loaded->c_avro, x2s3::_db.pqopt, err);
        ret = &x2s3::parqform_Alloc();
        ret->schema = schema;
        ret->form = file != NULL;
        ret->reason = err;
        x2s3::parqform_XrefMaybe(*ret);
        if (file) {
            lib_parquet::file_Delete(*file);
        }
    }
    return ret;
}

// Seal FETCH's filling batch when its Parquet file holds rows of another schema
// than SCHEMA, so an object holds one schema.  An empty SCHEMA names a run with
// no Avro body, which goes into any object, and so does a run of a schema with no
// Parquet form, whose payloads AddRows leaves out.  A batch keeps its upload
// until it is sealed.
static void SealSchemaChange(x2s3::FFetch &fetch, x2::SchemaId schema) {
    x2s3::FBatch *batch = zd_batch_Last(fetch);
    bool filling = batch && !batch->sealed;
    bool other = schema != x2::SchemaId() && filling && batch->c_upload->c_pqfile && batch->schema != schema;
    x2s3::FParqform *judged = other ? ParqformJudge(schema) : NULL;
    if (judged && judged->form) {
        SealBatch(*batch);
    }
}

// Return the schema of the first Avro payload of MSG that no gateway answer settled (a
// refused /sys/schema, a failed or expired key query), or NULL.  Such a schema may exist,
// so its payload is held back (FetchStall), never left out.
static lib_x2cli::FSchema *UnsettledSchema(x2::Txnmsg &msg) {
    lib_x2cli::FSchema *ret = NULL;
    ind_beg(x2::Txnmsg_payload_curs, payload, msg) {
        x2::AvroMsg *avro = PayloadAvro(payload);
        lib_x2cli::FSchema *schema = avro ? lib_x2cli::ind_schema_Find(avro->schema) : NULL;
        bool unsettled = schema && schema->state == lib_x2cli_Schemastate_unknown && !schema->answered;
        ret = ret || !unsettled ? ret : schema;
    }ind_end;
    return ret;
}

// Hold FETCH back at SEQ, the record whose payload names SCHEMA, which no gateway answer
// settled (a key query that failed or expired): the record is not taken, the stream waits a
// delay that grows with each stall and reads again from SEQ (bh_fetch_retry_Step), and the
// loader asks for the schema again when the record arrives (lib_x2cli SchemaGet).  The other
// streams go on.  The later records of the stream are dropped while it waits, since only a
// fetch in progress takes records.  A refused /sys/schema settles no schema again, so x2s3
// ends with a named error, and a run with the access it needs exports the stream.
static void FetchStall(x2s3::FFetch &fetch, i64 seq, x2::SchemaId schema) {
    vrfy(!lib_x2cli::_db.schema_refused, tempstr() << "x2s3.schema_refused"
         << Keyval("stream", fetch.name)
         << Keyval("seq", seq)
         << Keyval("schema", schema)
         << Keyval("comment", "the gateway refused /sys/schema, so no payload schema settles; grant x2s3 read on /sys/schema"));
    fetch.nstall += 1;
    x2s3::_db.trace.n_stream_stall++;
    double delay = lib_x2s3::RetryDelay(fetch.nstall);
    prerr("x2s3.schema_unsettled"
          <<Keyval("stream",fetch.name)
          <<Keyval("seq",seq)
          <<Keyval("schema",schema)
          <<Keyval("nstall",fetch.nstall)
          <<Keyval("delay_sec",delay)
          <<Keyval("comment","no gateway answer settled the payload's schema; the stream reads it again after the delay")
          );
    FetchWait(fetch, x2s3::FetchState(x2s3_FetchState_value_backoff), delay);
}

// Leave the payload at SEQ out of BATCH's Parquet object, count it in the object's
// footer (x2.n_skip), and say why: REASON.
static void SkipRow(x2s3::FBatch &batch, i64 seq, algo::strptr reason) {
    x2s3::_db.trace.n_row_skip++;
    batch.nskip += 1;
    prerr("x2s3.parquet_skip"
          <<Keyval("stream",batch.p_fetch->name)
          <<Keyval("seq",seq)
          <<Keyval("comment",reason)
          );
}

// Add each payload of MSG, at positions from SEQ, to BATCH's Parquet object as one
// row (lib_x2s3::UploadAddRowMaybe), which goes onto the object as part of a row
// group once the held rows reach a part.  The file opens at the first row with the
// schema that row names.  A
// payload that gives no row is left out and named (SkipRow): no Avro body, a
// schema that is no Avro schema or has no Parquet form, or a body that does not
// decode.  In_Txnmsg cuts a record at a schema change and seals the batch when the
// new schema has a Parquet form (SealSchemaChange), so a body naming another schema
// than the file's has none, and is left out the same way.  A record whose schema no
// gateway answer settled reaches no object: In_Txnmsg holds its stream back
// (FetchStall).
static void AddRows(x2s3::FBatch &batch, x2::Txnmsg &msg, i64 seq) {
    lib_x2s3::FUpload &upload = *batch.c_upload;
    i64 idx = 0;
    ind_beg(x2::Txnmsg_payload_curs, payload, msg) {
        x2::AvroMsg *avro = PayloadAvro(payload);
        lib_x2cli::FSchema *schema = avro ? lib_x2cli::ind_schema_Find(avro->schema) : NULL;
        lib_avro::FSchema *decoder = schema ? schema->c_avro : NULL;
        x2s3::FParqform *judged = decoder ? ParqformJudge(avro->schema) : NULL;
        cstring err;
        lib_parquet::FFile *file = NULL;
        if (!avro) {
            err = "the payload carries no Avro body (x2.AvroMsg)";
        } else if (!decoder) {
            err = tempstr() << "schema " << avro->schema << " is no Avro schema on /sys/schema";
        } else if (!upload.c_pqfile && !judged->form) {
            err = tempstr() << "schema " << avro->schema << " has no Parquet form: " << judged->reason;
        } else if (!upload.c_pqfile) {
            file = lib_parquet::FileOpen(*decoder, x2s3::_db.pqopt, err);
            batch.schema = avro->schema;
        }
        if (file) {
            lib_x2s3::UploadParquet(upload, *file);
        }
        bool added = false;
        if (upload.c_pqfile && ch_N(err) == 0 && avro->schema != batch.schema) {
            err = tempstr() << "schema " << avro->schema << " has no Parquet form";
        } else if (upload.c_pqfile && ch_N(err) == 0) {
            added = lib_x2s3::UploadAddRowMaybe(upload, data_Getary(*avro), err);
        }
        if (!added) {
            SkipRow(batch, seq + idx, err);
        }
        idx++;
    }ind_end;
}

// Add MSG to BATCH's object in the configured -format.  SEQ is the record's
// position on the axis the caller's fetch names.  txnmsg needs no framing, because
// a record's length spans the whole record.  The switch has no default, so a
// format added to the schema fails to compile here until it says what a record
// becomes.  The upload measures the object as stored, compressed if -compress is
// on, because that is what -batch_mb bounds, and sends a part once it fills
// -part_mb.
static void WriteRecord(x2s3::FBatch &batch, x2::Txnmsg &msg, i64 seq) {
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
    case command_x2s3_format_parquet:
        AddRows(batch, msg, seq);
        break;
    }
    if (!ParquetQ()) {
        lib_x2s3::UploadWrite(*batch.c_upload, record);
    }
    batch.last_seq = seq + span - 1;
    batch.last_part_seq = i64(msg.part_seq.value) + span - 1;
    batch.last_append = algo::CurrUnTime();
}

// True once BATCH has crossed the record-count or byte-size trigger; the two
// time triggers are BatchStaleQ's.
static bool BatchFullQ(x2s3::FBatch &batch) {
    i64 nrecord = batch.last_seq - batch.start_seq + 1;
    return nrecord >= x2s3::_db.cmdline.batch_n || batch.c_upload->nbyte >= NbyteFromMb(x2s3::_db.cmdline.batch_mb);
}

// True once BATCH has aged past -batch_sec since its first record, or sat
// untouched for -idle_sec since its last.  -idle_sec:0 leaves that clock off.
static bool BatchStaleQ(x2s3::FBatch &batch, algo::UnTime now) {
    bool aged = algo::ToSecs(now - batch.first_append) >= x2s3::_db.cmdline.batch_sec;
    bool idle = x2s3::_db.cmdline.idle_sec > 0 && algo::ToSecs(now - batch.last_append) >= x2s3::_db.cmdline.idle_sec;
    return aged || idle;
}

// Seal every batch that has gone stale.
static void RotateTimerStep() {
    algo::UnTime now = algo::CurrUnTime();
    ind_beg(x2s3::_db_zd_fetch_curs, fetch, x2s3::_db) {
        x2s3::FBatch *batch = zd_batch_Last(fetch);
        if (batch && !batch->sealed && BatchStaleQ(*batch, now)) {
            SealBatch(*batch);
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
            FetchWait(fetch, x2s3::FetchState(x2s3_FetchState_value_opened), lib_x2s3::RetryDelay(fetch.nattempt));
        }
    }ind_end;
}

// True while FETCH waits on S3 before its first read: the manifest read, then
// the sweep.  The call is with S3, not the gateway, and outlives a session.
static bool S3WaitQ(x2s3::FFetch &fetch) {
    return fetch.state == x2s3::FetchState(x2s3_FetchState_value_manifest)
        || fetch.state == x2s3::FetchState(x2s3_FetchState_value_sweep);
}

// Open the configured streams once the connection is authenticated, so that each
// resumes from the position it has read to.
static void AuthOkCb() {
    ind_beg(x2s3::_db_zd_fetch_curs, fetch, x2s3::_db) {
        fetch.open_acked = false;
        fetch.nattempt = 0;
        if (!S3WaitQ(fetch)) {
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
    bool reading = S3WaitQ(fetch);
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
        } else if (lib_x2cli::FSchema *unsettled = ParquetQ() ? UnsettledSchema(msg) : NULL) {
            FetchStall(*fetch, seq, unsettled->schema_id);
        } else {
            fetch->nstall = 0;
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
                // one cursor walks the payload once over every piece, at message IDX
                x2::Txnmsg_payload_curs curs;
                x2::Txnmsg_payload_curs_Reset(curs, msg);
                // A Parquet object holds one schema, so a record is cut at a schema change too.
                while (idx < span) {
                    x2::SchemaId schema;
                    // a run takes at least one position and none past the record's span, whatever
                    // payload count the record holds
                    i64 run = ParquetQ() ? i64_Max(1, i64_Min(SchemaRunN(curs, schema), span - idx)) : span - idx;
                    SealSchemaChange(*fetch, schema);
                    x2s3::FBatch &batch = FillBatch(*fetch, seq + idx);
                    // a batch holds the positions of each record written to it, whether or not
                    // its payloads gave rows
                    i64 held = batch.last_append != algo::UnTime() ? batch.last_seq - batch.start_seq + 1 : 0;
                    i64 take = i64_Min(run, i64_Max(x2s3::_db.cmdline.batch_n - held, 1));
                    x2::Txnmsg *part = take == span ? &msg : lib_x2prot::TxnmsgSliceAt(msg, curs, u32(idx), u32(idx + take), buf);
                    WriteRecord(batch, *part, seq + idx);
                    if (BatchFullQ(batch)) {
                        SealBatch(batch);
                    }
                    idx += take;
                    while (x2::Txnmsg_payload_curs_ValidQ(curs) && curs.index < idx) {
                        x2::Txnmsg_payload_curs_Next(curs);
                    }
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

// Fill FDb.pqopt, the Parquet writer's choices, from the command line: the codec
// -pqcodec names at -compress_level, or none with -compress:N; data pages of -pqpage_kb;
// bloom filters on the -pqbloom columns.  A codec with no row of serdedb.pqcodec, and a
// page size outside 1 KiB to 1 GiB, refuse; lib_parquet::FileOpen refuses a bloom column
// the schema lacks.
static void SetWriteopt() {
    lib_parquet::Writeopt &opt = x2s3::_db.pqopt;
    bool codec_ok = parquet::value_SetStrptrMaybe(opt.codec, x2s3::_db.cmdline.pqcodec);
    codec_ok = codec_ok && lib_parquet::ind_pqcodec_id_Find(opt.codec.value) != NULL;
    vrfy(codec_ok, tempstr()<<"x2s3.bad_pqcodec"
         <<Keyval("pqcodec",x2s3::_db.cmdline.pqcodec)
         <<Keyval("comment","name a row of serdedb.pqcodec (acr serdedb.pqcodec)")
         );
    if (!x2s3::_db.cmdline.compress) {
        opt.codec.value = parquet_CompressionCodec_value_UNCOMPRESSED;
    }
    opt.level = x2s3::_db.cmdline.compress_level;
    // a page header holds its size in 32 bits, and one row may pass the page size
    vrfy(x2s3::_db.cmdline.pqpage_kb >= 1 && x2s3::_db.cmdline.pqpage_kb <= 1024 * 1024, tempstr()<<"x2s3.bad_pqpage_kb"
         <<Keyval("pqpage_kb",x2s3::_db.cmdline.pqpage_kb)
         <<Keyval("comment","use -pqpage_kb from 1 to 1048576")
         );
    opt.pagesize = x2s3::_db.cmdline.pqpage_kb * 1024;
    opt.bloom = x2s3::_db.cmdline.pqbloom;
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
    vrfy(_db.cmdline.group_mb >= 1, tempstr()<<"x2s3.group_too_small"
         <<Keyval("group_mb",_db.cmdline.group_mb)
         <<Keyval("comment","a Parquet row group takes at least 1 MB; use -group_mb:1 or more")
         );
    SetWriteopt();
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
    if (shm) {
        // the trace counters reach x2mon, so n_upload_refused raises alarm s3_refused;
        // a process outside the cluster has no proc id to publish under
        lib_ams::MetricStdEnable(&_db.trace, tempstr() << _db.trace);
    }
    if (ParquetQ()) {
        // a row needs its payload's schema, so a record waits for it in the loader's park
        lib_x2cli::_db.schema_wait_sec = _db.cmdline.schema_wait_sec;
        lib_x2cli::SchemaInit(x2::Schemaload(x2_Schemaload_lazy));
    }
    hook_Set0(_db.th_rotate, RotateTimerStep);
    ThScheduleRecur(_db.th_rotate, algo::ToSchedTime(1.0));
    // Picks up streams created since the last ask that a -stream regex matches.
    hook_Set0(_db.th_open, SendOpenStream);
    ThScheduleRecur(_db.th_open, algo::ToSchedTime(600.0));
    // Backstop for the budget, which is otherwise judged wherever it changes.
    hook_Set0(_db.th_mem, MemGate);
    ThScheduleRecur(_db.th_mem, algo::ToSchedTime(1.0));
    lib_x2s3::h_release_Set0(MemGate);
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
