// Copyright (C) 2026 AlgoX2 Corp
// Copyright (C) 2024 AlgoRND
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
// Source: cpp/x2cli/x2cli.cpp
//
// Transport lives in lib_x2cli.  x2cli owns the lib_rl REPL, command rewriting,
// signal handling, and the per-request lifecycle that suspends input while a
// command is in flight.

#include "include/algo.h"
#include "include/x2cli.h"
#include "include/gen/x2db_gen.h"
#include "include/gen/x2db_gen.inl.h"
#include "include/gen/x2cmd_gen.h"
#include "include/gen/x2cmd_gen.inl.h"
#include "include/lib_ams.h"
#include "include/lib_x2prot.h"
#include "include/lib_rl.h"

void x2cli::OnAckRequest(x2::RequestId id) {
    u64_UpdateMax(_db.done_request_id.value, id.value);
}

// Record the side-effect verdict for the executing command (exec_cmd).  Commands
// run serially, so an x2rest.Cmdstat belongs to the latest ExecCmd.
void x2cli::RecordBenign(bool benign) {
    _db.exec_benign = benign;
}

// Empty line: repeat the last command, but only a benign one whose run asserted no
// side effect; any other is restated.  Runs when the session is ready, so the
// verdict is recorded.
void x2cli::ExecRepeat() {
    if (ch_N(_db.exec_cmd)) {
        if (_db.exec_benign) {
            cstring cmd(_db.exec_cmd);
            ExecCmd(cmd);
        } else {
            prlog("# last command: "<<_db.exec_cmd<<" (not repeated, contains side effect)");
        }
    }
}

// Return the request id of x2cli's next request, from the library's count of the app's
// ids (lib_x2cli::NextAppRequestId), which the library's reads draw from too, so no two
// requests of the process share an id.  next_request_id moves past it (NoteRequestId).
x2::RequestId x2cli::NextRequestId() {
    x2::RequestId ret = lib_x2cli::NextAppRequestId();
    NoteRequestId(ret);
    return ret;
}

// Count ID, a request of x2cli's or the open of a key read it made, among the requests
// InflightQ waits on: next_request_id moves one past it.  The library's own requests of
// a read draw ids between, which x2cli does not wait on.
void x2cli::NoteRequestId(x2::RequestId id) {
    u64_UpdateMax(_db.next_request_id.value, id.value + 1);
}

bool x2cli::InflightQ() {
    return  !_db.cmdline.async && _db.done_request_id.value + 1 < _db.next_request_id.value;
}

// exit if needed
void x2cli::ExitMaybe() {
    if (!InflightQ() && _db.eof && zd_cmdq_EmptyQ()) {
        algo_lib::ReqExitMainLoop();
    }
}

// Turn this matched stream into a queued fetch.  The response's request_id maps to
// the read's opening placeholder, which lives until the open's end-request because
// a wildcard yields one response per stream.
void x2cli::In_GUOpenStreamResponseMsg(x2::GUOpenStreamResponseMsg &msg) {
    if (x2cli::FFetch *openmark = ind_fetch_Find(msg.request_id)) {
        if (openmark->opening) {
            FetchCreate(*openmark, msg.stream_id, name_Getary(msg), msg.end_seq, msg.beg_seq, msg.single);
        }
    }
}

// Capture clustername and fsid for the prompt; lib_x2cli's own handler has
// validated fsid and the signature.  With -cluster it prints the name and ends
// the run, since a caller that asks for the name wants no command.
void x2cli::In_GUConnectMsg(x2::GUConnectMsg &msg) {
    tempstr fsid;
    fsid << msg.fsid;
    _db.clustername = clustername_Getary(msg);
    if (_db.cmdline.cluster) {
        prlog("x2cli.cluster"<<Keyval("name",_db.clustername));
        algo_lib::ReqExitMainLoop();
    }
    if (_db.fsid != "" && _db.fsid != fsid) {
        prlog("x2cli: instance was restarted, new fsid "<<fsid);
    }
    _db.fsid = fsid;
    RefreshPrompt();
}

// Route an inbound sequenced message to its read via FetchRecvData; an unmatched
// Seqmsg is dropped.
void x2cli::In_Txnmsg(x2::Txnmsg &msg) {
    FetchRecvData(msg);
}

