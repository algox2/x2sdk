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
// Target: atf_ci (exe) -- Normalization tests (see citest table)
// Exceptions: yes
// Source: cpp/atf_ci/comp-1.cpp
//

#include "include/algo.h"
#include "include/atf_ci.h"

// -----------------------------------------------------------------------------

void atf_ci::citest_atf_amc() {
    command::atf_amc_proc atf_amc;
    atf_amc_ExecX(atf_amc);
}

// -----------------------------------------------------------------------------

// Indent any .json files under ts/.
void atf_ci::citest_check_json() {
    ind_beg(_db_gitfile_curs,gitfile,_db) {
        if (StartsWithQ(gitfile.gitfile,"ts/") && GetFileExt(gitfile.gitfile) == ".json") {
            SysCmd(tempstr()<<"bin/check-json.mjs "<<algo::strptr_ToBash(gitfile.gitfile),FailokQ(false));
        }
    }ind_end;
}



// -----------------------------------------------------------------------------

void atf_ci::citest_atf_unit() {
    command::atf_unit_proc atf_unit;
    atf_unit.cmd.capture = CaptureQ();
    atf_unit.cmd.perf_secs=0;
    atf_unit_ExecX(atf_unit);
}

// -----------------------------------------------------------------------------

// Run the comptests whose cijob field names CIJOB, one share of the component
// tests, capturing their output when the run captures.
// The comptests take over forty minutes in one job, so each comptest's cijob
// field names one of five jobs that run side by side, comp-0 to comp-4.  comp-1
// also runs the unit, amc and editor citests, and comp-3 runs the tutorials.  The
// tests are assigned by measured runtime, those citests counted, longest first
// onto the job with the least, about eleven minutes of tests per job.  Each
// comptest runs with the C++ programs and with every impl that passes it.
void atf_ci::RunCompShard(strptr cijob) {
    command::atf_comp_proc atf_comp;
    atf_comp.cmd.capture = CaptureQ();
    atf_comp.cmd.maxerr = 3;
    Regx_ReadSql(atf_comp.cmd.cijob, cijob, true);
    Regx_ReadSql(atf_comp.cmd.impl, "%", true);
    atf_comp_ExecX(atf_comp);
}

// Run the comptests tagged cijob:comp-1 (see RunCompShard for how the suite is cut).
void atf_ci::citest_atf_comp_1() {
    atf_ci::RunCompShard(atfdb_cijob_comp_1);
}

// -----------------------------------------------------------------------------

// Run ams_sendtest once in the shape AMS_SENDTEST describes, echo everything the
// run prints, and check that it moved all of its data.  Return the writer's
// report row, whose refusal counts (by the lane's room and by a write channel's
// limit) say whether the shape reached the backpressure it was meant to.
// Three readers make a shared lane and a lane per reader different arrangements.
// Board mode asks for messages of 8 to 16 kilobytes, because the board exists for
// messages a ring cannot hold.  Two time limits apply: the tool's own, and the
// subprocess alarm behind it, because a blocking send waits for room without a
// deadline and a reader that stops for good would hang it.
// The verdict is one report.ams_sendtest row per process: the writer's says how
// many messages it sent and whether every reader exited zero, each reader's says
// how many it received and that the lane's read offset accounts for them.  The
// rows make a truncated run visible, where the exit status of a process that
// decided its own time was up does not.
static report::ams_sendtest RunAmsSendtest(command::ams_sendtest_proc &ams_sendtest) {
    ams_sendtest.cmd.nchild = 3;
    ams_sendtest.cmd.nmsg = 2000;
    ams_sendtest.cmd.timeout = 60;
    ams_sendtest.proc.timeout = 120;
    if (ams_sendtest.cmd.board) {
        ams_sendtest.cmd.msgsize_min = 8192;
        ams_sendtest.cmd.msgsize_max = 16384;
    }
    tempstr cmdline = ams_sendtest_ToCmdline(ams_sendtest);
    prlog("atf_ci.sendtest"<<Keyval("cmd",cmdline));
    ams_sendtest.proc.fstdout = "|";
    report::ams_sendtest writer;
    int n_writer = 0;
    int n_reader = 0;
    int n_fail = 0;
    ams_sendtest_Start(ams_sendtest);
    ind_beg(algo::FileLine_curs,line,ams_sendtest.proc.from_stdout) {
        prlog(line);
        report::ams_sendtest row;
        if (report::ams_sendtest_ReadStrptrMaybe(row,line)) {
            n_fail += !row.success;
            // the writer is the one process in the run that sent anything
            if (row.n_msg_send > 0) {
                writer = row;
                n_writer += row.n_msg_send == row.n_msg;
            } else {
                n_reader += row.n_msg_recv == row.n_msg;
            }
        }
    }ind_end;
    algo_lib::ProcWait(ams_sendtest.proc);
    vrfy(ams_sendtest.proc.status == 0, tempstr()<<"atf_ci.sendtest_exit"<<Keyval("cmd",cmdline)
         <<Keyval("comment",algo::DescribeWaitStatus(ams_sendtest.proc.status)));
    vrfy(n_fail == 0, tempstr()<<"atf_ci.sendtest_verdict"<<Keyval("cmd",cmdline)
         <<Keyval("n_fail",n_fail)<<Keyval("comment","a process reported success:N"));
    vrfy(n_writer == 1, tempstr()<<"atf_ci.sendtest_writer"<<Keyval("cmd",cmdline)
         <<Keyval("n_writer",n_writer)<<Keyval("comment","one writer must report every message sent"));
    vrfy(n_reader == ams_sendtest.cmd.nchild, tempstr()<<"atf_ci.sendtest_reader"<<Keyval("cmd",cmdline)
         <<Keyval("n_reader",n_reader)<<Keyval("nchild",ams_sendtest.cmd.nchild)
         <<Keyval("comment","every reader must report every message received"));
    return writer;
}

