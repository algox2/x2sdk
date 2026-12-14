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
// Target: samp_exch (exe) -- Sample X2 exchange: fan-in order entry, a hot-hot matcher pair and a trade tape
// Exceptions: yes
// Source: cpp/samp_exch/samp_exch.cpp
//
// samp_exch stands up a whole exchange and drives it, as one worked example of every
// capability an exchange needs.  It starts a supervisor, creates the streams, and runs its
// matchers as userprocs under a named session called exch, so stopping them is one verb.
// The exchange takes -npart partitions, each carrying the orders of the symbols it owns.
// One cut, /cut/exch, stands over the partitions, and one templated userproc, meng, runs a
// hot-hot pair of matchers on each (meng-0-A and meng-0-B on the first).  Filters over each
// partition's trade tape ride the same session as samp_cat userprocs.
// The pieces shown are documented in txt/x2/userproc.md (named session, template, bridge
// modes), txt/x2/checkpoint.md (cut of several members, snapshot, resume) and
// txt/x2/idempotency.md (append mode, and the positional dedup that lets two matchers
// publish one tape).

#include "include/algo.h"
#include "include/samp_exch.h"

// Directory holding the exchange instance (x2 filesystem, logs, pidfile).  X2INITDIR (set by
// atf_comp) takes precedence, keeping a test's exchange and its clients' gw discovery inside
// the test's tempdir; the default is a per-env shared location.
static tempstr RunDir() {
    strptr x2initdir = strptr(getenv(algo_lib::dev_envvar_X2INITDIR));
    tempstr ret;
    if (ch_N(x2initdir)) {
        ret << x2initdir;
    } else {
        ret << "run/public/exch." << samp_exch::_db.cmdline.env;
    }
    return ret;
}

static tempstr ProcName() {
    return tempstr() << samp_exch::_db.cmdline.env << ".x2sup-0-0";
}

// Wait up to a minute for x2sup to print READY_FOR_TEST in its log file and return whether it
// did.  The node-0 supervisor prints one line once every node is testable, whatever the
// topology size.
static bool WaitReady() {
    tempstr logfile = DirFileJoin(RunDir(), tempstr() << ProcName() << ".log");
    bool ready = algo::WaitFileLine(logfile, "READY_FOR_TEST", algo::UnDiffSecs(60));
    prlog("samp_exch.wait_ready"
          <<Keyval("success",ready));
    return ready;
}

// Run shell command, return true on success
static bool Run(strptr cmd) {
    verblog("samp_exch.run"<<Keyval("cmd", cmd));
    int rc = SysCmd(cmd, FailokQ(true), DryrunQ(false));
    if (rc != 0) {
        prlog("samp_exch.error"<<Keyval("cmd", cmd)<<Keyval("rc", rc));
    }
    return rc == 0;
}

// Feed SCRIPT to x2cli as root and return whether every verb succeeded.  The output goes to
// LOGNAME in the rundir, so a test transcript stays short.  Retries are off: a bootstrap
// script runs after WaitReady, and a stop script may run against a stale pidfile.
static bool RunScript(strptr script, strptr logname) {
    command::x2cli x2cli;
    x2cli.r = true;
    x2cli.gw = "first";
    x2cli.conn_max_retry = 0;
    tempstr cmd;
    cmd << "echo " << algo::strptr_ToBash(script) << " | " << command::x2cli_ToCmdline(x2cli)
        << " >" << DirFileJoin(RunDir(), logname) << " 2>&1";
    return Run(cmd);
}

// Publish MSGS, one ams message per line, to STREAM in append mode.  The payload is x2msg,
// so each line lands as its typed message and a checkpointing matcher dispatches on the
// type.
//
// The gateways are taken in node order (-gw:first) instead of the random start, so the
// sample prints the same transcript every run.
static bool Publish(strptr stream, strptr msgs) {
    command::x2write x2write;
    x2write.stream = stream;
    x2write.gw = "first";
    x2write.mode = x2::Openmode(x2_Openmode_append);
    x2write.payload = command_x2write_payload_x2msg;
    x2write.printacks = false;
    tempstr cmd;
    cmd << "echo " << algo::strptr_ToBash(msgs) << " | " << command::x2write_ToCmdline(x2write);
    return Run(cmd);
}