// Print each line of log record MSG.
void x2cli::In_LogMsg(ams::LogMsg &msg) {
    tempstr out;
    LogMsgFmt(msg, NULL, out);
    PrintLines(out);
}

// Append to OUT each line of log record MSG as x2cli prints it, behind the sender's proc id
// under -showsrc, ending each in a newline; with INC, only the lines that contain a match of INC.
void x2cli::LogMsgFmt(ams::LogMsg &msg, algo_lib::Regx *inc, algo::cstring &out) {
    algo::strptr text = text_Getary(msg);
    ind_beg(algo::Line_curs,line,text) {
        tempstr fmt;
        if (_db.cmdline.showsrc) {
            fmt << msg.proc_id << " ";
        }
        fmt << line;
        if (!inc || Regx_Match(*inc, fmt)) {
            out << fmt << "\n";
        }
    }ind_end;
}

// Print each line of TEXT, as LogMsgFmt appends them, as a log line.
void x2cli::PrintLines(algo::strptr text) {
    ind_beg(algo::Line_curs,line,text) {
        prlog(line);
    }ind_end;
}

// Accumulate stdout command output for rendering at end-of-request.  Stderr prints
// at once to the client's stderr, so a batch caller that discards the table still
// sees the error.
void x2cli::In_GUCmdOutputMsg(x2::GUCmdOutputMsg &msg) {
    if (ComplRecvQ(msg.request_id, text_Getary(msg))) {
        // a listing Tab asked for: nobody typed the question, so nothing prints
    } else if (msg.request_id.value > _db.done_request_id.value) {
        strptr logcat = logcat_Getary(msg);
        strptr text   = text_Getary(msg);
        bool passthru = logcat == "stderr" || logcat == "plain";
        if (passthru) {
            bool err = logcat == "stderr";
            ind_beg(algo::Line_curs, line, text) {
                tempstr out;
                if (_db.cmdline.showsrc) {
                    out << msg.proc_id << " ";
                }
                out << line;
                if (err) {
                    prerr(out);
                } else {
                    prlog(out);
                }
            }ind_end;
        } else {
            _db.outbuf << text;
        }
    }
}

// The prompt is idle when nothing is queued (zd_cmdq), in flight (InflightQ) or
// streaming (zd_fetch).  It ignores cmd_suspend, so a fresh [disconnected] prompt
// shows and Enter re-arms the connect.
bool x2cli::IdleQ() {
    return zd_cmdq_EmptyQ() && !InflightQ() && zd_fetch_EmptyQ();
}

// Restate the prompt: the real one only while idle, else empty, so it returns
// exactly once when the command completes.
void x2cli::RefreshPrompt() {
    lib_rl::SetPrompt(IdleQ() ? EvalPrompt() : strptr(""));
}

// Drop every queued command (Ctrl-C), which makes the prompt return.
void x2cli::CmdqClear() {
    while (x2cli::FCmdq *cmdq = zd_cmdq_First()) {
        cmdq_Delete(*cmdq);
    }
}

void x2cli::SuspendRead() {
    if (bool_Update(_db.cmd_suspend,true)) {
        verblog("SUSPEND");
    }
    RefreshPrompt();
}

void x2cli::ResumeRead() {
    // clear the execution latch even at EOF, so lines queued before the handshake still
    // drain
    if (bool_Update(_db.cmd_suspend,false)) {
        verblog("RESUME");
        _db.cmd_step = !_db.eof;
    }
    CmdqStep();
    ExitMaybe();
    RefreshPrompt();
}

// Execute queued commands in arrival order while the connection is ready and no
// request is in flight.  An empty entry is a queued Enter and resolves at the head.
// Loop, since a command that completes synchronously suspends nothing.  Under -e a
// failed command drops the queue and every line that arrives later.
void x2cli::CmdqStep() {
    bool more = true;
    while (more) {
        more = false;
        if (_db.cmdline.e && algo_lib::_db.exit_code != 0) {
            CmdqClear();
        } else if (lib_x2cli::_db.cur_conn && !_db.cmd_suspend && !InflightQ()) {
            if (x2cli::FCmdq *cmdq = zd_cmdq_First()) {
                tempstr line(cmdq->line);
                cmdq_Delete(*cmdq);
                if (lib_rl::_db.isatty) {
                    // restate the line at its execution point, since it was typed under an earlier
                    // prompt
                    prlog(EvalPrompt() << line);
                }
                if (ch_N(line)) {
                    ExecCmd(line);
                } else {
                    ExecRepeat();
                }
                more = true;
            }
        }
    }
}

