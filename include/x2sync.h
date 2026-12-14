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
// Target: x2sync (exe) -- X2 - Sync append-only files between a local directory and x2 streams
// Exceptions: yes
// Header: include/x2sync.h
//

#include "include/gen/x2sync_gen.h"
#include "include/gen/x2sync_gen.inl.h"

namespace x2sync { // update-hdr
    // Dear human:
    //     Text from here to the closing curly brace was produced by scanning
    //     source files. Editing this text is futile.
    //     To refresh the contents of this section, run 'update-hdr'.
    //     To convert this section to a hand-written section, remove the word 'update-hdr' from namespace line.

    // -------------------------------------------------------------------
    // cpp/x2sync/recv.cpp
    //

    // Set up the receive direction into the local directory LOCAL, creating it if absent.
    void RecvInit(algo::strptr local);

    // The row of the stream at RELPATH under the prefix, created in state wait_conn.  A
    // RELPATH that RelpathQ refuses fails its new row at once: only a forged gateway answer
    // carries one, so the run reports it and exits nonzero, and its row keeps the verdict.
    x2sync::FFile &RecvAddFile(algo::strptr relpath);

    // The connection authenticated: list the streams under the prefix with one read open,
    // and when following, watch the path table for later streams.  Every unfinished file
    // returns to wait_conn, since a request sent on the previous connection is lost.
    void RecvStart();

    // One stream the listing open matched.  The file records the stream's id and eof and
    // waits for the listing to end before its read starts.
    void RecvListStream(x2::GUOpenStreamResponseMsg &msg);

    // The listing open ended.  Every file it answered for starts its read.  Any other
    // file (reported first by the watch, or known from a previous connection) is opened
    // by name, and a gone stream fails through that open's refusal.
    void RecvListEnd();

    // A row of the path table from the watch.  A stream under the prefix with no file
    // gets one, opened by name once the listing has ended unless RecvAddFile failed it.
    void RecvWatchRow(x2::GUSsimMsg &msg);

    // Start reading FILE's stream from its first message into the local file, opened
    // without truncation and created with its directories if absent.  The file's offset
    // starts at the local size.  A following run reads without end; otherwise the read
    // stops at the eof the open answered.
    void RecvFetch(x2sync::FFile &file);

    // Write BLOCK into FILE.  The part below the file's offset is on disk and skipped;
    // the rest goes at the offset, which moves to the block's end.  A block that starts
    // past the offset fails the file.
    void RecvBlock(x2sync::FFile &file, x2::FileBlock &block);

    // A bounded read of FILE ended: every block up to the eof is on disk.
    void RecvFetchEnd(x2sync::FFile &file);

    // End a -follow:N receive once the listing has ended and every file has been read to
    // its eof or has failed.
    void RecvExitMaybe();

    // -------------------------------------------------------------------
    // cpp/x2sync/send.cpp
    //

    // True when RELPATH can be carried in an x2 path: a component holds no ':', '%' or '@'.
    bool SendNameOkQ(algo::strptr relpath);

    // Begin FILE on the current connection by asking for its stream to be created with
    // any missing parent directories.  An existing stream is left alone, so the same
    // request serves a first run and a restart.
    void SendStartFile(x2sync::FFile &file);

    // Mark FILE idle (it has not grown for -idle_sec), so its short tail may go out.
    // Bound as the file's idle timer.
    void SendIdle(x2sync::FFile &file);

    // Note that FILE just grew: it is no longer idle, and its idle timer restarts.
    void SendGrow(x2sync::FFile &file);

    // The row of the local file RELPATH, created on first sight, or NULL when no stream
    // can carry the name.  A new row opens the file for reading, arms its idle timer, and
    // starts at once if the connection is up; otherwise the next authentication starts it.
    x2sync::FFile *SendAddFile(algo::strptr relpath);

    // Watch the local directory RELDIR and queue it for a scan.  The watch goes on before
    // the scan, so a file created between the two is reported; a path has one row, so
    // seeing it both ways is harmless.  A directory already watched is skipped.
    void SendWatchDir(algo::strptr reldir);

