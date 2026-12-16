// Copyright (C) 2024-2026 AlgoX2 Corp
// Copyright (C) 2023-2024 AlgoRND
// Copyright (C) 2020-2023 Astra
// Copyright (C) 2013-2019 NYSE | Intercontinental Exchange
// Copyright (C) 2008-2013 AlgoEngineering LLC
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
// Contacting ICE: <https://www.theice.com/contact>
// Target: algo_lib (lib) -- Support library for all executables
// Exceptions: NO
// Source: cpp/lib/algo/lib.cpp -- Main file
//

#include "include/algo.h"

#if !defined(WIN32)
#include <arpa/inet.h>// inet_pton
#include <ifaddrs.h>// getifaddrs
#include <sys/mman.h>// mmap,mlockall
#if defined(__MACH__)
#include <libproc.h>// proc_pidinfo, proc_listallpids
#include <sys/sysctl.h>// sysctl KERN_PROCARGS2
#endif
#include <termios.h>// ReadMasked
#endif

#if defined(__linux__)
#include <sys/prctl.h>
#endif

#include "include/gen/command_gen.h"
#include "include/gen/command_gen.inl.h"

// -----------------------------------------------------------------------------

// Run CMD under bash and return its stdout.  A command printing more than
// MAX_OUTPUT bytes (default 16MB, a runaway guard) is killed and the output is
// empty.  Without FAIL_OK, that case and a command that cannot start or exits
// nonzero fail the call.  ECHO prints CMD first.  OUT_STATUS, if non-NULL, receives
// the child's raw wait status (0 for an empty command).
tempstr algo::SysEval(strptr cmd, FailokQ fail_ok, int max_output DFLTVAL(1 << 24), bool echo DFLTVAL(false), int *out_status DFLTVAL(NULL)) {
    tempstr result;
    bool ok = true;
    int start_code=0;
    if (out_status) {
        *out_status = 0;
    }
    // empty command succeeds immediately
    if (cmd != "") {
        if (echo) {
            prlog(cmd);
        } else {
            verblog(cmd);
        }
        // run the shell command through bash via the hand-written algo_lib::FProc
        algo_lib::FProc proc;
        ary_Alloc(proc.args) = "bash";
        ary_Alloc(proc.args) = "-c";
        ary_Alloc(proc.args) = cmd;
        proc.fstdout = "|"; // capture stdout through a pipe
        start_code = algo_lib::ProcStart(proc);
        vrfy(start_code==0 || fail_ok
             ,tempstr("algo_lib.exec_error")
             <<Keyval("code",start_code)
             <<Keyval("cmd",cmd));
        if (ok && algo::ReadToEnd(proc.from_stdout, result, max_output) == EFBIG) {
            algo_lib::ProcKill(proc);// terminate subprocess
            vrfy(fail_ok,tempstr("algo_lib.max_output_exceeded")
                 << Keyval("max_n",max_output)
                 << Keyval("cmd",cmd));
            ok = false;
        }
        // wait for subprocess to finish
        algo_lib::ProcWait(proc);
        if (out_status) {
            *out_status = proc.status;
        }
        if (ok) {
            errno_vrfy(proc.status==0 || fail_ok
                       ,tempstr("algo_lib.cmd_status_error")
                       << Keyval("comment",algo::DescribeWaitStatus(proc.status))
                       << Keyval("cmd",cmd));
        }
    }
    if (!ok) {
        result="";
    }
    return result;
}

// -----------------------------------------------------------------------------

