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
// Target: samp_vod (exe) -- Sample video-on-demand index: clips, moderated chat and polls over HLS segment records
// Exceptions: yes
// Source: cpp/samp_vod/start.cpp
//
// -start and -stop: the local X2 a channel runs in.  -start starts a one-node X2
// under its run directory, creates the channel's streams, and starts the ingest, the
// moderator and the tally as userprocs.  The run directory is X2INITDIR when a test
// sets it, and run/public/vod otherwise.  chat is a directory, so chat/raw,
// chat/approved and chat/reject are its streams.  seg carries the dense index on
// segno that -play reads a clip's segments by, and rides the partition chat/approved
// rides, since the tally reads both.  clip indexes its keyed records so a clip is
// found by name.  /cut/vod/<chan> must exist before the first checkpoint: a seal into
// a missing directory is refused, and the userproc then resumes cold on every restart
// without saying so.  Every userproc runs in session vod, so -stop ends them by
// ending the session before it stops the supervisor.  A developer's shell may carry
// X2INITDIR pointed at an instance of their own, and -start deletes its run
// directory to begin fresh, so it marks the directory it makes with samp_vod.rundir
// and replaces only an absent, empty or marked one.

#include "include/algo.h"
#include "include/samp_vod.h"
#include "include/lib_x2cli.h"
#include "include/gen/x2rest_gen.h"
#include "include/gen/x2rest_gen.inl.h"

// Return the directory holding the local X2: its filesystem, logs and pidfile.
static tempstr GetRunDir() {
    strptr x2initdir = strptr(getenv(algo_lib::dev_envvar_X2INITDIR));
    tempstr ret;
    if (ch_N(x2initdir) > 0) {
        ret << x2initdir;
    } else {
        ret << "run/public/vod";
    }
    return ret;
}

// Return the proc name of the local X2's first supervisor, in the topology -topo
// names.  It starts every node of that topology.
static tempstr GetSupProc() {
    return tempstr() << samp_vod::_db.cmdline.topo << ".x2sup-0-0";
}

// Wait up to a minute for the supervisor to print READY_FOR_TEST in its log, and
// return whether it did.  The line appears once every node can serve.
static bool WaitReady() {
    tempstr logfile = algo::DirFileJoin(GetRunDir(), tempstr() << GetSupProc() << ".log");
    bool ready = algo::WaitFileLine(logfile, "READY_FOR_TEST", algo::UnDiffSecs(60));
    prlog("samp_vod.wait_ready" << Keyval("success", ready));
    return ready;
}

// Return the x2cli that the setup scripts and queries run: as root, on the first
// gateway of the X2 the tools find, failing at once when none answers.
static command::x2cli GetX2cli() {
    command::x2cli ret;
    ret.r = true;
    ret.gw = "first";
    ret.conn_max_retry = 0;
    return ret;
}

// Feed SCRIPT to x2cli as root and return whether every verb in it succeeded.  Its
// output goes to the file LOG.
static bool RunScript(strptr script, strptr log) {
    command::x2cli x2cli = GetX2cli();
    tempstr cmd;
    cmd << "echo " << algo::strptr_ToBash(script) << " | " << command::x2cli_ToCmdline(x2cli)
        << " >" << algo::strptr_ToBash(log) << " 2>&1";
    int rc = lib_x2cli::ChildRun(cmd);
    if (rc != 0) {
        prerr("samp_vod.script_failed"
              << Keyval("log", log)
              << Keyval("rc", rc));
    }
    return rc == 0;
}

// Return what x2cli prints for SCRIPT, a script of queries, and set OK to whether
// x2cli reached the X2 and answered every query.  A query for a missing row prints
// nothing and still succeeds, so an empty answer alone cannot tell a missing row from
// an X2 that is down.
tempstr samp_vod::QueryX2Status(strptr script, bool &ok) {
    command::x2cli x2cli = GetX2cli();
    tempstr cmd;
    cmd << "echo " << algo::strptr_ToBash(script) << " | " << command::x2cli_ToCmdline(x2cli) << " 2>/dev/null";
    int status = 0;
    tempstr ret = algo::SysEval(cmd, algo::FailokQ(true), 1 << 20, false, &status);
    ok = status == 0;
    return ret;
}

// Return what x2cli prints for SCRIPT, a script of queries; empty when nothing
// answers.
tempstr samp_vod::QueryX2(strptr script) {
    bool ok = false;
    return samp_vod::QueryX2Status(script, ok);
}

// Return the path of channel -chan's LEAF (samp_vod::GetChanPath) as one word of an x2cli
// line, quoted in ssim form (strptr_ToSsimWord), which x2cli reads, when the channel name needs it.
static tempstr ChanWord(strptr leaf) {
    return algo::strptr_ToSsimWord(samp_vod::GetChanPath(leaf));
}

