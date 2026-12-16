// Copyright (C) 2025-2026 AlgoX2 Corp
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
// Target: lib_ams (lib) -- Library for AMS middleware, supporting file format & messaging
// Exceptions: NO
// Header: include/lib_ams.h
//

#pragma once
#include "include/algo.h"
#include "include/gen/lib_ams_gen.h"
#include "include/gen/lib_ams_gen.inl.h"

#define amslog(x) prlog(lib_ams::_db.proc_id<<": "<<x)
#define amscat(cat,x) prcat(cat,lib_ams::_db.proc_id<<": "<<x)


namespace lib_ams {
    typedef void (*MsgCb)(lib_ams::FShm &shm, ams::MsgHeader &msg);
    struct shm_c_shmember_curs {
        typedef ams::Shmember ChildType;
        lib_ams::FShm* shm;
        int limit;
        int index;
        shm_c_shmember_curs() { shm=NULL; index=0; }
    };
    struct shm_c_channel_curs {
        typedef ams::Shmchannel ChildType;
        lib_ams::FShm* shm;
        int index;
        shm_c_channel_curs() { shm=NULL; index=0; }
    };
}

// The metric subsystem's prototypes live in include/lib_ams_metric.h, so this
// section names the sources it takes prototypes from rather than taking all of
// them.  A source added to lib_ams and left out of this list gets no
// declaration, and its definition then fails -Werror=missing-declarations.
namespace lib_ams { // update-hdr srcfile:"(cpp/lib_ams/(board|bridge|channel|dump|fdin|lib|outmsg|shm|signal)\.cpp|include/lib_ams\.inl\.h)"
    // Dear human:
    //     Text from here to the closing curly brace was produced by scanning
    //     source files. Editing this text is futile.
    //     To refresh the contents of this section, run 'update-hdr'.
    //     To convert this section to a hand-written section, remove the word 'update-hdr' from namespace line.

    // -------------------------------------------------------------------
    // cpp/lib_ams/board.cpp
    //

    // Return the board of lane SHM's writer, or NULL when that process keeps none.
    // The lookup is by the writer's proc id (the lane's owner unless the row names
    // another, LaneWriter), and the answer is cached on the lane.  On a lane this
    // process reads and does not write, the board is opened here when not yet mapped;
    // the open fails until the writer has created its board.
    lib_ams::FShm *BoardOf(lib_ams::FShm &shm);

    // Return the chunk of BOARD whose bytes include address PTR, or NULL when PTR
    // lies outside the board's body.
    lib_ams::FChunk *ChunkOf(lib_ams::FShm &board, const void *ptr);

    // TRUE when address PTR lies in a board this process maps.  Other processes
    // read a shared board's bytes too, so a reader never writes there.
    bool BoardPtrQ(const void *ptr);

    // Give back one hold ChunkHold took on CHUNK.  A chunk nobody holds or
    // references any longer goes back to the board's free list.
    void ChunkRelease(lib_ams::FChunk &chunk);

    // Describe BOARD's mapped body as chunks of its chunk size, every one free, and
    // make it a board this process fills.  The count follows from the segment, so a
    // board of the default or a topology-sized length is described as it is.  The
    // chunks of each board join the process's chunk pool after those of the boards
    // described before it; a board already described stays.
    void BoardInitChunks(lib_ams::FShm &board);

    // Create this process's message board, a segment whose body holds at least BODY
    // bytes as chunks of CHUNK_SIZE bytes, and open it for writing.  Return NULL if
    // the segment cannot be made or the tmpfs cannot hold it.
    //
    // A chunk is the largest message the board carries and the unit a reader's lag
    // is charged in: a lane references at most board_max_chunkref chunks, so a
    // stopped reader holds that many and the rest of the board keeps turning over.
    // Size BODY for the burst all readers may be behind by, plus the chunks the
    // stopped readers hold.
    //
    // The segment is created by ShmCreate, which commits and locks its pages, so the
    // tmpfs answers here, where the caller can fall back.  A process in a topology
    // opens the board its supervisor creates and does not call this.
    lib_ams::FShm *BoardCreate(u64 body, u32 chunk_size);

    // Return the bytes a board segment takes to hold a body of BODY bytes as chunks
    // of CHUNK_SIZE: the header page and whole chunks, at least one.
    u64 BoardSize(u64 body, u32 chunk_size);

    // Create a message board as a private anonymous mapping of this process alone, of
    // BODY bytes as chunks of CHUNK_SIZE, and open it for writing.  INDEX is the
    // board's index among this process's boards; index 0 is the one readers open
    // (BoardOpen), so a private board beside a shared one takes another index.
    // Return NULL when the memory cannot be mapped.
    //
    // The board keeps the chunk arena, the allocation and the eviction, and gives up
    // the segment: no other process can open it, so a reference sent into it would
    // resolve to nothing.  The board says so on `privateq`, and a writer tests that
    // before sending a reference.  The mapping is populated at creation (BoardPopulate),
    // so the arena's first fill takes no page faults.
    lib_ams::FShm *BoardCreatePrivate(u64 body, u32 chunk_size, u32 index = 0);

    // Open process WRITER's message board for reading, so references arriving on
    // that writer's lanes resolve; open it before the first reference arrives.
    // Return NULL when the segment is missing.  The open costs a mapping: the board
    // takes no member slot, joins no poll list, and the reader never writes it.
    lib_ams::FShm *BoardOpen(ams::ProcId writer);

    // Return the offset of lane SHM's slowest reader: the least consume offset over
    // its members that read, the ring start when it has no members, and the write
    // offset when every member has left (ReaderLeave).  A message at or below it
    // has been read by every reader, so the writer may overwrite its bytes and free
    // its board chunk.  Each reader fences its loads of a message before it stores
    // the offset past it (cd_poll_read_Step); the fence here is the writer's half.
    u64 SlowestReaderOffset(lib_ams::FShm &shm);

    // Release what lane SHM's readers have finished with: every Chunkref whose
    // offset the slowest reader has reached gives its count back to its chunk and
    // leaves the table.  BoardSend calls it when it needs a row the table lacks.
    void BoardReap(lib_ams::FShm &shm);

    // Release every reference lane SHM holds on any chunk, and forget them.  Call
    // when the lane closes, since its readers' offsets stop moving.
    void ChunkrefReleaseAll(lib_ams::FShm &shm);

    // Forget BOARD's lanes and every lane's references into it, and the chunks of
    // every board this process fills.  Call when the board closes.  The chunk pool
    // spans the process's boards, so a process that fills several closes them
    // together.
    void BoardReset(lib_ams::FShm &board);

    // Reap every lane that references a chunk of BOARD, so each chunk whose last
    // reference its reader has passed returns to the free list.  A board's owner
    // that judges its chunks by how many are free calls this first, since a quiet
    // lane is otherwise reaped only on a send or when the free list runs dry.
    void BoardReapAll(lib_ams::FShm &board);

    // Take a free chunk of BOARD to fill, off the free list and emptied, or NULL
    // when none is free after reaping every lane that references the board.  The
    // caller holds the chunk by filling it; ChunkRelease with no references
    // outstanding frees it.  A module that fills several chunks at once takes them
    // here and reserves with ChunkAlloc; BoardAlloc is the one-chunk form.
    lib_ams::FChunk *ChunkTake(lib_ams::FShm &board);

    // Reserve LEN bytes at the end of CHUNK and return where to write them, or NULL
    // when the chunk has no room.  The reservation publishes nothing.  It is exactly
    // LEN bytes, so messages lie back to back and a datagram read into a chunk is a
    // run of messages the board can reference without moving a byte.
    void *ChunkAlloc(lib_ams::FChunk &chunk, int len);

    // Reserve LEN bytes of message space in BOARD and return where to write them, or
    // NULL when no chunk can take them.  The space is the next run of the chunk being
    // filled; a message that does not fit retires that chunk and starts a free one
    // (ChunkTake).  A message longer than a chunk is refused.  The reservation
    // publishes nothing: the caller formats the message in place and sends it with
    // BoardSend, or gives the space back with BoardTrim.
    void *BoardAlloc(lib_ams::FShm &board, int len);

    // Shorten the most recent reservation of BOARD, at PTR, to LEN bytes: ChunkTrim
    // on the chunk being filled, when PTR lies in it.
    void BoardTrim(lib_ams::FShm &board, void *ptr, int len);

    // Return TRUE when lane SHM references CHUNK already, so a further reference
    // into CHUNK on SHM pins no chunk the lane does not pin now.
    bool LaneRefQ(lib_ams::FShm &shm, lib_ams::FChunk &chunk);

    // Return how many chunks of BOARD its lanes reference, summed over the lanes.  A
    // chunk that two lanes reference counts twice, so the count bounds the pinned
    // chunks from above.
    u64 BoardPinN(lib_ams::FShm &board);