// A gateway error fails the invocation, as an error status does (RecordCmdstat); a
// read refused by the gateway has no status footer, and the script would read exit
// 0.  The library withholds errors that are its own business.
void x2cli::In_GUErrorMsg(x2::GUErrorMsg &) {
    algo_lib::_db.exit_code = 1;
}

// Request completion.  A fetch record (placeholder, foreground or background) goes
// to FetchComplete; otherwise an ordinary command's output ended, so resume.
void x2cli::In_GUEndRequestMsg(x2::GUEndRequestMsg &msg) {
    if (ComplEndQ(msg.request_id)) {
        // the cache is filled; nothing was held for it, so nothing is released
    } else if (x2cli::FFetch *fetch = ind_fetch_Find(msg.request_id)) {
        FetchComplete(*fetch);
    } else {
        RenderOutput();
        OnAckRequest(msg.request_id);
        ResumeRead();
        ExitMaybe();
    }
}

// Enter while disconnected forces an immediate reconnect instead of waiting for
// the backoff, after canceling any attempt so connections do not stack.
void x2cli::EarlyReconnect() {
    prerr("x2cli.early_reconnect"<<Keyval("gw",lib_x2cli::CurGw()));
    lib_x2cli::CancelConnect();
    lib_x2cli::_db.conn_retry = 0;
    lib_x2cli::BeginConnect();
}

// lib_rl iohook handler.  The read step always runs, and lines that cannot execute
// yet queue in zd_cmdq.
void x2cli::CmdRead(void*, algo_lib::FIohook&) {
    _db.cmd_step = true;
    if (lib_rl::_db.isatty) {
        ComplPrefetch(lib_rl::CurLine());
    }
}

// Does AT, a regx in the cmd-table "at" dialect, target this client (proc id
// x2cli-0-0)?  Both "x2cli-0-0" and "x2cli-%" match.
bool x2cli::SelfTargetQ(strptr at) {
    algo_lib::Regx regx;
    Regx_ReadSql(regx, at, true);
    return Regx_Match(regx, "x2cli-0-0");
}

// Recognize the client-side `read` verb in CMDLINE, optionally behind an "at
// x2cli-0-0" prefix, and parse its arguments into CMD.  Return true for a `read`;
// a malformed argument list forces -help.
bool x2cli::ReadCmdQ(strptr cmdline, x2cmd::read &cmd) {
    algo::StringAry args;
    bool ret = x2cli::CmdArgsQ(cmdline, "read", args);
    if (ret) {
        algo::cstring err;
        // field-aware parse; a malformed argument list forces -help
        if (!x2cmd::read_ReadArgv(cmd, args, err)) {
            cmd.help = true;
        }
    }
    return ret;
}

// Print ATTR as one attribute of a command line: a named one as Tuple_Print prints it, and a
// positional word quoted also when it holds a ':' (strptr_ToSsimWord), which the tuple
// reader would otherwise read as the end of an attribute name.
static void PrintCmdAttr(algo::Attr &attr, cstring &out) {
    if (ch_N(attr.name)) {
        algo::PrintAttr(out, attr.name, attr.value);
    } else {
        out << algo::strptr_ToSsimWord(attr.value);
    }
}

// Strip the client view toggles -ssim (render_ssim) and -count (render_count) from
// CMD, recording each on FDb.  Neither changes the server's reply.  The words left go
// out as Tuple_Print lays them out, each one reading back as the word it was
// (PrintCmdAttr), so a quoted name holding a ':' stays one word.
static void StripViewOpt(cstring &cmd) {
    algo::Tuple tuple;
    algo::Tuple_ReadStrptrMaybe(tuple, cmd);
    bool found = false;
    int i = algo::attrs_N(tuple);
    while (i > 0) {
        i -= 1;
        algo::Attr *attr = algo::attrs_Find(tuple, i);
        if (attr->name == "" && attr->value == "-ssim") {
            x2cli::_db.render_ssim = true;
            found = true;
            algo::attrs_Remove(tuple, i);
        } else if (attr->name == "" && attr->value == "-count") {
            x2cli::_db.render_count = true;
            found = true;
            algo::attrs_Remove(tuple, i);
        }
    }
    if (found) {
        cmd = tempstr();
        PrintCmdAttr(tuple.head, cmd);
        ind_beg(algo::Tuple_attrs_curs, attr, tuple) {
            cmd << "  ";
            PrintCmdAttr(attr, cmd);
        }ind_end;
    }
}

