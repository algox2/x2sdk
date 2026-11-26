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
// Source: cpp/lib_ams/signal.cpp
//
// Signaled-mode wakeup protocol.  In signaled mode an idle process sleeps in the main
// loop's wait.  A reader with no data parks (sleeping flag in its member slot, dropped
// from the poll loop); a writer with no budget parks (writer_sleeping flag in the
// segment header).  The peer that frees the resource owes a wakeup, and sends it from
// the zd_wake step at the end of its pass.
//
// A wakeup is one byte written to a FIFO.  The writer and each reader slot have a FIFO
// in the instance's wake directory beside the ring files, and the parked process waits
// on it as an iohook of the main loop.  The waker builds the path from the ring and
// the slot, opens the FIFO once and keeps the descriptor.  A wakeup names its ring, so
// the woken process re-polls that ring alone.  Every park/wake pair re-checks the
// resource under a full barrier (mfence), since the handshake is Dekker-shaped.
//
// A reader this process opened is on exactly one of cd_poll_read and zd_park_read.
// Every wakeup path walks the parked set alone.  This file also owns the signals by
// which the outside world asks this process to stop.
//
// The wake directory also holds the tombstone of each ring whose owner was reaped: a
// regular file the reaper writes before it unlinks the ring, which tells a reader that
// opens the ring late that the ring ended (WriteTombstone, ShmOpen).

#include "include/algo.h"
#include "include/lib_ams.h"
#if defined(WIN32)
#include <windows.h>
#endif

// This process was asked to stop.  One definition serves every spelling of the
// request: an inbound ams.TerminateMsg addressed to this proc, the stdin EOF that
// a parent's exit closes, and a routed SIGTERM or SIGINT.  Each calls it from the
// main loop, since its flush and its hook allocate and write files, which a signal
// handler may not do.  h_terminate is where a role says what stopping means.  The
// default ends the main loop, which suits every process except a supervisor, whose
// stop is the orderly shutdown of its node and whose own exit is the last step of it.
void lib_ams::Terminate() {
    // a SIGKILL that may follow the request skips the exit's write of the coverage counters
    algo_lib::CovFlush();
    if (lib_ams::_db.h_terminate) {
        lib_ams::h_terminate_Call();
    } else {
        algo_lib::ReqExitMainLoop();
    }
}

#ifndef WIN32
// Write SIG's number to the pipe the main loop polls, and do nothing else.  A
// handler runs on any instruction, so it may perform only operations that stay
// correct there.  A write to a non-blocking pipe qualifies, since it touches no
// allocator and no structure of this program.  A full pipe is not an error: the
// byte means "look again", and the read step re-examines every child.
static void StopsigHandler(int sig) {
    // Save and restore errno around the write: the handler can interrupt code between a
    // failing syscall and its read of errno.
    int save = errno;
    u8 signo = u8(sig);
    ssize_t n = write(lib_ams::_db.stopsig_write.value, &signo, 1);
    (void)n;
    errno = save;
}

// SIGTERM and SIGINT handler of a process that sets no h_terminate: end the main
// loop with one store to the loop's limit.  Calling Terminate here would start a gcov
// dump inside the exit's dump of a coverage build, and the outer dump would then
// fwrite through the FILE the inner one closed.  A signal that interrupts the loop's
// wait ends the loop at once.  One that lands after giveup_time_Step read the limit
// and before the wait began, or in a call that SA_RESTART resumes, takes effect when
// that wait or call returns, or the supervisor's SIGKILL ends the process first.
static void TerminateSignal(int sig) {
    (void)sig;
    algo_lib::ReqExitMainLoop();
}