// Return the x2cli script that creates the channel's directories and streams, and
// lets the x2ui console write the two streams a viewer writes.  A path that exists is
// kept and an ACL row is replaced, so the script is safe to repeat.  A viewer's
// browser reaches the gateway as ui, x2ui's principal for a reader who has not signed
// in.  ui reads /public, so the script grants ui w on view, where the console records
// a seek, and on chat/raw, where it posts a chat line.  The channel's userprocs alone
// write every other stream.  A grant on the channel directory would let any browser
// post to chat/approved and skip the moderator.
static tempstr GetPathScript() {
    tempstr ret;
    ret << "path " << ChanWord("chat") << " " << ChanWord("snap")
        << " " << algo::strptr_ToSsimWord(samp_vod::GetCutPath("")) << " -create -t:dir -p\n";
    ret << "path " << ChanWord("chat/raw") << " " << ChanWord("chat/approved")
        << " " << ChanWord("chat/reject")
        << " " << ChanWord("poll") << " " << ChanWord("view") << " -create\n";
    ret << "path " << ChanWord("snap/ingest") << " " << ChanWord("snap/moderate")
        << " " << ChanWord("snap/tally") << " -create\n";
    ret << "path " << ChanWord("clip") << " -create -keyed\n";
    ret << "acl " << ChanWord("view") << " -addperm:ui:+w\n";
    ret << "acl " << ChanWord("chat/raw") << " -addperm:ui:+w\n";
    return ret;
}

// Return the x2cli script that creates seg on the partition chat/approved rides, or an
// empty one when no stream listing names chat/approved.  The tally reads both streams,
// and a checkpointing reader's inputs ride one partition: records of two partitions
// would reach it in an order nothing records.  A stream's id names its partition
// first.
static tempstr GetSegScript() {
    tempstr ret;
    tempstr out = samp_vod::QueryX2(tempstr() << "stream " << ChanWord("chat/approved") << " -ssim\n");
    ind_beg(algo::Line_curs, line, out) {
        x2rest::Stream row;
        if (ch_N(ret) == 0 && x2rest::Stream_ReadStrptrMaybe(row, line)) {
            ret << "path " << ChanWord("seg") << " -create -parent:" << algo::strptr_ToSsim(tempstr() << "/sys/txn/part-" << algo::Pathcomp(row.id, ".LL")) << "\n";
        }
    }ind_end;
    return ret;
}

// Return the name of the dense index on seg that -play reads a clip's segments by.
static tempstr GetSegIndex() {
    return tempstr() << samp_vod::GetChanPath("seg") << ":segno";
}

// Return the x2cli verb that creates userproc NAME in session vod, running samp_vod
// with the command line CMD.
static tempstr GetProcVerb(strptr name, command::samp_vod &cmd) {
    tempstr ret;
    ret << "userproc " << algo::strptr_ToSsimWord(name) << " -create -t:native-api -session:vod"
        << " -cmd:" << algo::strptr_ToSsim(command::samp_vod_ToCmdline(cmd)) << "\n";
    return ret;
}

// Return whether HAVE, what x2cli printed for -ssim queries, lists the row whose key
// attribute is KEY:NAME.  Each line is read as a tuple, so a NAME the listing prints quoted,
// such as a channel path holding a blank, matches too.
static bool ListsQ(strptr have, strptr key, strptr name) {
    bool ret = false;
    ind_beg(algo::Line_curs, line, have) {
        algo::Tuple tuple;
        algo::Attr *attr = algo::Tuple_ReadStrptrMaybe(tuple, line) ? algo::attr_Find(tuple, key) : NULL;
        ret = ret || (attr && attr->value == name);
    }ind_end;
    return ret;
}

// Return the x2cli script that creates session vod and the three userprocs in it,
// leaving out each one HAVE lists, so the script creates only what is missing.  HAVE
// is what the -ssim queries of the session and the userprocs printed.  Each userproc
// runs with this run's -chan and -ckpt_every, the ingest with DIR, a full path, and
// the moderator with -words and -rate_ms.
static tempstr GetProcScript(strptr dir, strptr have) {
    command::samp_vod &cmd = samp_vod::_db.cmdline;
    command::samp_vod ingest;
    ingest.ingest = true;
    ingest.chan = cmd.chan;
    ingest.dir = dir;
    ingest.ckpt_every = cmd.ckpt_every;
    command::samp_vod moderate;
    moderate.moderate = true;
    moderate.chan = cmd.chan;
    moderate.words = cmd.words;
    moderate.rate_ms = cmd.rate_ms;
    moderate.ckpt_every = cmd.ckpt_every;
    command::samp_vod tally;
    tally.tally = true;
    tally.chan = cmd.chan;
    tally.ckpt_every = cmd.ckpt_every;
    tempstr ret;
    if (!ListsQ(have, "session", "vod")) {
        ret << "session vod -create\n";
    }
    if (!ListsQ(have, "name", "vod_ingest")) {
        ret << GetProcVerb("vod_ingest", ingest);
    }
    if (!ListsQ(have, "name", "vod_moderate")) {
        ret << GetProcVerb("vod_moderate", moderate);
    }
    if (!ListsQ(have, "name", "vod_tally")) {
        ret << GetProcVerb("vod_tally", tally);
    }
    return ret;
}

