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
// Target: lib_ams (lib) -- Library for AMS middleware, supporting file format & messaging
// Exceptions: NO
// Source: cpp/lib_ams/lib.cpp
//

#include "include/algo.h"
#include "include/lib_ams.h"


static lib_ams::FShm *CreateLoopbackShm(lib_ams::MsgCb cb) {
    ams::GrpId grp_id;
    grp_id.proc_id = lib_ams::_db.proc_id;
    grp_id.grptype = ams::Grptype(ams_Grptype_prsup);
    lib_ams::ind_proc_GetOrCreate(grp_id.proc_id);// FShm xref requires parent FProc
    lib_ams::FShm *shm = lib_ams::ind_shm_GetOrCreate(grp_id);
    bool ok = shm != NULL;
    if (ok) {
        ams::ShmFlags flags;
        read_Set(flags, true);
        write_Set(flags, true);
        algo::cstring saved_prefix = lib_ams::_db.file_prefix;
        lib_ams::_db.file_prefix = "";// force lpool allocation (no file)
        ok = lib_ams::ShmCreate(*shm, flags);
        lib_ams::_db.file_prefix = saved_prefix;
    }
    if (ok) {
        // ShmCreate with an empty prefix allocates in-process memory, so set up the
        // read/write state by hand (ShmOpen expects a file-backed shm).
        shm->c_reader = lib_ams::AddReadShmember(*shm, lib_ams::_db.proc_id);
        shm->c_reader->pid = algo_lib::GetHostPid();
        read_Set(shm->flags, true);
        write_Set(shm->flags, true);
        shm->locked = true;
        shm->c_shmhdr->writer_pid = algo_lib::GetHostPid();
        cd_poll_read_Insert(*shm);
        h_amsmsg_Set2(*shm, *shm, cb);
        // Track loopback so cd_fdin_eof_Step can drop it when stdin EOFs.
        lib_ams::_db.c_loopback_shm = shm;
    }
    if (!ok) {
        prerr("lib_ams: failed to create loopback shm");
        shm = NULL;
    }
    return shm;
}