    // Return TRUE when lane SHM can take a reference to a message in CHUNK now: it
    // holds a Chunkref row for CHUNK or has room for one, and the ring has room for
    // the reference with nothing queued ahead of it.
    bool BoardRoomQ(lib_ams::FShm &shm, lib_ams::FChunk &chunk);

    // Make room on lane SHM for a reference to a message in CHUNK, and say whether
    // there is any: BoardRoomQ now, and after one reap when there is not.  A run of
    // messages out of one chunk pays for no reap.  Ask this of every lane a message
    // goes to before sending it to any, since a reader that missed one message of a
    // numbered stream has a gap it cannot ask to have filled.
    bool BoardMakeRoom(lib_ams::FShm &shm, lib_ams::FChunk &chunk);

    // Begin sending MSG, a message in a chunk of this process's board, to lane SHM by
    // a reference message of REFLEN bytes.  Return the ring slot to format the
    // reference into, or NULL when MSG is not in the board, the board is private, the
    // lane references board_max_chunkref chunks and reaping frees none
    // (n_board_nochunkref), or the ring has no room.  The caller finishes with
    // BoardEndSend, so a module may carry a reference inside a message of its own.
    void *BoardBeginSend(lib_ams::FShm &shm, ams::MsgHeader &msg, int reflen);

    // Publish the reference that BoardBeginSend reserved PTR for on lane SHM,
    // REFLEN bytes long, and count it against CHUNK, the chunk the referenced
    // message lies in.  The chunk is charged right after the publish, so no reader
    // sees a reference to a chunk the writer thinks free.  A reader is done with the
    // payload when its lane offset passes the reference, recorded in the row's
    // `woffset`.
    void BoardEndSend(lib_ams::FShm &shm, lib_ams::FChunk &chunk, void *ptr, int reflen);

    // Send MSG, a message formatted into a chunk of this process's board, to lane
    // SHM: write an ams::BoardrefMsg naming it into the ring and count it against its
    // chunk.  Return TRUE when the reference was published.  Return FALSE when MSG is
    // not in the board, the lane references board_max_chunkref chunks and reaping
    // frees none, or the ring has no room.  The message stays in the board, and the
    // caller retries or gives its space back with BoardTrim.
    bool BoardSend(lib_ams::FShm &shm, ams::MsgHeader &msg);

    // Return the LENGTH bytes at board OFFSET on lane SHM's writer's board, or NULL
    // when they lie outside the board's body.  A module that carries several messages
    // under one reference walks them from here; BoardResolve resolves a single
    // message.  A lane whose writer's board is unmapped counts n_board_noboard; every
    // span resolved counts n_board_resolve.
    u8 *BoardSpan(lib_ams::FShm &shm, u64 offset, u32 length);

    // -------------------------------------------------------------------
    // cpp/lib_ams/bridge.cpp
    //

    // Find the lowest slot N for a new bridged process of PROCTYPE on NODEIDX.  N is
    // both the process index in the new ProcId and the grpidx of the bridge shms.
    // The caller's own slot is skipped, as is any slot whose shm pair already exists
    // locally, since a live bridge owns it.
    int NextBridgeSlot(ams::Proctype proctype, int nodeidx);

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
    bool CreateShmPair(ams::GrpId grp_in, ams::GrpId grp_out, ams::ProcId child_proc_id, ams::ProcId reader_proc_id, lib_ams::FShm *&shm_in, lib_ams::FShm *&shm_out, i64 size = 0, i32 maxmsg = 0);

    // Create the ring pair of a bridged user process CHILD_PROC_ID at GRPIDX (use
    // NextBridgeSlot to pick one), keyed by the child, and return whether both shm
    // files exist (CreateShmPair).  READER_PROC_ID is the parent that reads the
    // child's ring; the real reader's own AddReadShmember on open is then a dedup
    // no-op.  The caller opens the shms for its own reads and writes, or leaves
    // them for another process to open (e.g. lib_x2).
    // ignore:ptr_byref
    bool CreateBridgeShms(ams::ProcId child_proc_id, int grpidx, ams::ProcId reader_proc_id, lib_ams::FShm *&shm_in, lib_ams::FShm *&shm_out, i64 size = 0, i32 maxmsg = 0);

    // Return the -proc spec that initializes child CHILD_PROC_ID on a ring pair
    // that this process created (CreateShmPair).  The rings are named from the
    // child's side: it reads GRP_IN and writes GRP_OUT.  NICKNAME prefixes the
    // child's published metrics in place of the proc id.  The prefix is a path, the
    // segment directory and then the file prefix, so a child finds its rings from
    // the spec alone.
    ams::Procspec PairProcspec(ams::ProcId child_proc_id, ams::GrpId grp_in, ams::GrpId grp_out, algo::strptr nickname = algo::strptr());

    // Return the -proc spec that initializes a bridged child with CHILD_PROC_ID at
    // GRPIDX.  The child's rings are named from its own side: it reads `in`, the
    // parent's BridgeOutGrp, and writes `out`, the parent's BridgeInGrp.  NICKNAME,
    // the child's human-facing name, prefixes its published metrics in place of the
    // proc id.  A caller with more to tell the child sets those fields before
    // printing the spec.  The prefix is a path, so a child finds its rings from the
    // spec alone, as a Python or Rust child has no algo_lib::ShmDir to ask.
    ams::Procspec ChildProcspec(ams::ProcId child_proc_id, int grpidx, algo::strptr nickname = algo::strptr());

    // Format the value of a `-proc:` argument that initializes a bridged child with
    // CHILD_PROC_ID at GRPIDX under NICKNAME, and return it (ChildProcspec).
    tempstr ChildProcStr(ams::ProcId child_proc_id, int grpidx, algo::strptr nickname = algo::strptr());

    // -------------------------------------------------------------------
    // cpp/lib_ams/channel.cpp
    //

    // Return slot I of the channel table in the control page HDR, or NULL past the
    // table's end.  MAX_SHMEMBER and MAX_CHANNEL are the table sizes the caller read
    // from HDR once and checked (ShmGeometryQ), so a writer that rewrites the header
    // later moves no slot past the tables.  A tool that maps a segment without opening
    // it reads the table through this.  A slot whose key is 0 is free.
    ams::Shmchannel *HdrChannelFind(ams::Shmhdr &hdr, u32 max_shmember, u32 max_channel, int i);

    // Return slot I of the channel table of SHM, or NULL past the table's end or when
    // the segment is not mapped.  The table sizes are the ones ShmMap read.
    ams::Shmchannel *channel_Find(lib_ams::FShm &shm, int i);

    // Return this process's handle on the channel of ring SHM keyed KEY, or NULL when
    // the ring has no slot for KEY.  Key 0 is the base channel, the ring as a whole,
    // which needs no slot.  The writer and its reader may each open a keyed channel
    // first.  A new channel has written and read nothing and has no room until its
    // reader sets a window or grants some.  ShmClose deletes the handle with the
    // mapping.
    lib_ams::FChannel *ChannelOpen(lib_ams::FShm &shm, u64 key);

    // Park the writer on CHANNEL waiting for budget for EXTRA more bytes, as
    // ParkWriter parks it on a ring, and return true when the ring's budget and the
    // channel's room both have it after all (HasBudgetQ).
    bool ParkWriter(lib_ams::FChannel &channel, u32 extra = 0);

    // Return true when a message of EXTRA more bytes may be written on CHANNEL now:
    // the ring has budget for it, and a keyed channel has room under its limit.
    bool HasBudgetQ(lib_ams::FChannel &channel, u32 extra = 0);

    // Begin writing a message of LENGTH bytes on CHANNEL, non-blocking: return the
    // write pointer, or NULL when the channel's limit or the ring refuses it now.  A
    // refusing channel parks the writer in signaled mode, so the reader's next raise
    // wakes the process.  The retry is the caller's.
    void *BeginWrite(lib_ams::FChannel &channel, i32 length);

    // Count NBYTE bytes on CHANNEL as written, as its writer, with no message of the
    // channel's own.  A writer charges what a message commits the channel's flow to
    // when the message travels on another channel or carries several flows.  The
    // reader counts the same bytes with ChannelRead.  The base channel counts nothing.
    void ChannelCharge(lib_ams::FChannel &channel, u64 nbyte);

    // Finish the message of LEN bytes begun at PTR on CHANNEL: publish it to the ring
    // and count it on the channel.
    void EndWrite(lib_ams::FChannel &channel, void *ptr, i32 len);

    // Count NBYTE bytes this process read on CHANNEL, as the channel's reader.  On a
    // channel with a window the limit becomes the count plus the window.  A process
    // that is not the channel's reader counts nothing.
    void ChannelRead(lib_ams::FChannel &channel, u64 nbyte);

