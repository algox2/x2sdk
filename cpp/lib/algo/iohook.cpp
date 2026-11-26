// Copyright (C) 2025-2026 AlgoX2 Corp
// Copyright (C) 2023-2024 AlgoRND
// Copyright (C) 2020-2021 Astra
// Copyright (C) 2018-2019 NYSE | Intercontinental Exchange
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
// Source: cpp/lib/algo/iohook.cpp
//

#include "include/algo.h"
#if defined(__MACH__) || __FreeBSD__>0
// kqueue.h
#include <sys/types.h>
#include <sys/event.h>
#include <sys/time.h>
#include <sys/param.h>
#include <fcntl.h>
#elif defined(__CYGWIN__)
#include <sys/types.h>
#include <sys/time.h>
//#include <Windows.h>
#elif defined(__linux__)
#include <dlfcn.h>
#endif

// -----------------------------------------------------------------------------

// Watch PARENT on this process's queue so the wait loop sends this process SIGKILL
// when PARENT exits, as PR_SET_PDEATHSIG does on Linux.  Return false when the
// queue refuses: PARENT is gone, or this is a forked child whose parent's kqueue
// did not survive.  Only macOS watches.
bool algo_lib::DieWithWatchQ(i32 parent) {
    bool ret = false;
#if defined(__MACH__)
    struct kevent ev;
    EV_SET(&ev, pid_t(parent), EVFILT_PROC, EV_ADD, NOTE_EXIT, 0, NULL);
    ret = algo_lib::_db.epoll_fd >= 0 && kevent(algo_lib::_db.epoll_fd, &ev, 1, NULL, 0, NULL) == 0;
    if (ret) {
        algo_lib::_db.die_with = parent;
    }
#else
    (void)parent;
#endif
    return ret;
}

// Open this process's event queue, which every iohook registers with and the main
// loop waits on, and pick how the loop waits on it.
// The queue closes at exec: a started program that held it could add a descriptor
// with a pointer of its choosing, which this process would follow as an iohook.
// On Linux the loop waits to the nanosecond with epoll_pwait2 when one probe call
// succeeds (kernel 5.11+).  epoll_wait rounds a wait down to whole milliseconds, so
// a process with a 10ms timer spins a tenth of a core on zero timeouts.  A preloaded
// netstack (vma, xlio) takes over epoll_wait and leaves epoll_pwait2 to libc.  A
// process that waited with epoll_pwait2 there would read the kernel's epoll set, where
// the netstack registered descriptors with its own data, follow that data as an
// iohook and crash.  So every process, a client tool as much as a cluster process,
// waits with epoll_wait when the two names resolve to different objects.
void algo_lib::IohookInit() {
    // A forked child closes the queue it inherited before opening its own: an epoll
    // survives fork, a kqueue does not.  A die-with watch lived on the old queue.
    if (algo_lib::_db.epoll_fd >= 0) {
        (void)close(algo_lib::_db.epoll_fd);
        algo_lib::_db.epoll_fd = -1;
    }
    algo_lib::_db.die_with = 0;
#if defined(__MACH__) || __FreeBSD__>0
    algo_lib::_db.epoll_fd = kqueue();
    if (algo_lib::_db.epoll_fd == -1) {
        FatalErrorExit("kqueue");
    }
#if defined(__MACH__)
    // ALGO_DIE_WITH is <child>:<parent>, set by DieWithParent.  It holds across exec for
    // the child whose pid matches; a gone parent kills this process now.  Clear it for children.
    const char *die_with = getenv(algo_lib::dev_envvar_ALGO_DIE_WITH);
    if (die_with) {
        char *rest = NULL;
        i32 child = i32(strtol(die_with, &rest, 10));
        i32 parent = *rest == ':' ? i32(strtol(rest + 1, NULL, 10)) : 0;
        (void)unsetenv(algo_lib::dev_envvar_ALGO_DIE_WITH);
        if (child == i32(getpid()) && !DieWithWatchQ(parent)) {
            (void)kill(getpid(), SIGKILL);
        }
    }
#endif
#elif defined(__CYGWIN__)
#elif defined(WIN32)
#else
    algo_lib::_db.epoll_fd = epoll_create1(EPOLL_CLOEXEC);
    if (algo_lib::_db.epoll_fd == -1) {
        FatalErrorExit("epoll_create");
    }
    // epoll_wait takes whole milliseconds; epoll_pwait2 (kernel 5.11+) takes nanoseconds.
    // One zero-timeout call probes for it.
    struct timespec zero = {0, 0};
    epoll_event probe;
    bool probe_ok = epoll_pwait2(algo_lib::_db.epoll_fd, &probe, 1, &zero, NULL) >= 0;
    algo_lib::_db.use_epoll_pwait2 = probe_ok && algo_lib::SameObjectQ("epoll_wait", "epoll_pwait2");
#endif
}

