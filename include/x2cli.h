// Copyright (C) 2025-2026 AlgoX2 Corp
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
// Target: x2cli (exe) -- X2 command-line client
// Exceptions: yes
// Header: include/x2cli.h
//

#include "include/gen/x2cli_gen.h"
#include "include/gen/x2cli_gen.inl.h"
#include "include/lib_netio.h"
#include "include/lib_netio.inl.h"
#include "include/gen/dev_gen.h"
#include "include/gen/x2_gen.h"
#include "include/gen/x2_gen.inl.h"
#include "include/gen/x2cmd_gen.h"
#include "include/lib_rl.h"
#include "include/lib_x2cli.h"

namespace x2cli { // update-hdr
    // Dear human:
    //     Text from here to the closing curly brace was produced by scanning
    //     source files. Editing this text is futile.
    //     To refresh the contents of this section, run 'update-hdr'.
    //     To convert this section to a hand-written section, remove the word 'update-hdr' from namespace line.

    // -------------------------------------------------------------------
    // cpp/x2cli/cmd.cpp
    //

    // `read` -- open a stream on this client's own connection and print what arrives.
    // Nothing travels afterwards, but a started read leaves the request outstanding
    // until its data ends.
    //     (user-implemented function, prototype is in amc-generated header)
    // void cmd_read(x2cli::Localcmd &local); // x2db.cmdat:x2cli/read

    // `passwd [<user>]` -- set a password.  The password must not travel, so the
    // prompt and hashing happen locally and the cluster gets `user -update
    // -passhash:<hash>`.  See cpp/x2cli/passwd.cpp for why the hash is what may appear
    // in a command line.
    // void cmd_passwd(x2cli::Localcmd &local); // x2db.cmdat:x2cli/passwd

    // Fill ARGS with the words CMDLINE passes to VERB, and return whether the line
    // names that verb.  A self-directed prefix (`at x2cli-0-0 passwd alice`) comes off
    // before the verb is read.
    bool CmdArgsQ(algo::strptr cmdline, algo::strptr verb, algo::StringAry &args);

    // Run LOCAL's command line through the handler for its verb, if this client answers
    // it.  Return false when no handler is bound, so the caller sends the line as it
    // stands.
    bool LocalCmdDispatch(x2cli::Localcmd &local);

    // -------------------------------------------------------------------
    // cpp/x2cli/compl.cpp
    //

    // Take a chunk of the listing we asked for into the cache, and say whether it was
    // ours; the caller prints it otherwise.  `ls` gives a name below the root and a
    // whole path at the root, so the last component serves for both.  A directory keeps
    // its slash, so the next component is typed straight after it.
    bool ComplRecvQ(x2::RequestId request_id, algo::strptr text);

    // Close the listing REQUEST_ID answered, and say whether it was ours; nobody waits
    // on it, so the caller leaves the prompt and the queue alone.
    bool ComplEndQ(x2::RequestId request_id);

    // Forget the cache.  An unqualified directory resolves against the cwd, and a new
    // connection is a new namespace.
    void ComplClear();

    // Ask for what the line being typed will want completed.  A repeated Tab lists
    // candidates, so the listing has to be in hand before the first Tab; one ask
    // covers a whole directory.
    void ComplPrefetch(algo::strptr line);

    // h_compl hook: say what completes the word the user is on.
    void ComplCb(int &, lib_rl::Compl &compl_);

    // -------------------------------------------------------------------
    // cpp/x2cli/fetch.cpp
    //

    // Begin a read of SPEC (stream name, @range and key part).  A range read parks the
    // parsed range on an "opening" placeholder FFetch keyed by the open request_id and sends
    // the UGOpenStreamMsg.  A key address opens the library's read of it, which the FFetch
    // holds under the read's open_req; the library refuses what it would not read
    // (lib_x2cli::KeyAddrRefusal), and the refusal prints as bad_addr with its reason.  BG
    // marks a background read.  INC, the -inc regx, compiles once here, and each fetch of the
    // read takes the compiled regx; an INC that does not compile prints as bad_inc and sets
    // exit code 1.  Return true when the prompt waits for the read: a foreground read that was
    // sent, or a background range read until its open ends.  A background key read returns the
    // prompt at once, since its one end comes only when the read is done, which a follow never is.
    bool ReadBegin(algo::strptr spec, bool quiet, bool bg, algo::strptr inc);

    // Turn one matched stream of a read's open-ack into a queued fetch with its own
    // request_id, not yet sent.  OPENMARK supplies the symbolic range, resolved against
    // CURRENT_EOF and OPEN_BEG, plus the quiet/bg flags and the -inc regx.  SINGLE says the
    // ack answered one message because the read named an address, which settles both ends.
    void FetchCreate(x2cli::FFetch &openmark, x2::StreamId stream_id, algo::strptr name, i64 current_eof, i64 open_beg, bool single);