// If CMD is a local command, interpret it and empty it; otherwise combine it with
// any prefixes: `at <x>` sets the node prefix, `at` removes it, `at <x> y` goes
// to the remote as is.
void x2cli::RewriteCmd(cstring &cmd) {
    _db.render_ssim  = false;
    _db.render_count = false;
    StripViewOpt(cmd);
    algo::Tuple tuple;
    algo::Tuple_ReadStrptrMaybe(tuple,cmd);
    if (tuple.head.value == "cd") {
        // cd targets the session's x2txn and takes no node prefix
    } else if (tuple.head.value=="at") {
        if (attrs_N(tuple)<=1) {
            _db.cmdline.at = attr_GetString(tuple,"");
            RefreshPrompt();
            cmd = "";
        } else {
            // send to remote as-is
        }
    } else {
        // combine with prefix
        if (_db.cmdline.at != "") {
            cmd = tempstr() << "at " << algo::strptr_ToSsimWord(_db.cmdline.at) << " " << cmd;
        }
    }
    // -u = unreliable; append it if it was specsified at the command line
    if (cmd != "" && _db.cmdline.u) {
        cmd << " -u";
    }
}

// Execute one command line on the live connection: a verb this client answers runs
// its own handler (cpp/x2cli/cmd.cpp), anything else is rewritten and sent as a
// UGCmdMsg.  A sent command suspends execution, not input, until its end-request.
void x2cli::ExecCmd(strptr cmdline) {
    _db.exec_cmd = cmdline;
    bool sent = false;
    cstring msg(cmdline);
    x2cli::Localcmd local;
    local.cmdline = msg;
    bool handled = x2cli::LocalCmdDispatch(local);
    if (handled) {
        // answered here: a local verb asserts no cluster side effect, so Enter may repeat it
        RecordBenign(true);
        sent = local.pending;
        if (local.forward && ch_N(local.cmdline) > 0) {
            UGCmdMsg_FmtByteAry(_db.msgbuf,NextRequestId(), ams::ProcId(),local.cmdline);
            sent = out_WriteAll(*lib_x2cli::_db.cur_conn,_db.msgbuf.ary_elems,_db.msgbuf.ary_n);
            lib_x2cli::ConnRoomSync(*lib_x2cli::_db.cur_conn);
        }
    } else {
        RewriteCmd(msg);
        if (msg != "") {
            UGCmdMsg_FmtByteAry(_db.msgbuf,NextRequestId(), ams::ProcId(),msg);
            sent = out_WriteAll(*lib_x2cli::_db.cur_conn,_db.msgbuf.ary_elems,_db.msgbuf.ary_n);
            lib_x2cli::ConnRoomSync(*lib_x2cli::_db.cur_conn);
            // verdict pending: not repeatable until the reply's Cmdstat asserts no side effect
            RecordBenign(false);
        } else {
            // local command (at-prefix change): idempotent, safe to repeat
            RecordBenign(true);
        }
    }
    if (_db.cmdline.echo && (handled || sent || msg=="")) {
        prlog(msg);
    }
    if (sent) {
        SuspendRead();
    }
}