    // Count NBYTE bytes this process read on the channel of ring SHM keyed KEY, as the
    // channel's reader, for a message that names the channel it was charged to.  KEY 0
    // is the ring itself, which counts nothing here.  The count includes a message
    // whose request this process no longer holds.
    void ChannelReadKey(lib_ams::FShm &shm, u64 key, u64 nbyte);

    // Make CHANNEL's limit follow its read count by WINDOW bytes, as its reader, raise
    // the limit to that at once, and return true when the window was set.  WINDOW 0
    // leaves the limit to grants.  A window no larger than the ring's largest message
    // would refuse that message forever, since with everything read the room is
    // exactly the window.  So such a window is refused, as is one from a process that
    // is not the channel's reader, and the channel keeps its window.
    bool ChannelSetWindow(lib_ams::FChannel &channel, u64 window);

    // Raise CHANNEL's limit to WLIM by hand, as its reader, and return true when it
    // rose.  For a reader whose room is set by something other than what it has read,
    // such as records it holds until others release them.
    bool ChannelGrant(lib_ams::FChannel &channel, u64 wlim);

    // Count as read, on every channel of ring SHM whose reader is PROC_ID, the bytes written that the
    // reader never read, and raise each limit by as much, so the channel keeps the room it would have
    // had once they drained.  A reader incarnation that dies leaves them unread, and the next one
    // rejoins the ring past them (ReaderJoin), so without the skip nread never meets nwrite again and
    // a channel full at the death stays full.  The skip is exact once the writer has stopped
    // charging the dead reader's channels: a message published before the join and charged after
    // it is skipped uncounted, and leaves the channel that many bytes short.  A writer that stops
    // writing to a reader as soon as it learns of the death, before the new incarnation starts,
    // closes that window.
    void ChannelSkip(lib_ams::FShm &shm, ams::ProcId proc_id);

    // Step the channel cursor CURS to the next slot.
    void shm_c_channel_curs_Next(shm_c_channel_curs &curs);

    // Start the channel cursor CURS at the first slot of the table of ring PARENT.
    void shm_c_channel_curs_Reset(shm_c_channel_curs &curs, lib_ams::FShm &parent);

    // Return true while CURS stands on a claimed slot.  The claimed slots are a
    // prefix of the table, so the walk ends at the first free slot or the table's end.
    bool shm_c_channel_curs_ValidQ(shm_c_channel_curs &curs);

    // Return the slot CURS stands on.
    ams::Shmchannel& shm_c_channel_curs_Access(shm_c_channel_curs &curs);

    // -------------------------------------------------------------------
    // cpp/lib_ams/dump.cpp
    //

    // Add the group table's columns to TBL: the group, its type, and one column per
    // process of this node, which holds that process's membership of the group.
    void GrpTableCols(algo_lib::FTxttbl &tbl);

    // Add one row per mapped ring matching REGX to TBL, of type ring: for each
    // process of the node, R when it reads the ring -- green while its heartbeat is
    // fresh, red once stale -- with the bytes it lags the writer by when that is more
    // than a few, and W when it writes the ring.
    void GrpTableRings(algo_lib::FTxttbl &tbl, algo_lib::Regx &regx);

    // Add one row to TBL per shm channel of each mapped ring matching REGX: the ring,
    // the channel's key and reader, the bytes written and read, its limit and window,
    // the room the writer has left, and the bytes written and not yet read.
    void ChannelTable(algo_lib::FTxttbl &tbl, algo_lib::Regx &regx);

    // Print the shm channels of this node's rings matching REGX as a table, when
    // there are any.  Both group-table dumps end with it.
    void PrintChannelTable(algo_lib::Regx &regx);

    // Print the group table of this node's rings matching REGX, for a process that
    // knows no fabric group; lib_x2::DumpGrpTableVisual adds those.  The shm channels
    // of those rings follow in a table of their own, when there are any.
    void DumpGrpTableVisual(algo_lib::Regx &regx);

    // Print message MSG to string OUT according to format FMT.  FMT.STRIP outer
    // layers are stripped.  An envelope, whose msgtype says strip:Always, yields what
    // it nests in every format.  A message whose msgtype says strip:Decode yields what
    // it nests or the bytes it carries only under FMT.PRETTY; ssim and bin output
    // print it whole.  With FMT.FORMAT bin, the message left after stripping prints
    // whole as binary; otherwise as text.  FMT.PRETTY prints each nested message and
    // byte payload on its own indented line, cut to the payload limit.  FMT.SHOWLEN
    // includes the message length.  amc generates the printer from the schema.
    void PrintMsg(algo::MsgFmt &fmt, ams::MsgHeader &msg, cstring &out);

    // Print MSG, the PAYLOAD of lane SHM, to the ams logcat in pretty format.  Call
    // when the ams logcat is enabled.  Heartbeats (msgtype heartbeat:Y) are skipped
    // unless verbose 2 is on.
    void TraceMsg(algo_lib::FLogcat *logcat, lib_ams::FShm &shm, ams::MsgHeader *payload);
    tempstr ToString(ams::MsgHeader &msg);

    // Convert message MSG to a string for debugging; some information is lost for
    // readability.
    tempstr ToDbgString(ams::MsgHeader &msg);

    // -------------------------------------------------------------------
    // cpp/lib_ams/fdin.cpp
    //

    // Inline step, input band, every pass while the stdin reader list holds a row:
    // read one newline-delimited line from stdin, parse it as an ams message, and
    // write one parsed ams.MsgHeader to the c_shm_stdin ring (prsup on a server, the
    // loopback on a stdio peer).  A line that parses as neither is wrapped in an
    // InputLineMsg.  A message written to the loopback is read back by cd_poll_read
    // later in the same pass.  A line whose target ring was never found is dropped,
    // counted in n_fdin_drop_notgt, and traced in verbose mode.
    //
    // Arming: the descriptor is registered with epoll edge-triggered and the iohook
    // callback is cd_fdin_read_Insert, so arriving bytes arm the step.
    // BeginReadStdin registers once, because one descriptor takes one registration.
    // Disarming: the buffer refill reaching EAGAIN removes the record.  A full target
    // ring removes it as backpressure: the parse succeeded, WriteMsg found no budget,
    // n_fdin_pushback is incremented, and the line stays in the buffer unparsed.
    // Quantum: one line and one reader record per pass, so a stdio peer moves one
    // message per main-loop pass.  It is a control path, not a data path.
    // The waker after a pushback is UpdateBudget, which re-arms every stdin reader
    // when the write limit of any ring this process writes advances.  No timer calls
    // it, so a process with a silent stdin and nothing else to write stays stopped
    // until a byte arrives.
    //     (user-implemented function, prototype is in amc-generated header)
    // void cd_fdin_read_Step(); // dmmeta.fstep:lib_ams.FDb.cd_fdin_read

    // Armed step, work band, while the cd_fdin_eof list holds rows: read the stdin
    // reader record whose buffer will carry no further message and delete it.  Write
    // an ams.TerminateMsg to the c_shm_stdin ring and drop the loopback ring from the
    // poll list.  Once both are gone, MainLoop has no input source from the stdio
    // path, and an app with no other shm peers exits naturally.
    //
    // Arming: the generated buffer code inserts the record into cd_fdin_eof from
    // cd_fdin_read_Step when the buffer holds no complete message and the descriptor
    // is at end of file.  This step runs before cd_fdin_read in the pass, so the end
    // is serviced a pass after the one that saw it.  A process launched over a pipe
    // its parent holds open sets exit_on_fdin_eof and calls _exit here, because the
    // end of its stdin means its parent is gone.  Deleting the record closes its
    // descriptor and withdraws the epoll registration (fildes_Cleanup).
    // void cd_fdin_eof_Step(); // dmmeta.fstep:lib_ams.FDb.cd_fdin_eof

    // Begin reading ams control messages from stdin.  lib_ams::Init takes it for a
    // stdio peer, and an interactive process takes it when it opens its shms.  Stdin
    // is one descriptor with one epoll registration, so the second caller joins the
    // reader the first one made.  A call after stdin's end (_db.stdin_eof) does nothing,
    // because cd_fdin_eof_Step closed descriptor 0 and the number may now name another file.
    void BeginReadStdin();

    // -------------------------------------------------------------------
    // cpp/lib_ams/lib.cpp
    //

    // Initialize the library as the process SPEC describes, with MSG_CB receiving
    // every message read, and return whether it could.  SPEC's id is a proc key,
    // `[<cluster>.]<proctype>-<node>-<proc>`, and its last part is the proc id.  The
    // fields SPEC sets decide the role:
    // id alone                a stdio peer: messages parsed from stdin reach MSG_CB
    // through a loopback ring; no shm namespace
    // id and prefix           a server: PREFIX names the shm files it creates, and
    // stale unlocked ones are cleaned on first call
    // id, prefix, in and out  a bridged child: open the existing ring pair, reading
    // IN and writing OUT; PREFIX identifies the server
    // NICK, when set, prefixes published metrics in place of the proc id.  The
    // connection keys, gw and shadow, belong to the client library.
    bool InitProcspec(ams::Procspec &spec, lib_ams::MsgCb msg_cb = NULL);