    // Start the unstarted fetches at the head of the foreground queue.  A foreground
    // fetch stays at the head once started, so foreground fetches run serially; a
    // background fetch moves to zd_bgfetch on start, so every one drains.
    void FetchAdvance();

    // One answer MSG of a key read, stamped with a query of the library's read
    // (lib_x2cli::ReadOpenList): each record prints as a fetched record.  A key's miss
    // and an x2.Key closing a full page are the library's.
    //     (user-implemented function, prototype is in amc-generated header)
    // void In_GUQueryRecMsg(x2::GUQueryRecMsg &msg); // dmmeta.dispatch_msg:x2cli.In/x2.GUQueryRecMsg

    // A Seqmsg arrived.  Route it to the foreground fetch at the head of the queue, else
    // to a matching background fetch.  Return true if it belonged to a read.
    bool FetchRecvData(x2::Txnmsg &msg);

    // A request ended for one fetch record: a placeholder's open-ack, a bounded range
    // draining (or, foreground, our cancel acked), or the one end of a key read.
    void FetchComplete(x2cli::FFetch &fetch);

    // Report FETCH unless it is the placeholder, release its key read, drop the record, then
    // advance the foreground queue and resume the prompt.  The end of a background read leaves
    // both alone, since the prompt went on without it and a command typed since may be out;
    // a background range read's placeholder resumes the prompt once its open ends.
    void FetchEnd(x2cli::FFetch &fetch);

    // Ctrl-C during a foreground read: abort the in-flight fetch on the gateway, drop
    // the foreground queue, and resume.  Background fetches keep running.
    void ReadCancel();

    // Close every background read whose stream name matches PATTERN: abort its fetch on
    // the gateway, report it, and drop it.
    void ReadStop(algo::strptr pattern);

    // Resume the prompt once the foreground queue has drained; no-op while foreground
    // fetches or an opening placeholder remain.
    void ReadResumeMaybe();

    // -------------------------------------------------------------------
    // cpp/x2cli/passwd.cpp
    //

    // Rewrite CMDLINE, a `passwd [<user>]` line, into the user command that records
    // the new password, prompting and hashing here.  CMDLINE is emptied on failure;
    // the original line never travels.  USER names whose password changes.
    void PasswdRewrite(algo::strptr user, algo::cstring &cmdline);

    // -------------------------------------------------------------------
    // cpp/x2cli/render.cpp
    //

    // Render the buffered reply of the completed command: raw tuples under -ssim,
    // else tables colored as -color says.
    void RenderOutput();

    // -------------------------------------------------------------------
    // cpp/x2cli/x2cli.cpp
    //
    void OnAckRequest(x2::RequestId id);

    // Record the side-effect verdict for the executing command (exec_cmd).  Commands
    // run serially, so an x2rest.Cmdstat belongs to the latest ExecCmd.
    void RecordBenign(bool benign);

    // Empty line: repeat the last command, but only a benign one whose run asserted no
    // side effect; any other is restated.  Runs when the session is ready, so the
    // verdict is recorded.
    void ExecRepeat();

    // Return the request id of x2cli's next request, from the library's count of the app's
    // ids (lib_x2cli::NextAppRequestId), which the library's reads draw from too, so no two
    // requests of the process share an id.  next_request_id moves past it (NoteRequestId).
    x2::RequestId NextRequestId();

    // Count ID, a request of x2cli's or the open of a key read it made, among the requests
    // InflightQ waits on: next_request_id moves one past it.  The library's own requests of
    // a read draw ids between, which x2cli does not wait on.
    void NoteRequestId(x2::RequestId id);
    bool InflightQ();

    // exit if needed
    void ExitMaybe();

    // Turn this matched stream into a queued fetch.  The response's request_id maps to
    // the read's opening placeholder, which lives until the open's end-request because
    // a wildcard yields one response per stream.
    //     (user-implemented function, prototype is in amc-generated header)
    // void In_GUOpenStreamResponseMsg(x2::GUOpenStreamResponseMsg &msg); // dmmeta.dispatch_msg:x2cli.In/x2.GUOpenStreamResponseMsg

    // Capture clustername and fsid for the prompt; lib_x2cli's own handler has
    // validated fsid and the signature.  With -cluster it prints the name and ends
    // the run, since a caller that asks for the name wants no command.
    // void In_GUConnectMsg(x2::GUConnectMsg &msg); // dmmeta.dispatch_msg:x2cli.In/x2.GUConnectMsg

    // Route an inbound sequenced message to its read via FetchRecvData; an unmatched
    // Seqmsg is dropped.
    // void In_Txnmsg(x2::Txnmsg &msg); // dmmeta.dispatch_msg:x2cli.In/x2.Txnmsg

    // Print each line of log record MSG.
    // void In_LogMsg(ams::LogMsg &msg); // dmmeta.dispatch_msg:x2cli.In/ams.LogMsg