// Initialize the library as the process SPEC describes, with MSG_CB receiving
// every message read, and return whether it could.  SPEC's id is a proc key,
// `[<cluster>.]<proctype>-<node>-<proc>`, and its last part is the proc id.  The
// fields SPEC sets decide the role:
//   id alone                a stdio peer: messages parsed from stdin reach MSG_CB
//                           through a loopback ring; no shm namespace
//   id and prefix           a server: PREFIX names the shm files it creates, and
//                           stale unlocked ones are cleaned on first call
//   id, prefix, in and out  a bridged child: open the existing ring pair, reading
//                           IN and writing OUT; PREFIX identifies the server
// NICK, when set, prefixes published metrics in place of the proc id.  The
// connection keys, gw and shadow, belong to the client library.
bool lib_ams::InitProcspec(ams::Procspec &spec, lib_ams::MsgCb msg_cb DFLTVAL(NULL)) {
    lib_ams::_db.h_amsmsg = (lib_ams::_db_h_amsmsg_hook)msg_cb;
    lib_ams::_db.h_amsmsg_ctx = 0;
    algo::strptr comment;
    ams::ProcId proc_id;
    bool ok = ams::ProcId_ReadStrptrMaybe(proc_id, algo::Pathcomp(spec.id, ".RR"));
    bool bridged = BridgedQ(spec);
    if (!ok) {
        comment = "cannot parse the proc id";
    }
    if (ok) {
        lib_ams::_db.proc_id     = proc_id;
        lib_ams::_db.file_prefix = spec.prefix;
        lib_ams::_db.nickname    = spec.nick;
        lib_ams::_db.c_thisproc  = &lib_ams::ind_proc_GetOrCreate(proc_id);
        // Run after the proc id is recorded: an unset id resolves to the empty proctype,
        // whose stoprank is 0, so every module would install the handler a client wants.
        lib_ams::SetupTerminateSignal();
        // A writer keeps a descriptor on every segment it writes, and a gateway one per
        // connection, so the count grows with the userprocs.
        algo_lib::RaiseFdLimit();
    }
    if (ok && bridged) {
        // Bridged-child path: open the existing shm pair.  A group may be keyed
        // by the parent (CreateShmPair), and an FShm's xref requires the FProc
        // its group id names.
        lib_ams::ind_proc_GetOrCreate(spec.in.proc_id);
        lib_ams::ind_proc_GetOrCreate(spec.out.proc_id);
        lib_ams::FShm *in_shm  = lib_ams::ind_shm_GetOrCreate(spec.in);
        lib_ams::FShm *out_shm = lib_ams::ind_shm_GetOrCreate(spec.out);
        ams::ShmFlags rflags;
        read_Set(rflags, true);
        ams::ShmFlags wflags;
        write_Set(wflags, true);
        // ShmOpen reports a failed attach.  This report adds which of the pair the child
        // could not take, and a shm table with no room for the rows.
        bool row_ok = in_shm && out_shm;
        bool in_ok = row_ok && lib_ams::ShmOpen(*in_shm, rflags);
        ok = in_ok && lib_ams::ShmOpen(*out_shm, wflags);
        if (!row_ok) {
            comment = "no room in the shm table for the bridge pair";
        } else if (!in_ok) {
            comment = "cannot read the inbound ring";
        } else if (!ok) {
            comment = "cannot write the outbound ring";
        }
        if (ok && msg_cb) {
            h_amsmsg_Set2(*in_shm, *in_shm, msg_cb);
        }
        if (ok) {
            lib_ams::_db.c_shm_stdout = out_shm;
            // Match the signaled mode of either shm's writer (a signaled cluster whose
            // netstack allows it), so this process parks and its peers wake it.
            if ((in_shm->c_shmhdr  && in_shm->c_shmhdr->signaled)
                || (out_shm->c_shmhdr && out_shm->c_shmhdr->signaled)) {
                SetSignaledMode(true);
            }
        }
    } else if (ok && ch_N(spec.prefix)) {
        // Server path: own the shm namespace.
        if (bool_Update(lib_ams::_db.shm_files_cleaned, true)) {
            lib_ams::CleanOldShmFiles();
        }
    } else if (ok) {
        // Stdio peer: route stdin-parsed messages through a loopback shm to MSG_CB.
        if (msg_cb) {
            lib_ams::_db.c_shm_stdin = CreateLoopbackShm(msg_cb);
        }
        BeginReadStdin();
    }
    if (!ok) {
        prerr("lib_ams.init_error"<<Keyval("proc",spec)<<Keyval("comment",comment));
    }
    return ok;
}

// Initialize the library from PROC_STR, the value of a -proc argument, with
// MSG_CB receiving every message read, and return whether it could.  PROC_STR is
// read as an ams.Procspec (InitProcspec says what each field does); a string that
// does not parse is reported and refused.
bool lib_ams::Init(algo::strptr proc_str, lib_ams::MsgCb msg_cb DFLTVAL(NULL)) {
    ams::Procspec spec;
    bool ok = ams::Procspec_ReadStrptrMaybe(spec, proc_str);
    if (!ok) {
        prerr("lib_ams.init_error"<<Keyval("proc_str",proc_str)<<Keyval("comment","the proc string does not parse"));
    } else {
        ok = InitProcspec(spec, msg_cb);
    }
    return ok;
}

void lib_ams::Uninit() {
    SetSignaledMode(false);
    shm_RemoveAll();
}

// Emit message MSG: write it to the output shm in shm mode, print it as text in
// stdio mode.
void lib_ams::EmitMsg(ams::MsgHeader &msg) {
    amscat(verbose,"emit "<<msg);
    if (lib_ams::_db.c_shm_stdout) {
        lib_ams::WriteMsgBlock(*lib_ams::_db.c_shm_stdout, msg);
    } else {
        prlog(lib_ams::ToString(msg));
    }
}