// Move a numbered stream through every shape an ams lane can take, then through the
// same shapes past a reader too slow to keep up.
// Three independent choices make a lane's shape: where a message goes (one lane every
// reader shares, or a lane per reader), how it travels (inline, or as a reference to a
// chunk of the writer's message board), and how a waiting party is woken (the poll
// loop finds the data, or a signal delivers it).  ams_sendtest checks each arrival
// against its position, so a wrong reference, reused chunk or wrapped ring shows as a
// payload mismatch.
// A reader pausing 200 microseconds per message falls behind, and its lane is an order
// smaller than the stream.  A non-blocking send is refused, and the run must count and
// retry the refusals and still deliver every message to every reader; a blocking send
// waits for room and is never refused.  Both end on the message count.
// Then a shm channel per reader on the lane shapes: a flow inside the lane whose limit
// follows its reader's read count, so each reader paces the writer.
// The last pass checks the writer's wake.  Earlier passes send from a recurring timer,
// which hides a missing wake; in park mode the writer sleeps when refused, and a
// missing wake stops the run.
void atf_ci::citest_ams_sendtest() {
    // bit 0 is a lane per reader, bit 1 is the board, bit 2 is signaled wakeup
    for (int shape = 0; shape < 8; shape++) {
        command::ams_sendtest_proc ams_sendtest;
        ams_sendtest.cmd.uc = (shape & 1) != 0;
        ams_sendtest.cmd.board = (shape & 2) != 0;
        ams_sendtest.cmd.signaled = (shape & 4) != 0;
        RunAmsSendtest(ams_sendtest);
    }
    // every shape again, this time behind a reader that cannot keep up, on a lane
    // an order smaller than the stream it has to carry
    for (int shape = 0; shape < 8; shape++) {
        command::ams_sendtest_proc ams_sendtest;
        ams_sendtest.cmd.uc = (shape & 1) != 0;
        ams_sendtest.cmd.board = (shape & 2) != 0;
        ams_sendtest.cmd.signaled = (shape & 4) != 0;
        ams_sendtest.cmd.recvdelay_ns = 200000;
        ams_sendtest.cmd.bufsize = 32768;
        u64 n_write_wait = RunAmsSendtest(ams_sendtest).n_write_wait;
        vrfy(n_write_wait > 0, tempstr()<<"atf_ci.sendtest_nobackpressure"
             <<Keyval("cmd",ams_sendtest_ToCmdline(ams_sendtest))
             <<Keyval("comment","a lane smaller than its stream must refuse a writer whose reader is behind"));
    }
    // Fan-out over a lane per reader with one slow reader: the board must keep delivering to the
    // others, and lane sizing must still refuse the writer when the slow one is behind.
    {
        command::ams_sendtest_proc ams_sendtest;
        ams_sendtest.cmd.uc = true;
        ams_sendtest.cmd.board = true;
        ams_sendtest.cmd.slowreader = true;
        ams_sendtest.cmd.recvdelay_ns = 200000;
        ams_sendtest.cmd.bufsize = 32768;
        u64 n_write_wait = RunAmsSendtest(ams_sendtest).n_write_wait;
        vrfy(n_write_wait > 0, tempstr()<<"atf_ci.sendtest_nobackpressure"
             <<Keyval("cmd",ams_sendtest_ToCmdline(ams_sendtest))
             <<Keyval("comment","a lane smaller than its stream must refuse a writer whose reader is behind"));
    }
    // The blocking send waits for room on the shared lane rather than taking a
    // refusal, so the same slow reader must produce no refusal at all.
    {
        command::ams_sendtest_proc ams_sendtest;
        ams_sendtest.cmd.blocking = true;
        ams_sendtest.cmd.signaled = true;
        ams_sendtest.cmd.recvdelay_ns = 200000;
        ams_sendtest.cmd.bufsize = 32768;
        u64 n_write_wait = RunAmsSendtest(ams_sendtest).n_write_wait;
        vrfy(n_write_wait == 0, tempstr()<<"atf_ci.sendtest_blocking_refused"
             <<Keyval("cmd",ams_sendtest_ToCmdline(ams_sendtest))
             <<Keyval("n_write_wait",n_write_wait)
             <<Keyval("comment","a blocking send waits for room instead of being refused"));
    }
    // The lane shapes again with a shm channel per reader.  Each reader sets a window smaller than
    // the lane, so the channels bind first and the writer is refused on its limit.
    for (int shape = 0; shape < 4; shape++) {
        command::ams_sendtest_proc ams_sendtest;
        ams_sendtest.cmd.uc = (shape & 1) != 0;
        ams_sendtest.cmd.signaled = (shape & 2) != 0;
        ams_sendtest.cmd.channel = true;
        ams_sendtest.cmd.channel_window = 1024;
        ams_sendtest.cmd.recvdelay_ns = 200000;
        u64 n_limit_wait = RunAmsSendtest(ams_sendtest).n_limit_wait;
        vrfy(n_limit_wait > 0, tempstr()<<"atf_ci.sendtest_nolimit"
             <<Keyval("cmd",ams_sendtest_ToCmdline(ams_sendtest))
             <<Keyval("comment","a channel window smaller than the lane must refuse the writer on its limit"));
    }
    // A window no larger than the ring's largest message would refuse the writer forever, so the
    // parent refuses the run before any process starts.  Ask for the refusal by name.
    {
        command::ams_sendtest_proc ams_sendtest;
        ams_sendtest.cmd.channel = true;
        ams_sendtest.cmd.channel_window = 300;
        ams_sendtest.cmd.timeout = 10;
        int status = 0;
        tempstr out(SysEval(tempstr() << ams_sendtest_ToCmdline(ams_sendtest) << " 2>&1", FailokQ(true), 1024*64, false, &status));
        vrfy(status != 0 && algo::FindStr(out, "ams_sendtest.badwindow") != -1, tempstr()<<"atf_ci.sendtest_badwindow_accepted"
             <<Keyval("cmd",ams_sendtest_ToCmdline(ams_sendtest))
             <<Keyval("status",status)
             <<Keyval("comment","a channel window no larger than a message must be refused by name"));
    }
    // A writer that sleeps: in park mode it parks when refused and only its readers' wakeups run it
    // again, so a lost wake leaves it asleep until the time limit.
    for (int shape = 0; shape < 4; shape++) {
        command::ams_sendtest_proc ams_sendtest;
        ams_sendtest.cmd.uc = (shape & 1) != 0;
        ams_sendtest.cmd.channel = (shape & 2) != 0;
        ams_sendtest.cmd.signaled = true;
        ams_sendtest.cmd.parkwrite = true;
        ams_sendtest.cmd.recvdelay_ns = 200000;
        ams_sendtest.cmd.bufsize = 32768;
        ams_sendtest.cmd.channel_window = 1024;
        u64 n_writer_park = RunAmsSendtest(ams_sendtest).n_writer_park;
        vrfy(n_writer_park > 0, tempstr()<<"atf_ci.sendtest_nopark"
             <<Keyval("cmd",ams_sendtest_ToCmdline(ams_sendtest))
             <<Keyval("comment","a writer behind a slow reader must park, and a reader's wake must resume it"));
    }
}