    // Scan every watched directory not scanned yet.  Each regular file becomes a row;
    // unless the source is a single file, each subdirectory is watched and queued, so the
    // walk covers any depth without recursion.
    void SendScan();

    // Apply one inotify report: watch descriptor WD, event MASK, and NAME of the entry.
    // A new subdirectory is watched and scanned.  A file gets a row, and growth and a
    // writer's close are noted; a live file goes on the send list.
    void SendApplyEvent(i32 wd, u32 mask, algo::strptr name);

    // Read every inotify report waiting on the descriptor and apply each.  Bound as the
    // descriptor's iohook; it reads until the descriptor is empty, so no report waits for
    // a wakeup that will not come.
    void SendInotifyRead();

    // Set up the send direction for LOCAL, a directory or a single file.  A directory is
    // the root and everything under it is synced; a file is synced alone with its
    // directory as root, so its stream is <prefix>/<name>.  The root is watched and
    // scanned here, so rows exist before the connection does; only a following run listens
    // for later reports.
    void SendInit(algo::strptr local);

    // The connection authenticated: start every file that has not failed.  A -follow:N run
    // can lose its connection after sending the close round, and the closes sent on the
    // lost connection are never confirmed.  So every authentication forgets the round, and
    // SendExitMaybe sends it again once every file is live.
    void SendStart();

    // FILE's position in x2 is known: check that the local file still holds that much,
    // and start publishing what lies past it.
    void SendLive(x2sync::FFile &file);

    // FILE's append open answered.  An empty stream starts the file at byte 0.  Otherwise
    // read back the last block, whose offset and length say how far the file stands in x2;
    // the offset is left at a value no block produces, so an end with no block is told apart.
    // The read takes the block whole, because the gateway trims a header-only message's
    // payload length, and the block's end is its offset plus that length.
    void SendOpenEnd(x2sync::FFile &file);

    // The read of FILE's last block ended.  With the block the file goes live; without it
    // the position is unknown and the file fails rather than publish at a guess.
    void SendLastEnd(x2sync::FFile &file);

    // Publish the next block of FILE, or take the file off the send list when it has none.
    // A full block always goes.  A short one goes only when the writer closed the file, the
    // file has been idle for -idle_sec, or the run is -follow:N; otherwise it waits for the
    // next inotify report or the idle timer, which puts the file back.
    void SendBlock(x2sync::FFile &file);

    // Publish one block of the file at the head of cd_file_send while the connection's out
    // buffer has room, so a backlog stays on disk; the step runs again on the next pass.
    // With no authenticated connection the list is emptied, and the next authentication
    // restarts every file.
    //     (user-implemented function, prototype is in amc-generated header)
    // void cd_file_send_Step(); // dmmeta.fstep:x2sync.FDb.cd_file_send

    // End a -follow:N send once every file has published what it holds: close each stream
    // and leave once the gateway has confirmed every close.  The gateway confirms a close
    // after this connection's publishes reached the txn, so no block is left on the gateway.
    void SendExitMaybe();

    // Report every stream whose close never came back confirmed, and fail the run.  Call
    // after the main loop.
    void SendReportUnclosed();

    // -------------------------------------------------------------------
    // cpp/x2sync/x2sync.cpp
    //

    // The next request id this client stamps on a request, advancing the counter.
    x2::RequestId NextRequestId();

    // The stream FILE is synced with: its relative path under the stream prefix.
    tempstr GetStreamName(x2sync::FFile &file);

    // The local path of RELPATH, relative to the local root; empty names the root.
    tempstr GetLocalPath(algo::strptr relpath);

    // The relative path of NAME inside the relative directory RELDIR; empty RELDIR is the root.
    tempstr JoinRel(algo::strptr reldir, algo::strptr name);

    // True once the current connection has authenticated, the first moment a request may
    // go out on it.
    bool ConnReadyQ();

    // The request id that names no request.  A default x2.RequestId holds value 1, the
    // first id handed out, so value 0, never handed out, stands for "none".
    x2::RequestId NoRequest();