// Read the -dir and -chan of the ingest that OUT, what x2cli printed for the ingest's
// -ssim query, lists into INGEST, and return whether OUT shows the ingest's command
// line.  A listing carries the command line once the ingest runs.  GetProcVerb wrote
// it with samp_vod_ToCmdline, which quotes a value for bash, so CmdlineToArgv undoes
// that quoting and the generated field reader reads each value back as the setup
// wrote it.  INGEST keeps its default for an option the command line leaves out.
bool samp_vod::ReadIngestCmd(strptr out, command::samp_vod &ingest) {
    bool ret = false;
    ind_beg(algo::Line_curs, line, out) {
        x2rest::Userproc userproc;
        if (x2rest::Userproc_ReadStrptrMaybe(userproc, line) && userproc.name == "vod_ingest" && ch_N(userproc.cmd) > 0) {
            algo::StringAry words;
            algo::CmdlineToArgv(userproc.cmd, words);
            ind_beg(algo::StringAry_ary_curs, word, words) {
                if (algo::StartsWithQ(word, "-dir:") || algo::StartsWithQ(word, "-chan:")) {
                    command::samp_vod_ReadFieldMaybe(ingest, algo::ch_RestFrom(algo::Pathcomp(word, ":LL"), 1), algo::Pathcomp(word, ":LR"));
                }
            }ind_end;
            ret = true;
        }
    }ind_end;
    return ret;
}

// Return whether channel -chan may act on the X2 whose ingest OUT, what x2cli printed
// for the ingest's -ssim query, shows.  Session vod and its userprocs carry no
// channel name, so an X2 runs one channel, and a setup or detach of a second channel
// would reach the first one's userprocs.  An X2 that shows no ingest's command line
// runs no channel yet.
static bool SameChanQ(strptr out) {
    command::samp_vod ingest;
    bool listed = samp_vod::ReadIngestCmd(out, ingest);
    return !listed || ingest.chan == samp_vod::_db.cmdline.chan;
}

// Say that the X2 runs another channel than -chan, the one the ingest in OUT, what
// x2cli printed for the ingest's -ssim query, serves.
static void PrintOtherChan(strptr out) {
    command::samp_vod ingest;
    samp_vod::ReadIngestCmd(out, ingest);
    prerr("samp_vod.chan_other"
          << Keyval("chan", samp_vod::_db.cmdline.chan)
          << Keyval("running", ingest.chan)
          << Keyval("comment", "an X2 runs one channel; name the running one with -chan"));
}

// Return the path x2ui's relay serves channel -chan's files from: vod/<chan> in
// INSTDIR, the X2 instance's directory.
static tempstr GetVodPath(strptr instdir) {
    return algo::DirFileJoin(algo::DirFileJoin(instdir, "vod"), samp_vod::_db.cmdline.chan);
}

// Return whether vod/<chan> in INSTDIR can serve DIR, the HLS directory: it is
// absent, a link an earlier setup made, or DIR itself.  A real directory there is one
// an upload or an import made the channel's HLS directory, and a link to another
// directory cannot replace it.
static bool VodPathFreeQ(strptr instdir, strptr dir) {
    tempstr path = GetVodPath(instdir);
    struct stat st;
    bool exists = lstat(algo::Zeroterm(path), &st) == 0;
    return !exists || S_ISLNK(st.st_mode) || algo::GetFullPath(path) == algo::GetFullPath(dir);
}

// Link vod/<chan> in INSTDIR, the X2 instance's directory, to DIR, the HLS directory,
// replacing a link an earlier setup made.  A segment record names a file of DIR, and
// the browser opens no file, so x2ui's relay serves the instance's vod directory at
// /vod/ and the player fetches a segment as /vod/<chan>/<file>.  When vod/<chan> is
// DIR itself, as after an import set the channel up, the relay serves it as it stands.
static void LinkVodDir(strptr instdir, strptr dir) {
    algo::CreateDirRecurse(algo::DirFileJoin(instdir, "vod"));
    tempstr target(dir);
    tempstr link = GetVodPath(instdir);
    struct stat st;
    bool exists = lstat(algo::Zeroterm(link), &st) == 0;
    if (exists && S_ISLNK(st.st_mode)) {
        algo::DeleteFile(link);
    }
    if (!exists || S_ISLNK(st.st_mode)) {
        errno_vrfy_(symlink(algo::Zeroterm(target), algo::Zeroterm(link)) == 0);
    }
}