// -----------------------------------------------------------------------------

// True when the dynamic linker resolves SYM1 and SYM2 to functions of one loaded
// object, such as libc.  False when either name resolves to nothing, or when the two
// resolve to different objects: a preloaded library took over one name and left the
// other to the object that defines both.  Only Linux resolves names; elsewhere false.
bool algo_lib::SameObjectQ(strptr sym1, strptr sym2) {
    bool ret = false;
#if defined(__linux__)
    void *addr1 = dlsym(RTLD_DEFAULT, Zeroterm(tempstr() << sym1));
    void *addr2 = dlsym(RTLD_DEFAULT, Zeroterm(tempstr() << sym2));
    Dl_info info1 = {};
    Dl_info info2 = {};
    bool found = addr1 && addr2;
    found = found && dladdr(addr1, &info1) != 0;
    found = found && dladdr(addr2, &info2) != 0;
    ret = found && info1.dli_fbase == info2.dli_fbase;
#else
    (void)sym1;
    (void)sym2;
#endif
    return ret;
}

// -----------------------------------------------------------------------------

// True if FD is a socket or a pipe in blocking mode.  Such a descriptor stalls the
// main loop: an edge-triggered hook reads until EAGAIN, and a blocking read never
// answers EAGAIN.  A regular file or a device is no such descriptor.
static bool BlockingStreamQ(algo::Fildes fd) {
    struct stat st;
    bool stream = fstat(fd.value, &st) == 0 && (S_ISSOCK(st.st_mode) || S_ISFIFO(st.st_mode));
    int fl = stream ? fcntl(fd.value, F_GETFL) : -1;
    return fl >= 0 && !(fl & O_NONBLOCK);
}

// -----------------------------------------------------------------------------