// lib_rl read step: consume completed lines.  A line typed while the link is down
// or a request is in flight queues in zd_cmdq (CmdqStep).  An empty line is an
// Enter-repeat (ExecRepeat), queued as an empty entry when it cannot resolve yet.
void x2cli::cmd_step_Step() {
    cstring msg(lib_rl::GetLine());
    if (lib_rl::LineValidQ()) {
        // The Enter that ^C's cancel message promises.  Re-arm only a parked connect, since
        // re-arming cancels the attempt in flight; test here because the iohook fires first.
        if (lib_rl::_db.isatty && !lib_x2cli::_db.cur_conn && _db.connect_paused) {
            _db.connect_paused = false;
            EarlyReconnect();
        }
        bool ready = lib_x2cli::_db.cur_conn && !_db.cmd_suspend && !InflightQ() && zd_cmdq_EmptyQ();
        if (_db.cmdline.e && algo_lib::_db.exit_code != 0) {
            // under -e a failed command ends the run (CmdqStep)
        } else if (ready) {
            if (ch_N(msg)) {
                ExecCmd(msg);
            } else {
                ExecRepeat();
            }
        } else {
            x2cli::FCmdq &cmdq = cmdq_Alloc();
            cmdq.line = msg;
            vrfy_(cmdq_XrefMaybe(cmdq));
        }
        lib_rl::SkipLine();
        // a queued or just-sent command leaves the session non-idle, so no prompt shows; a
        // command that ran without suspending leaves it idle
        RefreshPrompt();
    } else {
        _db.cmd_step = false;
        if (lib_rl::EofQ()) {
            _db.eof = true;
            ExitMaybe();
        }
    }
}

// sigint (^C) handler: mark "^C", stop waiting on the in-flight request and resume
// read; cancel a pending connect; cancel a read in flight; kill the edit buffer.
void x2cli::sigint_Step() {
    _db.sigint = false;
    if (lib_rl::ReadlineQ() && lib_rl::SubstateQ()) {
        lib_rl::CancelSubstate();
    } else if (!lib_x2cli::_db.cur_conn) {
        // disconnected: cancel the pending connect and drop the queued commands; Enter
        // re-arms the connect
        lib_x2cli::CancelConnect();
        _db.connect_paused = true;
        lib_rl::KillBuffer();
        CmdqClear();
        prerr("x2cli.connect_canceled"<<Keyval("gw",lib_x2cli::CurGw())<<Keyval("note","press Enter to retry"));
        RefreshPrompt();
    } else if (!zd_fetch_EmptyQ()) {
        // a `read` is in flight: abort it and drop the queue behind it
        CmdqClear();
        ReadCancel();
    } else {
        // a command is in flight or queued: abandon the wait, drop the queue, and resume
        lib_rl::KillBuffer();
        CmdqClear();
        u64_UpdateMax(_db.done_request_id.value, _db.next_request_id.value - 1);
        ResumeRead();
    }
}

// The principal this session speaks as.  The gateway's answer after authentication
// is the only one that accounts for a bearer token; before it, -user or the
// pre-login identity stands in.
algo::strptr x2cli::GetCurUser() {
    algo::strptr ret = lib_x2cli::_db.username;
    if (!ch_N(ret)) {
        ret = ch_N(lib_x2cli::_db.cmdline.user)
            ? strptr(lib_x2cli::_db.cmdline.user)
            : strptr("anon");
    }
    return ret;
}

tempstr x2cli::EvalPrompt() {
    tempstr ret;
    bool connected = lib_x2cli::_db.cur_conn != NULL;
    if (!connected) {
        ret << "[disconnected] ";
    }
    ret << x2cli::GetCurUser() << "@" << lib_x2cli::CurGw() << _db.cwd;
    if (_db.cmdline.at != "") {
        ret << " at "<<_db.cmdline.at;
    }
    ret << (_db.cmdline.r ? "# " : "> ");
    return ret;
}

// Sigint handler - just activate step
void x2cli::HandleSigint(int) {
    _db.sigint = true;
}

// Setup sigint hander
void x2cli::SetupSigint() {
    struct sigaction sa = {};
    sa.sa_handler = HandleSigint;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = SA_RESTART;
    sigaction(SIGINT, &sa, NULL);
}

// h_msg hook: forward inbound messages to x2cli's amc-generated dispatch table.
static void MsgCb(int& /*ctx*/, ams::MsgHeader &msg) {
    x2cli::In_DispatchVoid(msg);
}

// h_disconnect hook: a reply the dying connection owed cannot arrive, so settle the
// debt, which would otherwise hold InflightQ true and block ^D and CmdqStep.  A
// scripted run fails with exit 1 and no reconnect, since the command may have run
// and re-sending is unsafe.  An interactive session reports it and keeps its prompt.
static void DisconnectCb() {
    bool lost = x2cli::InflightQ();
    if (lost) {
        prerr("x2cli.request_lost" << Keyval("comment", "the connection ended before the reply; the command may not have run"));
    }
    if (lost && !lib_x2cli::_db.cmdline.interactive) {
        algo_lib::_db.exit_code = 1;
        lib_x2cli::Leave();
    }
    u64_UpdateMax(x2cli::_db.done_request_id.value, x2cli::_db.next_request_id.value - 1);
    x2cli::ComplClear();
    x2cli::RefreshPrompt();
}

