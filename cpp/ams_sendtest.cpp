// Copyright (C) 2026 AlgoX2 Corp
// Copyright (C) 2023-2024 AlgoRND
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
// Target: ams_sendtest (exe) -- Algo Messaging System test tool
// Exceptions: yes
// Source: cpp/ams_sendtest.cpp
//
// Shms:
// -  amstest-0.out-0
// Processes:
// -  amstest-0: parent
// -  amstest-{1..N}: child processes
// Parent: spawn N children
// -  Write amstest-0.out-0
// Each child #K:
// -  read amstest-0.out-0
// Parent: write N messages to output shm
// -  Each child: read messages and note latency; once a fixed number
// -  of messages are read, report average latency and exit

#include "include/algo.h"
#include "include/ams_sendtest.h"
#include "include/lib_ams.h"
#include <algorithm>

lib_ams::FShm &ams_sendtest::GetOrCreateShm(ams::GrpId grp_id) {
    lib_ams::ind_proc_GetOrCreate(grp_id.proc_id);
    lib_ams::FShm *ret = lib_ams::ind_shm_GetOrCreate(grp_id);
    vrfy(ret, tempstr() << "ams_sendtest: cannot create shm " << grp_id);
    return *ret;
}

// child reads parent messsage
void ams_sendtest::ReadParentMsg(lib_ams::FShm &shm, ams::MsgHeader &msg) {
    (void)shm;
    // -slowreader confines the delay to the first child, so one reader lags
    if (ams_sendtest::_db.cmdline.recvdelay_ns>0 && (!_db.cmdline.slowreader || _db.cmdline.id == 1)) {
        u64 clock=algo::get_cycles();
        u64 limit=clock + ams_sendtest::_db.cmdline.recvdelay_ns / algo_lib::_db.clocks_to_ns;
        while (clock < limit) {
            // waste time
            sfence();
            clock=algo::get_cycles();
        }
    }
    ams_sendtest::_db.test.n_msg_recv++;
    ams_sendtest::_db.test.off_recv = lib_ams::AddOffset(_db.test.off_recv, lib_ams::cd_poll_read_First()->c_cur_msg->length);
    // In channel mode message n belongs to child n % nchild + 1, whose channel counts it
    ams::LogMsg *owned = _db.c_channel ? ams::LogMsg_Castdown(msg) : NULL;
    if (owned && i32((_db.test.n_msg_recv - 1) % u64(_db.cmdline.nchild)) + 1 == _db.cmdline.id) {
        lib_ams::ChannelRead(*_db.c_channel, u64(msg.length));
    }
    // zero out first message latency
    if (ams::LogMsg *logmsg = ams::LogMsg_Castdown(msg)) {
        // Check the contents as well as the count: the parent numbers each message and pads it with
        // one character, so a wrongly resolved board reference delivers another message's contents.
        tempstr expect;
        expect << "parent message #" << (_db.test.n_msg_recv - 1) << " ";
        algo::strptr text = ams::text_Getary(*logmsg);
        vrfy(algo::StartsWithQ(text, expect)
             , tempstr() << "ams_sendtest.payload"
             << Keyval("expect", expect)
             << Keyval("got", algo::strptr(text.elems, i32_Min(ch_N(text), ch_N(expect)))));
        vrfy(ch_N(text) == 0 || text[ch_N(text)-1] == 'z'
             , tempstr() << "ams_sendtest.payload_tail" << Keyval("len", ch_N(text))
             << Keyval("tail", algo::strptr(text.elems + i32_Max(0,ch_N(text)-6), i32_Min(6,ch_N(text)))));
        u64 tsc = algo::get_cycles();
        u64 msgtsc = logmsg->tstamp.value;
        _db.test.sum_recv_latency += tsc - msgtsc;
        recv_latency_ns_Alloc(_db.test) = u64(double(tsc - msgtsc) * algo_lib::_db.clocks_to_ns);
        amscat(verbose,"read "<<*logmsg<<", latency "<<tsc-msgtsc<<" clocks");
        if (_db.test.n_msg_recv >= _db.test.n_msg_limit) {
            prlog("child: received all messages, offset "<<_db.test.off_recv);
            algo_lib::ReqExitMainLoop();
        }
    }
}