// -----------------------------------------------------------------------------

// Runs in sandbox
void atf_ci::citest_acr_ed_ssimfile() {
    // create a new ssimdb
    {
        command::acr_ed_proc acr_ed;
        acr_ed.cmd.create=true;
        acr_ed.cmd.target="ssimdb";
        acr_ed.cmd.nstype=dmmeta_Nstype_ssimdb;
        acr_ed.cmd.write=true;
        acr_ed_ExecX(acr_ed);
    }

    // create a new ssimfile
    {
        command::acr_ed_proc acr_ed;
        acr_ed.cmd.create=true;
        acr_ed.cmd.ssimfile="ssimdb.xyz";
        acr_ed.cmd.write=true;
        acr_ed_ExecX(acr_ed);
    }

    // insert a tuple
    vrfy_(SysCmd("echo dev.xyz xyz:blah | acr -insert -write")==0);
    // query it
    vrfy_(SysCmd("acr xyz")==0);

    // check that everything is ok
    command::acr_proc acr;
    acr.cmd.query = "%";
    acr.cmd.check=true;
    acr_ExecX(acr);

    // build everything
    command::abt_proc abt;
    abt.cmd.target.expr="abt";
    abt_ExecX(abt);
}

// -----------------------------------------------------------------------------

// Runs in sandbox
void atf_ci::citest_acr_ed_ssimdb() {
    // create a new ssimdb
    command::acr_ed_proc acr_ed;
    acr_ed.cmd.create=true;
    acr_ed.cmd.target="ssimdb";
    acr_ed.cmd.nstype=dmmeta_Nstype_ssimdb;
    acr_ed.cmd.write=true;
    acr_ed_ExecX(acr_ed);

    // check that everything is ok
    command::acr_proc acr;
    acr.cmd.query = "%";
    acr.cmd.check=true;
    acr_ExecX(acr);
}