// Return whether OUT, what x2cli printed for -ssim userproc queries, lists userproc
// NAME running.
static bool ProcRunQ(strptr out, strptr name) {
    bool ret = false;
    ind_beg(algo::Line_curs, line, out) {
        ret = ret || (ListsQ(line, "name", name) && algo::FindStr(line, " state:run ") >= 0);
    }ind_end;
    return ret;
}

// Wait up to ten seconds for each of the channel's three userprocs to run, and return
// whether they do, saying which did not.  A userproc's listing carries its command
// line only once it runs, and a caller that reads the channel right after a setup, as
// the demo script reads the ingest's -dir, has to find it there.  Each userproc is
// judged by its own name, since a listing can hold more rows than the channel's three.
static bool WaitProcRun() {
    tempstr out;
    bool run = false;
    for (int i = 0; i < 100 && !run; i++) {
        if (i > 0) {
            algo::SleepMsec(100);
        }
        out = samp_vod::QueryX2("userproc vod_ingest -ssim\nuserproc vod_moderate -ssim\nuserproc vod_tally -ssim\n");
        run = ProcRunQ(out, "vod_ingest") && ProcRunQ(out, "vod_moderate") && ProcRunQ(out, "vod_tally");
    }
    if (!run) {
        prerr("samp_vod.proc_not_running"
              << Keyval("ingest", ProcRunQ(out, "vod_ingest") ? "run" : "not running")
              << Keyval("moderate", ProcRunQ(out, "vod_moderate") ? "run" : "not running")
              << Keyval("tally", ProcRunQ(out, "vod_tally") ? "run" : "not running")
              << Keyval("comment", "the channel's userprocs did not all start within 10 s; see the X2's x2sup log"));
    }
    return run;
}

// Make channel -chan run on the X2 the tools find, with the ingest reading DIR, and
// return whether it does.  The streams, the seg index, session vod and the three
// userprocs are created where missing and kept where present, so a second setup of
// the same channel changes nothing.  An ingest that reads another directory is
// refused, since its segment records name that directory's files.  It returns once
// the three userprocs run.  The scripts log into INSTDIR, the instance's directory,
// which also gets the vod/<chan> link x2ui serves the video through.  A real
// directory standing at vod/<chan> that is not DIR is refused before anything is
// created.
bool samp_vod::SetupChannel(strptr dir, strptr instdir) {
    tempstr ingest = samp_vod::QueryX2("userproc vod_ingest -ssim\n");
    command::samp_vod running;
    samp_vod::ReadIngestCmd(ingest, running);
    bool samechan = SameChanQ(ingest);
    if (!samechan) {
        PrintOtherChan(ingest);
    }
    bool ok = samechan && (running.dir == "" || running.dir == dir);
    if (samechan && !ok) {
        prerr("samp_vod.chan_dir"
              << Keyval("chan", samp_vod::_db.cmdline.chan)
              << Keyval("dir", running.dir)
              << Keyval("comment", "the channel's ingest reads another directory; run samp_vod -detach first"));
    }
    if (ok && !VodPathFreeQ(instdir, dir)) {
        prerr("samp_vod.vod_dir_taken"
              << Keyval("path", GetVodPath(instdir))
              << Keyval("dir", dir)
              << Keyval("comment", "an import made this directory the channel's; name it with -dir, or move it away"));
        ok = false;
    }
    ok = ok && RunScript(GetPathScript(), algo::DirFileJoin(instdir, "setup.log"));
    tempstr segscript = ok ? GetSegScript() : tempstr();
    if (ok && ch_N(segscript) == 0) {
        prerr("samp_vod.seg_part"
              << Keyval("stream", samp_vod::GetChanPath("chat/approved"))
              << Keyval("comment", "no stream listing names chat/approved, so seg has no partition to join"));
    }
    ok = ok && ch_N(segscript) > 0 && RunScript(segscript, algo::DirFileJoin(instdir, "seg.log"));
    tempstr have = ok ? samp_vod::QueryX2(tempstr() << "index " << ChanWord("seg") << ":segno" << " -ssim\n"
                                          << "session vod -ssim\n"
                                          << "userproc vod_ingest -ssim\n"
                                          << "userproc vod_moderate -ssim\n"
                                          << "userproc vod_tally -ssim\n")
        : tempstr();
    if (ok && !ListsQ(have, "index", GetSegIndex())) {
        ok = RunScript(tempstr() << "index " << ChanWord("seg") << ":segno" << " -field:ams.SampVodSegMsg/segno -create\n", algo::DirFileJoin(instdir, "index.log"));
    }
    tempstr procscript = ok ? GetProcScript(dir, have) : tempstr();
    if (ch_N(procscript) > 0) {
        ok = RunScript(procscript, algo::DirFileJoin(instdir, "proc.log"));
    }
    ok = ok && WaitProcRun();
    if (ok) {
        LinkVodDir(instdir, dir);
    }
    return ok;
}