    // Append to OUT each line of log record MSG as x2cli prints it, behind the sender's proc id
    // under -showsrc, ending each in a newline; with INC, only the lines that contain a match of INC.
    void LogMsgFmt(ams::LogMsg &msg, algo_lib::Regx *inc, algo::cstring &out);

    // Print each line of TEXT, as LogMsgFmt appends them, as a log line.
    void PrintLines(algo::strptr text);

    // Accumulate stdout command output for rendering at end-of-request.  Stderr prints
    // at once to the client's stderr, so a batch caller that discards the table still
    // sees the error.
    //     (user-implemented function, prototype is in amc-generated header)
    // void In_GUCmdOutputMsg(x2::GUCmdOutputMsg &msg); // dmmeta.dispatch_msg:x2cli.In/x2.GUCmdOutputMsg

    // The prompt is idle when nothing is queued (zd_cmdq), in flight (InflightQ) or
    // streaming (zd_fetch).  It ignores cmd_suspend, so a fresh [disconnected] prompt
    // shows and Enter re-arms the connect.
    bool IdleQ();

    // Restate the prompt: the real one only while idle, else empty, so it returns
    // exactly once when the command completes.
    void RefreshPrompt();

    // Drop every queued command (Ctrl-C), which makes the prompt return.
    void CmdqClear();
    void SuspendRead();
    void ResumeRead();

    // Execute queued commands in arrival order while the connection is ready and no
    // request is in flight.  An empty entry is a queued Enter and resolves at the head.
    // Loop, since a command that completes synchronously suspends nothing.  Under -e a
    // failed command drops the queue and every line that arrives later.
    void CmdqStep();

    // A gateway error fails the invocation, as an error status does (RecordCmdstat); a
    // read refused by the gateway has no status footer, and the script would read exit
    // 0.  The library withholds errors that are its own business.
    //     (user-implemented function, prototype is in amc-generated header)
    // void In_GUErrorMsg(x2::GUErrorMsg &); // dmmeta.dispatch_msg:x2cli.In/x2.GUErrorMsg

    // Request completion.  A fetch record (placeholder, foreground or background) goes
    // to FetchComplete; otherwise an ordinary command's output ended, so resume.
    // void In_GUEndRequestMsg(x2::GUEndRequestMsg &msg); // dmmeta.dispatch_msg:x2cli.In/x2.GUEndRequestMsg

    // Enter while disconnected forces an immediate reconnect instead of waiting for
    // the backoff, after canceling any attempt so connections do not stack.
    void EarlyReconnect();

    // lib_rl iohook handler.  The read step always runs, and lines that cannot execute
    // yet queue in zd_cmdq.
    void CmdRead(void*, algo_lib::FIohook&);

    // Does AT, a regx in the cmd-table "at" dialect, target this client (proc id
    // x2cli-0-0)?  Both "x2cli-0-0" and "x2cli-%" match.
    bool SelfTargetQ(strptr at);

    // Recognize the client-side `read` verb in CMDLINE, optionally behind an "at
    // x2cli-0-0" prefix, and parse its arguments into CMD.  Return true for a `read`;
    // a malformed argument list forces -help.
    bool ReadCmdQ(strptr cmdline, x2cmd::read &cmd);

    // If CMD is a local command, interpret it and empty it; otherwise combine it with
    // any prefixes: `at <x>` sets the node prefix, `at` removes it, `at <x> y` goes
    // to the remote as is.
    void RewriteCmd(cstring &cmd);

    // Execute one command line on the live connection: a verb this client answers runs
    // its own handler (cpp/x2cli/cmd.cpp), anything else is rewritten and sent as a
    // UGCmdMsg.  A sent command suspends execution, not input, until its end-request.
    void ExecCmd(strptr cmdline);

    // lib_rl read step: consume completed lines.  A line typed while the link is down
    // or a request is in flight queues in zd_cmdq (CmdqStep).  An empty line is an
    // Enter-repeat (ExecRepeat), queued as an empty entry when it cannot resolve yet.
    //     (user-implemented function, prototype is in amc-generated header)
    // void cmd_step_Step(); // dmmeta.fstep:x2cli.FDb.cmd_step

    // sigint (^C) handler: mark "^C", stop waiting on the in-flight request and resume
    // read; cancel a pending connect; cancel a read in flight; kill the edit buffer.
    // void sigint_Step(); // dmmeta.fstep:x2cli.FDb.sigint

    // The principal this session speaks as.  The gateway's answer after authentication
    // is the only one that accounts for a bearer token; before it, -user or the
    // pre-login identity stands in.
    algo::strptr GetCurUser();
    tempstr EvalPrompt();

    // Sigint handler - just activate step
    void HandleSigint(int);

    // Setup sigint hander
    void SetupSigint();

    // Main routine
    //     (user-implemented function, prototype is in amc-generated header)
    // void Main(); // dmmeta.main:x2cli
}