// Run CMD with system() and return the status code.
// FAIL_OK: if true, a failing command throws.  DRY_RUN: print CMD without running.
// ECHO: print CMD (always printed in verbose mode).
int algo::SysCmd(strptr cmd, FailokQ fail_ok DFLTVAL(FailokQ(true)), DryrunQ dry_run DFLTVAL(DryrunQ(false)), EchoQ echo DFLTVAL(EchoQ(false))) {
    int ret = 0;
    if (dry_run) {
        prlog("dry_run: "<<cmd);// make it clear that the command is not executing
    } else {
        // _Exec prints the command in verbose mode, so do not print twice
        if (echo && !algo_lib::_db.cmdline.verbose) {
            prlog(cmd);
        }
        // empty command will cause a long-living shell; don't do it
        if (cmd.n_elems > 0) {
            // arbitrary shell command string -- run it through bash via FProc
            algo_lib::FProc proc;
            ary_Alloc(proc.args) = "bash";
            ary_Alloc(proc.args) = "-c";
            ary_Alloc(proc.args) = cmd;
            ret = algo_lib::ProcExec(proc);
            vrfy(ret==0 || fail_ok, tempstr() << "algo_lib.exec"
                 << Keyval("cmd", cmd)
                 << Keyval("comment", algo::DescribeWaitStatus(proc.status)));
        }
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Return the command that runs the toolchain BIN, taken from environment variable
// ENVVAR where that is set and from the path otherwise, or an empty string when BIN
// is nowhere.  A toolchain installed off the path is what the variable is for.  A
// test of a client in another language (Go, Rust) runs only where its toolchain is.
tempstr algo::NativeTool(strptr envvar, strptr bin) {
    const char *value = getenv(Zeroterm(tempstr(envvar)));
    tempstr ret(value && *value ? strptr(value) : bin);
    if (algo::SysCmd(tempstr() << "command -v " << strptr_ToBash(ret) << " >/dev/null", FailokQ(true)) != 0) {
        ret = tempstr();
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Return GO, the command that runs the Go toolchain as algo::NativeTool finds it, with
// Go's build cache set to build/gocache of the current directory, as cargo's target
// dir is build/cargo: a test of the Go client writes inside the tree alone.  An empty
// GO, a host with no Go toolchain, stays empty.
tempstr algo::GoCmd(strptr go) {
    tempstr ret;
    if (ch_N(go)) {
        ret << algo_lib::dev_envvar_GOCACHE << "="
            << strptr_ToBash(DirFileJoin(GetCurDir(), "build/gocache")) << " " << go;
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Keep in FAIL the failure of command CMD, which ended with wait status STATUS, unless
// STATUS is 0 or FAIL holds an earlier failure.  FAIL holds two keyvals, cmd and status
// (DescribeWaitStatus), and no record head, so the caller's record carries them after
// its own head and before its own comment.  A caller that runs one command per pattern
// of a selection runs every pattern, then fails with FAIL, so a failure on one
// pattern's rows holds back no other pattern.
void algo_lib::KeepFirstFail(algo::cstring &fail, algo::strptr cmd, int status) {
    if (status != 0 && fail == "") {
        fail << Keyval("cmd", cmd) << Keyval("status", algo::DescribeWaitStatus(status));
    }
}

// -----------------------------------------------------------------------------

// Return a human-readable description of STATUS as returned by wait() / waitpid()
tempstr algo::DescribeWaitStatus(int status) {
    tempstr ret;
    if (WIFEXITED(status)) {
        ret << "exit code "<<WEXITSTATUS(status);
    } else if (WIFSIGNALED(status)) {
        ret << "signal "<<WTERMSIG(status);
        if (WCOREDUMP(status)) {
            ret << " (core dumped)";
        }
    } else {
        ret << "status "<<status;
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Convert wait()/waitpid() STATUS into a process exit code.  A raw status is not
// an exit code: exit(N) yields N<<8, whose low eight bits are zero, so a failure
// would read as success.  An exited child yields its exit code, a signal-killed
// child yields 128 plus the signal, and any other status yields 1.
int algo::WaitStatusToExitCode(int status) {
    int ret = 1;
    if (WIFEXITED(status)) {
        ret = WEXITSTATUS(status);
    } else if (WIFSIGNALED(status)) {
        ret = 128 + WTERMSIG(status);
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Return the signal that killed the child with wait status STATUS, or 0.
int algo::WaitStatusToSignal(int status) {
    int ret = 0;
    if (WIFSIGNALED(status)) {
        ret = WTERMSIG(status);
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Record child wait status STATUS as this process's exit facts: exit_code gets the
// shell-convention code (exit N -> N, signal -> 128+signal) and exit_signal gets
// the terminating signal, or 0.  The one site that decomposes a wait status.
void algo_lib::ExportWaitStatus(int status) {
    algo_lib::_db.exit_code = algo::WaitStatusToExitCode(status);
    algo_lib::_db.exit_signal = algo::WaitStatusToSignal(status);
}

// -----------------------------------------------------------------------------

// The Throw variants keep setup instructions out of the execution path to avoid
// polluting the instruction cache.
void algo::Throw(strptr text, Errcode err) NORETURN {
    tempstr str;
    str << text;
    if (code_Get(err)!=0) {
        str << ": "
            <<Keyval("errno", code_Get(err))
            <<Keyval("errtext", err);
    }
    throw algo_lib::ErrorX(str);
}

void algo::Throw() NORETURN {
    Throw("", Errcode());
}

// Set exit time of main loop to current time.  A fixed-task tool calls this as its
// normal end.  A server ends on its own instead: MainLoop returns once no FIohook,
// non-empty step list or timehook keeps the next cycle below infinity, and a server that
// calls this hides whichever of them a state bug left alive.  It drains inbound shm
// (c_shmhdr->eof, or cd_poll_read_Remove at the peer's end of stream), leaves signaled
// mode (lib_ams::SetSignaledMode(false)) before MainLoop ends, since lib_ams::Uninit runs
// after it, calls fdin_RemoveAll at stdin EOF, removes the reaping timehook
// once waitpid answers ECHILD, and removes an FCmd at its in-fbuf EOF.
void algo_lib::ReqExitMainLoop() {
    algo_lib::_db.limit = algo_lib::_db.clock;
}

void algo_lib::fd_Cleanup(algo_lib::FFildes &fildes) {
    if (ValidQ(fildes.fd)) {
        (void)close(fildes.fd.value);
        fildes.fd = algo::Fildes();
    }
}

Attr* algo::attr_Find(Tuple &tuple, strptr name, int occurence DFLTVAL(0)) {
    Attr *ret = NULL;
    frep_(i,attrs_N(tuple)) {
        if (attrs_qFind(tuple,i).name == name) {
            if (occurence <= 0) {
                ret = &attrs_qFind(tuple,i);
                break;
            }
            occurence--;
        }
    }
    return ret;
}

strptr algo::attr_GetString(Tuple &T, strptr name, strptr dflt DFLTVAL(strptr())) {
    Attr *attr = attr_Find(T, name, 0);
    return attr ? strptr(attr->value) : dflt;
}

// Append new attribute with specified name and value.
void algo::attr_Add(Tuple &T, strptr name, strptr value) {
    Attr &attr = attrs_Alloc(T);
    attr.name = name;
    attr.value = value;
}

// Update atribute if exists, otherwise create new one
void algo::attr_Set(Tuple &T, strptr name, strptr value) {
    ind_beg(algo::Tuple_attrs_curs,attr,T) {
        if (attr.name==name) {
            attr.value=value;
            return;
        }
    }ind_end;
    attr_Add(T,name,value);
}

// -----------------------------------------------------------------------------

void algo_lib::fildes_Cleanup(algo_lib::FIohook &iohook) {
    if (iohook.in_epoll) {
        IohookRemove(iohook);
    }
    if (ValidQ(iohook.fildes) && !iohook.nodelete) {
        close(iohook.fildes.value);
    }
    iohook.fildes=algo::Fildes();// strip
}

// -----------------------------------------------------------------------------

// Call sleep/usleep, giving up MS milliseconds
void algo::SleepMsec(int ms) {
#ifdef WIN32
    Sleep(ms);
#else
    if (ms>=1000) {
        sleep(ms/1000);
        ms -= (ms/1000)*1000;
    }
    if (ms>0) {
        usleep(ms*1000);
    }
#endif
}

// -----------------------------------------------------------------------------

// Reeturn Errcode corresponding to a UNIX error code VAL
Errcode algo::FromErrno(i64 val) {
    Errcode ret;
    code_Set(ret, val);
    type_Set(ret, algo_Errns_unix);
    return ret;
}

// Return the Errcode for namespace NS and code VAL.  The namespace needs a decoder
// function (decode_Call(*errns_Find(ns), val)).
Errcode algo::MakeErrcode(algo::Errns ns, i64 val) {
    Errcode ret;
    type_Set(ret, ns);
    code_Set(ret, val);
    return ret;
}

i64 algo::I64Power10(u32 power) {
    switch(power) {
    case  0: return 1;
    case  1: return 10;
    case  2: return 100;
    case  3: return 1000;
    case  4: return 10000;
    case  5: return 100000;
    case  6: return 1000000;
    case  7: return 10000000;
    case  8: return 100000000;
    case  9: return 1000000000;
    case 10: return 10000000000;
    case 11: return 100000000000;
    case 12: return 1000000000000;
    case 13: return 10000000000000;
    case 14: return 100000000000000;
    case 15: return 1000000000000000;
    case 16: return 10000000000000000;
    case 17: return 100000000000000000;
    default: return LLONG_MAX; // LLONG_MAX = 9223372036854775807LL
    }
}

// Copy bytes from one location to another in blocks of 16 bytes.
void algo::StreamFromToB16(void *from, void *to, u32 n) {
#ifdef AOS_SSE42
    n = (n+15)/16;
    __m128i *F    = (__m128i*)from;
    __m128i *T    = (__m128i*)to;
    for (u32 i=0; i<n; i++) {
        __m128i v0 = F[0];
        _mm_stream_si128(T, v0);
        F++;
        T++;
    }
#else
    memcpy(to,from,n);
#endif
}

void algo::CopyFromToB16(void *from, void *to, u32 n) {
#ifdef AOS_SSE42
    n = (n+15)/16;
    __m128i *F    = (__m128i*)from;
    __m128i *T    = (__m128i*)to;
    for (u32 i=0; i<n; i++) {
        __m128i v0 = F[0];
        T[0] = v0;
        F++;
        T++;
    }
#else
    memcpy(to,from,n);
#endif
}


// SSE fast exponentiation after http//nic.linotune.com/pubs/Schraudolph99.pdf.
// It goes bad at y < -709 and has a steady relative error of about 2%.
double algo::ExpFast(double y) {
#if defined(AOS_SSE42) && !defined(WIN32)
    __m128d x = _mm_setr_pd((1<<20) / M_LN2, 1072693248 - 60801);
    // how do we get rid of the resulting movddup??
    __m128d ry = _mm_set1_pd(y);
    x = _mm_mul_sd(x,ry);
    x = _mm_hadd_pd(x,x);
    __m128i z = _mm_cvtpd_epi32(x);
    z = _mm_shuffle_epi32(z,0x62);
    double ret;
    _mm_store_sd(&ret,_mm_castsi128_pd(z));
    return ret;
#else
    return exp(y);
#endif
}

// -----------------------------------------------------------------------------

// Lock all present and future allocated bytes in physical memory.  Return success;
// errno has details.
bool algo::LockAllMemory() {
#if defined(WIN32) || defined(__CYGWIN__)
    // not supported
    return false;
#else
    return mlockall(MCL_CURRENT | MCL_FUTURE)==0;
#endif
}

// -----------------------------------------------------------------------------

static void SignalHandler(int sig) {
    algo_lib::_db.last_signal = sig;
    i64 t_now = algo::get_cycles();
    // 2 interrupts within 2 seconds die; otherwise the process becomes unkillable
    i64 thresh = algo_lib::_db.t_last_signal + algo::get_cpu_hz_int()*2;
    if (thresh > t_now) {
        kill(getpid(), SIGKILL);
    }
    algo_lib::_db.t_last_signal.value = t_now;
    algo_lib::_db.limit = algo_lib::_db.clock; // interrupt
}

void algo::SetupExitSignals(bool sigint DFLTVAL(true)) {
    struct sigaction sigact;
    sigact.sa_handler = SignalHandler;
    sigemptyset(&sigact.sa_mask);
    sigact.sa_flags = SA_RESTART;
    (void)sigaction( SIGHUP, &sigact, 0);
    if (sigint) {
        (void)sigaction( SIGINT, &sigact, 0);
    }
    (void)sigaction(SIGTERM, &sigact, 0);
    // SIGPIPE on a socket should yield EPIPE, not kill the process
    signal(SIGPIPE, SIG_IGN);
}

// Install HANDLER for SIGTERM, SIGINT and SIGHUP, all masked while it runs.  Use
// it where the process must release children or shared memory before exit.
void algo::SetupTeardownSignal(void (*handler)(int)) {
    struct sigaction sigact;
    sigact.sa_handler = handler;
    sigact.sa_flags = 0;
    sigemptyset(&sigact.sa_mask);
    int sig_arr[] = {SIGTERM, SIGINT, SIGHUP};
    // the mask is complete before the first handler goes in
    for (int i = 0; i < 3; i++) {
        sigaddset(&sigact.sa_mask, sig_arr[i]);
    }
    for (int i = 0; i < 3; i++) {
        (void)sigaction(sig_arr[i], &sigact, 0);
    }
}

// Set algo_lib::_db.hup: a supervisor asks this process to leave at its next
// quiet point.
static void HangupHandler(int) {
    algo_lib::_db.hup = true;
}

// Install the SIGHUP handler that only sets algo_lib::_db.hup.  A supervised daemon
// reads the flag between units of work it must not interrupt and exits 0 there.
// SA_RESTART keeps its reads and waits from failing with EINTR.
// A parent may block SIGHUP (a Claude Code session starts every command so), and the
// mask survives fork and exec, so the hangup would never arrive and the supervisor
// would kill the daemon mid-work.  The call therefore also unblocks SIGHUP.
void algo::SetupHangupSignal() {
    struct sigaction sigact;
    sigact.sa_handler = HangupHandler;
    sigemptyset(&sigact.sa_mask);
    sigact.sa_flags = SA_RESTART;
    (void)sigaction(SIGHUP, &sigact, 0);
    sigset_t hup;
    sigemptyset(&hup);
    sigaddset(&hup, SIGHUP);
    (void)sigprocmask(SIG_UNBLOCK, &hup, 0);
}

// Fire the due time hook at the top of the work-band heap: reschedule it DELAY
// clocks out if recurrent, else remove it from the heap, then call it.
void algo_lib::bh_timehook_Step() {
    algo_lib::FTimehook *timehook = algo_lib::bh_timehook_First();
    if (timehook->recurrent) {
        timehook->time.value = algo_lib::_db.clock + timehook->delay;
        algo_lib::bh_timehook_ReheapFirst();
    } else {
        algo_lib::bh_timehook_RemoveFirst();
    }
    hook_Call(*timehook,*timehook);
}

// Call, in bit order, every step whose bit is set in ARMED, one band's armed mask,
// through CALL, that band's table of calls by bit (dealt in Steps() order).
// The walk rereads the mask after each call and takes the lowest bit above the one
// just called.  So a step armed above it runs in this pass, which lets a hand-off
// from step A to a later step B cost no extra pass; a step armed at or below it
// runs in the next; a step an earlier call disarmed is skipped.  Each step runs at
// most once per pass.
static void WalkArmed(u64 &armed, algo::ImdbStepFcn *call) {
    u64 walk = armed;
    while (walk != 0) {
        u64 idx = algo::u64_BitScanForward(walk);
        // bits 0..idx; for idx 63 the shift wraps to 0 and the mask is all ones
        u64 through = (u64(2) << idx) - 1;
        call[idx]();
        walk = armed & ~through;
    }
}

// Call the armed steps of the work band.
void algo_lib::step_armed_Step() {
    WalkArmed(algo_lib::_db.step_armed, algo_lib::_db.step_call_elems);
}

// Call the armed steps of the idle band.
void algo_lib::step_armed_idle_Step() {
    WalkArmed(algo_lib::_db.step_armed_idle, algo_lib::_db.step_call_idle_elems);
}

// Fire the due time hook at the top of the idle-band heap, as bh_timehook_Step does
// for the work band.  Steps() calls it after the output band, so an idle hook never
// delays a pass's flush.
void algo_lib::bh_timehook_idle_Step() {
    algo_lib::FTimehook *timehook = algo_lib::bh_timehook_idle_First();
    if (timehook->recurrent) {
        timehook->time.value = algo_lib::_db.clock + timehook->delay;
        algo_lib::bh_timehook_idle_ReheapFirst();
    } else {
        algo_lib::bh_timehook_idle_RemoveFirst();
    }
    hook_Call(*timehook,*timehook);
}

// -----------------------------------------------------------------------------

// Check signature on incoming data
bool algo_lib::dispsigcheck_InputMaybe(dmmeta::Dispsigcheck &dispsigcheck) {
    bool retval=true;
    algo_lib::FDispsigcheck *current = algo_lib::ind_dispsigcheck_Find(dispsigcheck.dispsig);
    if (current && !(dispsigcheck.signature==current->signature)) {
        tempstr sig1 (ch_FirstN( tempstr() << current->signature , 8));
        tempstr sig2 (ch_FirstN( tempstr() << dispsigcheck.signature ,8));
        prerr("algo_lib.dispsigcheck"
              <<Keyval("dispsig",dispsigcheck.dispsig)
              <<Keyval("compiled_sig",sig1)
              <<Keyval("incoming_sig",sig2)
              <<Keyval("comment","signature mismatch -- this program is not compatible with incoming data"));
        _exit(1);// immediately exit
    }
    if (!current) {
        retval = algo_lib::dispsigcheck_InsertMaybe(dispsigcheck);
    }
    return retval;
}

// -----------------------------------------------------------------------------

// Return the signature digest of dispatch DISPSIG as compiled into this binary, or
// zero when the binary has no such dispatch.  The 40-character hex form is
// `tempstr() << GetDispsig(...)`.
algo::Signature algo_lib::GetDispsig(algo::strptr dispsig) {
    algo::Signature ret;
    algo_lib::FDispsigcheck *dispsigcheck = algo_lib::ind_dispsigcheck_Find(dispsig);
    if (dispsigcheck) {
        ret = dispsigcheck->signature;
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Apply the common options that the tool's generated reader put in
// algo_lib::_db.cmdline, and return true when the tool should load its input and
// run.  HELP is the usage text; ERR holds the reader's errors.  -debug, -verbose
// and -trace always take effect.  -version prints the source revision; -signature
// prints the compiled dispatch signatures; -help overrides both.  Then ERR prints,
// then -help prints HELP.  ERR and -help set the exit code to 1.  After any of
// these four the function returns false.
bool algo_lib::cmdline_OnArgv(const char *help, algo::strptr err) {
    algo_lib::Cmdline &cmdline = algo_lib::_db.cmdline;
    bool fail = err != "" || cmdline.help;
    bool version = !cmdline.help && cmdline.version;
    bool signature = !cmdline.help && !cmdline.version && cmdline.signature;
    bool ret = !fail && !version && !signature;
    algo_lib_logcat_debug.enabled = cmdline.debug;
    algo_lib_logcat_verbose.enabled = cmdline.verbose > 0;
    algo_lib_logcat_verbose2.enabled = cmdline.verbose > 1;
    algo_lib::ApplyTrace(cmdline.trace);
    if (version) {
        prlog(algo::gitinfo_Get());
    }
    if (signature) {
        ind_beg(algo_lib::_db_dispsigcheck_curs, dispsigcheck, algo_lib::_db) {
            dmmeta::Dispsigcheck out;
            dispsigcheck_CopyOut(dispsigcheck, out);
            prlog(out);
        }ind_end;
    }
    if (err != "") {
        prerr_(err); // already has eol
    }
    if (cmdline.help) {
        prlog(help);
    }
    if (fail) {
        algo_lib::_db.exit_code = 1;
    }
    return ret;
}

// -----------------------------------------------------------------------------

const tempstr algo::GetHostname() {
    tempstr str;
    ch_Reserve(str,128);
    int ret = gethostname(str.ch_elems,str.ch_max);
    if (ret == 0) {
        str.ch_n = u32(strlen(str.ch_elems));
    }
    return str;
}

const tempstr algo::GetDomainname() {
    tempstr str;
    ch_Reserve(str,128);
    int ret = getdomainname(str.ch_elems,str.ch_max);
    if (ret == 0) {
        str.ch_n = u32(strlen(str.ch_elems));
    }
    return str;
}

// Give a forked child a clean signal state, in the child between fork and exec:
// every signal takes its default disposition, but signal N with bit N set in
// SIGIGN, which is ignored, and then the signal mask is empty.  The dispositions
// are all in place before the mask empties, so a signal that arrived since the
// fork is delivered to the disposition the child asked for.
//
// A child inherits its parent's handlers until exec, its ignored signals across
// exec, and its signal mask across exec.  A kill aimed at the child before exec
// would run the parent's handler and be consumed.  A stop signal the parent
// blocked -- SIGHUP under a shell that blocks it -- would stay pending in the
// command for its whole life, and the supervisor would wait out its grace and
// kill it.  So nothing a child does may rest on what its parent blocked or
// ignored.  Each process sets up the signals it uses for itself.  A process that
// writes to a socket or a pipe whose reader may vanish ignores SIGPIPE, as
// SetupExitSignals does, and SetupHangupSignal unblocks SIGHUP.
void algo_lib::ResetChildSignal(u64 sigign DFLTVAL(0)) {
    for (int sig = 1; sig < NSIG; sig++) {
        bool ignore = sig < 64 && (sigign >> sig) & 1;
        (void)signal(sig, ignore ? SIG_IGN : SIG_DFL);
    }
    sigset_t none;
    sigemptyset(&none);
    (void)sigprocmask(SIG_SETMASK, &none, NULL);
}

// Fork a child that is to exec.  Return its pid in the parent, 0 in the child, -1 on
// failure.  The child returns with a clean signal state (ResetChildSignal), the
// parent with its old mask.
// Every signal stays blocked from before the fork until the child has reset its
// handlers, because a child is the parent's image until then: a supervisor's SIGTERM
// to the child's group would run the supervisor's handler in the child, write the
// stop byte into the shared stop pipe, and shut the supervisor down.  A signal that
// arrives meanwhile waits, and the reset delivers it to the default action.
int algo_lib::ForkChild() {
    sigset_t all;
    sigset_t old;
    sigfillset(&all);
    (void)sigprocmask(SIG_SETMASK, &all, &old);
    int pid = fork();
    if (pid == 0) {
        algo_lib::ResetChildSignal();
    } else {
        (void)sigprocmask(SIG_SETMASK, &old, NULL);
    }
    return pid;
}

// Block SIGPIPE in this process, so a write to a gone reader answers EPIPE.  A
// daemon, and a tool whose run outlives a peer it writes to (a gateway socket, a
// child's stdin pipe), calls this first in Main, before starting a thread, because a
// thread takes its mask from its creator; a library and any other tool keep the default.  Never
// unblock SIGPIPE afterward or wait with a mask that leaves it unblocked: the
// pending signal would be delivered and end the process.  A child starts with an
// empty mask (ResetChildSignal).
void algo_lib::BlockSigpipe() {
    sigset_t pipeset;
    sigemptyset(&pipeset);
    sigaddset(&pipeset, SIGPIPE);
    (void)sigprocmask(SIG_BLOCK, &pipeset, NULL);
}

// Return this process's pid as the host sees it; every pid a process publishes is
// this one.  In a pid namespace getpid differs while /proc stays the host's, so
// /proc/self resolves to the host pid.  Off Linux, or with no /proc, it is getpid.
int algo_lib::GetHostPid() {
    int ret = getpid();
#ifdef __linux__
    char buf[32];
    ssize_t n = readlink("/proc/self", buf, sizeof(buf) - 1);
    i64 pid = n > 0 ? algo::ParseI64(algo::strptr(buf, int(n)), 0) : 0;
    if (pid > 0) {
        ret = int(pid);
    }
#endif
    return ret;
}

// Return true when no process with host pid PID exists.  Use the host's /proc,
// because kill(PID, 0) inside a pid namespace misses host pids.  Only a missing
// entry proves absence; any other failure, such as a permission refusal, names a
// live process.  Off Linux, kill with ESRCH alone proves absence.
bool algo_lib::HostPidGoneQ(int pid) {
    bool ret = false;
#ifdef __linux__
    tempstr path;
    path << "/proc/" << pid;
    ret = access(algo::Zeroterm(path), F_OK) == -1 && errno == ENOENT;
#else
    ret = kill(pid, 0) == -1 && errno == ESRCH;
#endif
    return ret;
}

// Return the NSpid line of process PID's status in the host's /proc, which lists the
// pids from the host's namespace down to its own, or empty when the process is gone
// or the kernel lists no NSpid.
static tempstr GetNspid(strptr pid) {
    tempstr ret;
    tempstr path;
    path << "/proc/" << pid << "/status";
    ind_beg(algo::FileLine_curs, line, path) {
        if (algo::StartsWithQ(line, "NSpid:")) {
            ret = algo::ch_RestFrom(line, 6);
        }
    }ind_end;
    return ret;
}

// Return the number of pid namespaces this process is in, the host's included, or 0
// where the kernel lists no NSpid.
static int PidnsDepth() {
    int ret = 0;
    tempstr self(GetNspid("self"));
    ind_beg(algo::Word_curs, word, self) {
        ret += ch_N(word) > 0 ? 1 : 0;
    }ind_end;
    return ret;
}

// Return the pid that this process's pid namespace gives the process with host pid
// HOST_PID, or 0 when it is gone or in a namespace above this one.  A published pid
// is a host pid (GetHostPid), and a process inside a pid namespace, such as a
// supervisor in a container, signals it only by this pid.  A target in a sibling
// namespace answers that namespace's pid, which no caller meets, since each one
// addresses a process of its own host.  Off Linux, or with no NSpid, return HOST_PID while
// it lives.
// Test the answer before a kill: kill(0, sig) signals the caller's own process group.
int algo_lib::GetLocalPid(int host_pid) {
    int ret = host_pid;
#ifdef __linux__
    tempstr target(GetNspid(tempstr() << host_pid));
    int depth = PidnsDepth();
    int idx = 0;
    int local = 0;
    ind_beg(algo::Word_curs, word, target) {
        idx++;
        if (idx == depth) {
            local = algo::ParseI32(word, 0);
        }
    }ind_end;
    if (depth > 0) {
        ret = local;
    }
#else
    if (HostPidGoneQ(host_pid)) {
        ret = 0;
    }
#endif
    return ret;
}

// Return the host pid of this process's child PID, given by its own namespace's
// pid, or 0 when not found.  An exited child keeps its entry until reaped, so call
// before the reap.  Off Linux, or in the host's namespace, return PID.
int algo_lib::GetChildHostPid(int pid) {
    int ret = pid;
#ifdef __linux__
    if (PidnsDepth() > 1) {
        ret = 0;
        ind_beg(algo::Dir_curs, task, tempstr() << "/proc/" << algo_lib::GetHostPid() << "/task/*") {
            tempstr list(algo::FileToString(algo::DirFileJoin(task.pathname, "children"), algo::FileFlags()));
            ind_beg(algo::Word_curs, word, list) {
                int host = algo::ParseI32(word, 0);
                if (ret == 0 && host > 0 && algo_lib::GetLocalPid(host) == pid) {
                    ret = host;
                }
            }ind_end;
        }ind_end;
    }
#endif
    return ret;
}

// Reap one exited child without blocking.  Return its pid, 0 when none has exited,
// or -1 with errno set (ECHILD for no child).  STATUS receives its wait status and
// HOST_PID its host pid, which names its death record.
int algo_lib::ReapChild(int &status, int &host_pid) {
    siginfo_t info;
    memset(&info, 0, sizeof(info));
    int ret = waitid(P_ALL, 0, &info, WEXITED | WNOHANG | WNOWAIT);
    host_pid = 0;
    if (ret == 0 && info.si_pid > 0) {
        host_pid = algo_lib::GetChildHostPid(info.si_pid);
        ret = waitpid(info.si_pid, &status, 0);
    }
    return ret;
}

// Arrange for this process to get SIGKILL when its parent exits.  Call it in a child
// between fork and exec, or in a running process.  Linux uses PR_SET_PDEATHSIG,
// which survives exec and clears in a forked child.  On macOS a running algo_lib
// process watches its parent on its own queue, and a child between fork and exec
// passes its pid and its parent's through ALGO_DIE_WITH for IohookInit to watch from
// startup.  So there the guarantee holds only for algo_lib programs whose loop reads
// the queue; another program, or one in a blocking call, outlives its parent.
// Without it a cluster's processes outlive a killed supervisor and spin.
void algo_lib::DieWithParent() {
#if defined(__MACH__)
    pid_t parent = getppid();
    if (!DieWithWatchQ(i32(parent))) {
        char pids[64];
        snprintf(pids, sizeof(pids), "%d:%d", int(getpid()), int(parent));
        (void)setenv(algo_lib::dev_envvar_ALGO_DIE_WITH, pids, 1);
    }
#elif __FreeBSD__>0 || defined(__CYGWIN__) || defined(WIN32)
    // no way to make a child exit when its parent dies
#else
    prctl(PR_SET_PDEATHSIG, SIGKILL);
    prctl(PR_SET_DUMPABLE, 1, 0, 0, 0); // produce dump as a child
#endif
}

// Return the name of the temp directory, defaulting to temp/<procname> from argv[0],
// and create the directory as needed.
algo::strptr algo_lib::GetTempDir() {
    if (_db.tempdir == "") {
        algo::strptr procname = algo::Pathcomp(algo::strptr(algo_lib::_db.argv[0]), "/RR");
        _db.tempdir << "temp/" << procname;
        mkdir("temp",0755);
        mkdir(Zeroterm(_db.tempdir),0755);// process-specific subdirectory
    }
    return _db.tempdir;
}

// Create a temp file under _db.tempdir and point tempfile.fildes at it.  PREFIX is a
// namespace-unique name such as "amc.xyz", which makes "temp/amc/xyz.XXXXXX".  The
// computed filename is saved to tempfile.filename.
void algo_lib::TempfileInitX(algo_lib::FTempfile &tempfile, strptr prefix) {
    if (tempfile.fildes.fd == algo::Fildes()) {
        tempfile.filename = DirFileJoin(GetTempDir(),tempstr()<<prefix<<".XXXXXX");
        mode_t mask = umask(S_IXUSR | S_IRWXG | S_IWOTH | S_IXOTH);
        tempfile.fildes.fd = algo::Fildes(mkstemp((char*)Zeroterm(tempfile.filename)));
        umask(mask);
        vrfy(fildes_XrefMaybe(tempfile.fildes), algo_lib::_db.errtext);
        errno_vrfy(!(tempfile.fildes.fd == algo::Fildes())
                   , tempstr()<<"algo_lib.tempfile"
                   <<Keyval("filename",tempfile.filename));
    }
}

void algo_lib::fildes_Cleanup(algo_lib::FTempfile &tempfile) {
    if (ch_N(tempfile.filename)) {
        unlink(Zeroterm(tempfile.filename));
    }
}

// Return a pseudorandom double uniform over [0, SCALE], from the C library's
// deterministic random().  Fit for test data and jitter, never for a secret.
double algo::double_WeakRandom(double scale) {
    // coverity[dont_call]
    return (double(random()) / double((1u<<31)-1)) * scale;
}

// Return a pseudorandom i32 over [0, MODULO) from the weak generator of
// double_WeakRandom, folded by %, so unless MODULO divides 2^31 low residues come up
// slightly more often.  A MODULO of one or less yields zero.
i32 algo::i32_WeakRandom(i32 modulo) {
    // coverity[dont_call]
    return random() % i32_Max(modulo,1);
}

// -----------------------------------------------------------------------------

// Interpret REDIRECT and return the resulting unique fd, closable with close(), or
// -1 when no redirect applies.  Redirects: >file (write), <file (read), >>file
// (append), >&fd and <&fd (point at fd).
int algo_lib::CreateRedirect(strptr redirect) {
    algo::StringIter iter(Trimmed(redirect));
    algo::FileFlags flags;
    int src_fd = -1;
    bool try_dup = false;
    if (SkipChar(iter,'<')) {// <
        flags = flags | algo_FileFlags_read;
        try_dup = true;
    } else if (SkipChar(iter, '>')) {// > or >>
        flags = flags | algo_FileFlags_write;
        if (SkipChar(iter,'>')) {
            flags = flags | algo_FileFlags_append;
        }
        try_dup = true;
    }
    // return existing fd
    if (try_dup && SkipChar(iter,'&')) {// >&, <&, >>& forms
        src_fd = dup(ParseI32(iter,-1));
    }
    // open file with flags
    if (src_fd == -1 && !iter.EofQ()) {// try filename
        tempstr fname;
        fname << Trimmed(iter.Rest());
        src_fd = algo::OpenFile(Zeroterm(fname), flags).value;
    }
    return src_fd;
}

// -----------------------------------------------------------------------------

// True if REDIRECT names a filesystem path.  A pipe "|" or an fd dup "<&N"/">&N" is
// internal plumbing, so _ToCmdline/ProcToCmdline omit it.
bool algo_lib::RedirectFileQ(strptr redirect) {
    bool ret = false;
    if (ch_N(redirect) && redirect != "|") {
        algo::StringIter iter(Trimmed(redirect));
        if (SkipChar(iter,'<')) {
            // input redirect operator consumed
        } else if (SkipChar(iter,'>')) {
            (void)SkipChar(iter,'>');// optional second '>' (append)
        }
        // "&" after the operator marks an fd dup (internal); otherwise a path
        ret = !SkipChar(iter,'&');
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Close FD if it holds a valid descriptor (value>=0), then mark it invalid.
// No-op when FD is already invalid.
void algo_lib::Close(algo::Fildes &fd) {
    if (fd.value >= 0) {
        (void)close(fd.value);
        fd.value = -1;
    }
}

// -----------------------------------------------------------------------------

bool algo_lib::IpmaskValidQ(const strptr ipmask) {
    bool valid = true;
    ietf::Ipv4 ip;
    strptr ip_str = Pathcomp(ipmask, "/LL");
    valid &= ietf::Ipv4_ReadStrptrMaybe(ip, ip_str);
    i32 i = Find(ipmask,'/');
    if (valid && i != -1) {
        strptr subnet_mask = Pathcomp(ipmask, "/RR");
        algo::StringIter iter(subnet_mask);
        u32 mask_len = 0;
        valid  = ch_N(subnet_mask) > 0 && TryParseU32(iter, mask_len);
        // 0.0.0.0/0 is valid
        valid  = valid && ((ip.ipv4 == 0 && mask_len == 0) || (mask_len > 0 && mask_len <=32));
        // /32 is valid for any addr
        valid  = valid && (mask_len == 32 || (ip.ipv4 << mask_len == 0));
    }
    return valid;
}

// -----------------------------------------------------------------------------

// Return TRUE if current user is root.
// #AL# is this more correct than checking that effective uid is 0?
bool algo_lib::RootQ() {
    //return geteuid()==0;
    return getenv(algo_lib::dev_envvar_USER)==strptr("root");
}

// -----------------------------------------------------------------------------

// Return the name of the user running this command, or of the original user under sudo.
tempstr algo_lib::EffectiveUser() {
    tempstr user(getenv(algo_lib::dev_envvar_USER));
    tempstr susr(getenv(algo_lib::dev_envvar_SUDO_USER));
    if (RootQ() && ch_N(susr)) {
        user = susr;
    }
    return user;
}

// -----------------------------------------------------------------------------

// if OWN_FD is cleared, clean up file descriptor before it is closed
void algo_lib::file_Cleanup(algo_lib::InTextFile &file) {
    if (!file.own_fd) {
        file.file.fd = algo::Fildes();
    }
}

// -----------------------------------------------------------------------------

// Send signal SIG to each process in the child tree of PID, in post-order, and to PID
// itself when KILL_TOPMOST.  Return the number of processes signaled.  A failing
// kill() prints an error and does not throw.  Linux only.
int algo_lib::KillRecurse(int pid, int sig, bool kill_topmost) {
    int ret(0);
#ifdef __linux__
    if (pid>0) {
        ind_beg(algo::Dir_curs,T,tempstr()<<"/proc/"<<pid<<"/task/*") {
            cstring ch_file(algo::DirFileJoin(T.pathname,"children"));
            cstring ch(algo::FileToString(ch_file,algo::FileFlags()));
            algo::StringIter iter(ch);
            i64 ch_pid;
            while (TryParseI64(iter, ch_pid)) {
                ret += KillRecurse(ch_pid,sig,true);
            }
        }ind_end;
        if (kill_topmost) {
            int err = kill(pid,sig)==0 ? 0 : errno;
            if (err && err != ESRCH) {
                prerr("kill "<<pid<<" "<<sig<<": "<<strerror(err));
            }
            ret += err ? 0 : 1;
        }
    }
#else
    (void)pid;
    (void)sig;
    (void)kill_topmost;
#endif
    return ret;
}

// -----------------------------------------------------------------------------

// Read the hex digits of STR into RESULT, as /proc writes an address or capability
// set.  Return TRUE when STR was one or more hex digits only.
bool algo_lib::ReadHexU64(algo::strptr str, u64 &result) {
    bool ok = str.n_elems > 0;
    result = 0;
    for (int i = 0; i < str.n_elems && ok; i++) {
        u8 digit = 0;
        ok = algo::ParseHex1(str.elems[i], digit) != 0;
        result = result * 16 + digit;
    }
    return ok;
}

// The directory of this host's shared memory segments.  Every lib_ams segment is a
// file here, and the free space of its filesystem bounds them.  It is RAM-backed: a
// tmpfs at /dev/shm on Linux, a RAM disk at /Volumes/shm on macOS, which has no tmpfs.
algo::strptr algo_lib::ShmDir() {
#if defined(__MACH__)
    algo::strptr ret("/Volumes/shm");
#else
    algo::strptr ret("/dev/shm");
#endif
    return ret;
}

// -----------------------------------------------------------------------------

#if defined(__MACH__)
// Run CMD under bash with its output discarded, and return whether it exited 0.
static bool ShmCmdMaybe(algo::strptr cmd) {
    int status = 0;
    (void)algo::SysEval(cmd, algo::FailokQ(true), 1 << 16, false, &status);
    return status == 0;
}

// Attach a RAM disk of BYTES, format it HFS+ under the name shm and mount
// it nobrowse, so it appears at algo_lib::ShmDir, hidden from Finder, with mode 1777.
// diskutil image attach prints the bare device (/dev/diskN).  A disk that did not become
// the directory, as when a same-named volume sends the mount elsewhere, is ejected, so a
// failure leaves no memory attached.
static void ShmDiskMount(i64 bytes) {
    int status = 0;
    tempstr attach(algo::SysEval(tempstr() << "diskutil image attach --noMount ram://" << bytes / 512
                                 , algo::FailokQ(true), 1 << 16, false, &status));
    algo::strptr disk = algo::Trimmed(attach);
    if (status == 0 && algo::StartsWithQ(disk, "/dev/disk")) {
        tempstr dev(algo::strptr_ToBash(disk));
        tempstr dir(algo_lib::ShmDir());
        bool ok = ShmCmdMaybe(tempstr() << "newfs_hfs -v shm " << dev);
        ok = ok && ShmCmdMaybe(tempstr() << "diskutil mount nobrowse " << dev);
        ok = ok && DirectoryQ(dir);
        ok = ok && chmod(Zeroterm(dir), 01777) == 0;
        if (!ok) {
            (void)ShmCmdMaybe(tempstr() << "diskutil eject " << dev);
        }
    }
}
#endif

// -----------------------------------------------------------------------------

// Make sure the segment directory exists, mounting it where this process can, and
// return whether it exists.  The cluster supervisor and the test runners call it before
// making segments.
// Linux has the tmpfs already.  On macOS any account may create and mount a RAM
// disk, so one of BYTES (default 8 GiB, for a host that many test runs share) goes to
// /Volumes/shm, mode 1777, hidden from Finder (ShmDiskMount).  The first caller after a
// boot sets the size, and a later caller uses the disk it finds, whatever its size.  It
// records no owners because only root can turn ownership on; a managed host mounts one
// with owners at boot, and atf_ci -reap sweeps only a disk that records them.
// Supervisors and runners start at once, so the check and the mount run under an
// exclusive lock on a file in /tmp, and the check repeats under the lock.
bool algo_lib::ShmDirMount(i64 bytes DFLTVAL(i64(8) << 30)) {
    bool ret = DirectoryQ(algo_lib::ShmDir());
#if defined(__MACH__)
    if (!ret) {
        // every account's supervisor and runner shares this lock; it is opened read-only and through no link
        int lock = open("/tmp/shmdir.lock", O_RDONLY | O_CREAT | O_NOFOLLOW | O_CLOEXEC, 0644); // ignore:tmp_name shared lock
        if (lock >= 0) {
            (void)flock(lock, LOCK_EX);
        }
        if (!DirectoryQ(algo_lib::ShmDir())) {
            ShmDiskMount(bytes);
        }
        ret = DirectoryQ(algo_lib::ShmDir());
        if (lock >= 0) {
            (void)close(lock);
        }
    }
#else
    (void)bytes; // the tmpfs has its size already
#endif
    return ret;
}

// -----------------------------------------------------------------------------

// Take back the effective uid this program started with, the owner of a set-user-id
// file, so the next system call runs with that owner's rights.  algo_lib::Userinit
// gave the uid up at start; call algo_lib::PrivDrop right after the call returns.
// Without the bit this changes nothing; off Linux it does nothing.
void algo_lib::PrivRaise() {
#if defined(__linux__)
    uid_t ruid = 0;
    uid_t euid = 0;
    uid_t suid = 0;
    // a refusal leaves the caller's uid in force, and the guarded call fails with EPERM
    int rc = getresuid(&ruid, &euid, &suid) == 0 ? seteuid(suid) : -1;
    (void)rc;
#endif
}

// -----------------------------------------------------------------------------

// Give up the effective uid that algo_lib::PrivRaise took back, so later calls run
// with the rights of the user who started the program.  Stop the program when the
// kernel refuses, since a program left privileged would act for a caller it cannot
// vouch for.  A real uid of root keeps the effective uid, because a root parent that
// set only its effective uid before exec would make a drop to the real uid root.
void algo_lib::PrivDrop() {
    if (geteuid() != getuid() && getuid() != 0) {
        if (seteuid(getuid()) != 0) {
            _exit(127);
        }
    }
}

// -----------------------------------------------------------------------------

// Read where the kernel holds PID: its state letter into STATE (R running, S
// sleeping, D uninterruptible sleep, T stopped, Z zombie) and the kernel function it
// waits in into WCHAN, empty while it runs.  Return TRUE when the state was read;
// FALSE, with both empty, for a gone pid or a platform with no /proc.
// A process in D takes no signal, SIGKILL included, until its call returns, so these
// two figures tell a slow death from an impossible one.  Neither file takes the
// process's memory lock, so asking about a stuck process does not get stuck.
// The state is the first word after the last `)` of the stat line, because comm may
// hold spaces and parentheses.  A wchan of `0` means not waiting.
bool algo_lib::ProcKernelState(int pid, algo::cstring &state, algo::cstring &wchan) {
    ch_RemoveAll(state);
    ch_RemoveAll(wchan);
#ifdef __linux__
    algo::cstring stat = algo::FileToString(tempstr() << "/proc/" << pid << "/stat", algo::FileFlags());
    state = Pathcomp(Trimmed(Pathcomp(stat, ")RR")), " LL");
    if (ch_N(state)) {
        wchan = Trimmed(algo::FileToString(tempstr() << "/proc/" << pid << "/wchan", algo::FileFlags()));
    }
    if (wchan == "0") {
        ch_RemoveAll(wchan);
    }
#else
    (void)pid;
#endif
    return ch_N(state) > 0;
}

// -----------------------------------------------------------------------------

// Return TRUE when process PID is on its way to a core of signal SIGNO: the kernel reports it
// writing a core (CoreDumping), or, unless DUMPING asks for that alone, SIGNO is pending or
// caught and blocked, which is how it reads while its handler runs.  A SIGKILL in that time
// cuts the core short, so a caller that would re-kill a process lets this one finish.  FALSE
// for a gone pid, one that ignores SIGNO, and a platform with no /proc.
bool algo_lib::CoreDumpQ(int pid, int signo, bool dumping DFLTVAL(false)) {
    bool ret = false;
#ifdef __linux__
    u64 bit = signo > 0 && signo <= 64 ? u64(1) << (signo - 1) : 0;
    u64 pend = 0, blk = 0, cgt = 0;
    ind_beg(algo::FileLine_curs, line, tempstr() << "/proc/" << pid << "/status") {
        algo::strptr key = Pathcomp(line, ":LL");
        algo::strptr val = Trimmed(Pathcomp(line, ":LR"));
        tempstr hex(val);
        u64 mask = strtoull(Zeroterm(hex), NULL, 16);
        if (key == "CoreDumping") {
            ret = ret || val == "1";
        } else if (key == "SigPnd" || key == "ShdPnd") {
            pend |= mask;
        } else if (key == "SigBlk") {
            blk = mask;
        } else if (key == "SigCgt") {
            cgt = mask;
        }
    }ind_end;
    ret = ret || (!dumping && ((pend & bit) != 0 || ((blk & bit) != 0 && (cgt & bit) != 0)));
#else
    (void)pid;
    (void)signo;
    (void)dumping;
#endif
    return ret;
}

// Return the name of the program process PID runs, as the kernel keeps it, or "" when
// PID is gone.  Linux reads /proc/<pid>/comm; macOS uses libproc.
tempstr algo_lib::GetProcName(i32 pid) {
    tempstr ret;
#ifdef __linux__
    ret << algo::Trimmed(algo::FileToString(tempstr() << "/proc/" << pid << "/comm", algo::FileFlags()));
#elif defined(__MACH__)
    char name[2 * MAXCOMLEN + 1];
    memset(name, 0, sizeof(name));
    if (pid > 0 && proc_name(pid, name, sizeof(name)) > 0) {
        ret << strptr(name);
    }
#else
    (void)pid;
#endif
    return ret;
}

// -----------------------------------------------------------------------------

// Return the start time of process PID, or "" when PID is gone.  A pid the kernel gave to
// another process starts at another time, so pid and start time name one process.  Linux
// reads field 22 of /proc/<pid>/stat in clock ticks: the fields after the last `)` start at
// field 3, since the command name may hold spaces and parentheses.  macOS uses libproc.
tempstr algo_lib::GetProcStart(i32 pid) {
    tempstr ret;
#ifdef __linux__
    algo::cstring stat;
    if (pid > 0) {
        stat = algo::FileToString(tempstr()<<"/proc/"<<pid<<"/stat", algo::FileFlags());
    }
    int idx = 0;
    ind_beg(algo::Word_curs, word, Pathcomp(stat, ")RR")) {
        if (idx == 19) {
            ret = word;
        }
        idx++;
    }ind_end;
#elif defined(__MACH__)
    struct proc_bsdinfo info;
    if (pid > 0 && proc_pidinfo(pid, PROC_PIDTBSDINFO, 0, &info, sizeof(info)) == int(sizeof(info))) {
        ret << info.pbi_start_tvsec << "." << info.pbi_start_tvusec;
    }
#else
    (void)pid;
#endif
    return ret;
}

// -----------------------------------------------------------------------------

// Append the id of every process on the host to PID.  Linux lists the numeric
// directories of /proc; macOS uses libproc.
void algo_lib::ListProcPid(algo::U32Ary &pid) {
#ifdef __linux__
    ind_beg(algo::Dir_curs, entry, "/proc/*") {
        int id = algo::ParseI32(entry.filename, 0);
        if (id > 0) {
            ary_Alloc(pid) = u32(id);
        }
    }ind_end;
#elif defined(__MACH__)
    // the first call counts the processes; the list leaves room for new ones
    int nproc = proc_listallpids(NULL, 0);
    algo::ByteAry buf;
    algo::aryptr<u8> raw = ary_AllocN(buf, i64(nproc + 64) * i64(sizeof(int)));
    int nlist = nproc > 0 ? proc_listallpids(raw.elems, raw.n_elems) : 0;
    for (int i = 0; i < nlist; i++) {
        int id = 0;
        memcpy(&id, raw.elems + i * sizeof(int), sizeof(int));
        if (id > 0) {
            ary_Alloc(pid) = u32(id);
        }
    }
#else
    (void)pid;
#endif
}

// -----------------------------------------------------------------------------

// Return the environment of process PID as NUL-ended `name=value` entries, or empty
// for a gone or zombie process, an unreadable one, or an unsupported platform.
// Linux reads /proc/<pid>/environ.  macOS uses sysctl KERN_PROCARGS2, whose buffer
// holds the argument count, the path, NUL padding, the arguments, then the environment.
tempstr algo_lib::GetProcEnviron(int pid) {
    tempstr ret;
#ifdef __linux__
    algo_lib::FFildes fd;
    fd.fd = algo::OpenRead(tempstr() << "/proc/" << pid << "/environ", algo::FileFlags());
    if (ValidQ(fd.fd)) {
        ret << algo::FdToString(fd.fd);
    }
#elif defined(__MACH__)
    int argmax = 0;
    size_t argmax_size = sizeof(argmax);
    int mib_argmax[2] = {CTL_KERN, KERN_ARGMAX};
    bool ok = sysctl(mib_argmax, 2, &argmax, &argmax_size, NULL, 0) == 0 && argmax > int(sizeof(int));
    algo::ByteAry buf;
    size_t size = ok ? size_t(argmax) : 0;
    algo::aryptr<u8> raw = ary_AllocN(buf, i64(size));
    int mib_args[3] = {CTL_KERN, KERN_PROCARGS2, pid};
    ok = ok && sysctl(mib_args, 3, raw.elems, &size, NULL, 0) == 0 && size > sizeof(int);
    if (ok) {
        const char *p = (const char*)raw.elems;
        int argc = 0;
        memcpy(&argc, p, sizeof(int));
        size_t i = sizeof(int);
        // the executable's path, then the NULs that pad it
        while (i < size && p[i] != 0) {
            i++;
        }
        while (i < size && p[i] == 0) {
            i++;
        }
        for (int n = 0; n < argc && i < size; n++) {
            while (i < size && p[i] != 0) {
                i++;
            }
            i++;
        }
        while (i < size && p[i] != 0) {
            size_t start = i;
            while (i < size && p[i] != 0) {
                i++;
            }
            ret << algo::strptr(p + start, int(i - start)) << '\0';
            i++;
        }
    }
#else
    (void)pid;
#endif
    return ret;
}

// -----------------------------------------------------------------------------

// Return directory of the worktree named NAME (empty name -> empty result)
tempstr algo_lib::WtDir(algo::strptr name) {
    tempstr ret;
    if (name != "") {
        ret << "wt/" << name;
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Return directory of the sandbox named NAME, below the checkout that makes it (empty name
// -> empty result).  A sandbox lives under temp/, since it holds only what a reset makes again.
tempstr algo_lib::SandboxDir(algo::strptr name) {
    tempstr ret;
    if (name != "") {
        ret << "temp/sandbox/" << name;
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Delete the object files, static archives and coverage notes under each build directory of
// the checkout at DIR; executables and shared libraries stay.  Take abt's build lock and keep
// the objects of a directory whose lock is taken, since a link would fail; a TOOL.keep line
// names it.  Skip the build/release link and tools linked from the main checkout.
static void StripBuild(strptr dir, strptr tool) {
    ind_beg(algo::Dir_curs, entry, algo::DirFileJoin(dir,"build/*")) if (entry.is_dir) {
        algo_lib::FLockfile lockfile;
        if (algo_lib::LockFileInit(lockfile, algo::DirFileJoin(entry.pathname,"abt.lock"), algo::FailokQ(true))) {
            algo::SysCmd(tempstr()<<"find "<<algo::strptr_ToBash(entry.pathname)<<" -type f"
                         <<" \\( -name '*.o' -o -name '*.a' -o -name '*.gcno' \\) -delete", algo::FailokQ(true));
        } else {
            prlog(tool<<".keep"
                  <<Keyval("dir",entry.pathname)
                  <<Keyval("comment","abt builds here; objects kept"));
        }
    }ind_end;
}

// -----------------------------------------------------------------------------

// Remove each entry of DIR that holds no path a process holds in PROCPATH (GetProcPath lines),
// and name each kept entry with a TOOL.keep line.  Dot entries stay.  rm deletes an entry, so a
// link goes and its target stays.
static void RemoveIdle(strptr dir, strptr procpath, strptr tool) {
    tempstr abs(algo::DirectoryQ(dir) ? algo::GetFullPath(dir) : tempstr());
    if (abs != "") {
        // fnmatch's * matches a leading dot, and git tracks temp/.empty and temp/.ffskip
        ind_beg(algo::Dir_curs, entry, tempstr()<<abs<<"/*") if (!algo::StartsWithQ(entry.filename, ".")) {
            if (algo_lib::GetPathPid(procpath, entry.pathname, " ") != "") {
                prlog(tool<<".keep"
                      <<Keyval("dir",entry.pathname)
                      <<Keyval("comment","a process holds a file inside; kept"));
            } else {
                algo::SysCmd(tempstr()<<"rm -rf "<<algo::strptr_ToBash(entry.pathname), algo::FailokQ(true));
            }
        }ind_end;
    }
}

// -----------------------------------------------------------------------------

// Shrink the checkout at DIR, a sandbox, to its source and programs: build directories lose
// their objects, and temp/sandbox/, temp/ and wt/ lose every entry no process works in, so a
// busy sandbox keeps only itself.  A TOOL.keep line names each kept entry.  Source stays, so a
// strip loses no work.
void algo_lib::StripCheckout(strptr dir, strptr tool) {
    StripBuild(dir, tool);
    tempstr procpath(GetProcPath(true));
    RemoveIdle(algo::DirFileJoin(dir,"temp/sandbox"), procpath, tool);
    RemoveIdle(algo::DirFileJoin(dir,"temp"), procpath, tool);
    RemoveIdle(algo::DirFileJoin(dir,"wt"), procpath, tool);
    algo::SysCmd(tempstr()<<"git -C "<<algo::strptr_ToBash(dir)<<" worktree prune", algo::FailokQ(true));
}

// -----------------------------------------------------------------------------

// Give the checkout at DIR, cut from the current directory (a branch worktree, a worktree
// sandbox), a symlink to each dataset attached under run/ of the current directory, so a
// tool there reads the same rows at its default -invdir.  Return false, with an
// algo_lib.runlink line, when a link cannot be made; true when every one stands or none is
// attached.  run/ is gitignored, so git gives DIR none of them.  The link names the
// resolved path, whether the attachment is a symlink or a clone, since a relative target
// would name another directory.  An entry DIR holds that resolves (a link made earlier, a
// file git checked out) stays; a dangling one is replaced.  A dot entry (run/.empty) is git's.
bool algo_lib::LinkRunMaybe(strptr dir) {
    bool ok = true;
    ind_beg(algo::Dir_curs, entry, "run/*") if (!algo::StartsWithQ(entry.filename, ".")) {
        tempstr target(algo::GetFullPath(entry.pathname));
        tempstr link(algo::DirFileJoin(algo::DirFileJoin(dir, "run"), entry.filename));
        if (target != "" && algo::GetFullPath(link) == "") {
            (void)algo::DeleteFile(link);
            algo::CreateDirRecurse(algo::GetDirName(link), false);
            if (symlink(Zeroterm(target), Zeroterm(link)) != 0) {
                prlog("algo_lib.runlink"
                      <<Keyval("link",link)
                      <<Keyval("target",target)
                      <<Keyval("comment",strerror(errno)));
                ok = false;
            }
        }
    }ind_end;
    return ok;
}

// -----------------------------------------------------------------------------

// Append to PATHS each lock file in ADMIN, the admin dir of a linked git worktree
// (.git/worktrees/<name>), that a killed git command can leave there: every *.lock and
// logs/*.lock.  A stale one fails the next git command that takes it (git commit takes
// MERGE_RR.lock under rerere.enabled).  The common dir's locks, which every worktree takes,
// lie outside ADMIN.  An ADMIN with no commondir file is no linked worktree's, and adds none.
void algo_lib::ListGitLocks(strptr admin, algo::StringAry &paths) {
    if (algo::FileQ(algo::DirFileJoin(admin, "commondir"))) {
        ind_beg(algo::Word_curs, pattern, "*.lock logs/*.lock") {
            ind_beg(algo::Dir_curs, entry, algo::DirFileJoin(admin, pattern)) if (!entry.is_dir) {
                algo::ary_Alloc(paths) = entry.pathname;
            }ind_end;
        }ind_end;
    }
}

// -----------------------------------------------------------------------------

// True when the current directory is in a worktree or a sandbox and not the main checkout.
// A linked worktree's .git is a gitdir-pointer file, the main checkout's a directory.  A
// cow-farm sandbox has its own .git directory, so its temp/sandbox/ path component finds it.
bool algo_lib::WorktreeQ() {
    bool ret = algo::FileQ(".git");
    if (!ret) {
        ret = FindStr(algo::GetCurDir(), "/temp/sandbox/", true) >= 0;
    }
    return ret;
}

// -----------------------------------------------------------------------------

// True when TEXT is a pattern: it holds a `%`, which no project path, account name or
// directory contains.
bool algo_lib::PatternQ(algo::strptr text) {
    return algo::FindChar(text, '%') >= 0;
}

// True when VALUE is what PATTERN names: VALUE itself, or, for a pattern (see
// PatternQ), any value the sql-style pattern matches, `%` standing for any run of
// characters, `/` included.
bool algo_lib::MatchPatternQ(algo::strptr pattern, algo::strptr value) {
    bool ret = pattern == value;
    if (!ret && PatternQ(pattern)) {
        algo_lib::Regx regx;
        Regx_ReadSql(regx, pattern, true);
        ret = Regx_Match(regx, value);
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Enter sandbox directory remember previous directory
void algo_lib::PushDir(algo::strptr dir) {
    ary_Alloc(algo_lib::_db.dirstack)=algo::GetCurDir();
    verblog("pushd "<<dir);
    errno_vrfy(chdir(Zeroterm(tempstr()<<dir))==0, "chdir");
}

// -----------------------------------------------------------------------------

// Change to the directory that was current before sandbox mode.  Balance with PushDir.
void algo_lib::PopDir() {
    if (ary_N(algo_lib::_db.dirstack)) {
        verblog("popd");
        errno_vrfy(chdir(Zeroterm(ary_qLast(algo_lib::_db.dirstack)))==0, "chdir");
        ary_RemoveLast(algo_lib::_db.dirstack);
    }
}

// -----------------------------------------------------------------------------

static void unix_Decode(algo_lib::FErrns &errns, i32 &code) {
    errns.outstr <<algo::reset<<strerror(code);
}

// Global initializer, called from algo_lib::FDb_Init
void algo_lib::errns_Userinit() {
    // add unix error decoder
    {
        algo_lib::FErrns &errns = *errns_Find(algo_Errns_unix);
        decode_Set2(errns,errns,unix_Decode);

    }
}

void algo_lib::UpdateRate(algo::I64Rate &rate, i64 val) {
    rate.delta=val-rate.last;
    rate.last=val;
}

// For InlineOnce and TimeHookOnce steps, break out of the enclosing while loop over
// timeouts.  Call it when the step learns that no further progress is possible.
void algo_lib::EndStep() {
    algo_lib::_db.step_limit.value = 0;
}

// Return true when this process started from a set-user-id file: the kernel keeps
// the owner's uid as the saved uid, which differs from the caller's real uid.  A
// platform without getresuid compares the effective uid.
static bool SetuidQ() {
    bool ret = geteuid() != getuid();
#if defined(__linux__)
    uid_t ruid = 0;
    uid_t euid = 0;
    uid_t suid = 0;
    ret = getresuid(&ruid, &euid, &suid) == 0 && suid != ruid;
#endif
    return ret;
}

// Return whether PID, the value of ALGOFATALPID, is the pid of this process as it sees it, which
// the spawn of a child its supervisor reaps wrote at the exec (algo_lib.Spawn.pidenv).  An exec
// keeps the pid, so a process the child runs in place (bash -c running one command) passes; any
// fork changes it, so a descendant fails, whoever its parent becomes.
bool algo_lib::FatalPidQ(algo::strptr pid) {
    return ch_N(pid) > 0 && algo::ParseI64(pid, -1) == i64(getpid());
}

// Name the file a fail-stop writes its report to, in the directory ALGOFATALDIR names, one file
// per pid, when ALGOFATALPID names this process (FatalPidQ).
// Stderr belongs to the spawner, and a supervised process's report would land in the
// supervisor's log and miss the records its cluster reads.  The supervisor reaps the
// pid, so it can read back what the pid wrote about its death.
// The path is composed and zero-terminated here, while memory is plentiful, because
// the writer runs after an allocation failed.  An unset ALGOFATALDIR, or an ALGOFATALPID that
// names another process, leaves the field empty and the report goes to stderr alone.
// A set-user-id program names no record: the caller controls the environment and
// could link the created file to any path.  It reports to stderr alone.
// A supervisor names the directory and the child's pid to each child it reaps
// (algo_lib.FProc.fataldir), so a descendant the child starts writes no record there, where no
// reap would read or remove it.  A descendant also sets its soft core limit to 0, for itself and
// what it starts: no reap keeps its core, and the ceiling it inherited is a module's memory.
static void FatalRecordInit() {
    algo_lib::_db.fatalerr_pid = getpid();
    algo::strptr dir = algo::strptr(getenv(algo_lib::dev_envvar_ALGOFATALDIR));
    algo::strptr pid = algo::strptr(getenv(algo_lib::dev_envvar_ALGOFATALPID));
    if (SetuidQ()) {
        // the caller chose the environment; report to stderr alone
    } else if (ch_N(dir) > 0 && algo_lib::FatalPidQ(pid)) {
        // absolute, because the crash handler enters the core directory before it writes the record
        tempstr absdir(algo::GetFullPath(dir));
        algo::strptr base = ch_N(absdir) > 0 ? algo::strptr(absdir) : dir;
        algo_lib::_db.fatalerr_file << algo_lib::GetDeathFile(base, algo_lib::GetHostPid(), "fatal");
        algo::Zeroterm(algo_lib::_db.fatalerr_file);
        algo_lib::_db.fatalerr_coredir << algo_lib::GetDeathFile(base, algo_lib::GetHostPid(), "core");
        algo::Zeroterm(algo_lib::_db.fatalerr_coredir);
    } else if (ch_N(dir) > 0 && ch_N(pid) > 0) {
        // a descendant of a reaped process: no reap keeps its core
        struct rlimit rlim;
        if (getrlimit(RLIMIT_CORE, &rlim) == 0) {
            rlim.rlim_cur = 0;
            (void)setrlimit(RLIMIT_CORE, &rlim);
        }
    }
}

// Return DIR/<PID>.<EXT>, a file the death of host pid PID leaves in the supervisor's fatal
// directory: EXT fatal names its record, EXT core the directory its core lands in.  The child,
// its relay and the reap name each file by this function.
tempstr algo_lib::GetDeathFile(algo::strptr dir, int pid, algo::strptr ext) {
    tempstr ret;
    ret << dir << "/" << pid << "." << ext;
    return ret;
}

// Return the separate debug file of the binary at PATH: <dir>/.debug/<file>.debug, where the Linux
// link writes it, -clean deletes it, and a packer finds it from the binary's path.
tempstr algo_lib::GetDebugfile(algo::strptr path) {
    tempstr ret;
    ret << DirFileJoin(DirFileJoin(Pathcomp(path, "/RL"), ".debug"), Pathcomp(path, "/RR")) << ".debug";
    return ret;
}

// Prepare this process's library state before the arguments are read: drop a
// set-user-id owner's uid, arm the fatal path, and install the signal handlers.
// A set-user-id program starts as the file owner with caller-chosen arguments,
// environment and directory, so a parse error over a path linked to a root-only
// file would print it.  So the first statement takes the caller's uid and keeps the
// owner's as the saved uid, before the fatal record, the arguments or any input is
// read; algo_lib::PrivRaise restores the owner's uid around one system call.
void algo_lib::Userinit() {
    // the first statement: run as the caller from here on
    algo_lib::PrivDrop();
    // Arm the fatal path first, because a death during startup is the hardest to recover.
    // The reserve lets a report compose its build, backtrace and trace counters without
    // allocating after an allocation failure.
    FatalRecordInit();
    ch_Reserve(algo_lib::_db.fatalerr, 32*1024);
    algo_lib::_db.last_signal = 0;
    // Arm the signal handler after the record and reserve exist, so a death by signal
    // states its cause.  The handler re-raises with the default disposition, so a core
    // is still produced.
    algo::SetupFatalSignals();
    ind_beg_aryptr(cstring, str, algo_lib::temp_strings_Getary()) {
        ch_Reserve(str, 256);
    }ind_end_aryptr;
    algo_lib::_db.n_temp = algo_lib::temp_strings_N();
    algo_lib::bh_timehook_Reserve(32);
    algo_lib::InitCpuHz();
}

// -----------------------------------------------------------------------------
// Ask the terminal PROMPT and read one line into OUT, echoing typed characters only
// when ECHO is set.  True once Enter is pressed; false, with OUT empty, when stdin is
// not a terminal or cannot be set up.
// It reads the descriptor a byte at a time because a stdio read would swallow typed
// input the next question needs.  Echo follows ECHO, applied without flushing pending
// input, so two pasted values survive into the second question.  The descriptor is
// made blocking, because an event-loop program leaves it non-blocking, and EAGAIN
// would read as an empty answer.
static bool ReadTermLine(algo::strptr prompt, algo::cstring &out, bool echo) {
    bool ok = false;
    out = "";
#if !defined(WIN32)
    ok = isatty(0) == 1;
    if (ok) {
        struct termios saved;
        struct termios quiet;
        int flags = fcntl(0, F_GETFL, 0);
        ok = flags != -1 && tcgetattr(0, &saved) == 0;
        if (ok) {
            quiet = saved;
            if (!echo) {
                quiet.c_lflag = quiet.c_lflag & ~tcflag_t(ECHO);
            }
            ok = tcsetattr(0, TCSANOW, &quiet) == 0
                && fcntl(0, F_SETFL, flags & ~O_NONBLOCK) != -1;
        }
        if (ok) {
            prlog_(prompt);
            char ch = 0;
            bool more = true;
            while (more) {
                ssize_t n = read(0, &ch, 1);
                if (n != 1 || ch == '\n') {
                    more = false;
                } else {
                    out << ch;
                }
            }
            fcntl(0, F_SETFL, flags);
            tcsetattr(0, TCSANOW, &saved);
            if (!echo) {
                prlog("");// the newline the user's Enter did not echo
            }
        }
    }
#endif
    return ok;
}

// -----------------------------------------------------------------------------
// Ask the terminal PROMPT for a secret into OUT, not shown as typed.  False, with
// OUT empty, when stdin is not a terminal; the caller should stop and say so.
bool algo_lib::ReadMasked(algo::strptr prompt, algo::cstring &out) {
    return ReadTermLine(prompt, out, false);
}

// -----------------------------------------------------------------------------
// Ask the terminal PROMPT for an echoed answer into OUT; false, with OUT empty, when
// stdin is not a terminal.  Pair it with ReadMasked: both read the descriptor
// directly, so a plain answer never swallows the secret typed after it.
bool algo_lib::ReadPlain(algo::strptr prompt, algo::cstring &out) {
    return ReadTermLine(prompt, out, true);
}

// -----------------------------------------------------------------------------

// Return the name of the kernel interface holding ipv4 address IP, or empty.  The
// address finds an interface that the inventory knows by another name.
tempstr algo_lib::KernelIntf(algo::strptr ip) {
    tempstr ret;
#if !defined(WIN32)
    struct ifaddrs *list = NULL;
    if (getifaddrs(&list) == 0) {
        for (struct ifaddrs *ifa = list; ifa; ifa = ifa->ifa_next) {
            if (ifa->ifa_addr && ifa->ifa_addr->sa_family == AF_INET && ret == "") {
                char buf[INET_ADDRSTRLEN];
                struct sockaddr_in *sin = (struct sockaddr_in *)ifa->ifa_addr;
                if (inet_ntop(AF_INET, &sin->sin_addr, buf, sizeof(buf)) && algo::strptr(buf) == ip) {
                    ret = ifa->ifa_name;
                }
            }
        }
        freeifaddrs(list);
    }
#endif
    return ret;
}

// Return VALUE through the SplitMix64 finalizer: a bijection of u64 that spreads every
// input bit over every output bit, so ids or seeds that come from a counter look random.
// A caller that mixes a counter adds 0x9e3779b97f4a7c15 (the SplitMix64 step) first.
u64 algo::Mix64(u64 value) {
    value = (value ^ (value >> 30)) * 0xbf58476d1ce4e5b9ULL;
    value = (value ^ (value >> 27)) * 0x94d049bb133111ebULL;
    return value ^ (value >> 31);
}

// Return the NUM/DEN nearest-rank percentile of the sorted samples SORTED: the sample at
// one-based rank ceil(num*n/den), in integer arithmetic, so p50 of two samples is the
// first and p100 the last.  A float rank truncates and sits one high, degenerating to
// the maximum for n <= 100.  Return 0 for no sample.
u64 algo::Percentile(algo::aryptr<u64> sorted, i64 num, i64 den) {
    i64 n = elems_N(sorted);
    return n == 0 ? 0 : sorted[i64_Min(n - 1, i64_Max(0, (num * n + den - 1) / den - 1))];
}