// Return the pid of the live supervisor whose pidfile is PIDFILE, or 0.  A pidfile
// outlives its process and the kernel reuses the number, so the pid counts only while
// /proc names its executable x2sup.
static i32 LiveSupPid(strptr pidfile) {
    i32 pid = algo::ParseI32(algo::Trimmed(algo::FileToString(pidfile, algo::FileFlags())), 0);
    tempstr comm;
    if (pid > 0 && kill(pid, 0) == 0) {
        comm << algo::Trimmed(algo::FileToString(tempstr() << "/proc/" << pid << "/comm", algo::FileFlags()));
    }
    return comm == "x2sup" ? pid : 0;
}

// Return the path of the file that marks the run directory as one -start made.
static tempstr GetMarkFile() {
    return algo::DirFileJoin(GetRunDir(), "samp_vod.rundir");
}

// Return whether samp_vod may stop and delete what the run directory holds: it is
// absent, empty, or marked by an earlier -start.  Otherwise say so, naming the
// directory.  X2INITDIR may name a developer's own instance, which neither -start nor
// -stop touches.
static bool OwnRunDirQ() {
    int nentry = 0;
    ind_beg(algo::Dir_curs, entry, tempstr() << GetRunDir() << "/*") {
        nentry += ch_N(entry.filename) > 0 ? 1 : 0;
    }ind_end;
    bool ret = !algo::DirectoryQ(GetRunDir()) || nentry == 0 || algo::FileQ(GetMarkFile());
    if (!ret) {
        prerr("samp_vod.foreign_rundir"
              << Keyval("rundir", GetRunDir())
              << Keyval("comment", "samp_vod starts and stops only a run directory -start made; unset X2INITDIR or name an empty directory"));
    }
    return ret;
}

// Stop the local X2 in the run directory, if one runs, whatever topology started it:
// end session vod, which ends every userproc in it, then stop every supervisor.  A
// supervisor this process runs as a child (-fg) is killed and waited for; a daemon is
// found by a *.x2sup-0-0.pid file naming a live x2sup, signaled, and waited for up to
// five seconds, and it removes its own pidfile.  A run directory that -start did not
// make is refused untouched, exit 1.
void samp_vod::RunStop() {
    bool child = _db.x2sup.pid > 0;
    bool own = child || OwnRunDirQ();
    tempstr pidglob;
    pidglob << GetRunDir() << "/*.x2sup-0-0.pid";
    int nlive = 0;
    if (own) {
        ind_beg(algo::Dir_curs, entry, pidglob) {
            nlive += LiveSupPid(entry.pathname) > 0 ? 1 : 0;
        }ind_end;
    }
    bool running = own && (child || nlive > 0);
    if (!own) {
        algo_lib::_db.exit_code = 1;
    }
    if (running) {
        RunScript("session vod -del\n", algo::DirFileJoin(GetRunDir(), "stop.log"));
    }
    if (child) {
        command::x2sup_Kill(_db.x2sup);
    }
    if (nlive > 0) {
        ind_beg(algo::Dir_curs, entry, pidglob) {
            i32 pid = LiveSupPid(entry.pathname);
            if (pid > 0) {
                kill(pid, SIGTERM);
            }
            for (int i = 0; i < 50 && pid > 0 && kill(pid, 0) == 0; i++) {
                algo::SleepMsec(100);
            }
        }ind_end;
    }
    if (running) {
        prlog("samp_vod.stop" << Keyval("rundir", GetRunDir()));
    }
}