// Notify lib_ams that process PID has exited with STATUS.  Clear the pid in any
// FProc record matching PID and return that record, if any.  PID is the dead
// child's pid as this process waited on it, and HOST_PID is its host pid, the one
// it wrote into the shm segments.  For each shm in the database:
//   - If HOST_PID was the writer, clear writer_pid and wake the ring's parked
//     readers, whose wakeup the writer may have died owing.  If this process
//     reads the shm, set the eof flag on its shmhdr so cd_poll_read_Step removes
//     it from the poll loop once the remaining messages drain.
//   - If HOST_PID was a reader, clear that shmember's pid so the writer's budget
//     no longer waits on it.
//
// The number of this process's cgroup members that the kernel's out-of-memory killer
// ended, global OOMs included (oom_kill of the cgroup v2 memory.events), or -1 when
// the host has no such file (the mac fabric, a cgroup v1 kernel).
i64 lib_ams::OomKillCount() {
    tempstr cgroup;
    ind_beg(algo::FileLine_curs,line,"/proc/self/cgroup") {
        cgroup << Pathcomp(line,":LR:LR");
        break;
    }ind_end;
    i64 ret = -1;
    ind_beg(algo::FileLine_curs,line,tempstr()<<"/sys/fs/cgroup"<<cgroup<<"/memory.events") {
        if (StartsWithQ(line,"oom_kill ")) {
            (void)i64_ReadStrptrMaybe(ret, Trimmed(ch_RestFrom(line,9)));
        }
    }ind_end;
    return ret;
}

// Return the first file of directory DIR, empty when it holds none.
static tempstr GetCoreFile(strptr dir) {
    tempstr ret;
    if (DirectoryQ(dir)) {
        ind_beg(algo::Dir_curs, entry, DirFileJoin(dir, "*")) {
            if (!entry.is_dir && ch_N(ret) == 0) {
                ret = entry.pathname;
            }
        }ind_end;
    }
    return ret;
}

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
tempstr lib_ams::KeepCore(strptr initdir, int pid, strptr name) {
    tempstr ret;
    tempstr dir(algo_lib::GetDeathFile(initdir, pid, "core"));
    tempstr file(GetCoreFile(dir));
    if (ch_N(file) == 0) {
        (void)rmdir(Zeroterm(dir));
    } else {
        ret << pid << ".core";
        tempstr kept(tempstr() << "core." << name);
        bool ok = ch_N(name) > 0 && FindChar(name, '/') < 0;
        ok = ok && rename(Zeroterm(file), Zeroterm(DirFileJoin(initdir, kept))) == 0;
        if (ok) {
            (void)rmdir(Zeroterm(dir));
            ret = kept;
        }
    }
    return ret;
}

// Classify the wait STATUS of child PID into BY, the actor that ended it, and REASON, plus the
// first line of INITDIR/<pid>.fatal that a fail-stop leaves.  The reap that calls it removes
// the file after its records, so a later pid of that number reads no stale cause.  A SIGKILL is the out-of-memory killer's
// (by:oom) when COUNT (OomKillCount) exceeds BASE, the kills already given to deaths, and the
// caller adds the kill it takes to BASE; -1 names none.  So N kills label at most N deaths, and
// a kill that no death reports (a grandchild's) labels at most the next SIGKILL.
// A death by signal names CORE, the name KeepCore returned for the core it kept, relative to INITDIR.
void lib_ams::DeathCause(strptr initdir, int pid, int status, i64 count, i64 base, strptr core, cstring &by, cstring &reason) {
    if (WIFSIGNALED(status) && WTERMSIG(status) == SIGKILL && base >= 0 && count > base) {
        by << "oom";
        reason << "killed by the kernel's out-of-memory killer";
    } else if (WIFEXITED(status)) {
        by << "exit";
        reason << "exit code " << WEXITSTATUS(status);
    } else if (WIFSIGNALED(status)) {
        by << "signal";
        reason << "signal " << strsignal(WTERMSIG(status));
        // the core's name in INITDIR alone: a proc row's reason holds 100 characters, and a long
        // instance dir would push the name past them.  A relay's death reads no WCOREDUMP, since
        // the relay dumps no core of its own (ReaperExitAs), so the kept core is what tells.
        if (ch_N(core) > 0) {
            reason << " (core dumped to " << core << ")";
        } else if (WCOREDUMP(status)) {
            reason << " (core dumped)";
        }
    } else {
        // An unclassifiable wait status must not read as an operator action (empty by is the operator).
        by << "unknown";
    }
    tempstr path;
    path << algo_lib::GetDeathFile(initdir, pid, "fatal");
    if (FileQ(path)) {
        tempstr cause;
        algo::cstring text = algo::FileToString(path, algo::FileFlags());
        ind_beg(algo::Line_curs, line, text) {
            if (ch_N(cause) == 0 && ch_N(line) > 0 && line != "algo.fatal_error") {
                cause << line;
            }
        }ind_end;
        if (ch_N(cause) > 0) {
            reason << ": " << cause;
        }
    }
}