// Register IOHOOK to be called when IO is possible, edge triggered, for INFLAGS.
// Re-registering replaces the flag set.  A descriptor carries one registration, so
// two hooks may not claim the same fd.  A socket or pipe must be in non-blocking
// mode (algo::SetBlockingMode), or the process stops with algo_lib.iohook_blocking.
void algo_lib::IohookAdd(algo_lib::FIohook& iohook, algo::IOEvtFlags inflags) NOTHROW {
    bool isnew = !iohook.in_epoll;
    if (BlockingStreamQ(iohook.fildes)) {
        FatalErrorExit(Zeroterm(tempstr()<<"algo_lib.iohook_blocking"
                                <<Keyval("fd",iohook.fildes.value)
                                <<Keyval("comment","a socket or pipe on an edge-triggered hook must be non-blocking; call algo::SetBlockingMode(fd,false) first")));
    }
#if defined(__MACH__) || __FreeBSD__>0
    // A kqueue keeps one filter per direction, so add each direction the new flags name
    // and delete each they drop; deleting a missing filter fails harmlessly.
    //
    // epoll refuses a regular file, which never blocks, so mark it ready at once.  kqueue
    // would fire a read only short of the end, and an empty file would wait forever.
    //
    // macOS posts no event when the last writer closes a named fifo after the reader has
    // read every byte.  So a read hook on a named fifo carries a 10 ms timer that
    // reports the hook readable each tick.  The reader's own read is the probe: 0 is end
    // of input, EAGAIN waits.  The hook never reads the fifo.
    //
    // The timer is keyed by the hook's address and IohookRemove deletes it.  kqueue
    // restarts a re-added timer, so add it only when evt_flags lacked read.
    struct stat st;
    bool known = fstat(iohook.fildes.value, &st) == 0;
    bool regular = known && S_ISREG(st.st_mode);
#if defined(__MACH__)
    char path[MAXPATHLEN];
    bool fifo = known && S_ISFIFO(st.st_mode) && fcntl(iohook.fildes.value, F_GETPATH, path) == 0;
#else
    bool fifo = false;
#endif
    bool held = !isnew && read_Get(iohook.evt_flags);
    bool refused = false;
    int filter[3] = {EVFILT_READ, EVFILT_WRITE, EVFILT_TIMER};
    uintptr_t ident[3] = {uintptr_t(iohook.fildes.value), uintptr_t(iohook.fildes.value), uintptr_t(&iohook)};
    u16 add[3] = {EV_ADD | EV_CLEAR, EV_ADD | EV_CLEAR, EV_ADD};
    bool want[3] = {read_Get(inflags), write_Get(inflags), read_Get(inflags) && fifo};
    bool keep[3] = {false, false, want[2] && held};
    intptr_t data[3] = {0, 0, 10};
    frep_(i, 3) {
        if (!regular && !keep[i]) {
            struct kevent ev;
            EV_SET(&ev, ident[i], filter[i], want[i] ? add[i] : EV_DELETE, 0, data[i], &iohook);
            refused = (kevent(algo_lib::_db.epoll_fd, &ev, 1, NULL, 0, NULL) < 0 && want[i] && errno == EINVAL) || refused;
        }
    }
    // kqueue refuses a device it cannot watch, such as /dev/null, with EINVAL.  Such a
    // device never blocks, so it is marked ready at once.
    if (refused || regular) {
        callback_Call(iohook,iohook);// immediate callback
    }
#elif defined(WIN32)
    // TODO: windows
    // always active
    callback_Call(iohook,iohook);
#elif defined(__CYGWIN__)
    callback_Call(iohook,iohook);
#else
    struct epoll_event ev;
    ev.events = 0;
    ev.events |= EPOLLET;// edge-trigger only
    if (read_Get(inflags)) {
        ev.events |= EPOLLIN;
    }
    if (write_Get(inflags)) {
        ev.events |= EPOLLOUT;
    }
    ev.data.ptr = (void*)&iohook;
    int req = isnew ? EPOLL_CTL_ADD : EPOLL_CTL_MOD;
    int rc = epoll_ctl(algo_lib::_db.epoll_fd, req, iohook.fildes.value, &ev);
    int err = rc < 0 ? errno : 0;
    // Linux returns EPERM for a descriptor that epoll cannot take.  Mark it "ready" at once.
    if (err == EPERM) {
        callback_Call(iohook,iohook);// immediate callback
    } else if (err == EEXIST) {
        // Two hooks on one fd is a caller error: an epoll registration holds one flag set
        // and one callback per descriptor.  Report it at registration, where the fd is known,
        // or the refused hook's connection would stall silently.
        FatalErrorExit(Zeroterm(tempstr()<<"algo_lib.iohook_taken"
                                <<Keyval("fd",iohook.fildes.value)
                                <<Keyval("comment","fd already registered by another iohook; one fd carries one registration")));
    }
#endif
    iohook.evt_flags = inflags;// flags we're now subscribed to
    iohook.in_epoll = true;
    algo_lib::_db.n_iohook += isnew;
}

// -----------------------------------------------------------------------------

// De-register interest in iohook
void algo_lib::IohookRemove(algo_lib::FIohook& iohook) NOTHROW {
    if (iohook.in_epoll) {
        algo_lib::_db.n_iohook -= 1;
        iohook.in_epoll = false;
#if defined(__MACH__) || __FreeBSD__>0
        // Delete both directions and the fifo timer, whatever the flags last named.  The
        // timer is keyed by the hook's address, so it goes even after the fd was closed.
        int filter[3] = {EVFILT_READ, EVFILT_WRITE, EVFILT_TIMER};
        uintptr_t ident[3] = {uintptr_t(iohook.fildes.value), uintptr_t(iohook.fildes.value), uintptr_t(&iohook)};
        frep_(i, 3) {
            struct kevent ev;
            EV_SET(&ev, ident[i], filter[i], EV_DELETE, 0, 0, &iohook);
            (void)kevent(algo_lib::_db.epoll_fd, &ev, 1, NULL, 0, NULL);
        }
#elif defined(WIN32)
        // TODO: fix
#elif defined(__CYGWIN__)

#else
        // epoll_ctl: a NULL last argument crashes DBL2.0 but is valid on Linux >2.6.9
        struct epoll_event ev;
        ev.events = 0;
        ev.data.ptr = (void*)&iohook;
        // the iohook may not be in epoll if IohookAdd ignored its descriptor
        int rc = epoll_ctl(algo_lib::_db.epoll_fd,EPOLL_CTL_DEL,iohook.fildes.value,&ev);
        (void)rc;// coverity
#endif
    }
}