    // Initialize the library from PROC_STR, the value of a -proc argument, with
    // MSG_CB receiving every message read, and return whether it could.  PROC_STR is
    // read as an ams.Procspec (InitProcspec says what each field does); a string that
    // does not parse is reported and refused.
    bool Init(algo::strptr proc_str, lib_ams::MsgCb msg_cb = NULL);
    void Uninit();

    // Emit message MSG: write it to the output shm in shm mode, print it as text in
    // stdio mode.
    void EmitMsg(ams::MsgHeader &msg);

    // Notify lib_ams that process PID has exited with STATUS.  Clear the pid in any
    // FProc record matching PID and return that record, if any.  PID is the dead
    // child's pid as this process waited on it, and HOST_PID is its host pid, the one
    // it wrote into the shm segments.  For each shm in the database:
    // - If HOST_PID was the writer, clear writer_pid and wake the ring's parked
    // readers, whose wakeup the writer may have died owing.  If this process
    // reads the shm, set the eof flag on its shmhdr so cd_poll_read_Step removes
    // it from the poll loop once the remaining messages drain.
    // - If HOST_PID was a reader, clear that shmember's pid so the writer's budget
    // no longer waits on it.
    //
    // The number of this process's cgroup members that the kernel's out-of-memory killer
    // ended, global OOMs included (oom_kill of the cgroup v2 memory.events), or -1 when
    // the host has no such file (the mac fabric, a cgroup v1 kernel).
    i64 OomKillCount();

    // Keep the core that the death of host pid PID left: the crash handler wrote it in
    // INITDIR/<pid>.core/ (algo::SetupFatalSignals), and a relay moved the directory to its own
    // pid (ReaperRelay).  Move the file to INITDIR/core.<NAME>, which replaces the core an earlier
    // incarnation of NAME left, and remove the directory, so the instance keeps one core per name.
    // Return the kept core's name relative to INITDIR; empty when PID left none.  A NAME that is
    // empty or holds a slash keeps the directory as written, and the return names the directory.
    // The handler makes the directory before the kernel decides to write a core (ASan's one-byte
    // limit and an absolute core_pattern write none there), so a directory with no file is removed
    // and names nothing.
    // The directory names the core by the host pid, so a pid namespace (a nested node's) and the
    // file name core_pattern gives it change nothing; an absolute or piped core_pattern writes no
    // core here.
    tempstr KeepCore(strptr initdir, int pid, strptr name);

    // Classify the wait STATUS of child PID into BY, the actor that ended it, and REASON, plus the
    // first line of INITDIR/<pid>.fatal that a fail-stop leaves.  The reap that calls it removes
    // the file after its records, so a later pid of that number reads no stale cause.  A SIGKILL is the out-of-memory killer's
    // (by:oom) when COUNT (OomKillCount) exceeds BASE, the kills already given to deaths, and the
    // caller adds the kill it takes to BASE; -1 names none.  So N kills label at most N deaths, and
    // a kill that no death reports (a grandchild's) labels at most the next SIGKILL.
    // A death by signal names CORE, the name KeepCore returned for the core it kept, relative to INITDIR.
    void DeathCause(strptr initdir, int pid, int status, i64 count, i64 base, strptr core, cstring &by, cstring &reason);

    // A segment's name belongs to the proc its grp id names, and only that proc's
    // death retires the name (ShmRetire, which leaves a tombstone for a late reader).
    // So the unlink is scoped to the segments the dead proc owns.  A writer of another proc's ring only clears writer_pid.  Unlinking every
    // segment the dead pid wrote would take the name from a bridged child that has not
    // yet opened its ring, and the child would report a startup failure from ENOENT.
    // A segment whose writer is gone and whose lock is free falls to the orphan sweep.
    // The dead proc leaves every ring it read (ReaderLeave), so a surviving writer
    // moves on, and a new incarnation rejoins at the write offset (ReaderJoin).
    lib_ams::FProc *ProcExit(int pid, int host_pid, int status);

    // Decline the message the hook is handling, so the poll step keeps the reader's
    // consume offset where it is and the next visit to the ring offers the message again.
    // The call names no ring: it acts on the head of cd_poll_read, which is the ring
    // being visited only while cd_poll_read_Step runs, so call it only from a hook.
    void UnreadMsg();

    // Set the segment size a ring this process creates gets by default: a body of at
    // least SIZE bytes for messages up to the process ceiling.
    void SetDfltShmSize(u32 size);

    // -------------------------------------------------------------------
    // cpp/lib_ams/outmsg.cpp
    //

    // Move SHM's queued messages into the ring, oldest first, stopping at the first
    // one the ring has no room for, which preserves the order.  BeginWrite calls this
    // before any reservation, so a direct writer never overtakes the queue; the
    // reservation here is the ring's own, ReserveWrite.
    void OutmsgFlush(lib_ams::FShm &shm);

    // Inline step, output band, every pass: write the queued messages of each ring that
    // holds any, oldest first, until the ring refuses one.  A drained ring leaves the list
    // and disarms.  A blocked ring goes to the back, so it delays only itself.  The list
    // length is sampled at entry, so a rotated ring is visited once per pass.
    //
    // Arming: EndWriteQueue arms the step when a message went to the queue; a ring with
    // room is written in place.  A ring whose reader stopped keeps its queue, and the step
    // retries every pass with next_loop set to now.
    //
    // Every writer yields to the queue: BeginWrite writes a ring's queued messages before
    // it reserves, and refuses the reservation while any remain.  Otherwise a txn filling
    // its committer's ring would take each freed slot and starve a queued command.
    //
    // A message with no other retry belongs here: a command, its output, a startup stage
    // and its acknowledgement, a terminate request.  A message that another loop re-sends
    // does not, since its sender parks it with a re-ask deadline.
    //     (user-implemented function, prototype is in amc-generated header)
    // void zd_outshm_Step(); // dmmeta.fstep:lib_ams.FDb.zd_outshm

    // Reserve LENGTH bytes for a message on SHM and return where to build it, in the
    // ring when it has room and in a record when it does not.  The answer is never
    // NULL, so a caller formats without testing.  EndWriteQueue must follow, and the
    // two communicate through _db.c_cur_outmsg, so a format call may not begin another
    // before it ends.  A message longer than the ring's largest is always built in a
    // record, because queued on the ring it would stand at the head forever.
    // EndWriteQueue sends such a message by the board.
    void *BeginWriteQueue(lib_ams::FShm &shm, int length);

    // Finish the message BeginWriteQueue started at PTR, LEN bytes long: publish it to
    // SHM when it was built there, send it by the board when it is longer than the
    // ring's largest message, and otherwise put it at the back of the ring's queue and
    // arm the step that writes it.  Return false when the message is oversize and the
    // board cannot take it now; it is dropped and counted in n_outmsg_oversize_drop.
    bool EndWriteQueue(lib_ams::FShm &shm, void *ptr, int len);

    // Write MSG to SHM, queued: into the ring when it has room and nothing waits ahead
    // of it, otherwise onto the ring's queue, which zd_outshm writes as budget appears.
    // Use it for a message with no retry of its own, such as a command and its answer,
    // where a drop leaves a requester waiting out its deadline.  Return false when MSG
    // is oversize and the board cannot take it now, which EndWriteQueue counts.
    bool WriteMsgQueue(lib_ams::FShm &shm, ams::MsgHeader &msg);

    // -------------------------------------------------------------------
    // cpp/lib_ams/shm.cpp
    //

    // Return the free bytes on the filesystem under the segment directory
    // (algo_lib::ShmDir), or INT64_MAX on statvfs failure, which callers read as no
    // limit, so a chroot without the directory does not fail them.
    i64 GetShmAvail();

    // Return the size in bytes of the filesystem under the segment directory, or 0
    // when statvfs cannot answer, so a reserve derived from it is zero.
    i64 GetShmTotal();

    // Return the path of the segment file FILENAME: the segment directory, then the
    // name.  Every segment is a file there on every platform.  A FILENAME that is
    // already a path is its own answer, which is how a bridged child reads a file
    // prefix that names the directory too (ChildProcStr).
    algo::tempstr ShmPath(algo::strptr filename);

    // Return the bytes the segment of GRP_ID already occupies on the tmpfs, or zero
    // when it does not exist yet; lib_x2's open reads a nonzero answer as a board the
    // supervisor placed.  It counts the space consumed (st_blocks) rather than the size
    // declared, because a fresh tmpfs segment stands at its full length while holding
    // almost no blocks.
    i64 ShmExistingSize(ams::GrpId grp_id);

    // Return TRUE when the segment of group GRP_ID exists on this node's tmpfs,
    // whoever made it and whether or not this process has opened it.
    bool ShmExistsQ(ams::GrpId grp_id);