// Perform the disposition for each signal that arrived since the last pass.  The
// handler writes the signal number, so one pipe carries every routed signal and
// this step decides what each means.
static void StopsigReadStep() {
    u8 signo = 0;
    while (read(lib_ams::_db.stopsig_read.value, &signo, 1) == 1) {
        if (signo == SIGCHLD) {
            lib_ams::h_sigchld_Call();
        } else {
            lib_ams::Terminate();
        }
    }
}
#endif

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
void lib_ams::RouteSignal(int sig) {
#ifndef WIN32
    if (!ValidQ(_db.stopsig_read)) {
        int fd[2] = {-1, -1};
        if (pipe(fd) == 0) {
            // Set both flags before anything can fork, so no child inherits an end of the
            // pipe and no handler blocks on a full one.
            (void)fcntl(fd[0], F_SETFD, FD_CLOEXEC);
            (void)fcntl(fd[1], F_SETFD, FD_CLOEXEC);
            (void)fcntl(fd[0], F_SETFL, O_NONBLOCK);
            (void)fcntl(fd[1], F_SETFL, O_NONBLOCK);
            _db.stopsig_read.value = fd[0];
            _db.stopsig_write.value = fd[1];
            _db.stopsig_iohook.fildes = _db.stopsig_read;
            callback_Set0(_db.stopsig_iohook, StopsigReadStep);
            algo::IOEvtFlags flags;
            read_Set(flags, true);
            algo_lib::IohookAdd(_db.stopsig_iohook, flags);
        }
    }
    if (ValidQ(_db.stopsig_read)) {
        struct sigaction sigact;
        sigact.sa_handler = StopsigHandler;
        // The routed signals need not mask each other: every handler is the same single
        // write, so a nested one costs a byte.
        sigemptyset(&sigact.sa_mask);
        sigact.sa_flags = SA_RESTART;
        (void)sigaction(sig, &sigact, 0);
    }
#else
    (void)sig;
#endif
}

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
void lib_ams::SetupTerminateSignal() {
#ifndef WIN32
    lib_ams::FProctype *proctype = lib_ams::ind_proctype_Find(value_ToCstr(proctype_Get(_db.proc_id)));
    bool module = proctype && proctype->stoprank > 0;
    bool route = !module && _db.h_terminate != NULL;
    if (route) {
        RouteSignal(SIGTERM);
        RouteSignal(SIGINT);
    } else {
        struct sigaction sigact;
        sigact.sa_handler = module ? SIG_IGN : TerminateSignal;
        sigemptyset(&sigact.sa_mask);
        sigact.sa_flags = SA_RESTART;
        (void)sigaction(SIGTERM, &sigact, 0);
        (void)sigaction(SIGINT , &sigact, 0);
    }
#endif
}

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
void lib_ams::UnparkReader(lib_ams::FShm &shm) {
    shm.c_reader->sleeping = 0;
    zd_park_read_Remove(shm);
    cd_poll_read_Insert(shm);
    algo_lib::_db.next_loop = algo_lib::_db.clock;
}

// Move every parked reader back into the poll loop, where the next
// cd_poll_read_Step re-checks each for data.  Leaving signaled mode ends parking,
// and this returns the parked set.
void lib_ams::UnparkReaderSet() {
    while (zd_park_read_N() > 0) {
        UnparkReader(*zd_park_read_First());
    }
}

// Return TRUE when SHM is a file that other processes map, so a wakeup between its
// endpoints crosses into another process through a FIFO.  A process with no file
// prefix keeps its rings in its own memory, and a private mapping is this
// process's alone; such a ring has this process on both ends, and its loopback
// publish is its own wakeup.
static bool SharedRingQ(lib_ams::FShm &shm) {
    bool ret = lib_ams::_db.file_prefix != "" && !shm.privateq;
#ifdef WIN32
    ret = false;
#endif
    return ret;
}

#ifndef WIN32
// Return the wake directory of this process's instance: the directory in the
// segment directory, named after the file prefix, that holds the wake FIFO of
// every ring endpoint of the instance.  A file prefix that is already a path, as a
// bridged child's is, names the same directory.
static algo::tempstr WakeDirPath() {
    return lib_ams::ShmPath(tempstr() << lib_ams::_db.file_prefix << ".wake");
}

// Return the path of the FIFO that wakes the endpoint ROLE of the ring of group
// GRP: "w" names the ring's writer, and a slot index names that reader slot.
static algo::tempstr WakeFifoPath(ams::GrpId grp, algo::strptr role) {
    algo::tempstr ret;
    ret << WakeDirPath() << "/" << grp << "." << role;
    return ret;
}

