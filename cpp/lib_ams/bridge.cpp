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

// Allocate FProc and both shm files, writable, for a bridged user process at
// GRPIDX (pick one with NextBridgeGrpidx).  On success the inbound and outbound
// files exist on disk, so the forked child finds them by name.  The child is
// pre-registered as a reader of shm_out.  READER_PROC_ID is pre-registered as a
// reader of shm_in (the child->parent ring), so the ring is bounded from the
// start and a child that writes before the real reader opens it blocks on
// backpressure; the real reader's own AddReadShmember is then a no-op.  Pass
// proctype_ (the null proctype) when there is no distinct parent reader.  SHM_IN
// and SHM_OUT return the rings.  SIZE and MAXMSG state the geometry of both rings.
// ignore:ptr_byref
bool lib_ams::CreateBridgeShms(ams::ProcId child_proc_id, int grpidx, ams::ProcId reader_proc_id, lib_ams::FShm *&shm_in, lib_ams::FShm *&shm_out, i64 size DFLTVAL(0), i32 maxmsg DFLTVAL(0)) {
    ind_proc_GetOrCreate(child_proc_id);
    shm_in  = ind_shm_GetOrCreate(BridgeInGrp(child_proc_id, grpidx));
    shm_out = ind_shm_GetOrCreate(BridgeOutGrp(child_proc_id, grpidx));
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


// Return the -proc spec that initializes a bridged child with CHILD_PROC_ID at
// GRPIDX.  The child's rings are named from its own side: it reads `in`, the
// parent's BridgeOutGrp, and writes `out`, the parent's BridgeInGrp.  NICKNAME,
// the child's human-facing name, prefixes its published metrics in place of the
// proc id.  A caller with more to tell the child sets those fields before
// printing the spec.  The prefix is a path, so a child finds its rings from the
// spec alone, as a Python or Rust child has no algo_lib::ShmDir to ask.
ams::Procspec lib_ams::ChildProcspec(ams::ProcId child_proc_id, int grpidx, algo::strptr nickname DFLTVAL(algo::strptr())) {
    ams::Procspec ret;
    ret.id << child_proc_id;
    ret.prefix = _db.file_prefix == "" ? tempstr() : ShmPath(_db.file_prefix);
    ret.in = BridgeOutGrp(child_proc_id, grpidx);
    ret.out = BridgeInGrp(child_proc_id, grpidx);
    ret.nick = nickname;
    return ret;
}

// Format the value of a `-proc:` argument that initializes a bridged child with
// CHILD_PROC_ID at GRPIDX under NICKNAME, and return it (ChildProcspec).
tempstr lib_ams::ChildProcStr(ams::ProcId child_proc_id, int grpidx, algo::strptr nickname DFLTVAL(algo::strptr())) {
    ams::Procspec spec = lib_ams::ChildProcspec(child_proc_id, grpidx, nickname);
    tempstr ret;
    ret << spec;
    return ret;
}