// -----------------------------------------------------------------------------

// Runs in sandbox
void atf_ci::citest_acr_ed_unittest() {
    // create a new ssimdb
    command::acr_ed_proc acr_ed;
    acr_ed.cmd.create=true;
    acr_ed.cmd.key="unittest:algo_lib.SomeTest";
    acr_ed.cmd.write=true;
    acr_ed_ExecX(acr_ed);

    // check that everything is ok
    command::acr_proc acr;
    acr.cmd.query = "%";
    acr.cmd.check=true;
    acr_ExecX(acr);

    command::abt_proc abt;
    abt.cmd.target.expr = "%";
    abt.cmd.build=true;
    abt_ExecX(abt);

    command::atf_unit_proc atf_unit;
    atf_unit.cmd.unittest.expr = "algo_lib.SomeTest";
    atf_unit_ExecX(atf_unit);
}

// --------------------------------------------------------------------------------

// Runs in sandbox
void atf_ci::citest_acr_ed_target() {
    // create a new target
    {
        command::acr_ed_proc acr_ed;
        acr_ed.cmd.create=true;
        acr_ed.cmd.target="acr_test";
        acr_ed.cmd.write=true;
        acr_ed_ExecX(acr_ed);
        command::abt_proc abt;
        abt.cmd.target.expr = "acr_test";
        abt_ExecX(abt);
    }
    // create 2 new ssimfiles
    {
        command::acr_ed_proc acr_ed;
        acr_ed.cmd.create=true;
        acr_ed.cmd.ssimfile="dev.test1";
        acr_ed.cmd.write=true;
        acr_ed_ExecX(acr_ed);

        acr_ed.cmd.ssimfile="dev.test2";
        acr_ed.cmd.subset="dev.Test1";
        acr_ed_ExecX(acr_ed);
    }
    // create finputs
    {
        command::acr_ed_proc acr_ed;
        acr_ed.cmd.create=true;
        acr_ed.cmd.finput=true;
        acr_ed.cmd.target="acr_test";
        acr_ed.cmd.ssimfile="dev.test1";
        acr_ed.cmd.indexed=true;
        acr_ed.cmd.write=true;
        acr_ed_ExecX(acr_ed);

        acr_ed.cmd.ssimfile="dev.test2";
        acr_ed.cmd.indexed=false;
        acr_ed_ExecX(acr_ed);
    }
    // create xrefs
    {
        command::acr_ed_proc acr_ed;
        acr_ed.cmd.create=true;
        acr_ed.cmd.field="acr_test.FTest1.c_test2";
        acr_ed.cmd.write=true;
        acr_ed_ExecX(acr_ed);

        acr_ed.cmd.field="acr_test.FTest2.p_test1";
        acr_ed_ExecX(acr_ed);

        command::amc_vis_proc amc_vis;
        amc_vis.cmd.ctype.expr="acr_test.%";
        amc_vis_ExecX(amc_vis);
    }
    // rename this target and check that everything compiles
    {
        command::acr_ed_proc acr_ed;
        acr_ed.cmd.target="acr_test";
        acr_ed.cmd.rename="samp_test";
        acr_ed.cmd.write=true;
        acr_ed_ExecX(acr_ed);
        command::abt_proc abt;
        abt.cmd.target.expr = "samp_test";
        abt_ExecX(abt);
    }
}