// Return the room the next message needs on a lane: a reference in board mode, else
// the largest message plus its header's rounding.
static u32 GetMsgNeed() {
    return ams_sendtest::_db.cmdline.board ? u32(sizeof(ams::BoardrefMsg)) : u32(ams_sendtest::_db.cmdline.msgsize_max) + 64;
}

// TRUE when CHILD's lane is one the parent writes: every child's with one lane per
// reader, else the first child's shared lane.
static bool LaneQ(ams_sendtest::FChild &child) {
    return ams_sendtest::_db.cmdline.uc || &child == ams_sendtest::child_Find(0);
}

// TRUE when every lane the next message goes to has ring room for it.  Asked before the
// message is built, so a refusal costs no padding; board mode needs room for a reference,
// and BoardSendAll asks whether the chunk may be referenced.
bool ams_sendtest::RoomQ() {
    bool ret = true;
    u32 need = GetMsgNeed();
    if (ams_sendtest::_db.cmdline.channel) {
        // the message's budget on each lane is its channel's: the lane's own, and on its child's
        // lane the channel's room too
        ind_beg(ams_sendtest::_db_child_curs, child, ams_sendtest::_db) {
            if (LaneQ(child)) {
                ret = ret && lib_ams::HasBudgetQ(ams_sendtest::LaneChannel(child), need);
            }
        }ind_end;
    } else if (ams_sendtest::_db.cmdline.uc) {
        ind_beg(ams_sendtest::_db_child_curs, child, ams_sendtest::_db) {
            ret = ret && lib_ams::HasBudgetQ(*child.p_shm, need);
        }ind_end;
    } else {
        ret = lib_ams::HasBudgetQ(*ams_sendtest::_db.c_out, need);
    }
    return ret;
}

// TRUE when the next message is refused by its owner's channel limit alone: every lane
// has ring room, and the owner's channel has none under the write limit.
bool ams_sendtest::LimitRefusedQ() {
    bool ring = true;
    u32 need = GetMsgNeed();
    ind_beg(ams_sendtest::_db_child_curs, child, ams_sendtest::_db) {
        if (LaneQ(child)) {
            ring = ring && lib_ams::HasBudgetQ(*child.p_shm, need);
        }
    }ind_end;
    ams_sendtest::FChild &owner = ams_sendtest::MsgChild();
    return ring && !lib_ams::SlotRoomQ(owner.c_channel->c_slot, need);
}

// Send MSG, formatted into the board, to every lane the run delivers on; TRUE when every
// lane took a reference.  Ask every lane for room first, because a reader that missed a
// numbered message cannot ask for it again; a refused message stays for the caller.
bool ams_sendtest::BoardSendAll(ams::MsgHeader &msg) {
    lib_ams::FShm &board = *lib_ams::BoardOf(*ams_sendtest::_db.c_out);
    lib_ams::FChunk *chunk = lib_ams::ChunkOf(board, &msg);
    bool ret = chunk != NULL;
    // children share a lane only when all of them do, so a child whose lane differs from the
    // previous child's names a new lane
    lib_ams::FShm *prev = NULL;
    ind_beg(ams_sendtest::_db_child_curs, child, ams_sendtest::_db) {
        if (child.p_shm != prev) {
            ret = ret && lib_ams::BoardMakeRoom(*child.p_shm, *chunk);
        }
        prev = child.p_shm;
    }ind_end;
    prev = NULL;
    ind_beg(ams_sendtest::_db_child_curs, child, ams_sendtest::_db) {
        if (ret && child.p_shm != prev) {
            ret = lib_ams::BoardSend(*child.p_shm, msg);
        }
        prev = child.p_shm;
    }ind_end;
    return ret;
}