// Start the supervisor of the local X2 in the run directory and return whether it
// started: as a daemon, or with -fg as a child of this process that dies with it, its
// output in the log a daemon would write.
static bool StartSup() {
    bool fg = samp_vod::_db.cmdline.fg;
    command::x2sup x2sup;
    x2sup.temp = true;
    x2sup.daemon = !fg;
    x2sup.proc = GetSupProc();
    x2sup.initdir = GetRunDir();
    bool ok = false;
    if (fg) {
        command::x2sup_proc &proc = samp_vod::_db.x2sup;
        proc.cmd = x2sup;
        proc.fstdin << "</dev/null";
        proc.fstdout << ">" << algo::DirFileJoin(GetRunDir(), tempstr() << GetSupProc() << ".log");
        proc.fstderr << ">&1";
        ok = command::x2sup_Start(proc) == 0 && proc.pid > 0; // ignore:x2cli_child the supervisor runs beside the loop
    } else {
        tempstr sh;
        sh << command::x2sup_ToCmdline(x2sup) << " </dev/null >" << algo::strptr_ToBash(algo::DirFileJoin(GetRunDir(), "start.log")) << " 2>&1";
        ok = lib_x2cli::ChildRun(sh) == 0;
    }
    return ok;
}

// With -start -fg, hold the started X2 until stdin ends (Ctrl-D, or a test closing the
// pipe) and then stop it.  The supervisor is a child, so a signal that ends this
// process ends it too.
static void HoldUntilEof() {
    prlog("samp_vod.ready");
    char buf[256];
    while (read(0, buf, sizeof(buf)) > 0) {
    }
    samp_vod::RunStop();
}

// Return -dir as a full path when it names a directory, or say why not and return an
// empty string.
static tempstr GetHlsDir() {
    command::samp_vod &cmd = samp_vod::_db.cmdline;
    tempstr ret = ch_N(cmd.dir) > 0 ? algo::GetFullPath(cmd.dir) : tempstr();
    if (ch_N(ret) == 0 || !algo::DirectoryQ(ret)) {
        prerr("samp_vod.bad_dir"
              << Keyval("dir", cmd.dir)
              << Keyval("comment", "name the HLS directory the ingest reads with -dir"));
        ret = "";
    }
    return ret;
}

// Start the local X2 for -chan: stop any earlier instance, start an X2 of -topo in a
// fresh run directory, and set the channel up in it with the ingest reading -dir.  A
// run directory that -start did not make is refused untouched.  Exit 1, saying which
// part failed, when one does; a failure after the supervisor started stops it again.
void samp_vod::RunStart() {
    command::samp_vod &cmd = _db.cmdline;
    tempstr dir = GetHlsDir();
    bool ok = ch_N(dir) > 0 && OwnRunDirQ();
    bool started = false;
    if (ok) {
        RunStop();
        algo::RemDirRecurse(GetRunDir(), true);
        algo::CreateDirRecurse(GetRunDir());
        algo::StringToFile(tempstr() << cmd.chan << "\n", GetMarkFile());
        started = StartSup();
        ok = started;
    }
    ok = ok && WaitReady();
    ok = ok && SetupChannel(dir, GetRunDir());
    if (!ok && started) {
        RunStop();
    }
    if (!ok) {
        algo_lib::_db.exit_code = 1;
    } else if (cmd.fg) {
        HoldUntilEof();
    } else {
        prlog("samp_vod.start"
              << Keyval("rundir", GetRunDir())
              << Keyval("chan", cmd.chan)
              << Keyval("dir", dir));
    }
}

// Return the directory of the X2 instance the tools find, as lib_x2cli finds it: the
// one X2INITDIR names, else the one the tree's temp/x2dir points to.  It is the
// directory x2ui serves /vod/ from.  Empty when no instance answers there, which is a
// directory with no port var.
tempstr samp_vod::GetInstDir() {
    lib_x2cli::LoadLocalPortVar();
    lib_x2cli::FVar *var = lib_x2cli::ind_var_Find("initdir");
    return var ? tempstr(var->value) : tempstr();
}

// Set channel -chan up on the X2 the tools find, which samp_vod did not start: its
// streams, index, session and userprocs, with the ingest reading -dir, and the
// vod/<chan> link in that instance's directory.  A repeat changes nothing.  Exit 1,
// saying why, when -dir names no directory, no instance answers, or the channel's
// ingest reads another directory.
void samp_vod::RunSetup() {
    command::samp_vod &cmd = _db.cmdline;
    tempstr dir = GetHlsDir();
    tempstr instdir = ch_N(dir) > 0 ? GetInstDir() : tempstr();
    if (ch_N(dir) > 0 && ch_N(instdir) == 0) {
        prerr("samp_vod.no_instance"
              << Keyval("comment", "no X2 instance found; start one, or name it with X2INITDIR"));
    }
    bool ok = ch_N(instdir) > 0 && SetupChannel(dir, instdir);
    if (!ok) {
        algo_lib::_db.exit_code = 1;
    } else {
        prlog("samp_vod.setup"
              << Keyval("instdir", instdir)
              << Keyval("chan", cmd.chan)
              << Keyval("dir", dir));
    }
}