    // Make REQUEST_ID the request FILE waits on, so the answer finds the file through
    // ind_file_req.  The index is keyed by this field, so this is the only place that
    // assigns it.  A null REQUEST_ID leaves the file waiting on nothing.
    void SetRequest(x2sync::FFile &file, x2::RequestId request_id);

    // Record STREAM_ID as the stream FILE's open answered with, so records and acks find
    // the file through ind_file_stream.  A null STREAM_ID takes the file out of the index.
    void SetStream(x2sync::FFile &file, x2::StreamId stream_id);

    // Put the request BUF holds on the current connection.  The out buffer grows to take it.
    void WriteRequest(algo::ByteAry &buf);

    // Open FILE's stream in MODE under a fresh request.  The call returns at once; the
    // response records the stream id and eof, and the end-request that follows moves the
    // file on (In_GUEndRequestMsg).
    void RequestOpen(x2sync::FFile &file, x2::Openmode mode);

    // Report that FILE cannot be synced, with COMMENT saying why, and stop working on it.
    // The row stays in state fail, so a later event for the same path finds the verdict.
    // The run exits nonzero.
    void FailFile(x2sync::FFile &file, algo::strptr comment);

    // Leave the main loop once a -follow:N run has finished its work.  A following run
    // never finishes, so this does nothing for it.
    void ExitMaybe();

    // Output of a stream create.  The reply's status footer (x2rest.Cmdstat) says whether
    // it succeeded; a refused one fails the file it was sent for.  Stderr text is printed
    // as it arrives, so the refusal carries its reason.
    //     (user-implemented function, prototype is in amc-generated header)
    // void In_GUCmdOutputMsg(x2::GUCmdOutputMsg &msg); // dmmeta.dispatch_msg:x2sync.In/x2.GUCmdOutputMsg

    // An open response.  In the receive direction the listing open answers once per stream
    // under the prefix; any other response belongs to the one file whose open it answers,
    // and records the stream id, the write handle and first seq of an append open, and the eof.
    // void In_GUOpenStreamResponseMsg(x2::GUOpenStreamResponseMsg &msg); // dmmeta.dispatch_msg:x2sync.In/x2.GUOpenStreamResponseMsg

    // The gateway finished a request, and the file waiting on it moves to its next state.
    // A create is followed by the append open.  An open that never answered with a stream
    // was refused, and the file fails; otherwise the file's position is resolved, by
    // reading the last block back when sending or starting the read when receiving.  The
    // end of a last-block read makes a sending file live; the end of a bounded read
    // finishes a receiving one.
    // void In_GUEndRequestMsg(x2::GUEndRequestMsg &msg); // dmmeta.dispatch_msg:x2sync.In/x2.GUEndRequestMsg

    // A message read from a file's stream.  During a sending file's resume it is the last
    // block, whose end is where publishing continues; for a receiving file it is the next
    // block to write.  A message that is not an x2.FileBlock means the stream holds
    // something other than a synced file.
    // void In_Txnmsg(x2::Txnmsg &msg); // dmmeta.dispatch_msg:x2sync.In/x2.Txnmsg

    // A publish the gateway refused.  A duplicate seq is a block that already landed, as
    // a restart's overlap produces.  Any other refusal leaves the stream behind the file
    // with no way to catch up in sequence, so the file fails.
    // void In_GUAckMsg(x2::GUAckMsg &msg); // dmmeta.dispatch_msg:x2sync.In/x2.GUAckMsg

    // A stream this client held was closed.  A userreq close is this client's own close
    // completing at the end of a -follow:N send.  Any other reason means the stream was
    // taken away (preempted or deleted), and the file fails.
    // void In_GUCloseStreamMsg(x2::GUCloseStreamMsg &msg); // dmmeta.dispatch_msg:x2sync.In/x2.GUCloseStreamMsg

    // A path row from the receive direction's watch on the path table.
    // void In_GUSsimMsg(x2::GUSsimMsg &msg); // dmmeta.dispatch_msg:x2sync.In/x2.GUSsimMsg
    // void Main(); // dmmeta.main:x2sync
}
