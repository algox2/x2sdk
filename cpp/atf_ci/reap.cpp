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
// Source: cpp/atf_ci/reap.cpp
//
// Return a CI runner to a known state before a job runs: kill every process of the
// CI user that belongs to no live job, then unlink the shared memory segments the
// user owns.  The pre_get_sources hook of .gitlab-ci.yml runs it on every job.
// A runner keeps the checkout and whatever an earlier job's processes outlived their
// job with: an abt holding its lock, a test server holding its port, a shm segment
// whose writer is gone.  A cancel ends a job's process group, so the reap is the net
// for what left the group.
// Walking up from a CI-user process, the first of three things met decides.  A
// process on the reap's own ancestry belongs to the current job and stays.  A process
// another user owns, other than PID 1, roots the candidate in a live supervisor and it
// stays.  PID 1 means the supervisor is gone, so the candidate is reaped.  The
// gitlab-runner daemon is kept and kept off the ancestry, or it would spare every
// leftover under it.  A peer job's tree also roots at PID 1, so the reap holds only
// on a runner that runs one job at a time (limit = 1, concurrent = 1).
// Outside a CI job the reap does nothing, since on a developer host the rule names
// every process the user runs; -dry_run lists what it would reap anywhere.  /tmp is
// left alone because /tmp/gcache is shared by every runner container.
//

#include "include/algo.h"
#include "include/atf_ci.h"

#include "include/algo.h"
#include "include/atf_ci.h"

// The value of the environment variable NAME, empty when it is unset.
static tempstr EnvValue(const char *name) {
    const char *value = getenv(name);
    return tempstr(value ? strptr(value) : strptr());
}

// True when PSROW is one of macOS's own agents: launchd starts them under every account that runs
// anything, with PID 1 as their parent, from directories no job installs into.
static bool SystemQ(atf_ci::FPsrow &psrow) {
    return StartsWithQ(psrow.comm, "/System/") || StartsWithQ(psrow.comm, "/usr/libexec/")
        || StartsWithQ(psrow.comm, "/usr/sbin/");
}

// Read the process table into psrow from one ps, which prints the pid, the parent, the real uid and
// the command name of every process on Linux and macOS alike.
static void LoadPsrow() {
    tempstr text(algo::SysEval("ps -A -o pid= -o ppid= -o ruid= -o comm=", algo::FailokQ(true)));
    ind_beg(algo::Line_curs, line, text) {
        algo::StringIter iter(line);
        i32 pid = algo::ParseI32(algo::GetWordCharf(iter), -1);
        i32 ppid = algo::ParseI32(algo::GetWordCharf(iter), -1);
        i32 uid = algo::ParseI32(algo::GetWordCharf(iter), -1);
        if (pid > 0) {
            atf_ci::FPsrow &psrow = atf_ci::psrow_Alloc();
            psrow.psrow = pid;
            psrow.ppid = ppid;
            psrow.uid = uid;
            psrow.comm = algo::Trimmed(iter.Rest());
            (void)atf_ci::psrow_XrefMaybe(psrow);
        }
    }ind_end;
}

// Mark the reap's own ancestry, up to and not including PID 1.  The gitlab-runner daemon on it is
// kept, and it is not ancestry (see the file header).
static void MarkAncestry() {
    atf_ci::FPsrow *psrow = atf_ci::ind_psrow_Find(getpid());
    for (int n = 0; psrow && psrow->psrow > 1 && n < atf_ci::psrow_N(); n++) {
        bool runner = algo::Pathcomp(psrow->comm, "/RR") == "gitlab-runner";
        psrow->keep = runner;
        psrow->ancestor = !runner;
        psrow = atf_ci::ind_psrow_Find(psrow->ppid);
    }
}

// True when PSROW belongs to no live job: walking up from it reaches PID 1 without meeting the reap's
// ancestry or a process another user than UID owns.
static bool LeftoverQ(atf_ci::FPsrow &psrow, i32 uid) {
    atf_ci::FPsrow *cur = &psrow;
    bool live = false;
    for (int n = 0; cur && cur->psrow > 1 && !live && n < atf_ci::psrow_N(); n++) {
        live = cur->ancestor || cur->uid != uid;
        cur = atf_ci::ind_psrow_Find(cur->ppid);
    }
    return !live && cur && cur->psrow == 1;
}