// -----------------------------------------------------------------------------

// Give up CPU for up to CLOCKS clocks with no I/O expected.  Sleeps under a few
// microseconds spin.
static void SleepClocks(u64 clocks) {
    if (clocks > 10000) {
#if defined(WIN32) || defined(__CYGWIN__)
        u64 msec = clocks * algo_lib::_db.clocks_to_ns / 1000000;
        if (msec > 0) {
            algo::SleepMsec(msec);
        }
#else
        // #AL# on some cygwin implementations nanosleep delays by 20x
        u64 sleep_nsec = u64(clocks * algo_lib::_db.clocks_to_ns);
        struct timespec t;
        t.tv_sec = sleep_nsec / 1000000000;
        t.tv_nsec = sleep_nsec % 1000000000;
        nanosleep(&t,&t);
#endif
    }
}

// -----------------------------------------------------------------------------

// Return the I/O wait in nanoseconds for WAIT_CLOCKS clocks, capped at a minute.
// A process with no timer waits until the loop's limit, effectively forever, so the
// product with the clock rate overflows any integer.  Converting it is undefined,
// and on Darwin arm64 it yields a timeout kevent refuses, so an idle daemon spins.
// The product is capped while still a double.
static u64 GetWaitNsec(u64 wait_clocks) {
    double wait_ns = double(wait_clocks) * algo_lib::_db.clocks_to_ns;
    double cap = 60.0 * algo::UNTIME_PER_SEC;
    return u64(wait_ns < cap ? wait_ns : cap);
}

// -----------------------------------------------------------------------------

#if defined(__MACH__) || __FreeBSD__>0
// Return the number of events delivered.
static inline int IohookWaitClocks_Kqueue(u64 wait_clocks) {
    struct kevent events[20];
    u64 wait_nano = GetWaitNsec(wait_clocks);
    const i64 billion = 1000000000;
    struct timespec timeout;
    timeout.tv_sec = wait_nano / billion;
    timeout.tv_nsec = wait_nano % billion;
    int n = kevent(algo_lib::_db.epoll_fd
                   , NULL, 0
                   , events, _array_count(events)
                   , &timeout);
    // a queue this process did not open, such as one inherited through fork without
    // IohookInit, fails every wait at once and the loop would spin
    if (n < 0 && errno == EBADF) {
        FatalErrorExit("algo_lib.kqueue_closed  comment:\"the event queue is not open in this process; a forked child calls IohookInit\"");
    }
    for (int i=0; i<n; i++) {
        struct kevent &ev = events[i];
        if (ev.filter == EVFILT_PROC) {
            // the parent DieWithParent named has exited (IohookInit)
            (void)kill(getpid(), SIGKILL);
        } else {
            algo_lib::FIohook *iohook = (algo_lib::FIohook*)ev.udata;
            iohook->flags.value = 0;
            if (ev.flags & EV_EOF) {
                eof_Set(iohook->flags, true);
            }
            // a tick of the fifo timer (IohookAdd) asks the reader to read
            if (ev.filter == EVFILT_READ || ev.filter == EVFILT_TIMER) {
                read_Set(iohook->flags, true);
            }
            if (ev.filter == EVFILT_WRITE) {
                write_Set(iohook->flags, true);
            }
            callback_Call(*iohook,*iohook);// immediate callback
        }
    }
    return n > 0 ? n : 0;
}
#endif

// -----------------------------------------------------------------------------