// Return TRUE when ST describes a wake directory this process may use or remove: a
// directory this account owns with mode 0700, so no other account can add, rename
// or remove an entry in it.
static bool OwnWakeDirQ(struct stat &st) {
    return S_ISDIR(st.st_mode) && st.st_uid == geteuid() && (st.st_mode & 0777) == 0700;
}

// Make the wake directory when it is missing, and return TRUE when the directory
// is one this process may use.  The segment directory is open to every account, so
// another account can take the name first, and a FIFO it plants under a name a peer
// is about to open would receive that peer's wakeups.  So a directory found in
// place is used only when this account owns it with mode 0700.
static bool MakeWakeDir() {
    tempstr path(WakeDirPath());
    bool ok = mkdir(Zeroterm(path), 0700) == 0;
    if (!ok && errno == EEXIST) {
        struct stat st;
        ok = lstat(Zeroterm(path), &st) == 0 && OwnWakeDirQ(st);
    }
    return ok;
}

// Read every byte waiting in the FIFO of IOHOOK.  Wakeups that arrive before the
// drain read as one, since each says only that the peer freed something.
static void DrainWakeFifo(algo_lib::FIohook &iohook) {
    u8 buf[64];
    while (read(iohook.fildes.value, buf, sizeof(buf)) > 0) {
    }
}

// Take the wakeup the writer of SHM sent this process, a reader parked on SHM:
// drain the FIFO and move the ring back into the poll loop.  A byte that lands
// while the ring is already polled leaves the ring where it is.
static void ReceiveReaderWake(lib_ams::FShm &shm) {
    DrainWakeFifo(shm.wakefifo_reader);
    lib_ams::_db.trace.n_wake_recv++;
    if (lib_ams::zd_park_read_InLlistQ(shm)) {
        lib_ams::UnparkReader(shm);
    }
}

// Take the wakeup a reader of SHM sent this process, the ring's parked writer:
// drain the FIFO and keep the loop awake for a pass, in which the step that was
// refused room retries its write.
static void ReceiveWriterWake(lib_ams::FShm &shm) {
    DrainWakeFifo(shm.wakefifo_writer);
    lib_ams::_db.trace.n_wake_recv++;
    algo_lib::_db.next_loop = algo_lib::_db.clock;
}

// Open the FIFO of the endpoint ROLE of ring SHM as IOHOOK, for this process to
// wait on, and register it with the main loop with FCN as its callback.  Make the
// FIFO when it is missing.  Return TRUE when IOHOOK holds the FIFO, now or from an
// earlier call.  A FIFO outlives the process that holds its endpoint, so the next
// owner opens the same FIFO and a peer's descriptor reaches whoever holds the
// endpoint now.  It opens for reading and writing, since a read-only FIFO reports
// end of file each time its last writer closes and wakes the main loop.  The open
// refuses a link and a file that is no FIFO.
static bool OpenWakeFifo(lib_ams::FShm &shm, algo_lib::FIohook &iohook, algo::strptr role, void (*fcn)(lib_ams::FShm&)) {
    bool ok = ValidQ(iohook.fildes);
    if (!ok) {
        tempstr path(WakeFifoPath(shm.grp_id, role));
        algo::Fildes fd;
        ok = MakeWakeDir();
        if (ok) {
            // EEXIST is the FIFO an earlier owner of the endpoint made
            (void)mkfifo(Zeroterm(path), 0600);
            fd.value = open(Zeroterm(path), O_RDWR | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW);
        }
        struct stat st;
        ok = ok && ValidQ(fd) && fstat(fd.value, &st) == 0 && S_ISFIFO(st.st_mode);
        if (ok) {
            iohook.fildes = fd;
            callback_Set1(iohook, shm, fcn);
            algo::IOEvtFlags flags;
            read_Set(flags, true);
            algo_lib::IohookAdd(iohook, flags);
        } else if (ValidQ(fd)) {
            (void)close(fd.value);
        }
    }
    return ok;
}