// The value of CI_JOB_ID in the environment of PID, empty when it is unset or unreadable; macOS
// shows no other process's environment, so there it is empty.  /proc/<pid>/environ separates its
// entries with NUL, so the file is read whole (FdToString), since FileToString ends at the first NUL.
static tempstr ProcJob(i32 pid) {
    tempstr ret;
    algo_lib::FFildes fd;
    fd.fd = algo::OpenRead(tempstr() << "/proc/" << pid << "/environ", algo::FileFlags());
    tempstr env(ValidQ(fd.fd) ? algo::FdToString(fd.fd) : tempstr());
    tempstr prefix(tempstr() << algo_lib::dev_envvar_CI_JOB_ID << "=");
    ind_beg(algo::Sep_curs, tok, env, '\0') if (StartsWithQ(tok, prefix)) {
        ret = algo::Trimmed(ch_RestFrom(tok, ch_N(prefix)));
    }ind_end;
    return ret;
}

// The command line of PID on one line, at most 120 characters, its command name in brackets when it
// has none.
static tempstr ProcCmd(atf_ci::FPsrow &psrow) {
    tempstr cmd(algo::Trimmed(algo::SysEval(tempstr() << "ps -o args= -p " << psrow.psrow, algo::FailokQ(true))));
    return tempstr(ch_N(cmd) ? strptr(ch_FirstN(cmd, 120)) : strptr(tempstr() << "[" << psrow.comm << "]"));
}

// Send SIG to every leftover still alive, and return how many took it.
static int SignalLeftover(int sig) {
    int ret = 0;
    ind_beg(atf_ci::_db_psrow_curs, psrow, atf_ci::_db) if (psrow.leftover) {
        ret += kill(psrow.psrow, sig) == 0;
    }ind_end;
    return ret;
}

// Clear the leftover mark of every leftover that has exited, and return how many are alive.
static int CountLeftover() {
    int ret = 0;
    ind_beg(atf_ci::_db_psrow_curs, psrow, atf_ci::_db) if (psrow.leftover) {
        psrow.leftover = kill(psrow.psrow, 0) == 0;
        ret += psrow.leftover;
    }ind_end;
    return ret;
}

// Wait up to SEC seconds for the leftovers to exit, and return how many are still alive.
static int WaitLeftover(int sec) {
    int ret = CountLeftover();
    for (int n = 0; ret > 0 && n < sec * 10; n++) {
        algo::SleepMsec(100);
        ret = CountLeftover();
    }
    return ret;
}

// Unlink every entry of DIR that the user UID owns, and return how many went.  RemDirRecurse reports
// no failure, so a directory counts once it is gone.
static int SweepShm(strptr dir, i32 uid) {
    int ret = 0;
    ind_beg(algo::Dir_curs, entry, algo::DirFileJoin(dir, "*")) {
        struct stat st;
        bool own = lstat(Zeroterm(tempstr(entry.pathname)), &st) == 0 && i32(st.st_uid) == uid;
        if (own && entry.is_dir) {
            algo::RemDirRecurse(entry.pathname, true);
            ret += !algo::DirectoryQ(entry.pathname);
        } else if (own) {
            ret += algo::DeleteFile(entry.pathname);
        }
    }ind_end;
    return ret;
}

// Unlink the shm segments the user UID owns, and return how many went.  Every
// segment left under the user is ownerless by now, because the kill left the user
// no process outside the current job, and each runner family gives its job a
// private /dev/shm.  A Mac's segment directory is its RAM disk at /Volumes/shm,
// shared by the host's runners, each its own user, so a sweep reaches only its own
// segments, on a disk that records owners (the daemon osparam installs makes
// one).  A disk a test mounted as a user is left alone.
static int ReleaseShm(i32 uid) {
    int ret = SweepShm("/dev/shm", uid);
    if (algo::DirectoryQ("/Volumes/shm")) {
        bool noowners = false;
        tempstr mounts(algo::SysEval("mount", algo::FailokQ(true)));
        ind_beg(algo::Line_curs, line, mounts) if (algo::FindStr(line, " on /Volumes/shm (") != -1) {
            noowners = algo::FindStr(line, "noowners") != -1;
        }ind_end;
        if (noowners) {
            prlog("atf_ci.reap_shm_noowners"
                  << Keyval("dir", "/Volumes/shm")
                  << Keyval("comment", "the disk records no owners, so no segment on it can be told as this user's; it is not swept"));
        } else {
            ret += SweepShm("/Volumes/shm", uid);
        }
    }
    return ret;
}