// Holds x2sup as a child process when running with -fg.  Empty otherwise.
static command::x2sup_proc fg_x2sup;

// End the exchange's named session and with it every process the exchange runs: x2sup kills
// each child whose -session named it, wherever it runs.  Failure is ignored, since the
// supervisor is about to be killed.
static void EndSession() {
    RunScript("session exch -del\n", "stop.log");
}

// Stop a previously started instance: the exchange first by ending session exch, then the
// cluster it ran in.
static void Stop() {
    tempstr rundir = RunDir();
    tempstr x2sup_pidfile = DirFileJoin(rundir, tempstr() << ProcName() << ".pid");
    i32 x2sup_pid = ParseI32(Trimmed(algo::FileToString(x2sup_pidfile, algo::FileFlags())), 0);
    if (fg_x2sup.proc.pid > 0 || x2sup_pid > 0) {
        EndSession();
    }
    // kill the foreground x2sup if we own one (started via -fg)
    if (fg_x2sup.proc.pid > 0) {
        kill(fg_x2sup.proc.pid, SIGTERM);
        algo_lib::ProcWait(fg_x2sup.proc);
    }
    // kill any daemon x2sup recorded by an earlier non-fg start
    if (x2sup_pid > 0) {
        kill(x2sup_pid, SIGTERM);
        for (int i = 0; i < 50 && kill(x2sup_pid, 0) == 0; i++) {
            algo::SleepMsec(100);
        }
        DeleteFile(x2sup_pidfile);
    }
}

// Return how many partitions the exchange leaves to automatic placement, the first ones of
// the topology.  They take the system's and the clients' streams.  Every node needs one:
// partition P is homed on node P mod nsup, and a node whose every partition is isolated
// refuses to start (x2fs.isol_node).  A topology that keeps metric history also gives
// /sys/metric a free partition of its own (x2fs.metric_part), so it takes one more, at
// least three.  Otherwise the count is the -env topology's node count, at least two.
static u32 FreePartN() {
    samp_exch::FTopo *topo = samp_exch::ind_topo_Find(samp_exch::_db.cmdline.env);
    u32 nsup = topo ? u32(topo->nsup) : 1u;
    bool metric = topo && topo->metrichist;
    return metric ? u32_Max(nsup + 1, 3u) : u32_Max(nsup, 2u);
}

// Return the partition that carries order partition K, which follows the automatic ones.
static u32 OrderPart(u32 k) {
    return FreePartN() + k;
}

// Return the partition that carries every trade tape, after the last order partition.
static u32 TapePart() {
    return OrderPart(u32_Max(samp_exch::_db.cmdline.npart, 1u));
}

// Return the order partition that owns SYMBOL, so every order for a symbol meets one book.
// The owner is a hash of the name, so a symbol keeps its partition however many are listed.
static u32 SymbolPart(algo::strptr symbol) {
    u32 npart = u32_Max(samp_exch::_db.cmdline.npart, 1u);
    return u32(algo::Fnv1a64Step(14695981039346656037ULL, (const u8*)symbol.elems, size_t(symbol.n_elems)) % npart);
}