// Compose TEXT as a LogMsg and deliver it to every reader; TRUE when all got it.
// Delivery is all or nothing, so a refusal here (a race with a reader, or an empty
// board) is retried.  The message goes to one shared ring or a ring per reader, inline or
// as a board reference; inline delivery to N rings is the N copies the board removes.
bool ams_sendtest::SendText(algo::strptr text) {
    bool ret = false;
    algo::SchedTime now = algo::CurrSchedTime();
    if (ams_sendtest::_db.cmdline.channel) {
        ret = true;
        ind_beg(ams_sendtest::_db_child_curs, child, ams_sendtest::_db) {
            if (LaneQ(child)) {
                lib_ams::FChannel &channel = ams_sendtest::LaneChannel(child);
                ret = ret && lib_ams::LogMsg_FmtAlloc(lib_ams::GetAlloc(channel), lib_ams::_db.proc_id, now, "", text) != NULL;
            }
        }ind_end;
    } else if (ams_sendtest::_db.cmdline.board) {
        lib_ams::FShm &board = *lib_ams::BoardOf(*ams_sendtest::_db.c_out);
        ams::LogMsg *msg = lib_ams::LogMsg_FmtAlloc(lib_ams::BoardGetAlloc(board), lib_ams::_db.proc_id, now, "", text);
        if (msg) {
            ret = ams_sendtest::BoardSendAll(ams::Castbase(*msg));
            if (!ret) {
                lib_ams::BoardTrim(board, msg, 0);
            }
        }
    } else if (ams_sendtest::_db.cmdline.uc) {
        ret = true;
        ind_beg(ams_sendtest::_db_child_curs, child, ams_sendtest::_db) {
            ret = ret && lib_ams::LogMsg_FmtShm(*child.p_shm, lib_ams::_db.proc_id, now, "", text) != NULL;
        }ind_end;
    } else {
        ret = lib_ams::LogMsg_FmtShm(*ams_sendtest::_db.c_out, lib_ams::_db.proc_id, now, "", text) != NULL;
    }
    return ret;
}

// Return the child the next message belongs to in channel mode: message n goes to child
// n % nchild + 1.
ams_sendtest::FChild &ams_sendtest::MsgChild() {
    return ams_sendtest::child_qFind(u64(ams_sendtest::_db.test.n_msg_send % u64(ams_sendtest::child_N())));
}

// Return the channel the next message uses on CHILD's lane in channel mode: its owner's
// channel on the owner's lane, else the lane's base channel.
lib_ams::FChannel &ams_sendtest::LaneChannel(ams_sendtest::FChild &child) {
    ams_sendtest::FChild &owner = ams_sendtest::MsgChild();
    lib_ams::FChannel *ret = owner.c_channel->p_shm == child.p_shm ? owner.c_channel : child.c_base;
    return *ret;
}

// Park the writer on every target the next message has no room on; return true when one
// had room after all, so the next pass retries.  A park raises writer_sleeping and
// re-checks under a barrier, so a reader either wakes it or the re-check sees the room.
bool ams_sendtest::ParkRefused() {
    bool ret = false;
    u32 need = GetMsgNeed();
    ind_beg(ams_sendtest::_db_child_curs, child, ams_sendtest::_db) {
        bool lane = LaneQ(child);
        if (lane && ams_sendtest::_db.cmdline.channel) {
            lib_ams::FChannel &channel = ams_sendtest::LaneChannel(child);
            if (!lib_ams::HasBudgetQ(channel, need)) {
                ret = lib_ams::ParkWriter(channel, need) || ret;
            }
        } else if (lane && !lib_ams::HasBudgetQ(*child.p_shm, need)) {
            ret = lib_ams::ParkWriter(*child.p_shm, need) || ret;
        }
    }ind_end;
    return ret;
}

// Send messages until one is refused, in park mode.  A pass that sent something, or
// waits for children to start, keeps the loop awake; a pass refused for room parks the
// writer and lets the loop sleep until a reader's wakeup arrives.
void ams_sendtest::send_Step() {
    u64 nsend = _db.test.n_msg_send;
    u64 nwait = _db.test.n_write_wait;
    for (int i = 0; i < 64 && _db.send && _db.test.n_write_wait == nwait; i++) {
        ams_sendtest::SendMsg();
    }
    bool refused = _db.test.n_write_wait != nwait;
    bool again = _db.test.n_msg_send != nsend || (!refused && _db.send);
    if (refused && !again) {
        again = ams_sendtest::ParkRefused();
        _db.test.n_writer_park += !again;
    }
    if (again) {
        algo_lib::_db.next_loop = algo_lib::_db.clock;
    }
}