// Wake the parked peer at the endpoint ROLE of ring SHM: write one byte to the
// endpoint's FIFO through FILDES, which this process opens at its first wakeup of
// the endpoint and keeps.  A full FIFO already holds a wakeup, so a refused write
// loses nothing.  The descriptor opens for reading and writing: a FIFO nobody
// reads refuses a write-only open, and a write to one whose last reader closed
// raises SIGPIPE.  An endpoint passes between processes, and with a read end of
// its own the waker keeps a valid descriptor across each gap.  A byte written in
// the gap waits and wakes the next owner once.  Return TRUE when FILDES holds the
// FIFO, so the byte went in or the FIFO already held one; FALSE when the FIFO
// failed to open and the endpoint got no wakeup.
static bool SendWake(lib_ams::FShm &shm, algo_lib::FFildes &fildes, algo::strptr role) {
    if (!ValidQ(fildes.fd)) {
        fildes.fd.value = open(Zeroterm(WakeFifoPath(shm.grp_id, role)), O_RDWR | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW);
        struct stat st;
        bool fifo = ValidQ(fildes.fd) && fstat(fildes.fd.value, &st) == 0 && S_ISFIFO(st.st_mode);
        if (!fifo) {
            algo::Refurbish(fildes);
        }
    }
    if (ValidQ(fildes.fd)) {
        u8 wake = 1;
        ssize_t n = write(fildes.fd.value, &wake, 1);
        (void)n;
        lib_ams::_db.trace.n_wake_send++;
    } else {
        lib_ams::_db.trace.n_wake_nopeer++;
    }
    return ValidQ(fildes.fd);
}

// Return the descriptor through which this process, the writer of SHM, wakes the
// reader in slot SLOT, growing the table of descriptors to reach the slot.
static algo_lib::FFildes &GetReaderWakefd(lib_ams::FShm &shm, i64 slot) {
    i64 need = slot + 1 - lib_ams::wakefd_reader_N(shm);
    if (need > 0) {
        algo::aryptr<algo_lib::FFildes> added = lib_ams::wakefd_reader_AllocN(shm, need);
        (void)added;
    }
    return lib_ams::wakefd_reader_qFind(shm, u64(slot));
}
#endif

// Unlink the wake FIFOs of the ring of group GRP: its writer's and every reader
// slot's.  Call it where the ring's file is unlinked, so a FIFO lives as long as
// its ring.  A process that holds one open keeps it after the unlink.  The wake
// directory goes too once it is empty; an endpoint that parks later makes it again.
void lib_ams::UnlinkWakeFifo(ams::GrpId grp) {
#ifndef WIN32
    if (_db.file_prefix != "") {
        (void)unlink(Zeroterm(WakeFifoPath(grp, "w")));
        for (u32 i = 0; i < RingShmemberN(); i++) {
            (void)unlink(Zeroterm(WakeFifoPath(grp, tempstr() << i)));
        }
        // a directory that still holds a FIFO refuses with ENOTEMPTY and stays
        (void)rmdir(Zeroterm(WakeDirPath()));
    }
#else
    (void)grp;
#endif
}

#ifndef WIN32
// Return the path of the tombstone of the ring of group GRP: a regular file in the
// instance's wake directory, beside the ring's FIFOs.
static algo::tempstr TombstonePath(ams::GrpId grp) {
    algo::tempstr ret;
    ret << WakeDirPath() << "/" << grp << ".retired";
    return ret;
}
#endif

// Write the tombstone of the ring of group GRP, the evidence that the ring's owner
// was reaped and its name retired, and return TRUE when it stands.  Call it before the
// unlink of the ring's file, so a reader that finds the file missing finds the
// tombstone (ShmOpen).  The wake directory is this account's own with mode 0700
// (MakeWakeDir), so no other account plants or removes one.
bool lib_ams::WriteTombstone(ams::GrpId grp) {
    bool ok = false;
#ifndef WIN32
    if (_db.file_prefix != "") {
        ok = MakeWakeDir();
        int fd = ok ? open(Zeroterm(TombstonePath(grp)), O_WRONLY | O_CREAT | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK, S_IRUSR | S_IWUSR) : -1;
        ok = fd >= 0;
        if (fd >= 0) {
            (void)close(fd);
        }
    }
#else
    (void)grp;
#endif
    return ok;
}

// Return TRUE when the tombstone of the ring of group GRP stands: a regular file
// (WriteTombstone).
bool lib_ams::TombstoneQ(ams::GrpId grp) {
    bool ret = false;
#ifndef WIN32
    struct stat st;
    ret = _db.file_prefix != "" && lstat(Zeroterm(TombstonePath(grp)), &st) == 0 && S_ISREG(st.st_mode);
#else
    (void)grp;
#endif
    return ret;
}