    // Populate this process's page tables over the whole of board SHM, so no store or
    // read into the board takes a page fault later.  FLAGS are the open's: a writer
    // populates for stores, a reader, whose mapping is read-only, for loads.
    // Committing fills the tmpfs and
    // leaves each mapping process a minor fault on every 4K page; a txn filling a 6 GB
    // board took about 600K faults inside the pass that reads the fabric.  This call
    // moves them to startup.  A private board (BoardCreatePrivate) has no file but the
    // same first-touch cost: a txn filling its 4.2 GB private board took ~590K
    // faults/s over its first three benchmark runs, so it is populated too.  A
    // kernel that refuses the advice leaves the board to fault on first touch, counted
    // in n_board_unpopulated and logged at verbose level.
    void BoardPopulate(lib_ams::FShm &shm, ams::ShmFlags flags);

    // Open the segment file at PATH for reading, for a tool that inspects a ring, and return the
    // descriptor, or -1 when the open fails or the file is not the effective user's own segment
    // (OwnSegmentQ), the test ShmMap and the sweep apply.  The tool trusts the header it maps, so a
    // file another account placed under a segment's name is refused, root's tool included: inspect
    // a cluster as the account that runs it.  The open neither follows a link nor waits on a FIFO.
    int SegmentOpenRead(algo::strptr path);

    // Scan the segment directory for orphaned ams segments and unlink them.  A segment
    // is an orphan when no process holds its write lock and it is no longer being
    // created (OrphanSegmentQ): its writer crashed or was killed without unlinking,
    // or it was created but never claimed.  Orphans are collected during the walk and
    // unlinked after it, so the unlink does not mutate the directory Dir_curs is
    // iterating.  A file this account does not own, or that is no regular file, is left
    // alone (OwnSegmentQ), and the open neither follows a link nor waits on a FIFO.  The wake FIFOs whose rings are gone go after them (CleanOldWakeFifo).
    void CleanOldShmFiles();

    // Return TRUE if this process has segment SHM mapped.
    bool ShmMappedQ(lib_ams::FShm &shm);

    // Return the segment size that gives a ring a writable body of at least BODY
    // bytes while carrying messages of up to MAXMSG.  A segment is a control header
    // of whole pages, a power-of-two body that a message offset wraps inside, and one
    // message of linear overflow past the body, so a message near the top of the body
    // never straddles the end.  The size counts one header page; ShmCreate adds the
    // pages a ring's declared shm channels need (ShmControlSize).
    //
    // The body is floored at four messages.  A writer holds two messages back from the
    // slowest reader so it cannot lap that reader mid-message, so a body of two
    // leaves a writable span of zero and every send reports no budget forever, and a
    // body below two puts the write limit behind the reader.  Four leaves the ring
    // half its body to write into.
    u32 ShmSize(u32 body, u32 maxmsg);

    // Return the bytes the segment of a group of GRPTYPE takes for a body of BODY bytes and
    // messages of up to MAXMSG: a board's chunks (BoardSize), or a ring (ShmSize).
    i64 SegmentSize(ams::Grptype grptype, u64 body, u32 maxmsg);

    // Return whether HDR, the header of a segment another process created, describes a
    // layout inside the SIZE bytes this process mapped.  Every opener reads its geometry
    // from HDR.  A BOARD holds a header page and chunks of max_msg_size bytes.  A ring
    // holds the header, member and channel tables before datastart, then a power-of-two
    // body and one max_msg_size of overflow.
    bool ShmGeometryQ(ams::Shmhdr &hdr, i64 size, bool board);

    // Create (or open) shared memory for reading or writing as FLAGS say, and return
    // success.  The mapping holds no descriptor on return (ShmFdRelease); a later
    // ShmOpen for writing opens one to lock.
    bool ShmCreate(lib_ams::FShm &shm, ams::ShmFlags flags);

    // Return TRUE once a writer has mapped segment SHM: the writer stamps writer_pid when it takes
    // the write lock (ShmOpen), and its close leaves the stamp.  A supervisor holding an ended
    // bridge's rings reads its gateway's map this way: from the map on, the gateway's mapping outlives
    // the files, so the rings may go.  A reaper clears the stamp of a writer that died (ProcExit),
    // which reads as never mapped.
    bool ShmWriterMappedQ(lib_ams::FShm &shm);

    // Open shm for reading or writing (or both).  Opening for writing creates a
    // missing segment; otherwise it must exist from ShmCreate.  A successful return
    // means attached, and on a read it includes holding a slot in the segment's member
    // table, where the ring records how far this reader has consumed.  A reader with
    // no slot is delivered nothing and is invisible to the writer's budget, so such an
    // open fails.  A read open of a ring whose file is gone while its tombstone stands
    // (WriteTombstone) fails with no line and sets shm.retired: the ring's owner was
    // reaped, and the caller reads the ring as ended.  Each of three failures names
    // itself here:
    // - the segment is missing or unmappable, as when a child starts before its ring
    // exists or after it was unlinked with no tombstone (a read open never creates one);
    // - the member table has no slot for this reader, because the writer never
    // registered it or the table is full;
    // - another process holds the write lock, a live predecessor.
    bool ShmOpen(lib_ams::FShm &shm, ams::ShmFlags flags);

    // Update the budget for SHM and return TRUE if the WRITELIMIT was updated.
    // WRITELIMIT is the point beyond which no message can be written without
    // overwriting data that a read member has not consumed.  A board has no write
    // budget, since its space is tracked by chunk in the writer's own memory.  A limit
    // that advances re-arms every stdin reader a full ring stopped; it is their only
    // waker.  The re-arm waits while _db.expect_str is non-empty, and no code sets
    // that field, so the re-arm always runs.
    bool UpdateBudget(lib_ams::FShm &shm);

    // Return true when SHM can be written: it is open for writing and its control
    // header is mapped.  Every function that samples or charges the write budget reads
    // that header, so each asks this first.  ShmClose clears both conditions, and the
    // pointer matters: a closed ring keeps its shm table record and max_msg_size, so a
    // stale writer's message would pass a length check and reach a budget counter
    // through a null header, as a bridge ring released under a live connection does.
    bool WritableQ(lib_ams::FShm &shm);

    // Wait for write space in SHM and return TRUE if writing can proceed.  A success
    // guarantees room for a full max_msg_size message, since the ring reserves that
    // slack, so there is nothing to wait for per length (WriteMsg/BeginWrite reject
    // any oversize write).  With BLOCK false, sample the budget once, re-running
    // UpdateBudget.  With BLOCK true and no room, re-sample this ring's budget in a
    // tight loop until a reader drains it, so a blocking write never drops; the loop
    // rides no list and nothing else in this process runs while it spins.  Before it
    // spins it sends the wakeups the pass owes its peers (FlushWake).  A closed ring
    // returns FALSE at once in blocking mode too, since no reader can drain it.
    // Public so a caller can wait for room ahead of a zero-copy *_FmtShm.
    bool WaitBudget(lib_ams::FShm &shm, bool block);

    // Reserve LENGTH bytes at SHM's write offset and return where to build the
    // message, or NULL when the ring refuses the length or has no room now.  This is
    // the ring's own admission and the hot path of every write, so the budget check is
    // inlined.  On a miss the budget is re-sampled once through UpdateBudget, and in
    // signaled mode the writer then parks (ParkWriter) so a draining reader wakes it.
    // Still no room bumps nnobudget.  A too-big message returns NULL without touching the
    // counters, which live in the ring's header; a ring that is not writable has no header
    // to count in, so the process counts it in n_write_closed.  BeginWrite is what a writer
    // calls; it puts the ring's queued messages ahead of the reservation.
    void *ReserveWrite(lib_ams::FShm &shm, int length);

    // Begin writing a message of LENGTH bytes to SHM, non-blocking: return the write
    // pointer, or NULL when the ring cannot take the message now.  A ring may hold
    // messages an earlier writer queued because it was full (BeginWriteQueue).  A txn
    // keeps a committer's ring full while the committer reads slower than records
    // arrive, and a command relayed onto that ring would wait out the whole run if
    // record delivery reserved each freed slot.  So the queue is written first, the
    // reservation is refused while any of it remains, and a queued message is never
    // overtaken.
    void *BeginWrite(lib_ams::FShm &shm, int length);

    // Begin writing a message of LENGTH bytes, blocking until the ring has room.
    // WaitBudget busy-waits for a max_msg_size slot; BeginWrite then returns the write
    // pointer, or NULL for a too-big message.
    void *BeginWriteBlock(lib_ams::FShm &shm, int length);