void ams_sendtest::SendMsg() {
    if (_db.test.n_msg_send < _db.test.n_msg_limit) {
        if (_db.test.n_msg_send == 1 && i32(_db.nsync) < child_N()) {
            _db.nsync=0;
            ind_beg(ams_sendtest::_db_child_curs,child,ams_sendtest::_db) {
                // each child is registered on the lane it reads: its own in unicast mode, else the
                // shared one
                ams::Shmember *reader = FindReadShmember(*child.p_shm,child.proc_id);
                vrfy_(reader);
                _db.nsync += reader->offset == child.p_shm->c_shmhdr->woff;
            }ind_end;
            if (i32(_db.nsync) == child_N()) {
                prlog("all children started up");
                // measure the rate from here, so a child's startup is not charged to the send
                _db.test.send_begin_tsc = algo::get_cycles();
            }
        } else if (!(_db.cmdline.blocking || ams_sendtest::RoomQ())) {
            // no room on a lane: the message is not built, and the next pass asks again
            _db.test.n_write_wait++;
            if (_db.cmdline.channel && ams_sendtest::LimitRefusedQ()) {
                _db.test.n_limit_wait++;
            }
        } else {
            tempstr text;
            text << "parent message #"<<_db.test.n_msg_send<<" ";
            // The length hashes the message number, so a refused send retries the same message; a
            // fresh draw would skew the byte rate under backpressure.
            int range = ams_sendtest::_db.cmdline.msgsize_max - ams_sendtest::_db.cmdline.msgsize_min;
            int msglen = ams_sendtest::_db.cmdline.msgsize_min + i32((_db.test.n_msg_send * u64(2654435761u)) % u64(range));
            // Pad in one allocation: a per-character append would dominate the loop at board sizes
            // and the throughput would measure message building
            int pad = msglen - ch_N(text);
            if (pad > 0) {
                memset(ch_AllocN(text, pad).elems, 'z', size_t(pad));
            }
            // -blocking emulates a blocking send: wait for ring budget, then use the non-blocking
            // zero-copy FmtShm.  Without it a full ring drops the message and bumps n_write_wait.
            if (_db.cmdline.blocking) {
                lib_ams::WaitBudget(*ams_sendtest::_db.c_out, true);
            }
            bool sent = ams_sendtest::SendText(text);
            if (sent) {
                _db.test.n_msg_send++;
                _db.test.n_byte_send += u64(msglen);
                if (_db.test.n_msg_send == _db.test.n_msg_limit) {
                    _db.test.send_end_tsc = algo::get_cycles();
                    bh_timehook_Remove(_db.test.h_write);
                    _db.send = false;
                    // The parent's work ends with its last message: a parked writer's wake FIFO
                    // stays armed until the lane closes, so an idle loop would run on.
                    algo_lib::ReqExitMainLoop();
                    UpdateBudget(*ams_sendtest::_db.c_out);
                    prlog("parent: wrote all "<<_db.test.n_msg_limit<<" messages"
                          <<", wlimit updates: "<<ams_sendtest::_db.c_out->n_wlim_update
                          <<", offset "<<ams_sendtest::_db.c_out->c_shmhdr->woff
                          <<", budget "<<GetBudget(*ams_sendtest::_db.c_out));
                }
            } else {
                _db.test.n_write_wait++;
            }
        }
    }
}

// -----------------------------------------------------------------------------