// Return a CI runner to a known state (see the file header): read the process
// table, list each leftover with its job, end the leftovers with SIGTERM and after
// ten seconds SIGKILL, unlink the CI user's shm segments, and print one
// atf_ci.reap_done line.  Under -dry_run only the list is printed.  Outside a CI
// job, without -dry_run, print atf_ci.reap_skip and do nothing.  The exit code is
// 1 when a process outlived its SIGKILL.
void atf_ci::Reap() {
    bool dry = atf_ci::_db.cmdline.dry_run;
    i32 uid = i32(getuid());
    tempstr myjob(EnvValue(algo_lib::dev_envvar_CI_JOB_ID));
    if (!dry && EnvValue(algo_lib::dev_envvar_GITLAB_CI) == "") {
        prlog("atf_ci.reap_skip" << Keyval("comment", "not a CI job (GITLAB_CI unset); use -dry_run to see what would be reaped"));
    } else {
        LoadPsrow();
        atf_ci::FPsrow *self = atf_ci::ind_psrow_Find(getpid());
        // a process placed in a new pid namespace without a matching procfs reads the table of the
        // namespace it left, where its own pid names a stranger and its ancestry resolves to strangers
        if (!self || self->uid != uid || self->ppid != getppid()) {
            prlog("atf_ci.reap_badproc"
                  << Keyval("pid", getpid())
                  << Keyval("ppid", getppid())
                  << Keyval("comment", "the process table does not describe this process; refusing to act on someone else's"));
            algo_lib::_db.exit_code = 1;
        } else {
            MarkAncestry();
            ind_beg(atf_ci::_db_psrow_curs, psrow, atf_ci::_db) {
                psrow.leftover = psrow.psrow != 1 && psrow.uid == uid && !psrow.ancestor && !psrow.keep && !SystemQ(psrow)
                    && LeftoverQ(psrow, uid);
            }ind_end;
            ind_beg(atf_ci::_db_psrow_curs, psrow, atf_ci::_db) if (psrow.leftover) {
                tempstr job(ProcJob(psrow.psrow));
                prlog("atf_ci.reap_leftover"
                      << Keyval("pid", psrow.psrow)
                      << Keyval("job", job == "" ? strptr("-") : strptr(job))
                      << Keyval("dry", dry ? "Y" : "N")
                      << Keyval("cmd", ProcCmd(psrow)));
            }ind_end;
            int n_term = dry ? 0 : SignalLeftover(SIGTERM);
            int n_kill = 0;
            int n_survivor = 0;
            int n_shm = 0;
            if (!dry) {
                (void)WaitLeftover(10);
                ind_beg(atf_ci::_db_psrow_curs, psrow, atf_ci::_db) if (psrow.leftover) {
                    prlog("atf_ci.reap_kill" << Keyval("pid", psrow.psrow) << Keyval("sig", "KILL") << Keyval("comment", "did not exit on SIGTERM"));
                }ind_end;
                n_kill = SignalLeftover(SIGKILL);
                n_survivor = WaitLeftover(10);
                ind_beg(atf_ci::_db_psrow_curs, psrow, atf_ci::_db) if (psrow.leftover) {
                    prlog("atf_ci.reap_survivor"
                          << Keyval("pid", psrow.psrow)
                          << Keyval("cmd", ProcCmd(psrow))
                          << Keyval("comment", "still present after SIGKILL; this runner cannot promise a fresh machine"));
                }ind_end;
                n_shm = ReleaseShm(uid);
            }
            prlog("atf_ci.reap_done"
                  << Keyval("job", myjob == "" ? strptr("-") : strptr(myjob))
                  << Keyval("n_term", n_term)
                  << Keyval("n_kill", n_kill)
                  << Keyval("n_shm", n_shm)
                  << Keyval("n_survivor", n_survivor)
                  << Keyval("dry", dry ? "Y" : "N"));
            algo_lib::_db.exit_code = n_survivor > 0;
        }
    }
}