    // Finish writing the message of length LEN and publish it: sfence so the payload
    // is visible before the woff store, then re-arm the reader's poll entry.  In
    // signaled mode, owe any reader parked on the ring a wakeup (WakeReader), which
    // the end of the pass sends.  A ring whose c_reader is this process's own slot is
    // a loopback, and its publish goes through the local wake path (UnparkReader),
    // since a same-process writer sends itself no wakeup and a parked loopback ring
    // would otherwise sit on the park list while polled.  UnparkReader also sets
    // next_loop, so the ring is polled before the loop sleeps.
    void EndWrite(lib_ams::FShm &shm, void *ptr, int len);

    // Write message MSG to SHM, non-blocking.  Return TRUE on success; FALSE when the
    // ring has no budget, and the caller decides whether to retry or discard.  A
    // message the ring cannot hold is copied into the writer's message board, and the
    // ring carries a reference to it.  The board path answers as the ring does (FALSE
    // when it cannot take the message, and the board space is given back), and a
    // writer with no board rejects an oversize message and counts n_board_noboard.
    bool WriteMsg(lib_ams::FShm &shm, ams::MsgHeader &msg);

    // Write message MSG to SHM, blocking until the ring has room: WaitBudget
    // busy-waits for a max_msg_size slot, then WriteMsg writes.  Fails only for a
    // too-big message or a closed ring.  Use only where dropping would be incorrect.
    bool WriteMsgBlock(lib_ams::FShm &shm, ams::MsgHeader &msg);
    //     (user-implemented function, prototype is in amc-generated header)
    // void shm_file_Cleanup(lib_ams::FShm &shm); // dmmeta.ffunc:lib_ams.FShm.shm_file.Cleanup

    // Retire the ring SHM, whose owner this process reaped (ProcExit): send the wakeups
    // owed on it, write its tombstone, then unlink its file and its wake FIFOs, and
    // forget the file name.  Mappings stay valid, so a reader that mapped the ring
    // earlier drains it to the eof ProcExit sets, and a reader that opens it later
    // finds the tombstone and reads it as ended (ShmOpen).  The tombstone goes before
    // the unlink, so no reader sees the file gone without it.  The creator unlinks the
    // tombstone when it closes the ring; another reaper leaves it to the wake
    // directory's sweep (CleanOldWakeFifo).
    void ShmRetire(lib_ams::FShm &shm);

    // Close shm: unmap the region, drop the fd, and unlink the file if this process
    // created it.  Send the wakeups the pass owes first, and clear the sleeping flag
    // if a reader was sleeping.  The record stays in the shm table, so the next
    // incarnation under the same grp reuses it.
    void ShmClose(lib_ams::FShm &shm);

    // Register PROC_ID as reader of shm SHM_ID starting at offset 0.  The writer
    // does this, and the change updates shared memory (shmhdr) and is at once visible
    // to clients.  The member table is fixed at creation, so registration can run out
    // of room.  The registered proc cannot see that: its own open finds no slot and
    // it reads a ring that never delivers.  So the writer reports the failure at the
    // moment it happens and names the table's size.
    ams::Shmember *AddReadShmember(lib_ams::FShm &shm, ams::ProcId proc_id);
    ams::Shmember *FindReadShmember(lib_ams::FShm &shm, ams::ProcId proc_id);

    // Take PROC_ID, a reader that died, off ring SHM: its slot stops holding the
    // writer back (SlowestReaderOffset) and the wake step skips it.  The slot stays in
    // the table, since live readers hold pointers into the table, and keeps its place
    // for the next incarnation (ReaderJoin).  A ring with no slot for PROC_ID is left
    // alone.  The reaper calls this; the writer sees the change at its next budget test.
    void ReaderLeave(lib_ams::FShm &shm, ams::ProcId proc_id);

    // Register PROC_ID as reader of ring SHM for a new incarnation: a slot a dead
    // incarnation left (ReaderLeave) rejoins at the ring's write offset with no
    // heartbeat yet, so the reader starts at the live position and the watchdog waits
    // for its first heartbeat, and the channels it reads count the skipped bytes as read
    // (ChannelSkip); a proc with no slot gets one (AddReadShmember).
    // Return the slot, or NULL when the table is full.
    ams::Shmember *ReaderJoin(lib_ams::FShm &shm, ams::ProcId proc_id);
    void CloseAllShms();

    // Return the current budget of SHM.  A ring that cannot be written has no budget:
    // zero, with no read through its released header.
    u64 GetBudget(lib_ams::FShm &shm);

    // Return whether SHM has room to write at least 2 messages, plus EXTRA,
    // re-sampling the current budget if needed.  A ring that cannot be written has no
    // room and no header to count in, so the process counts the miss in n_write_closed.
    bool HasBudgetQ(lib_ams::FShm &shm, u32 extra = 0);

    // Return a pointer to the next message of SHM when it is open for reading and a
    // message is available.  The writer copies a message in, fences, then stores woff
    // (EndWrite).  The reader mirrors it: load woff, fence, then read the header and
    // body.  A fence ahead of the load would leave the payload read unordered after
    // the woff read, and on a weakly ordered core (aarch64, where lfence is dmb ishld)
    // the reader could read the bytes the slot held before.  A reloaded woff equal to
    // the cached one announces nothing new, and the fence taken when it was cached
    // orders every read below it, so an idle ring skips the fence.
    ams::MsgHeader *PeekMsg(lib_ams::FShm &shm);

    // TRUE when PROC_ID names a process this process cannot trust to write well-formed messages, or
    // to leave a message alone once written: a user process (a tenant's userproc) or an external
    // client.  A module's ring is read in place; an untrusted writer's ring is read through CopyIn.
    bool UntrustedQ(ams::ProcId proc_id);

    // Give the LEN-byte message at the head of SHM back to its writer, and peek the
    // next one into c_cur_msg.  Every reader of a ring consumes through here: the
    // poll step after its handler, and a library that drains a ring of its own for
    // an answer it waits on.  In signaled mode the writer is owed a wakeup once half
    // the ring is free, because a writer woken for one message's room writes one
    // message and parks again.
    void ConsumeMsg(lib_ams::FShm &shm, u32 len);

    // Inline step, input band, every pass while the poll list holds a ring: read from each
    // ring on cd_poll_read up to the slot's burst of messages within its visit quantum, call
    // the ring's h_amsmsg hook on each message in place (a private copy when an untrusted process
    // writes the ring, CurPayload), and write the reader's consume offset in the member slot.
    // Every inbound ring of the process is on this one list.
    //
    // The offset advance is the whole write side: the writer's limit follows the slowest
    // reader's offset, and BoardReap frees a board chunk once the lane's slowest offset
    // passes its last reference.  An lfence between the hook and the offset store keeps
    // an aarch64 core from publishing the offset while the hook's loads are pending.
    //
    // Arming: ShmOpen inserts the ring on a successful read open.  EndWrite re-inserts a
    // loopback ring through UnparkReader.  A process that
    // bridges rings re-inserts a bridge's inbound ring itself.  Disarming: a ring at eof with a drained backlog leaves for good; a
    // ring this process writes itself leaves; in signaled mode an empty ring parks and
    // leaves until a wakeup; ShmClose removes it.  Other rings rotate to the back.
    //
    // Quantum: one walk of the list (length sampled at entry).  A visit takes up to
    // ams.Shmember.burst messages, default 10, while their payload bytes fit in
    // ams.Shmember.quantum, default 1 MB; it reads both once per visit and always takes the
    // first message.  The burst sets the visit for every lane up to 100 KB messages; the
    // quantum bounds a visit on a lane of megabyte payloads to the larger of the quantum
    // and the lane's largest message (`maxmsg`, or the largest board payload when the
    // writer has a board).  The ring's creator writes FShm.quantum into each new slot, and
    // `shm <slot> -update -burst:N -quantum:N` writes a slot on a running node.  A non-empty list
    // sets next_loop to now, so the process spins; signaled mode removes the spin (see
    // lib_ams.md).  A message the hook declines is retried by UnreadMsg: the one
    // backpressure primitive a handler has.
    //
    // The hook may close the ring it runs on, which unmaps the header and takes the ring
    // off the list mid-walk; a read through the ring after that touches unmapped memory.
    // So the walk re-checks the list's length, and c_shmhdr after the hook and before the
    // rotation; work added after the hook call keeps all three tests.
    //     (user-implemented function, prototype is in amc-generated header)
    // void cd_poll_read_Step(); // dmmeta.fstep:lib_ams.FDb.cd_poll_read

    // Return member slot I of SHM, or NULL past the live member count or the table size
    // that ShmMap read once.  The writer may raise the live count, so the mapped size
    // keeps the slot inside the table.
    ams::Shmember *shmember_Find(lib_ams::FShm &shm, int i);
    void shm_c_shmember_curs_Next(shm_c_shmember_curs &curs);
    void shm_c_shmember_curs_Reset(shm_c_shmember_curs &curs, lib_ams::FShm &parent);
    bool shm_c_shmember_curs_ValidQ(shm_c_shmember_curs &curs);
    ams::Shmember& shm_c_shmember_curs_Access(shm_c_shmember_curs &curs);