// State this process's verdict as one report row on _db.report.  SHM is the lane it
// wrote or read, ISPARENT says which, CHILD_OK is whether every child exited zero
// (meaningless in a child).  The verdict names the work: the parent sent every message
// and every child exited zero; a child received every message and its read offset
// accounts for all of them, so a stall fails and -timeout is a liveness check.
static void FillReport(lib_ams::FShm &shm, bool isparent, bool child_ok) {
    report::ams_sendtest &report = ams_sendtest::_db.report;
    ams_sendtest::FTest &test = ams_sendtest::_db.test;
    report.proc << lib_ams::_db.proc_id;
    report.n_msg = test.n_msg_limit;
    report.n_msg_send = test.n_msg_send;
    report.n_msg_recv = test.n_msg_recv;
    report.n_write_wait = test.n_write_wait;
    report.n_limit_wait = test.n_limit_wait;
    report.n_writer_park = test.n_writer_park;
    report.woff = shm.c_shmhdr ? shm.c_shmhdr->woff : 0;
    report.roff = shm.c_reader ? shm.c_reader->offset : 0;
    double avg_clock = double(test.sum_recv_latency) / double(u64_Max(test.n_msg_recv,1));
    report.latency_ns = avg_clock * algo_lib::_db.clocks_to_ns;
    // an average hides a slow wake, so a child also reports the median and 99th percentile
    algo::aryptr<u64> latency = recv_latency_ns_Getary(test);
    std::sort(latency.elems, latency.elems + latency.n_elems);
    report.p50_ns = latency.n_elems > 0 ? latency[latency.n_elems / 2] : 0;
    report.p99_ns = latency.n_elems > 0 ? latency[latency.n_elems * 99 / 100] : 0;
    if (isparent) {
        report.success = child_ok && test.n_msg_send == test.n_msg_limit;
        // The send rate runs from when every child had consumed the first message to the last
        // send, counting one copy of each payload
        report.send_s = double(test.send_end_tsc - test.send_begin_tsc) * algo_lib::_db.clocks_to_ns / 1e9;
        if (report.send_s > 0) {
            report.msg_per_s = double(test.n_msg_send) / report.send_s;
            report.mb_per_s = double(test.n_byte_send) / report.send_s / 1e6;
        }
    } else {
        report.success = test.n_msg_recv == test.n_msg_limit && report.roff == test.off_recv;
    }
}

// -----------------------------------------------------------------------------