// The script that creates the exchange's streams, for each order partition K:
//
//   /public/exch/in/<K>/u<u> - order entry, nusers streams embedded in the
//                              partition, which sequences them into one order
//   /public/exch/order/<K>   - a link to the partition, the matcher's input
//   /public/exch/tape/<K>    - the partition's trade tape, on the tape partition
//   /public/exch/trade/<K>   - its trades only
//   /public/exch/refdata/<K> - its symbol and user definitions
//
// and once for the exchange:
//
//   /cut/exch               - the cut over every order link, from their start
//   /public/exch/procevent  - the lifecycle of every process the exchange runs
//
// Order entry fans in because the partition gives many writers one sequence, and a
// partition's two matchers must see one sequence to compute the same tape.  Nothing else is
// written to an order partition, since a matcher reads the whole partition and its own
// snapshot or tape would come back as input.  The template's state streams land on the
// partitions automatic placement deals, which leaves the order partitions out.
static tempstr StreamScript() {
    tempstr ret;
    ret << "path /public/exch/order /public/exch/tape /public/exch/trade /public/exch/refdata -create -t:dir -p\n";
    for (u32 k = 0; k < u32_Max(samp_exch::_db.cmdline.npart, 1u); k++) {
        ret << "path /public/exch/in/" << k << " -create -t:dir -p\n";
        ret << "path /public/exch/order/" << k << " -create -linkto:/sys/txn/part-" << OrderPart(k) << "\n";
        ret << "path /public/exch/tape/" << k << " -create -parent:/sys/txn/part-" << TapePart() << "\n";
        ret << "path /public/exch/trade/" << k << " /public/exch/refdata/" << k << " -create\n";
        for (u32 u = 0; u < samp_exch::_db.cmdline.nusers; u++) {
            ret << "path /public/exch/in/" << k << "/u" << u << " -create -parent:/sys/txn/part-" << OrderPart(k) << "\n";
        }
    }
    ret << "path /public/exch/procevent -create\n";
    ret << "path /cut/exch -create -linkto:/public/exch/order/%@eof\n";
    return ret;
}

// The verb creating the matchers: the template meng over /cut/exch, which runs a pair on each
// order partition of the cut, hot-hot or hot-warm as -ha says.  The cut names each
// partition, so the platform tells each child its partition and where its state lives.  The
// `%` in the output becomes the child's position in the cut, so the pair on partition K
// writes tape K.  Hot-hot twins append the same records under their own replica tags and
// positional dedup keeps one copy.  A hot-warm twin waits until the other's hold on the
// state stream ends, then takes over from the snapshot.  The mode must be native-api, since
// only a native client can be a member of a cut.  -lb:home starts twin A on the node that
// appends its partition.
static tempstr MengVerb() {
    tempstr exec;
    exec << "samp_meng"
         << " -out:/public/exch/tape/%"
         << " -ckpt_every:10";
    tempstr ret;
    ret << "userproc meng -create -t:native-api -session:exch -cut:/cut/exch -ha:" << samp_exch::_db.cmdline.ha << " -lb:home"
        << " -cmd:" << algo::strptr_ToSsim(exec) << "\n";
    return ret;
}

// One verb creating filter NAME as a userproc under session exch, reading trade tape IN and
// copying the records INC selects to OUT.  samp_cat decides on a record's printed text and
// copies the record itself, so OUT carries typed messages.  The regx is bash-quoted because a
// userproc's command line goes through a shell.
static tempstr FilterVerb(strptr name, strptr in, strptr out, strptr inc) {
    tempstr exec;
    exec << "samp_cat -in:" << in << "@0.. -out:" << out
         << " -inc:" << algo::strptr_ToBash(inc);
    tempstr ret;
    ret << "userproc " << algo::strptr_ToSsimWord(name) << " -create -t:native-api -session:exch"
        << " -cmd:" << algo::strptr_ToSsim(exec) << "\n";
    return ret;
}

// The script that creates the exchange's session and the userprocs riding it: the matcher
// template and two filters per trade tape.  The order is forced: a spawn naming a missing
// session is refused, and a spawn copies the notification destination onto the proc's row, so
// a channel set after a spawn never reaches it.
static tempstr ProcScript() {
    tempstr ret;
    ret << "session exch -create\n";
    ret << "session exch -update -notifystream:/public/exch/procevent\n";
    ret << MengVerb();
    for (u32 k = 0; k < u32_Max(samp_exch::_db.cmdline.npart, 1u); k++) {
        tempstr tape;
        tape << "/public/exch/tape/" << k;
        ret << FilterVerb(tempstr() << "trade_filter" << k, tape, tempstr() << "/public/exch/trade/" << k, "ams.SampMengOrderTradeMsg");
        ret << FilterVerb(tempstr() << "refdata_filter" << k, tape, tempstr() << "/public/exch/refdata/" << k, "(ams.SampMengNewSymbolMsg|ams.SampMengNewUserMsg)");
    }
    return ret;
}