    // -------------------------------------------------------------------
    // cpp/lib_ams/signal.cpp
    //

    // This process was asked to stop.  One definition serves every spelling of the
    // request: an inbound ams.TerminateMsg addressed to this proc, the stdin EOF that
    // a parent's exit closes, and a routed SIGTERM or SIGINT.  Each calls it from the
    // main loop, since its flush and its hook allocate and write files, which a signal
    // handler may not do.  h_terminate is where a role says what stopping means.  The
    // default ends the main loop, which suits every process except a supervisor, whose
    // stop is the orderly shutdown of its node and whose own exit is the last step of it.
    void Terminate();

    // Install a handler for SIG that writes one byte to a pipe, so the disposition
    // runs from the main loop between two actions.  A handler runs at an arbitrary
    // instruction, and a disposition that allocates or moves a structure the main loop
    // also moves would leave a container reporting a lost member or an allocator
    // deadlocked against its own lock.  The pipe's read end is an iohook.
    //
    // No signal is blocked, since a blocked mask survives exec and a parent that
    // blocked SIGCHLD would hand every child the mask.  The first routed signal opens
    // the pipe, and one iohook reads it for all of them.  Routing is idempotent, and a
    // process that routes nothing keeps its dispositions.
    //
    // Routing is requested, since a registered iohook holds next_loop at the clock
    // through `giveup_time_Step`.  A process that ends by running out of inputs to
    // poll would never end, so only a process whose exit is its own decision may route.
    void RouteSignal(int sig);

    // Install this process's answer to SIGTERM and SIGINT, which its proctype
    // decides.  Call it once the proc id is known, since the proctype comes from it.
    // A process that owns its own stop gets a handler that ends its main loop.  A node's
    // drain sends SIGTERM to a userproc group leader as the polite stop, and the default
    // disposition would kill it mid-write.
    // A process that is not a module and sets h_terminate has both routed, so Terminate
    // runs the hook from the main loop.
    // A module of a node ignores both: Ctrl-C signals the whole foreground group, so
    // every module would exit while its supervisor is still on the first step of the
    // node's stop.  A module waits for an ams.TerminateMsg in stoprank order, and
    // stoprank names exactly that set, since a client, a supervisor or a one-shot tool
    // carries zero.
    void SetupTerminateSignal();

    // Move SHM's parked reader back into the poll loop: clear the sleeping flag its
    // writer reads, take it off the park list, and re-arm it for polling.  Every wake
    // goes through here, so the two lists stay a partition of the open readers.
    //
    // It also keeps the loop awake.  A ring on the poll list is polled only on a pass
    // the loop runs, and giveup_time sleeps unless a step sets next_loop to now.  The
    // cd_poll_read step sets it only while its list is already non-empty, and the
    // loopback publish in EndWrite hands a ring back mid-pass after that gate was
    // read, so a ring with data would sleep unpolled.  Setting next_loop here holds
    // the invariant that a pollable ring keeps the loop awake.  A ring handed back by
    // its wake FIFO came from the wait returning, where next_loop is already set.
    void UnparkReader(lib_ams::FShm &shm);

    // Move every parked reader back into the poll loop, where the next
    // cd_poll_read_Step re-checks each for data.  Leaving signaled mode ends parking,
    // and this returns the parked set.
    void UnparkReaderSet();

    // Unlink the wake FIFOs of the ring of group GRP: its writer's and every reader
    // slot's.  Call it where the ring's file is unlinked, so a FIFO lives as long as
    // its ring.  A process that holds one open keeps it after the unlink.  The wake
    // directory goes too once it is empty; an endpoint that parks later makes it again.
    void UnlinkWakeFifo(ams::GrpId grp);

    // Write the tombstone of the ring of group GRP, the evidence that the ring's owner
    // was reaped and its name retired, and return TRUE when it stands.  Call it before the
    // unlink of the ring's file, so a reader that finds the file missing finds the
    // tombstone (ShmOpen).  The wake directory is this account's own with mode 0700
    // (MakeWakeDir), so no other account plants or removes one.
    bool WriteTombstone(ams::GrpId grp);

    // Return TRUE when the tombstone of the ring of group GRP stands: a regular file
    // (WriteTombstone).
    bool TombstoneQ(ams::GrpId grp);

    // Unlink the tombstone of the ring of group GRP, and the wake directory once it is
    // empty.  The process that wrote the tombstone calls it when it closes the ring.
    void UnlinkTombstone(ams::GrpId grp);

    // Remove the wake directory of every instance that has no ring file left and whose
    // FIFOs no process holds open, with the FIFOs and tombstones in it.  The sweep covers every
    // instance, as the segment sweep does.  It examines only a directory that this
    // account owns with mode 0700 (the MakeWakeDir test), and unlinks each FIFO through
    // the directory's descriptor, since another account could swap a same-named
    // directory for a link between the check and the unlink.
    //
    // The sweep removes a whole directory or nothing.  A userproc restarting under the
    // same name is between the unlink of its old rings and the first park on its new
    // ones, and unlinking its FIFO as the new endpoint opens it would leave the
    // endpoint parked on a FIFO no waker finds.  An instance with any ring file is
    // live, so its directory stays, and a FIFO whose ring went away waits there to be
    // reused.  A directory is removed only when none of its FIFOs is held: an open for
    // writing alone refuses with ENXIO exactly when no process holds the FIFO.
    void CleanOldWakeFifo();

    // Enter or leave signaled mode as ENABLE says.  Entering sets the mode only; the
    // FIFO of a ring endpoint is made at the endpoint's first park, so a process that
    // never parks holds none.  Leaving first sends the wakeups this pass owes its
    // peers, then closes every FIFO this process waits on and moves every parked
    // reader back into the poll loop.  A peer that wakes this process afterwards
    // writes into a FIFO the next owner of the endpoint drains.  A platform with no
    // FIFOs stays in poll mode.
    void SetSignaledMode(bool enable);

    // Owe the readers of SHM a wakeup for a message just published on it.  The ring
    // goes on the pass's wake list, and the zd_wake step wakes the parked readers
    // before the loop waits, so a pass that writes a thousand messages to one ring
    // walks its member slots once.
    void WakeReader(lib_ams::FShm &shm);

    // Owe the writer of SHM a wakeup for the room this reader freed on it, which the
    // pass's wake step sends if the writer is parked when the pass ends.
    void WakeWriter(lib_ams::FShm &shm);

    // Park the reader on SHM: open the FIFO its writer wakes it through, set its
    // sleeping flag, then under a full barrier re-check for a message that raced in
    // after the empty peek, since the writer's zd_wake_Step may have read sleeping==0
    // and skipped the wakeup.  Return true if parked (no data), false if a message is
    // present, in which case the flag is cleared and the caller keeps polling.  A
    // reader whose FIFO fails to open stays on the poll list and the loop polls it
    // every pass, which costs CPU and loses no message.
    bool ParkReader(lib_ams::FShm &shm);

    // Park the writer on SHM waiting for budget for EXTRA more bytes: open the FIFO a
    // reader wakes it through, set its writer_sleeping flag, then under a full barrier
    // re-sample the budget, since a reader may free it between the store and the load.
    // SLOT is the channel the write goes on, NULL for the base channel, and SLOT_EXTRA
    // is the room asked of it under its limit; EXTRA and SLOT_EXTRA are the tests the
    // caller asked the ring and the channel, so the re-check agrees with the test that
    // refused.  Return true if budget appeared (the flag is cleared and the caller
    // writes), false if parked (a reader's zd_wake_Step wakes it) or if the ring is not
    // writable, which parks nothing.  A writer whose FIFO fails to open returns false
    // without parking and holds the loop awake, so the refused step retries every pass.
    bool ParkWriter(lib_ams::FShm &shm, u32 extra = 0, ams::Shmchannel *slot = NULL, u32 slot_extra = 0);

    // Send the wakeups SHM is owed, now: one to each parked reader for a message
    // published on it, and one to a parked writer for room freed on it.  The pass's
    // wake step sends them for every ring at its end.  A library that waits for a
    // peer's answer inside a step sends them for the rings it waits on, since the
    // peer would otherwise sleep until the step ends.
    void WakeSendNow(lib_ams::FShm &shm);