// -----------------------------------------------------------------------------

// Runs in sandbox
//
// A table created now is listed by its namespace's page with no regeneration,
// because the list comes from dmmeta.ssimfile when the page is asked for.
void atf_ci::citest_doc_after_ssimfile_is_added() {
    // create a new ssimfile
    {
        command::acr_ed_proc acr_ed;
        acr_ed.cmd.create=true;
        acr_ed.cmd.ssimfile="dev.xyz";
        acr_ed.cmd.write=true;
        acr_ed_ExecX(acr_ed);
    }

    vrfy_(SysCmd("bin/doc txt/ssimdb/dev -pager:N -color:N -width:100 | grep 'dev.xyz'")==0);
}

// Check that each citest function lives in the file matching its cijob.
// Expected: citest:xyz with cijob:zzz → function citest_xyz in cpp/atf_ci/zzz.cpp
// TODO: make this table-driven, with table describing all function contraints
void atf_ci::citest_check_citest() {
    // load all function locations in one call
    command::src_ed_proc src;
    command::where_Alloc(src.cmd) << "name:atf_ci.citest_%";
    src.cmd.loc = true;
    // build map: function name (e.g. "citest_xyz") → source file
    // src_ed output: "cpp/atf_ci/comp.cpp:27: void atf_ci::citest_atf_amc() {"
    algo::strptr prefix = "atf_ci::citest_";
    src.proc.fstdout = "|";
    src_ed_Start(src);
    ind_beg(algo::FileLine_curs, line, src.proc.from_stdout) {
        strptr trimmed = Trimmed(line);
        strptr file = Pathcomp(trimmed, ":LL");
        strptr func = Pathcomp(trimmed, "(RL RR");// "cpp/atf_ci/comp.cpp:27: void atf_ci::citest_atf_amc"
        if (StartsWithQ(func, prefix)) {
            strptr name = RestFrom(func, prefix.n_elems);// "citest_xyz"
            atf_ci::FCitest *citest = atf_ci::ind_citest_Find(name);
            if (citest) {
                citest->srcfile = file;
            }
        }
    }ind_end;
    // Check each citest record.  A citest lives in the file named after its cijob; an extender may
    // add a file named after the job with its own suffix.
    int n_err = 0;
    ind_beg(atf_ci::_db_citest_curs, citest, atf_ci::_db) {
        tempstr expected = tempstr() << "cpp/atf_ci/" << citest.cijob << ".cpp";
        tempstr expected_x2 = tempstr() << "cpp/atf_ci/" << citest.cijob << "_x2.cpp";
        if (citest.srcfile != expected && citest.srcfile != expected_x2) {
            prlog("atf_ci.badloc"
                  <<Keyval("citest",citest.citest)
                  <<Keyval("actual",citest.srcfile)
                  <<Keyval("expected",expected));
            n_err++;
        }
    }ind_end;
    vrfy(n_err == 0, tempstr() << n_err << " citest function(s) in wrong file");
}