// h_auth_ok hook: the handshake is complete; subscribe to /sys/log-% as a
// background read if requested, refresh the prompt, and accept keystrokes.
static void AuthOkCb() {
    if (x2cli::_db.cmdline.showlog) {
        x2cli::ReadBegin("/sys/log-%", false, true, "");
    }
    x2cli::RefreshPrompt();
    x2cli::ResumeRead();
}

// Main routine
void x2cli::Main() {
    // log lines and command output carry bytes the cluster wrote
    algo_lib::EscapeTerm(_db.cmdline.term);
    lib_x2cli::Init();
    lib_x2cli::SetCred(_db.cmdline.user, _db.cmdline.r, _db.cmdline.token);
    lib_x2cli::_db.cmdline.env = _db.cmdline.env;
    // x2cli is a control-plane client: reach the gateway on the ctrl network.  -gw may
    // list several gateways and may carry a policy word; a lost connection rotates.
    lib_x2cli::InstallGwList(_db.cmdline.gw, lib_x2cli::TlsQ(_db.cmdline.tlsconf), "0-1", "ctrl", true);
    // x2cli never moves its connection, so lb and home read as random: a move re-sends
    // only the library's opens, and a read in flight would be answered by nobody
    if (lib_x2cli::_db.cmdline.gwselect == x2_Gwselect_lb || lib_x2cli::_db.cmdline.gwselect == x2_Gwselect_home) {
        lib_x2cli::_db.cmdline.gwselect = x2::Gwselect(x2_Gwselect_random);
    }

    // Configure lib_x2cli
    lib_x2cli::_db.cmdline.hb             = _db.cmdline.hb;
    lib_x2cli::_db.cmdline.hbtimeout      = _db.cmdline.hbtimeout;
    lib_x2cli::_db.cmdline.tlsconf_name   = _db.cmdline.tlsconf;
    lib_x2cli::_db.cmdline.conn_timeout   = _db.cmdline.conn_timeout;
    lib_x2cli::_db.cmdline.conn_backoff   = _db.cmdline.conn_backoff;
    lib_x2cli::_db.cmdline.conn_max_retry = _db.cmdline.conn_max_retry;
    lib_x2cli::_db.cmdline.procname       = "x2cli";
    // Interactive REPL: a per-request gateway error reports and keeps the prompt.
    lib_x2cli::_db.cmdline.error_policy    = lib_x2cli::ErrorPolicy(lib_x2cli_ErrorPolicy_value_report);
    // Auth failure is terminal, because the server drops the conn on any failure to
    // prevent brute force.  Connect without -user/-token to use the anon principal.
    lib_x2cli::_db.cmdline.auth_optional  = false;

    static int h_compl_ctx;
    lib_rl::h_compl_Set2(h_compl_ctx, x2cli::ComplCb);
    lib_rl::BeginReadline(dmmeta_Ns_ns_x2cli, EvalPrompt());
    lib_rl::_db.iohook.callback = CmdRead;
    if (lib_rl::_db.isatty) {
        SetupSigint();
    }
    // interactive: the prompt owns the session, so the connect retries on the backoff
    // forever
    lib_x2cli::_db.cmdline.interactive = lib_rl::_db.isatty;

    // wire hooks and bring up the connection; block stdin until the handshake completes,
    // so no UGCmdMsg precedes the gateway's acceptance
    _db.cmd_suspend = true;
    static int h_msg_ctx;
    lib_x2cli::h_msg_Set2(h_msg_ctx, MsgCb);
    lib_x2cli::h_auth_ok_Set0(AuthOkCb);
    lib_x2cli::h_disconnect_Set0(DisconnectCb);
    lib_x2cli::BeginConnect();

    _db.next_request_id.value = 1;// must start out positive since we occasionally subtract one.
    _db.done_request_id.value = 0;
    ComplClear();// the completion cache starts empty, and its request id at none
    MainLoop();
}