// A segment's name belongs to the proc its grp id names, and only that proc's
// death retires the name (ShmRetire, which leaves a tombstone for a late reader).
// So the unlink is scoped to the segments the dead proc owns.  A writer of another proc's ring only clears writer_pid.  Unlinking every
// segment the dead pid wrote would take the name from a bridged child that has not
// yet opened its ring, and the child would report a startup failure from ENOENT.
// A segment whose writer is gone and whose lock is free falls to the orphan sweep.
// The dead proc leaves every ring it read (ReaderLeave), so a surviving writer
// moves on, and a new incarnation rejoins at the write offset (ReaderJoin).
lib_ams::FProc *lib_ams::ProcExit(int pid, int host_pid, int status) {
    lib_ams::FProc *ret=NULL;
    ind_beg(lib_ams::_db_zd_proc_curs,proc,lib_ams::_db) {
        if (proc.pid == pid) {
            proc.pid = -1;
            proc.status = status;
            ret = &proc;
            break;
        }
    }ind_end;
    // Mark every read-side shm tied to the dead proc as eof, even when writer_pid never
    // matched, so MainLoop sees its input disappear and exits.
    if (ret) {
        ind_beg(lib_ams::proc_c_shm_curs, shm, *ret) {
            if (read_Get(shm.flags) && shm.c_shmhdr) {
                shm.c_shmhdr->eof = true;
            }
        }ind_end;
    }
    ind_beg(_db_shm_curs,shm,_db) {
        bool own = ret && shm.grp_id.proc_id == ret->proc_id;
        // Skip closed shms (c_shmhdr cleared by ShmClose).
        if (!shm.c_shmhdr) {
        } else if (host_pid > 0 && shm.c_shmhdr->writer_pid == host_pid) {
            shm.c_shmhdr->writer_pid=0;
            // A writer that died between its write and the end of its pass took a wakeup owed to
            // its readers.  The process that reaps it sends the wakeup from its own zd_wake step.
            lib_ams::WakeReader(shm);
            if (read_Get(shm.flags)) {
                shm.c_shmhdr->eof = true;
            }
            // The owner died without its own cleanup, so unlink the segment file now; existing
            // mappings stay valid.  The wakeup goes first, since a reader's FIFO leaves with the ring.
            if (own && shm.filename != "") {
                lib_ams::ShmRetire(shm);
            }
        }
        ind_beg(lib_ams::shm_c_shmember_curs,shmember,shm) {
            if (host_pid > 0 && shmember.pid == host_pid) {
                shmember.pid = 0;
            }
        }ind_end;
        // the dead reader stops holding each surviving ring's writer back
        if (ret) {
            lib_ams::ReaderLeave(shm, ret->proc_id);
        }
    }ind_end;
    return ret;
}

// Decline the message the hook is handling, so the poll step keeps the reader's
// consume offset where it is and the next visit to the ring offers the message again.
// The call names no ring: it acts on the head of cd_poll_read, which is the ring
// being visited only while cd_poll_read_Step runs, so call it only from a hook.
void lib_ams::UnreadMsg() {
    if (lib_ams::FShm *shm=cd_poll_read_First()) {
        shm->c_cur_msg=NULL;
        shm->n_unread++;
        _db.trace.n_unread++;
    }
}

// -----------------------------------------------------------------------------

// Set the segment size a ring this process creates gets by default: a body of at
// least SIZE bytes for messages up to the process ceiling.
void lib_ams::SetDfltShmSize(u32 size) {
    lib_ams::_db.shmem_size = i64(lib_ams::ShmSize(size, u32(lib_ams::_db.max_msg_size)));
}
