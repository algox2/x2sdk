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
// Target: samp_state (exe) -- Sample stateful userproc: keeps keyed state in lib_rocksdb and checkpoints it
// Exceptions: yes
// Source: cpp/samp_state/samp_state.cpp
//
// samp_state reads one input stream and keeps all of its state in two lib_rocksdb tables,
// the sample for a reader whose keyed state may outgrow memory.
// Each input gets a key, the FNV-1a hash of its bytes modulo 64.  The value table `key` holds
// one Keystate per key; the map table `hist` holds every input under its key at its
// partition position; the empty key holds the global Keystate, chained over each input's
// newest three hist rows and its key's new Keystate, so a restore that lost or repeated a
// row lands on a different number.
// Every second input emits the global Keystate as an ams.SampCkptstate, as samp_ckpt does.
// Nothing on FDb needs to survive a restart.

#include "include/algo.h"
#include "include/samp_state.h"
#include "include/lib_ams.h"
#include "include/lib_x2cli.h"
#include "include/lib_rocksdb.h"
#include <algorithm>

// Return the Keystate that table key holds under KEY, or zero when absent.  A value of
// another size ends the process.
static samp_state::Keystate GetKeystate(algo::strptr key) {
    samp_state::Keystate ret;
    bool found = lib_rocksdb::Get(*samp_state::_db.c_key, key, samp_state::_db.val);
    vrfy(!found || ary_N(samp_state::_db.val) == ssizeof(ret), tempstr() << "samp_state.bad_keystate"
         << Keyval("key", key) << Keyval("len", ary_N(samp_state::_db.val)));
    if (found) {
        memcpy(&ret, samp_state::_db.val.ary_elems, sizeof(ret));
    }
    return ret;
}

// Set the value of KEY in table key to KEYSTATE.
static void PutKeystate(algo::strptr key, samp_state::Keystate &keystate) {
    lib_rocksdb::Put(*samp_state::_db.c_key, key, algo::memptr((u8*)&keystate, ssizeof(keystate)));
}

// Return KEYSTATE's hash chained over BYTES, starting from FNV-1a's offset basis while
// KEYSTATE has read no input.
static u64 GetChainHash(const samp_state::Keystate &keystate, algo::memptr bytes) {
    u64 prev = keystate.n_in == 0 ? 14695981039346656037ULL : keystate.hash;
    return algo::Fnv1a64Step(prev, bytes.elems, size_t(bytes.n_elems));
}

// Publish global KEYSTATE on the output stream as an ams.SampCkptstate in an x2.RawMsg.
static void EmitKeystate(samp_state::Keystate &keystate) {
    ams::SampCkptstate out;
    out.hash = keystate.hash;
    out.n_in = keystate.n_in;
    x2::RawMsg_FmtAlloc(ary_GetAlloc(samp_state::_db.msgbuf), algo::strptr_ToMemptr(tempstr() << out));
    lib_x2cli::CkptEmit(samp_state::_db.c_out, (ams::MsgHeader*)samp_state::_db.msgbuf.ary_elems);
}

// h_ckpt_input hook: read message MSG into the tables.  Chain it into its key's Keystate and
// put it in hist at its partition position, then chain the key's newest three hist rows,
// oldest first, and its new Keystate into the global Keystate.
static void InputCb(samp_state::FDb &db, ams::MsgHeader &msg) {
    algo::memptr bytes = lib_ams::MsgBytes(msg);
    u64 hash = GetChainHash(samp_state::Keystate(), bytes);
    tempstr key;
    key << hash % 64;
    samp_state::Keystate keystate = GetKeystate(key);
    keystate.hash = GetChainHash(keystate, bytes);
    keystate.n_in++;
    PutKeystate(key, keystate);
    lib_rocksdb::MapPut(*db.c_hist, key, lib_rocksdb::EncodeMapkeyU64(lib_x2cli::_db.c_ckpt->part_seq.value), lib_ams::MsgBytes(msg));
    // Read the newest three rows newest first, each reversed, then reverse the run: rows oldest
    // first, each in its own byte order.
    ary_RemoveAll(db.row);
    ind_beg(lib_rocksdb::Map_curs, entry, *db.c_hist, key, lib_rocksdb_Dir_down, "", 3) {
        algo::aryptr<u8> row = ary_Addary(db.row, entry.val);
        std::reverse(row.elems, row.elems + row.n_elems);
    }ind_end;
    std::reverse(db.row.ary_elems, db.row.ary_elems + ary_N(db.row));
    samp_state::Keystate total = GetKeystate("");
    total.hash = GetChainHash(total, ary_Getary(db.row));
    total.hash = algo::Fnv1a64Step(total.hash, (u8*)&keystate, sizeof(keystate));
    total.n_in++;
    PutKeystate("", total);
    if (total.n_in % 2 == 0) {
        EmitKeystate(total);
    }
    u32 every = db.cmdline.ckpt_every;
    if (every > 0 && total.n_in % every == 0) {
        lib_x2cli::CkptNow();
    }
}

// h_auth_ok hook: resume from the cut, which restores the store first.
static void AuthOkCb() {
    lib_x2cli::CkptBegin();
}

// Userproc entry point: declare the streams and two tables, open the store in the checkpoints
// of -statedir (or the cut's directory), and run as a checkpointing reader until stopped.
void samp_state::Main() {
    lib_x2cli::Init();
    lib_x2cli::_db.cmdline.procname = "samp_state";
    lib_x2cli::_db.cmdline.quiet = true;
    lib_x2cli::CkptInit(_db.cmdline.cut, _db.cmdline.snap);
    _db.c_out = ch_N(_db.cmdline.out) > 0 ? &lib_x2cli::CkptAddOutput(_db.cmdline.out) : NULL;
    lib_x2cli::_db.c_ckpt->replica = _db.cmdline.replica;
    lib_x2cli::CkptAddInput(_db.cmdline.in);
    _db.c_key = &lib_rocksdb::TableAdd("key", lib_rocksdb_Kind_value);
    _db.c_hist = &lib_rocksdb::TableAdd("hist", lib_rocksdb_Kind_map);
    lib_rocksdb::_db.rate_mb = _db.cmdline.rate_mb;
    lib_rocksdb::CkptOpen(_db.cmdline.statedir);
    if (_db.cmdline.snap_mbps > 0) {
        lib_x2cli::_db.c_ckpt->snap_mbps = _db.cmdline.snap_mbps;
    }
    lib_x2cli::h_ckpt_input_Set2(_db, InputCb);
    lib_x2cli::h_auth_ok_Set0(AuthOkCb);
    lib_x2cli::BeginConnect(_db.cmdline.proc);
    lib_ams::MetricStdEnable(&_db.trace, tempstr() << _db.trace);
    lib_ams::TracefldToMetric(&lib_x2cli::_db.trace, tempstr() << lib_x2cli::_db.trace);
    samp_state::MainLoop();
}