// Publish the exchange's starting reference data, eleven symbols and eleven users, and return
// whether every publish succeeded.
//
// It enters through an order-entry stream and sequences through the partition, so a
// matcher's resume replays it.  A matcher sees its own partition alone, so each partition
// gets the symbols it owns and every partition gets every user, since a user may trade any
// symbol.
static bool Seed() {
    bool ok = true;
    for (u32 k = 0; k < u32_Max(samp_exch::_db.cmdline.npart, 1u); k++) {
        tempstr msgs;
        for (int i = 0; i <= 10; i++) {
            tempstr symbol;
            symbol << "SYM" << i;
            if (SymbolPart(symbol) == k) {
                msgs << "ams.SampMengNewSymbolReqMsg  symbol:" << symbol << "\n";
            }
        }
        for (int i = 0; i <= 10; i++) {
            msgs << "ams.SampMengNewUserReqMsg  user:" << i << "\n";
        }
        ok = ok && Publish(tempstr() << "/public/exch/in/" << k << "/u0", msgs);
    }
    return ok;
}

static void Start() {
    Stop();// kill any previous instance before starting fresh
    tempstr rundir = RunDir();
    RemDirRecurse(rundir,true);
    CreateDirRecurse(rundir);
    command::x2sup x2sup;
    x2sup.temp = true;
    // Order partitions take order-entry streams and the tape partition the trade tapes; both
    // are reserved from automatic assignment.  Other streams use the free partitions (FreePartN).
    algo::ListSep isol_sep("|");
    tempstr isolpart;
    for (u32 p = OrderPart(0); p <= TapePart(); p++) {
        isolpart << isol_sep << p;
    }
    x2sup.topo_opts = tempstr() << "npart:" << TapePart() + 1 << ",isolpart:" << isolpart;
    x2sup.daemon = !samp_exch::_db.cmdline.fg;
    x2sup.proc = ProcName();
    x2sup.initdir = rundir;
    bool ok = false;
    if (samp_exch::_db.cmdline.fg) {
        // Start x2sup as a direct child; command::x2sup_Start calls algo_lib::DieWithParent(),
        // so x2sup dies with samp_exch even on SIGKILL.
        fg_x2sup.cmd = x2sup;
        tempstr logfile = DirFileJoin(rundir, tempstr() << ProcName() << ".log");
        fg_x2sup.proc.fstdin << "</dev/null";
        fg_x2sup.proc.fstdout << ">" << logfile;
        fg_x2sup.proc.fstderr << ">&1";
        verblog("samp_exch.run"<<Keyval("cmd", command::x2sup_ToCmdline(fg_x2sup)));
        int rc = command::x2sup_Start(fg_x2sup);
        ok = rc == 0 && fg_x2sup.proc.pid > 0;
    } else {
        ok = Run(command::x2sup_ToCmdline(x2sup));
    }
    vrfy(ok, "failed to start at phase 1");
    // wait for x2 to be ready
    bool ready=WaitReady();
    vrfy(ready, "failed to start at phase 2");
    ok = ok && RunScript(StreamScript(), "setup.log");
    ok = ok && RunScript(ProcScript(), "proc.log");
    // Seed the reference data.  Matchers need no head start: a cut with no checkpoint names
    // the beginning, so a late matcher replays the seed.
    ok = ok && Seed();
    if (ok) {
        // allow the filters to flush seed data through to the output streams
        algo::SleepMsec(1000);
    }
    if (!ok) {
        algo_lib::_db.exit_code = 1;
    }
}

