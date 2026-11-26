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
// Target: lib_ams (lib) -- Library for AMS middleware, supporting file format & messaging
// Exceptions: NO
// Source: cpp/lib_ams/bridge.cpp
//

#include "include/algo.h"
#include "include/lib_ams.h"

// Find the lowest slot N for a new bridged process of PROCTYPE on NODEIDX.  N is
// both the process index in the new ProcId and the grpidx of the bridge shms.
// The caller's own slot is skipped, as is any slot whose shm pair already exists
// locally, since a live bridge owns it.
int lib_ams::NextBridgeSlot(ams::Proctype proctype, int nodeidx) {
    int self_skip = -1;
    if (proctype == proctype_Get(_db.proc_id) && nodeidx == nodeidx_Get(_db.proc_id)) {
        self_skip = procidx_Get(_db.proc_id);
    }
    int slot = 0;
    while (true) {
        ams::ProcId proc_id = MakeProcId(proctype, nodeidx, slot);
        if (slot != self_skip
            && !ind_shm_Find(BridgeInGrp(proc_id, slot))
            && !ind_shm_Find(BridgeOutGrp(proc_id, slot))) {
            break;
        }
        slot++;
    }
    return slot;
}

// Create the ring pair a parent shares with a child process it spawns, and
// return whether both shm files exist.  The parent reads GRP_IN, which the child
// writes, and writes GRP_OUT, which the child reads; SHM_IN and SHM_OUT receive
// the two rows.  CHILD_PROC_ID is registered as the reader of GRP_OUT, so its
// ShmOpen(read) succeeds.  READER_PROC_ID, the parent, is registered as the
// reader of GRP_IN, so the ring is bounded from the start: a child that writes
// before the parent opens the ring blocks on backpressure.  The null proctype
// skips this.  SIZE and MAXMSG give both rings' geometry; zero leaves the
// process-wide default.  The caller opens the rings it uses itself.
// ignore:ptr_byref
bool lib_ams::CreateShmPair(ams::GrpId grp_in, ams::GrpId grp_out, ams::ProcId child_proc_id, ams::ProcId reader_proc_id, lib_ams::FShm *&shm_in, lib_ams::FShm *&shm_out, i64 size DFLTVAL(0), i32 maxmsg DFLTVAL(0)) {
    // an FShm's xref requires the FProc its group id names
    ind_proc_GetOrCreate(grp_in.proc_id);
    ind_proc_GetOrCreate(grp_out.proc_id);
    shm_in  = ind_shm_GetOrCreate(grp_in);
    shm_out = ind_shm_GetOrCreate(grp_out);
    bool ok = shm_in && shm_out;
    if (ok) {
        // Both halves of a pair take the geometry the caller states; zero leaves the
        // process-wide default.  The segment size derives from the message size through
        // ShmSize, which refuses a size that holds fewer than four frames.
        shm_in->max_msg_size  = maxmsg;
        shm_out->max_msg_size = maxmsg;
        i64 want = size > 0 ? i64(ShmSize(u32(size), u32(maxmsg > 0 ? maxmsg : _db.max_msg_size))) : 0;
        shm_in->size  = want;
        shm_out->size = want;
        ams::ShmFlags wflags;
        write_Set(wflags, true);
        // Propagate the caller's signaled mode into the shm header, so the forked child
        // that opens the shm via -proc matches it without a cmdline flag.
        signaled_Set(wflags, _db.signaled);
        ok = ShmCreate(*shm_out, wflags);
        ok = ShmCreate(*shm_in, wflags) && ok;
    }
    if (ok) {
        AddReadShmember(*shm_out, child_proc_id);
        if (proctype_Get(reader_proc_id) != ams_Proctype_) {
            AddReadShmember(*shm_in, reader_proc_id);
            // The parent writes the out ring and the child keys both, so the out ring's row
            // names its writer: a board that a message on it refers to is the parent's (LaneWriter).
            shm_out->writer = reader_proc_id;
        }
    }
    return ok;
}

// Create the ring pair of a bridged user process CHILD_PROC_ID at GRPIDX (use
// NextBridgeSlot to pick one), keyed by the child, and return whether both shm
// files exist (CreateShmPair).  READER_PROC_ID is the parent that reads the
// child's ring; the real reader's own AddReadShmember on open is then a dedup
// no-op.  The caller opens the shms for its own reads and writes, or leaves
// them for another process to open (e.g. lib_x2).
// ignore:ptr_byref
bool lib_ams::CreateBridgeShms(ams::ProcId child_proc_id, int grpidx, ams::ProcId reader_proc_id, lib_ams::FShm *&shm_in, lib_ams::FShm *&shm_out, i64 size DFLTVAL(0), i32 maxmsg DFLTVAL(0)) {
    return lib_ams::CreateShmPair(BridgeInGrp(child_proc_id, grpidx), BridgeOutGrp(child_proc_id, grpidx), child_proc_id, reader_proc_id, shm_in, shm_out, size, maxmsg);
}

// Return the -proc spec that initializes child CHILD_PROC_ID on a ring pair
// that this process created (CreateShmPair).  The rings are named from the
// child's side: it reads GRP_IN and writes GRP_OUT.  NICKNAME prefixes the
// child's published metrics in place of the proc id.  The prefix is a path, the
// segment directory and then the file prefix, so a child finds its rings from
// the spec alone.
ams::Procspec lib_ams::PairProcspec(ams::ProcId child_proc_id, ams::GrpId grp_in, ams::GrpId grp_out, algo::strptr nickname DFLTVAL(algo::strptr())) {
    ams::Procspec ret;
    ret.id << child_proc_id;
    ret.prefix = _db.file_prefix == "" ? tempstr() : ShmPath(_db.file_prefix);
    ret.in = grp_in;
    ret.out = grp_out;
    ret.nick = nickname;
    return ret;
}

// Return the -proc spec that initializes a bridged child with CHILD_PROC_ID at
// GRPIDX.  The child's rings are named from its own side: it reads `in`, the
// parent's BridgeOutGrp, and writes `out`, the parent's BridgeInGrp.  NICKNAME,
// the child's human-facing name, prefixes its published metrics in place of the
// proc id.  A caller with more to tell the child sets those fields before
// printing the spec.  The prefix is a path, so a child finds its rings from the
// spec alone, as a Python or Rust child has no algo_lib::ShmDir to ask.
ams::Procspec lib_ams::ChildProcspec(ams::ProcId child_proc_id, int grpidx, algo::strptr nickname DFLTVAL(algo::strptr())) {
    return lib_ams::PairProcspec(child_proc_id, BridgeOutGrp(child_proc_id, grpidx), BridgeInGrp(child_proc_id, grpidx), nickname);
}

// Format the value of a `-proc:` argument that initializes a bridged child with
// CHILD_PROC_ID at GRPIDX under NICKNAME, and return it (ChildProcspec).
tempstr lib_ams::ChildProcStr(ams::ProcId child_proc_id, int grpidx, algo::strptr nickname DFLTVAL(algo::strptr())) {
    ams::Procspec spec = lib_ams::ChildProcspec(child_proc_id, grpidx, nickname);
    tempstr ret;
    ret << spec;
    return ret;
}