#ifdef __linux__
// Return the number of events delivered.
static inline int IohookWaitClocks_Epoll(u64 wait_clocks) {
    epoll_event events[20];
    int n = 0;
    if (algo_lib::_db.use_epoll_pwait2) {
        // the wait to the nanosecond, chosen by IohookInit where the kernel has it
        struct timespec twait;
        u64 sleep_nsec = GetWaitNsec(wait_clocks);
        twait.tv_sec  = sleep_nsec / algo::UNTIME_PER_SEC;
        twait.tv_nsec = sleep_nsec % algo::UNTIME_PER_SEC;
        n = epoll_pwait2(algo_lib::_db.epoll_fd, events, _array_count(events), &twait, NULL);
    } else {
        i32 wait_ms = i32(GetWaitNsec(wait_clocks) / 1000000);
        // WARNING: Any sleep under 1 msec will cause hot-spinning in the process.
        n = epoll_wait(algo_lib::_db.epoll_fd, events, _array_count(events), wait_ms);
    }
    for (int i=0; i<n; i++) {
        epoll_event &ev = events[i];
        algo_lib::FIohook *iohook = (algo_lib::FIohook*)ev.data.ptr;
        iohook->flags.value = 0;
        if (ev.events & EPOLLIN) read_Set(iohook->flags, true);
        if (ev.events & EPOLLOUT) write_Set(iohook->flags, true);
        if (ev.events & EPOLLHUP) eof_Set(iohook->flags, true);
        if (ev.events & EPOLLERR) err_Set(iohook->flags, true);
        callback_Call(*iohook,*iohook);// immediate callback
    }
    return n > 0 ? n : 0;
}
#endif

// -----------------------------------------------------------------------------

// Wait for i/o up to WAIT_CLOCKS on the platform's queue, deliver the events, and
// return how many were delivered.  Unsupported platforms deliver none.
static int IohookWaitClocks_Platform(u64 wait_clocks) {
    int n = 0;
#if defined(__MACH__) || __FreeBSD__>0
    n = IohookWaitClocks_Kqueue(wait_clocks);
#elif defined(__linux__)
    n = IohookWaitClocks_Epoll(wait_clocks);
#else
    (void)wait_clocks;
#endif
    return n;
}

// -----------------------------------------------------------------------------

static void _IohookWaitClocks(u64 wait_clocks) {
    // A heuristic: do not call epoll on every cycle.  An epoll costs 650 cycles/call
    // with vma_lib, a main step 200.
    if ((wait_clocks > 0) || (algo_lib::_db.giveup_count & 1) == 0) {
        (void)IohookWaitClocks_Platform(wait_clocks);
    }
}

// -----------------------------------------------------------------------------

// Deliver the i/o events the platform's queue holds now, without waiting, and
// return how many it delivered.  A process whose waiting an outer event loop owns
// overrides the giveup_time step with a step of its own (an Alias field and an
// fstep on it, rule cpp.hook) that polls here and reports when the loop next has
// work; the count tells it whether to run another pass at once.
int algo_lib::IohookPoll() {
    return IohookWaitClocks_Platform(0);
}

// -----------------------------------------------------------------------------

// Give up unused time to the OS: compute the clocks to sleep before the next
// scheduling cycle, up to algo_lib::_db.limit.  The sleep is zero when the previous
// cycle did not sleep, which prevents deadlock when a step creates work for an
// earlier step in the main loop.
void algo_lib::giveup_time_Step() {
    u64 limit = algo_lib::_db.limit;
    u64 slack = u64_SubClip(u64_Min(algo_lib::_db.next_loop, limit), algo_lib::_db.clock);
    u64 wait_clocks = algo_lib::_db.last_sleep_clocks == 0 ? 0 : slack;
    // A process with i/o in progress, or one watching its die-with parent, waits on the
    // queue.  Any other process sleeps with nanosleep unless next_loop equals limit.
    bool io = algo_lib::_db.n_iohook > 0;
    bool waitq = io || (algo_lib::_db.next_loop < limit && algo_lib::_db.die_with != 0);
    if (waitq) {
        algo_lib::_db.giveup_count++;
        _IohookWaitClocks(wait_clocks);
    } else if (algo_lib::_db.next_loop < limit) {
        SleepClocks(wait_clocks);
    }
    if (io) {
        // next_loop may equal _db.limit, which would exit the main loop; after an io wait
        // prevent that
        algo_lib::_db.next_loop = algo_lib::_db.clock;
    }
    algo_lib::_db.last_sleep_clocks = slack;
}