// Unlink the tombstone of the ring of group GRP, and the wake directory once it is
// empty.  The process that wrote the tombstone calls it when it closes the ring.
void lib_ams::UnlinkTombstone(ams::GrpId grp) {
#ifndef WIN32
    if (_db.file_prefix != "") {
        (void)unlink(Zeroterm(TombstonePath(grp)));
        // a directory that still holds a FIFO or a tombstone refuses with ENOTEMPTY and stays
        (void)rmdir(Zeroterm(WakeDirPath()));
    }
#else
    (void)grp;
#endif
}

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
void lib_ams::CleanOldWakeFifo() {
#ifndef WIN32
    algo::cstring dirs;
    ind_beg(algo::Dir_curs, dir, lib_ams::ShmPath("*.wake")) {
        int dirfd = open(Zeroterm(dir.pathname), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
        struct stat st;
        bool keep = !(dirfd >= 0 && fstat(dirfd, &st) == 0 && OwnWakeDirQ(st));
        ind_beg(algo::Dir_curs, ring, tempstr() << Pathcomp(dir.pathname, ".RL") << "-*.ams") {
            keep = keep || !ring.is_dir;
        }ind_end;
        algo::cstring names;
        ind_beg(algo::Dir_curs, entry, tempstr() << dir.pathname << "/*") {
            // only a held FIFO keeps the directory; a tombstone is a regular file no process holds
            struct stat entry_st;
            bool fifo = !keep && fstatat(dirfd, Zeroterm(entry.filename), &entry_st, AT_SYMLINK_NOFOLLOW) == 0 && S_ISFIFO(entry_st.st_mode);
            int fd = fifo ? openat(dirfd, Zeroterm(entry.filename), O_WRONLY | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW) : -1;
            keep = keep || (fifo && (fd >= 0 || errno != ENXIO));
            if (fd >= 0) {
                (void)close(fd);
            }
            names << entry.filename << eol;
        }ind_end;
        if (!keep) {
            ind_beg(algo::Line_curs, name, names) {
                (void)unlinkat(dirfd, Zeroterm(tempstr() << name), 0);
            }ind_end;
            dirs << dir.pathname << eol;
        }
        if (dirfd >= 0) {
            (void)close(dirfd);
        }
    }ind_end;
    // the segment directory changes only after its walk ends
    ind_beg(algo::Line_curs, path, dirs) {
        (void)rmdir(Zeroterm(tempstr() << path));
    }ind_end;
#endif
}

// Enter or leave signaled mode as ENABLE says.  Entering sets the mode only; the
// FIFO of a ring endpoint is made at the endpoint's first park, so a process that
// never parks holds none.  Leaving first sends the wakeups this pass owes its
// peers, then closes every FIFO this process waits on and moves every parked
// reader back into the poll loop.  A peer that wakes this process afterwards
// writes into a FIFO the next owner of the endpoint drains.  A platform with no
// FIFOs stays in poll mode.
void lib_ams::SetSignaledMode(bool enable) {
#ifndef WIN32
    if (enable) {
        _db.signaled = true;
    }
#endif
    if (!enable && _db.signaled) {
        FlushWake();
        ind_beg(lib_ams::_db_shm_curs, shm, lib_ams::_db) {
            algo::Refurbish(shm.wakefifo_reader);
            algo::Refurbish(shm.wakefifo_writer);
        }ind_end;
        UnparkReaderSet();
        _db.signaled = false;
    }
}

// Owe the readers of SHM a wakeup for a message just published on it.  The ring
// goes on the pass's wake list, and the zd_wake step wakes the parked readers
// before the loop waits, so a pass that writes a thousand messages to one ring
// walks its member slots once.
void lib_ams::WakeReader(lib_ams::FShm &shm) {
    shm.wake_reader = true;
    zd_wake_Insert(shm);
}

// Owe the writer of SHM a wakeup for the room this reader freed on it, which the
// pass's wake step sends if the writer is parked when the pass ends.
void lib_ams::WakeWriter(lib_ams::FShm &shm) {
    shm.wake_writer = true;
    zd_wake_Insert(shm);
}

// Park the reader on SHM: open the FIFO its writer wakes it through, set its
// sleeping flag, then under a full barrier re-check for a message that raced in
// after the empty peek, since the writer's zd_wake_Step may have read sleeping==0
// and skipped the wakeup.  Return true if parked (no data), false if a message is
// present, in which case the flag is cleared and the caller keeps polling.  A
// reader whose FIFO fails to open stays on the poll list and the loop polls it
// every pass, which costs CPU and loses no message.
bool lib_ams::ParkReader(lib_ams::FShm &shm) {
    bool wakeable = !SharedRingQ(shm);
#ifndef WIN32
    if (!wakeable) {
        tempstr slot;
        slot << i64(shm.c_reader - (ams::Shmember*)(shm.c_shmhdr + 1));
        wakeable = OpenWakeFifo(shm, shm.wakefifo_reader, slot, ReceiveReaderWake);
    }
#endif
    bool parked = false;
    if (!wakeable) {
        _db.trace.n_wake_nofifo++;
    } else {
        shm.c_reader->sleeping = 1;
        mfence();
        if (PeekMsg(shm)) {
            shm.c_reader->sleeping = 0;
        } else {
            zd_park_read_Insert(shm);
            parked = true;
        }
    }
    return parked;
}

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
bool lib_ams::ParkWriter(lib_ams::FShm &shm, u32 extra DFLTVAL(0), ams::Shmchannel *slot DFLTVAL(NULL), u32 slot_extra DFLTVAL(0)) {
    bool ok = false;
    bool writable = WritableQ(shm);
    bool wakeable = !SharedRingQ(shm);
#ifndef WIN32
    if (writable && !wakeable) {
        wakeable = OpenWakeFifo(shm, shm.wakefifo_writer, "w", ReceiveWriterWake);
    }
#endif
    if (writable && wakeable) {
        shm.c_shmhdr->writer_sleeping = 1;
        mfence();
        UpdateBudget(shm);
        ok = shm.c_shmhdr->woff + extra < shm.writelimit && SlotRoomQ(slot, slot_extra);
        if (ok) {
            shm.c_shmhdr->writer_sleeping = 0;
        }
    } else if (writable) {
        _db.trace.n_wake_nofifo++;
        algo_lib::_db.next_loop = algo_lib::_db.clock;
    }
    return ok;
}

// Send the wakeups SHM is owed, now: one to each parked reader for a message
// published on it, and one to a parked writer for room freed on it.  The pass's
// wake step sends them for every ring at its end.  A library that waits for a
// peer's answer inside a step sends them for the rings it waits on, since the
// peer would otherwise sleep until the step ends.
void lib_ams::WakeSendNow(lib_ams::FShm &shm) {
    mfence();
    lib_ams::zd_wake_Remove(shm);
    bool shared = SharedRingQ(shm);
#ifndef WIN32
    if (shm.wake_reader && shared) {
        ind_beg(lib_ams::shm_c_shmember_curs, member, shm) {
            if (member.sleeping && member.pid > 0) {
                i64 slot = ind_curs(member).index;
                SendWake(shm, GetReaderWakefd(shm, slot), tempstr() << slot);
            }
        }ind_end;
    }
#endif
    if (shm.wake_writer && shm.c_shmhdr->writer_sleeping && shm.c_shmhdr->writer_pid > 0) {
        shm.c_shmhdr->writer_sleeping = 0;
        bool woken = true;
#ifndef WIN32
        if (shared) {
            woken = SendWake(shm, shm.wakefd_writer, "w");
        }
#endif
        if (!shared) {
            algo_lib::_db.next_loop = algo_lib::_db.clock;
        }
        // a wakeup that reached no FIFO leaves the writer parked, so its flag
        // goes back up and the next drain of the ring tries again
        if (!woken) {
            shm.c_shmhdr->writer_sleeping = 1;
        }
    }
    shm.wake_reader = false;
    shm.wake_writer = false;
}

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
void lib_ams::zd_wake_Step() {
    while (lib_ams::FShm *shm = lib_ams::zd_wake_First()) {
        lib_ams::WakeSendNow(*shm);
    }
}
