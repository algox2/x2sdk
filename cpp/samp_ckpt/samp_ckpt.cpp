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
// Target: samp_ckpt (exe) -- Sample reading userproc: checkpoints its state and resumes from it
// Exceptions: yes
// Source: cpp/samp_ckpt/samp_ckpt.cpp
//
// samp_ckpt reads one input stream into a chained hash and emits one output message per two
// inputs.  samp_cat cannot be extended into it, because samp_cat's position is recoverable
// from its own output eof, while this reader's value (the hash of every message so far)
// appears nowhere in its output.  The value has to be written down together with the
// position it accounts for, and that pair is a checkpoint.
// The program runs as a native-api userproc, an ordinary X2 client reaching its
// attach-point gateway over the shm bridge.  It is the reference for how much a
// checkpoint-enabled client writes: this file.  The sequence that resumes from a cut,
// brackets a snapshot, numbers the output from the read count, checkpoints on request and
// composes the next cut lives in lib_x2cli (cpp/lib_x2cli/ckpt.cpp) and reaches this program
// as three hooks: restore one state record, read one input record, publish the state.

#include "include/algo.h"
#include "include/samp_ckpt.h"
#include "include/lib_ams.h"
#include "include/lib_x2cli.h"

// Publish STATE as an x2.RawMsg whose data is the ctype's own tuple, on the output stream or,
// when SNAP, as one record of the snapshot being written.
//
// The platform does not parse read state: the record is an ordinary payload, and only the
// reader that wrote it knows its meaning.  The tuple form keeps it legible, since an operator
// sees the fields and the generated reader parses them back.
static void PublishCkptstate(ams::SampCkptstate &state, bool snap) {
    algo::ByteAry rec;
    x2::RawMsg_FmtAlloc(ary_GetAlloc(rec), algo::strptr_ToMemptr(tempstr() << state));
    if (snap) {
        lib_x2cli::CkptPublishSnap((ams::MsgHeader*)rec.ary_elems);
    } else {
        lib_x2cli::CkptEmit(samp_ckpt::_db.c_out, (ams::MsgHeader*)rec.ary_elems);
    }
}

// h_ckpt_state hook: restore the reader's value from one record of the predecessor's snapshot.
static void CkptstateCb(samp_ckpt::FDb &db, ams::MsgHeader &msg) {
    x2::RawMsg *rec = x2::RawMsg_Castdown(msg);
    ams::SampCkptstate state;
    if (rec && ams::SampCkptstate_ReadStrptrMaybe(state, algo::memptr_ToStrptr(data_Getary(*rec)))) {
        db.hash = state.hash;
        db.n_in = state.n_in;
    }
}

// h_ckpt_snap hook: write the reader's value as this checkpoint's state.  One record is the
// whole of it, because the value is small and fixed while the input it stands in for grows.
static void SnapCb(samp_ckpt::FDb &db, lib_x2cli::FCkptstream &) {
    ams::SampCkptstate state;
    state.hash = db.hash;
    state.n_in = db.n_in;
    PublishCkptstate(state, true);
    prlog("samp_ckpt.ckpt"
          <<Keyval("n_in", db.n_in)
          <<Keyval("hash", db.hash));
}

// h_ckpt_input hook: read one input message, and emit every second one.
//
// The value is a hash chained from the previous value, so it depends on every message and
// their order, and a resume that loses or repeats one is detectable.
//
// A checkpoint every ckpt_every inputs is this reader's schedule.  The freeze is a
// self-imposed pause so a test can kill the reader while input remains above its last
// checkpoint; without it the reader outruns any kill and always checkpoints exactly current.
static void CkptInputCb(samp_ckpt::FDb &db, ams::MsgHeader &msg) {
    algo::memptr bytes = lib_ams::MsgBytes(msg);
    // FNV-1a chained from the previous value, seeded with the offset basis, so a replay that
    // repeats or drops a message lands on a different number.
    u64 prev = db.n_in == 0 ? 14695981039346656037ULL : db.hash;
    db.hash = algo::Fnv1a64Step(prev, bytes.elems, size_t(bytes.n_elems));
    db.n_in++;
    if (db.n_in % 2 == 0) {
        ams::SampCkptstate out;
        out.hash = db.hash;
        out.n_in = db.n_in;
        PublishCkptstate(out, false);
        db.n_out++;
    }
    u32 every = db.cmdline.ckpt_every;
    if (every > 0 && db.n_in % every == 0) {
        lib_x2cli::CkptNow();
    }
    // Freeze at most once per input message, or a sleep per freeze_every records of a merged
    // message would let the gateway drop the reader.  A new sequencing time marks a new message.
    u32 freeze = db.cmdline.freeze_every;
    algo::UnTime seq_time = lib_x2cli::_db.c_ckpt ? lib_x2cli::_db.c_ckpt->seq_time : algo::UnTime();
    if (freeze > 0 && db.n_in % freeze == 0 && seq_time != db.freeze_time) {
        db.freeze_time = seq_time;
        algo::SleepMsec(db.cmdline.freeze_ms);
    }
}

// h_auth_ok hook: resume, which for a checkpointed client is one call.
static void AuthOkCb() {
    lib_x2cli::CkptBegin();
}

// Userproc entry point: declare the reader's streams, bring up the native-api client, and
// let MainLoop drive the sequence until killed.
//
// The group is the reference: the entry holds the cut, so no child needs resolving, and the
// snapshot stream lives wherever the operator put it.
void samp_ckpt::Main() {
    lib_x2cli::Init();
    lib_x2cli::_db.cmdline.procname = "samp_ckpt";
    lib_x2cli::_db.cmdline.quiet = true;
    lib_x2cli::CkptInit(_db.cmdline.cut, _db.cmdline.snap);
    samp_ckpt::_db.c_out = ch_N(_db.cmdline.out) > 0 ? &lib_x2cli::CkptAddOutput(_db.cmdline.out) : NULL;
    lib_x2cli::_db.c_ckpt->acklevel = _db.cmdline.acklevel;
    lib_x2cli::_db.c_ckpt->replica = _db.cmdline.replica;
    lib_x2cli::CkptAddInput(_db.cmdline.in);
    lib_x2cli::h_ckpt_state_Set2(_db, CkptstateCb);
    lib_x2cli::h_ckpt_input_Set2(_db, CkptInputCb);
    lib_x2cli::h_ckpt_snap_Set2(_db, SnapCb);
    lib_x2cli::h_auth_ok_Set0(AuthOkCb);
    lib_x2cli::BeginConnect(_db.cmdline.proc);
    lib_ams::MetricStdEnable(&_db.trace, tempstr() << _db.trace);
    // The checkpoint library's counters, a refused seal among them, publish beside this
    // reader's, as a txn publishes lib_x2net's beside its own.
    lib_ams::TracefldToMetric(&lib_x2cli::_db.trace, tempstr() << lib_x2cli::_db.trace);
    lib_ams::FMetric &msg_in = lib_ams::MetricDef("msg_in", x2_MetricType_counter, x2_Unit_);
    lib_ams::SetSource(msg_in, _db.n_in);
    samp_ckpt::MainLoop();
}