// Return the names of the clips CLIPOUT holds, what x2read printed for the clip stream
// from its start: the keys whose newest record is no delete.
static void ReadClipName(strptr clipout, algo::StringAry &name) {
    algo::ByteAry buf;
    ind_beg(algo::Line_curs, line, clipout) {
        ary_RemoveAll(buf);
        bool ok = ams::MsgHeaderMsgs_ReadMsgMaybe(line, buf) && ary_N(buf) >= ssizeof(ams::MsgHeader);
        x2::KeyedMsg *keyed = ok ? x2::KeyedMsg_Castdown(*(ams::MsgHeader*)buf.ary_elems) : NULL;
        tempstr key = keyed ? tempstr(x2::key_Getary(*keyed)) : tempstr();
        int at = -1;
        for (int i = 0; i < ary_N(name) && keyed; i++) {
            if (ary_qFind(name, i) == key) {
                at = i;
            }
        }
        if (keyed && at >= 0 && x2::del_Get(keyed->flags)) {
            ary_Remove(name, at);
        } else if (keyed && at < 0 && !x2::del_Get(keyed->flags)) {
            ary_Alloc(name) = key;
        }
    }ind_end;
}

// Return the names of the polls that CHATOUT, what x2read printed for chat/approved,
// opens and POLLOUT, the poll stream, has not ended yet.  The tally ends polls in the
// order they opened, one result or cancel each, so a name is open while it opened
// more often than it ended.
static void ReadOpenPoll(strptr chatout, strptr pollout, algo::StringAry &name) {
    algo::StringAry opened;
    algo::ByteAry buf;
    ind_beg(algo::Line_curs, line, chatout) {
        ams::MsgHeader *msg = samp_vod::ReadMsg(line, buf);
        ams::SampVodPollOpenMsg *open = msg ? ams::SampVodPollOpenMsg_Castdown(*msg) : NULL;
        if (open) {
            ary_Alloc(opened) = tempstr(open->poll);
        }
    }ind_end;
    ind_beg(algo::Line_curs, line, pollout) {
        ams::MsgHeader *msg = samp_vod::ReadMsg(line, buf);
        ams::SampVodPollResultMsg *result = msg ? ams::SampVodPollResultMsg_Castdown(*msg) : NULL;
        ams::SampVodPollCancelMsg *cancel = msg ? ams::SampVodPollCancelMsg_Castdown(*msg) : NULL;
        tempstr ended = result ? tempstr(result->poll) : cancel ? tempstr(cancel->poll) : tempstr();
        int at = -1;
        for (int i = 0; i < ary_N(opened) && ch_N(ended) > 0; i++) {
            if (at < 0 && ary_qFind(opened, i) == ended) {
                at = i;
            }
        }
        if (at >= 0) {
            ary_Remove(opened, at);
        }
    }ind_end;
    ind_beg(algo::StringAry_ary_curs, poll, opened) {
        bool seen = false;
        ind_beg(algo::StringAry_ary_curs, have, name) {
            seen = seen || have == poll;
        }ind_end;
        if (!seen) {
            ary_Alloc(name) = poll;
        }
    }ind_end;
}

// Add to FILE the video files of the channel whose HLS directory is DIR, the ones a
// clear deletes.  DIR is whatever -dir the channel was set up with, so it can hold the
// user's own files beside the channel's.  The channel's are the segments its playlist
// names, taken by base name so a URI cannot reach outside DIR; the segments of its
// imports, imp-*.ts, which an import names that way even when it fails before the
// playlist lists them; and upload/, which only the relay and the import write.
static void ReadChanFile(strptr dir, algo::StringAry &file) {
    ind_beg(algo::FileLine_curs, line, algo::DirFileJoin(dir, "index.m3u8")) {
        strptr name = algo::StripDirName(algo::Trimmed(line));
        tempstr path = algo::DirFileJoin(dir, name);
        if (ch_N(name) > 0 && !algo::StartsWithQ(name, "#") && !algo::StartsWithQ(name, "imp-") && algo::FileQ(path)) {
            ary_Alloc(file) = path;
        }
    }ind_end;
    ind_beg(algo::Dir_curs, entry, algo::DirFileJoin(dir, "imp-*.ts")) {
        ary_Alloc(file) = entry.pathname;
    }ind_end;
    ind_beg(algo::Dir_curs, entry, tempstr() << algo::DirFileJoin(dir, "upload") << "/*") {
        ary_Alloc(file) = entry.pathname;
    }ind_end;
}