    // Callback step, yield band, every pass that marked a ring, just before
    // giveup_time: wake the peers every ring on the wake list is owed (WakeSendNow).
    // A write in signaled mode, a drain in signaled mode that leaves the ring at least
    // half empty, a signaled raise of a shm channel's limit that leaves half the
    // window, and ProcExit reaping the ring's writer each mark a ring.  The step
    // writes one byte to the FIFO of each parked endpoint: the parked readers of a
    // ring this pass wrote, and the parked writer of a ring this pass freed room on.
    // A writer's flag is cleared before its wakeup, so one wakeup is sent per park; a
    // reader clears its own flag when the wakeup unparks it.  If a FIFO fails to open,
    // the writer's writer_sleeping goes up again.  A slot whose pid is zero is a reader
    // that exited and gets no wakeup.  A ring with this process on both ends wakes its
    // own writer by holding the loop awake.
    //
    // Each ring takes its own barrier (WakeSendNow).  A reader parks by storing its
    // sleeping flag and then, under its own barrier, re-reading woff; the writer that
    // stored woff now loads the flag.  A parked writer stores its flag and re-samples
    // the reader's offset the same way.  Without a barrier between this process's
    // store and its load of the flag, the load may be served first, and the peer
    // sleeps on data or room nobody tells it about.
    //     (user-implemented function, prototype is in amc-generated header)
    // void zd_wake_Step(); // dmmeta.fstep:lib_ams.FDb.zd_wake

    // -------------------------------------------------------------------
    // include/lib_ams.inl.h
    //
    inline u64 AddOffset(u64 offset, int n);
    inline ams::MsgHeader *MsgAtOffset(lib_ams::FShm &shm, u64 offset);
    inline ams::ProcId MakeProcId(ams::Proctype proctype, int node, int index);

    // The process that writes lane SHM: the writer stamped on the row, else the
    // lane's owner.  A lane is keyed by its owner, and most owners write their own
    // lanes; where the writer is another process -- a bridge-out ring, keyed by
    // the child and written by the parent, or a userproc's delivery lane, keyed by
    // the child and written by its txn -- the writer stamps the row when it opens
    // the lane, and a reader that knows who writes stamps its own.  Return the
    // writer's proc id.
    inline ams::ProcId LaneWriter(lib_ams::FShm &shm);

    // Inbound shm group for a bridged user process: child writes, parent reads.
    // GRPIDX disambiguates multiple bridges between the same proc pair.
    inline ams::GrpId BridgeInGrp(ams::ProcId child_proc_id, int grpidx);

    // Outbound shm group for a bridged user process: parent writes, child reads.
    // GRPIDX disambiguates multiple bridges between the same proc pair.
    inline ams::GrpId BridgeOutGrp(ams::ProcId child_proc_id, int grpidx);
    inline algo::memptr MsgBytes(ams::MsgHeader &msg);
    inline algo::Alloc GetAlloc(lib_ams::FShm &shm);

    // Like GetAlloc, but the begin hook blocks (busy-waits for a max_msg_size
    // slot) instead of returning NULL when the ring is full -- so a *_FmtShm
    // built on it never drops, it backpressures the writer.
    inline algo::Alloc GetAllocBlock(lib_ams::FShm &shm);

    // An allocator that formats a message straight into BOARD's chunk being
    // filled, so a *_FmtAlloc built on it costs no copy: the begin hook is
    // BoardAlloc and returns NULL when no chunk can take the message, and the end
    // hook trims the reservation to the length the format used.  Nothing is sent
    // by the format; the caller sends the message with BoardSend, or gives the
    // space back with BoardTrim.
    inline algo::Alloc BoardGetAlloc(lib_ams::FShm &board);

    // Like GetAlloc, but a message the ring has no room for is queued on the ring
    // and written by lib_ams's own step as budget appears -- so a *_FmtAlloc built
    // on it neither drops nor blocks, and the caller has nothing to test.  This is
    // what a message with no other retry behind it is written through; see
    // cpp/lib_ams/outmsg.cpp.
    inline algo::Alloc GetAllocQueue(lib_ams::FShm &shm);

    // TRUE when SHM is a message board rather than a lane ring.
    inline bool BoardQ(lib_ams::FShm &shm);

    // Send every wakeup the pass owes now, without waiting for the end of the pass.
    // A caller that is about to wait outside the loop calls it first: WaitBudget
    // before it spins on a peer that may be asleep, ShmClose before the ring's
    // mapping goes, and leaving signaled mode before the lists stop being drained.
    inline void FlushWake();

    // Return the write budget of ring SHM once every reader has read all that its
    // writer wrote: the ring's body less two of its largest messages.  UpdateBudget
    // sets the write limit this far past the slowest reader, so a writer that finds
    // this budget knows its readers have drained the ring.
    inline u64 GetDrainedBudget(lib_ams::FShm &shm);

    // TRUE when this process, a reader of SHM, has at most half the ring left unread.
    inline bool HalfDrainedQ(lib_ams::FShm &shm);

    // Address of CHUNK's first byte in this process's mapping of its board.
    inline u8 *ChunkAddr(lib_ams::FChunk &chunk);

    // Count one hold on CHUNK that no reader releases: a module keeping records
    // that index into the chunk takes one, and the chunk is not reused until
    // ChunkRelease gives it back.
    inline void ChunkHold(lib_ams::FChunk &chunk);

    // The free room at the end of CHUNK: where the next reservation would start, and
    // the bytes left to it.  Nothing is reserved by asking; a caller that reads data
    // into the room reserves what landed with ChunkAlloc, and nothing else may
    // reserve in the chunk in between.
    inline algo::memptr ChunkRoom(lib_ams::FChunk &chunk);

    // Shorten the most recent reservation in CHUNK, at PTR, to LEN bytes, so the
    // next reservation starts right after it; a LEN of zero gives the space back
    // entirely.  Only the last reservation in a chunk can move, and only while no
    // reference to it has been sent.
    inline void ChunkTrim(lib_ams::FChunk &chunk, void *ptr, int len);

    // Board offset of MSG, a message in CHUNK: the coordinate a reference carries,
    // which a reader resolves against its own mapping of the board.
    inline u64 BoardOffset(lib_ams::FChunk &chunk, ams::MsgHeader &msg);

    // The message of LENGTH bytes at board OFFSET on lane SHM's writer's board, or
    // NULL when the coordinates do not describe a message this process can see.
    //
    // The bounds test and the length cross-check are not ceremony: one chunk serves
    // every recipient of the message, so a reference that has gone stale -- through
    // a sender accounting error, or a chunk reused before a reader was done with it
    // -- would hand the same wrong bytes to every reader at once.  A reference that
    // fails either test is refused rather than dispatched.
    inline ams::MsgHeader *BoardResolve(lib_ams::FShm &shm, u64 offset, u32 length);

    // The payload BOARDREF names on lane SHM's writer's board, or NULL when it does
    // not describe a message this process can see; the coordinate form is above.
    inline ams::MsgHeader *BoardResolve(lib_ams::FShm &shm, ams::BoardrefMsg &boardref);

    // True when SPEC names a ring pair, both IN and OUT: the process is a child
    // bridged to a server's namespace, and speaks to it over shared memory.
    inline bool BridgedQ(ams::Procspec &spec);

    // TRUE when the channel of slot SLOT has room for EXTRA more bytes: its count is
    // below its limit by more than EXTRA.  As on a ring, the last message may take
    // the count past the limit, and the one after it is refused.  A NULL SLOT is the
    // base channel, whose room is the ring's alone.
    inline bool SlotRoomQ(ams::Shmchannel *slot, u32 extra);

    // TRUE when CHANNEL's reader has claimed it and set a window, so a writer may
    // count a flow on it.  A reader that never opens the channel leaves it with no
    // room for the life of the ring, and a writer that tests this first keeps such a
    // reader's flow on the ring itself.
    inline bool ChannelClaimedQ(lib_ams::FChannel &channel);

    // Return the bytes the writer may still write on channel slot CHANNEL: the limit
    // its reader set less what the writer has written, and 0 at or past the limit.
    inline u64 ChannelRoom(ams::Shmchannel &channel);

    // Return the bytes the writer may still write on CHANNEL under its limit: the
    // slot's room on a keyed channel, and the ring's budget on the base channel.
    inline u64 ChannelRoom(lib_ams::FChannel &channel);

    // Return the number of member slots in a ring's control header, one per reader
    // the ring may carry.  A board has none.
    inline u32 RingShmemberN();

    // Return the offset of a ring's channel table in its control header: past the
    // header and the member slots.  A segment an older build laid out with other
    // sizes of these records is refused by its magic, and the asserts tie the sizes
    // the magic stands for to the build.
    inline u32 RingChannelStart();

    // Return the bytes of a ring's control header when its creator declares NCHANNEL
    // shm channels: the header, the member slots and the channel table, rounded up
    // to whole pages.  One page is the least, and it holds 62 channels, so a ring
    // declaring no more than that keeps a one-page header.
    inline u32 ShmControlSize(u32 nchannel);

    // Return an allocator that formats a message straight onto CHANNEL: its begin
    // is the channel's BeginWrite and its end the channel's EndWrite, so a generated
    // Msg_FmtAlloc writes on a channel as Msg_FmtShm writes on a ring, and the
    // message counts on the channel.
    inline algo::Alloc GetAlloc(lib_ams::FChannel &channel);
}

#include "include/lib_ams.inl.h"