// Read the reference data of every partition and print the lines matching GREP_PATTERN.
// Every partition holds every user, so a user list reads one partition (FIRST_ONLY) and a
// symbol list reads all.
static void ListRefdata(strptr grep_pattern, bool first_only) {
    command::x2read x2read;
    u32 npart = first_only ? 1u : u32_Max(samp_exch::_db.cmdline.npart, 1u);
    for (u32 k = 0; k < npart; k++) {
        algo::cstring &s = command::stream_Alloc(x2read);
        s = tempstr() << "/public/exch/refdata/" << k << "@0..eof";
    }
    x2read.format = command_x2read_format_human;
    x2read.gw = "first";
    x2read.q = true;
    x2read.conn_max_retry = 0;
    tempstr cmd;
    cmd << command::x2read_ToCmdline(x2read) << " | grep " << strptr_ToBash(grep_pattern);
    SysCmd(cmd, FailokQ(true), DryrunQ(false));
}

// Parse "usr,symbol,qty@price" specs and publish each as a NewOrderReqMsg to the partition
// that owns its symbol, in the order-entry stream /public/exch/in/<partition>/u<user % nusers>,
// so distinct users enter through distinct fan-in streams and the partition sequences them in
// submission order.
static void AddOrders() {
    u32 nusers = u32_Max(samp_exch::_db.cmdline.nusers, 1u);
    u32 npart = u32_Max(samp_exch::_db.cmdline.npart, 1u);
    for (u32 k = 0; k < npart; k++) {
        for (u32 sess = 0; sess < nusers; sess++) {
            tempstr msgs;
            ind_beg(command::samp_exch_addorder_curs, spec, samp_exch::_db.cmdline) {
                // parse: usr,symbol,qty@price
                strptr usr_str = Pathcomp(spec, ",LL");
                strptr rest = Pathcomp(spec, ",LR");
                strptr symbol = Pathcomp(rest, ",LL");
                strptr qtyrest = Pathcomp(rest, ",LR");
                strptr qty_str = Pathcomp(qtyrest, "@LL");
                strptr price_str = Pathcomp(qtyrest, "@LR");
                i32 qty = ParseI32(qty_str, 0);
                u32 user = u32(ParseI32(usr_str, 0));
                if (qty == 0 || price_str == "") {
                    if (k == 0 && sess == 0) {// report each bad spec once
                        prlog("samp_exch.error"<<Keyval("comment", "bad order spec")<<Keyval("spec", spec)
                              <<Keyval("expected", "usr,symbol,qty@price"));
                    }
                } else if (SymbolPart(symbol) == k && user % nusers == sess) {
                    msgs << "ams.SampMengNewOrderReqMsg"
                         << Keyval("ioc", "N")
                         << Keyval("qty", qty)
                         << Keyval("price", price_str)
                         << Keyval("symbol", symbol)
                         << Keyval("user", usr_str)
                         << "\n";
                }
            }ind_end;
            if (ch_N(msgs) > 0) {
                Publish(tempstr() << "/public/exch/in/" << k << "/u" << sess, msgs);
            }
        }
    }
}

void samp_exch::Main() {
    if (_db.cmdline.stop) {
        Stop();
    }
    if (_db.cmdline.start) {
        Start();
    }
    if (addorder_N(_db.cmdline) > 0) {
        AddOrders();
    }
    if (_db.cmdline.listsymbol) {
        ListRefdata("ams.SampMengNewSymbolMsg", false);
    }
    if (_db.cmdline.listuser) {
        ListRefdata("ams.SampMengNewUserMsg", true);
    }
    if (_db.cmdline.sim) {
        StartSim();
        samp_exch::MainLoop();
    }
    if (_db.cmdline.fg && _db.cmdline.start) {
        // tell the wrapper (samp_exch.Smoke, a launcher script, etc.) we're up
        prlog("EXCH_READY");
        // Block on stdin until Ctrl-D, atf_comp closing the pipe, or a signal; x2sup follows
        // via PR_SET_PDEATHSIG.
        char buf[256];
        while (read(0, buf, sizeof(buf)) > 0) {
        }
        Stop();
    }
}