// Clear channel -chan so its page reads as new, as far as X2 allows: stop the encoder
// userproc, delete every clip and the channel's video files from its HLS directory,
// leaving any other file there, and cancel every open poll.  It writes a
// SampVodClearMsg to chat/raw, which the moderator forwards to chat/approved, so a
// reader of the chat starts after it.  A stream only appends, so the chat, the segment
// records and the poll results stay on their streams; the playlist stays too, so the
// next encoder or import numbers its segments after the last one, as the ingest
// requires.  Refused when no ingest of -chan runs, when an import holds the channel's
// lock (the clear then holds it itself for its whole run), or when an encoder outside
// the channel keeps writing its playlist.  Exit 1 on a refusal or a failed write.
void samp_vod::RunClear() {
    command::samp_vod &cmd = _db.cmdline;
    tempstr dir = GetChanDir();
    bool ok = ch_N(dir) > 0;
    if (!ok) {
        prerr("samp_vod.no_chan" << Keyval("chan", cmd.chan) << Keyval("comment", "no ingest of the channel runs, so there is nothing to clear"));
    }
    algo_lib::FLockfile lock;
    if (ok && !LockChanDir(dir, lock)) {
        prerr("samp_vod.chan_busy" << Keyval("chan", cmd.chan) << Keyval("comment", "a samp_vod -import works on the channel; clear it once the import ends"));
        ok = false;
    }
    if (ok && ListsQ(samp_vod::QueryX2("userproc vod_encoder -ssim\n"), "name", "vod_encoder")) {
        ok = RunScript("userproc vod_encoder -del\n", algo::DirFileJoin(dir, "clear.log"));
    }
    if (ok && !WaitPlaylistQuiet(dir)) {
        prerr("samp_vod.encoder_busy" << Keyval("dir", dir) << Keyval("comment", "an encoder outside the channel writes its playlist; stop it first"));
        ok = false;
    }
    algo::StringAry clip;
    algo::StringAry poll;
    if (ok) {
        ReadClipName(ReadAddr(tempstr() << GetChanPath("clip") << "@0..eof"), clip);
        ReadOpenPoll(ReadAddr(tempstr() << GetChanPath("chat/approved") << "@0..eof"), ReadAddr(tempstr() << GetChanPath("poll") << "@0..eof"), poll);
    }
    ind_beg(algo::StringAry_ary_curs, name, clip) {
        ok = ok && WriteClipDel(name);
    }ind_end;
    ind_beg(algo::StringAry_ary_curs, name, poll) {
        algo::ByteAry msgbuf;
        ok = ok && WriteMsg(GetChanPath("chat/raw"), Castbase(*samp_vod::SampVodPollCancelMsg_FmtByteAry(msgbuf, name)));
    }ind_end;
    if (ok) {
        const char *user = getenv("USER");
        algo::ByteAry msgbuf;
        ok = WriteMsg(GetChanPath("chat/raw"), Castbase(*samp_vod::SampVodClearMsg_FmtByteAry(msgbuf, algo::strptr(user ? user : ""))));
    }
    algo::StringAry file;
    if (ok) {
        ReadChanFile(dir, file);
    }
    ind_beg(algo::StringAry_ary_curs, path, file) {
        algo::DeleteFile(path);
    }ind_end;
    if (ok) {
        prlog("samp_vod.clear" << Keyval("chan", cmd.chan) << Keyval("nclip", ary_N(clip)) << Keyval("npoll", ary_N(poll)) << Keyval("nfile", ary_N(file)));
    } else {
        algo_lib::_db.exit_code = 1;
    }
}

// End channel -chan's userprocs on the X2 the tools find by deleting session vod,
// which ends every userproc in it.  The X2, the channel's streams and its clips stay,
// so a later -setup resumes the userprocs from their checkpoints.  Exit 1, saying why,
// when no X2 answers (samp_vod.no_x2, since an empty session query alone reads the same
// as an X2 with nothing to end) or the X2 runs another channel.
void samp_vod::RunDetach() {
    bool reach = false;
    tempstr have = samp_vod::QueryX2Status("session vod -ssim\nuserproc vod_ingest -ssim\n", reach);
    bool session = ListsQ(have, "session", "vod");
    if (!reach) {
        prerr("samp_vod.no_x2"
              << Keyval("comment", "no X2 answers; start one, or name it with X2INITDIR"));
    } else if (!SameChanQ(have)) {
        PrintOtherChan(have);
    }
    tempstr instdir = GetInstDir();
    tempstr log = algo::DirFileJoin(ch_N(instdir) > 0 ? strptr(instdir) : strptr("."), "detach.log");
    bool ok = reach && SameChanQ(have);
    ok = ok && (!session || RunScript("session vod -del\n", log));
    if (!ok) {
        algo_lib::_db.exit_code = 1;
    } else {
        prlog("samp_vod.detach"
              << Keyval("chan", _db.cmdline.chan)
              << Keyval("ended", session ? "Y" : "N"));
    }
}