void ams_sendtest::Main() {
    ams::ProcId parent_proc = lib_ams::MakeProcId(ams_Proctype_ams_sendtest,0,0);
    ams::ProcId my_id = lib_ams::MakeProcId(ams_Proctype_ams_sendtest,0,_db.cmdline.id);
    prlog("start of process id "<<my_id);
    i32_UpdateMax(_db.cmdline.msgsize_max, _db.cmdline.msgsize_min+1);
    // In board mode the ring carries references and the board holds payloads; the board body bounds
    // the lag readers may build, and -board_chunkref bounds one stopped reader.
    lib_ams::_db.board_max_chunkref = _db.cmdline.board_chunkref;
    lib_ams::_db.max_msg_size = _db.cmdline.board ? 4096 : _db.cmdline.msgsize_max + 64;
    _db.test.n_msg_limit = _db.cmdline.nmsg;
    // a board message travels as a reference on the board's own path, which writes on no
    // channel, so the modes do not combine
    vrfy(!(_db.cmdline.channel && _db.cmdline.board), "ams_sendtest: -channel does not combine with -board");
    // a window no larger than a message would refuse it forever, so refuse the run
    vrfy(!_db.cmdline.channel || u64(_db.cmdline.channel_window) > u64(lib_ams::_db.max_msg_size)
         , tempstr() << "ams_sendtest.badwindow"
         << Keyval("channel_window", _db.cmdline.channel_window)
         << Keyval("max_msg_size", lib_ams::_db.max_msg_size)
         << Keyval("comment", "a channel window must exceed the ring's largest message"));
    // the board refuses a message longer than one chunk and the writer would retry it until
    // -timeout, so refuse the run
    vrfy(!_db.cmdline.board || u64(_db.cmdline.msgsize_max) + 64 <= u64(_db.cmdline.chunk_size)
         , tempstr() << "ams_sendtest.badchunk"
         << Keyval("chunk_size", _db.cmdline.chunk_size)
         << Keyval("msgsize_max", _db.cmdline.msgsize_max)
         << Keyval("comment", "a board chunk must hold the largest message"));
    // a parked writer is woken by a reader's wakeup, which polling mode never sends; a
    // blocking send waits in place and never parks
    vrfy(!_db.cmdline.parkwrite || (_db.cmdline.signaled && !_db.cmdline.blocking && !_db.cmdline.board)
         , "ams_sendtest: -parkwrite needs -signaled, and does not combine with -blocking or -board");
    bool isparent = procidx_Get(my_id) == 0;
    if (isparent) {// parent
        if (ams_sendtest::_db.cmdline.file_prefix == "") {
            ams_sendtest::_db.cmdline.file_prefix << "ams_sendtest_" << algo_lib::GetHostPid();
        }
    } else {
        vrfy(ams_sendtest::_db.cmdline.file_prefix != "", "file_prefix must be specified in child mode");
    }
    lib_ams::SetDfltShmSize(_db.cmdline.bufsize);

    ams::Procspec spec;
    spec.id << my_id;
    spec.prefix = ams_sendtest::_db.cmdline.file_prefix;
    lib_ams::InitProcspec(spec);
    if (_db.cmdline.signaled) {
        lib_ams::SetSignaledMode(true);
    }
    // a platform with no wake backend leaves signaled mode off, and a parked writer would
    // sleep out the time limit
    vrfy(!_db.cmdline.parkwrite || lib_ams::_db.signaled
         , tempstr() << "ams_sendtest.nowake"
         << Keyval("comment", "-parkwrite needs the FIFO wake, which this platform lacks"));

    // log0: output for the root process.  In unicast mode every reader gets its own lane (grpidx
    // names it), as a real fan-out does; a shared ring costs one write however many read it.
    int mygrp = _db.cmdline.uc && !isparent ? procidx_Get(my_id) - 1 : 0;
    lib_ams::FShm &log0=GetOrCreateShm(ams::GrpId(parent_proc, ams_Grptype_log,mygrp));

    // open shms
    if (isparent) {
        ams_sendtest::_db.c_out=&log0;

        vrfy_(lib_ams::ShmOpen(log0,ams_ShmFlags_write));

        // the board exists before the first child spawns, so no child opens a segment the parent
        // has not made
        lib_ams::FShm *board = _db.cmdline.board ? lib_ams::BoardCreate(u64(_db.cmdline.board_bufsize), u32(_db.cmdline.chunk_size)) : NULL;
        vrfy(board || !_db.cmdline.board, "ams_sendtest: cannot create the message board");

        // add readers
        for (int i=0; i<_db.cmdline.nchild; i++) {
            ams_sendtest::FChild &child = ams_sendtest::child_Alloc();
            child.proc_id = lib_ams::MakeProcId(ams_Proctype_ams_sendtest, 0,i+1);
            prlog("adding read shmember "<<child.proc_id);
            // shared mode registers every child on the one lane; unicast mode opens a lane per child
            child.p_shm = &log0;
            if (_db.cmdline.uc) {
                child.p_shm = &GetOrCreateShm(ams::GrpId(parent_proc, ams_Grptype_log, i));
                vrfy_(lib_ams::ShmOpen(*child.p_shm, ams_ShmFlags_write));
            }
            lib_ams::AddReadShmember(*child.p_shm,child.proc_id);
            // the parent opens each child's channel first, and the child finds the slot by key
            if (_db.cmdline.channel) {
                child.c_channel = lib_ams::ChannelOpen(*child.p_shm, u64(procidx_Get(child.proc_id)));
                child.c_base = lib_ams::ChannelOpen(*child.p_shm, 0);
                vrfy(child.c_channel, tempstr() << "ams_sendtest: no free channel slot" << Keyval("shm", child.p_shm->grp_id));
            }

            vrfy_(algo_lib::_db.argc);
            vrfy_(algo_lib::_db.argv[0]);
            child.child_path = algo_lib::_db.argv[0];
            child.child_cmd.file_prefix = ams_sendtest::_db.cmdline.file_prefix;
            child.child_cmd.id = procidx_Get(child.proc_id);
            child.child_cmd.nmsg = _db.cmdline.nmsg;
            child.child_cmd.recvdelay_ns = _db.cmdline.recvdelay_ns;
            child.child_cmd.senddelay_ns = _db.cmdline.senddelay_ns;
            child.child_cmd.timeout = _db.cmdline.timeout;
            child.child_cmd.bufsize = _db.cmdline.bufsize;
            child.child_cmd.msgsize_max = _db.cmdline.msgsize_max;
            child.child_cmd.msgsize_min = _db.cmdline.msgsize_min;
            child.child_cmd.signaled = _db.cmdline.signaled;
            child.child_cmd.board = _db.cmdline.board;
            child.child_cmd.board_chunkref = _db.cmdline.board_chunkref;
            child.child_cmd.board_bufsize = _db.cmdline.board_bufsize;
            child.child_cmd.chunk_size = _db.cmdline.chunk_size;
            child.child_cmd.slowreader = _db.cmdline.slowreader;
            child.child_cmd.uc = _db.cmdline.uc;
            child.child_cmd.nchild = _db.cmdline.nchild;
            child.child_cmd.channel = _db.cmdline.channel;
            child.child_cmd.channel_window = _db.cmdline.channel_window;
            child.child_cmd.parkwrite = _db.cmdline.parkwrite;
            prlog("spawning child "<<i+1);
            vrfy_(child_Start(child)==0);
        }
    } else {
        vrfy_(lib_ams::ShmOpen(log0,ams_ShmFlags_read));
        // hold the parent's board before the loop: a reference with no board mapped resolves to
        // nothing and counts as a bad reference
        if (_db.cmdline.board) {
            vrfy(lib_ams::BoardOpen(parent_proc), "ams_sendtest: cannot open the parent's message board");
        }
        // a child sets its channel's window before reading, so the parent's first message has
        // room; the limit then follows what the child has read
        if (_db.cmdline.channel) {
            _db.c_channel = lib_ams::ChannelOpen(log0, u64(_db.cmdline.id));
            vrfy(_db.c_channel, tempstr() << "ams_sendtest: cannot open channel" << Keyval("key", _db.cmdline.id));
            vrfy(lib_ams::ChannelSetWindow(*_db.c_channel, u64(_db.cmdline.channel_window))
                 , tempstr() << "ams_sendtest.badwindow"
                 << Keyval("channel_window", _db.cmdline.channel_window)
                 << Keyval("max_msg_size", log0.max_msg_size)
                 << Keyval("comment", "a channel window must exceed the ring's largest message"));
        }
        h_amsmsg_Set2(log0,log0,ReadParentMsg);
        vrfy(read_Get(log0.flags), "can't open log0 for reading");
    }
    // set time limit
    algo_lib::_db.limit = algo_lib::_db.clock + algo::ToSchedTime(_db.cmdline.timeout);
    // In park mode the parent sends from its step and nothing else wakes its loop; otherwise
    // a recurring timer sends one message per firing.
    if (isparent && _db.cmdline.parkwrite) {
        _db.send = true;
    } else if (isparent) {
        hook_Set0(_db.test.h_write, SendMsg);
        ThScheduleRecur(_db.test.h_write, algo::SchedTime(ams_sendtest::_db.cmdline.senddelay_ns / algo_lib::_db.clocks_to_ns));
    }
    prlog(lib_ams::_db.proc_id<<": entering main loop");
    ams_sendtest::MainLoop();// process events
    prlog(lib_ams::_db.proc_id<<": exit main loop");
    if (algo_lib::_db.cmdline.verbose) {
        algo_lib::Regx regx;
        Regx_ReadSql(regx,"%",true);
        lib_ams::DumpGrpTableVisual(regx);
    }
    // a child that fails its payload or offset checks exits non-zero, and the parent's
    // verdict covers the whole run, so read the status here
    bool child_ok = true;
    ind_beg(_db_child_curs,child,_db) {
        prlog("waiting for child "<<ind_curs(child).index+1);
        child_Wait(child);
        vrfy_(child.child_pid==0);
        child_ok = child_ok && child.child_status == 0;
        prlog("waiting for child "<<ind_curs(child).index+1
              <<": done"<<Keyval("status",child.child_status));
    }ind_end;
    // every channel must end with what the parent wrote on it read by its child, and never
    // more written than the child granted
    ind_beg(_db_child_curs,child,_db) {
        if (child.c_channel) {
            ams::Shmchannel &channel = *child.c_channel->c_slot;
            bool channel_ok = channel.nwrite == channel.nread && channel.nwrite <= channel.wlim
                && channel.reader == child.proc_id;
            if (!channel_ok) {
                prerr("ams_sendtest.channel_mismatch" << Keyval("channel", channel));
            }
            child_ok = child_ok && channel_ok;
        }
    }ind_end;
    if (isparent && _db.cmdline.channel) {
        algo_lib::Regx regx;
        Regx_ReadSql(regx,"%",true);
        lib_ams::PrintChannelTable(regx);
    }
    FillReport(log0,isparent,child_ok);
    if (!_db.report.success) {
        algo_lib::Regx regx;
        Regx_ReadSql(regx,"%",true);
        lib_ams::DumpGrpTableVisual(regx);
        algo_lib::_db.exit_code=1;
    }
    prlog(_db.report);
    // the parent created every segment (the board and a lane per child) and unlinks them
    // all; a child closes only its mapping
    if (isparent) {
        lib_ams::CloseAllShms();
    }
}
