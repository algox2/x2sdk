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
// Target: credd (exe) -- Hold a session's credentials unlocked in memory and hand them to the tools that authenticate
// Exceptions: yes
// Source: cpp/credd/daemon.cpp
//
// The daemon: the process that holds the master key, listens on credd.sock inside
// the store and owns an ssh agent that holds every private key of the store.  A
// request is one tuple on one line and gets one tuple back.  The daemon never
// writes the store; the command line does, then sends a reload.

#include "include/algo.h"
#include "include/credd.h"
#include <fcntl.h>
#include <signal.h>
#include <sys/file.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#if defined(__linux__)
#include <sys/prctl.h>
#endif

// Path of the daemon's socket, inside the store.
algo::tempstr credd::DaemonSock() {
    return algo::DirFileJoin(credd::_db.dir, "credd.sock");
}

// Return the path of the ssh agent's socket, ssh_auth_sock beside the store.
algo::tempstr credd::AgentSock() {
    return algo::DirFileJoin(algo::GetDirName(credd::_db.dir), "ssh_auth_sock");
}

// Send LINE to this store's daemon and return its reply, as lib_cred::Request
// reports it.
bool credd::Ask(algo::strptr line, algo::cstring &out_reply, algo::cstring &out_err) {
    return lib_cred::Request(credd::DaemonSock(), line, out_reply, out_err);
}

// Take an exclusive flock on the store directory without waiting, unless this
// process holds it already, keep its descriptor in _db.lock, and read the store
// again, since the previous holder may have written it.  When another credd
// holds the lock, a daemon of this store runs or a start is between its probe
// and its fork, and _db.lock stays invalid.  A forked daemon inherits the lock
// and holds it for its life; the kernel drops it when the last holder exits.
void credd::LockStore() {
    if (!ValidQ(credd::_db.lock.fd)) {
        int fd = open(Zeroterm(credd::_db.dir), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
        errno_vrfy_(fd >= 0);
        bool locked = flock(fd, LOCK_EX | LOCK_NB) == 0;
        int err = errno;
        if (locked) {
            credd::_db.lock.fd = algo::Fildes(fd);
            credd::LoadStore();
        } else {
            close(fd);
            vrfy(err == EWOULDBLOCK, tempstr() << "credd.lockfail" << Keyval("dir", credd::_db.dir)
                 << Keyval("errno", strerror(err)));
        }
    }
}

// Ask this store's daemon for its status.  Returns true when one answers, with
// its status in OUT.  A daemon built before the status tuple had its present
// shape answers with a tuple this binary cannot read; that still counts as
// answering, and OUT.build then says unreadable, so the caller reports an old
// daemon rather than a missing one.
bool credd::ProbeDaemon(lib_cred::Status &out) {
    bool ok = lib_cred::ProbeFrom(credd::DaemonSock(), "credd", out);
    if (ok && out.build == "unreadable") {
        out.dir = credd::_db.dir;
    }
    return ok;
}

// True when STATUS came from a daemon built from the same source as this binary.
// An older daemon cannot see a credential that the command line just added.
bool credd::SameBuildQ(lib_cred::Status &status) {
    return status.build == algo::gitinfo_Get();
}

// Say that the running daemon is from another build than this binary, and what
// to do about it; say nothing when the builds agree.
void credd::WarnOldBuild(lib_cred::Status &status) {
    if (!credd::SameBuildQ(status)) {
        prlog("credd.oldbuild" << Keyval("dir", status.dir) << Keyval("daemon", status.build)
              << Keyval("comment", "the daemon runs another build of credd than this command; credd -stop, then credd -start"));
    }
}

// Refuse to go on when a daemon of another build serves the store.  Call it before
// a verb that changes the store asks for anything, because such a daemon fails to
// reload a row of a kind it does not know, and the change would go unserved.
void credd::RefuseOldBuild() {
    lib_cred::Status status;
    bool old = credd::ProbeDaemon(status) && !credd::SameBuildQ(status);
    vrfy(!old, tempstr() << "credd.oldbuild" << Keyval("dir", status.dir) << Keyval("daemon", status.build)
         << Keyval("comment", "the daemon runs another build of credd and may not read what this change writes; credd -stop, then credd -start, then run this again"));
}

// Start an ssh agent on the agent socket, replacing any socket file, and remember
// its pid.  Dies when ssh-agent does not start.
static void StartAgent() {
    algo::tempstr sock = credd::AgentSock();
    (void)unlink(Zeroterm(sock));
    algo::tempstr cmd;
    cmd << "ssh-agent -a " << algo::strptr_ToBash(sock);
    int status = 0;
    algo::tempstr out = algo::SysEval(cmd, FailokQ(true), 4096, false, &status);
    // ssh-agent prints shell assignments; the pid is the one that matters
    ind_beg(algo::Line_curs, line, out) {
        if (algo::StartsWithQ(line, "SSH_AGENT_PID=")) {
            algo::strptr num = algo::Pathcomp(line, "=LR;LL");
            i32 pid = 0;
            (void)i32_ReadStrptrMaybe(pid, num);
            credd::_db.agent_pid = pid;
        }
    }ind_end;
    vrfy(status == 0 && credd::_db.agent_pid > 0, tempstr()
         << "credd.agentfail" << Keyval("cmd", cmd) << Keyval("status", status) << Keyval("out", out));
    setenv(algo_lib::dev_envvar_SSH_AUTH_SOCK, Zeroterm(sock), 1);
}

// Make the agent hold exactly the keys of the store; a key that does not open is
// reported and skipped.  Return whether the credential WANT reached the agent, and
// put the reason it did not into WHY, which goes to the client and the job log.
// An empty WANT, or one that is not an sshkey, is true.
static bool LoadAgent(algo::strptr want, algo::cstring &why) {
    bool ret = true;
    (void)algo::SysCmd("ssh-add -q -D 2>/dev/null", FailokQ(true));
    ind_beg(credd::_db_cred_curs, cred, credd::_db) if (cred.kind == creddb_Kind_kind_sshkey) {
        algo::cstring key;
        algo::cstring reason;
        bool ok = credd::Unseal(credd::_db.key, cred.secret, key);
        if (!ok) {
            reason << "the private key does not open under the master key; record damaged";
            prerr("credd.badkey" << Keyval("cred", cred.cred) << Keyval("comment", reason));
        } else {
            // ssh-add words its refusal by OpenSSH release, so read its message and report it
            // as a credd.sshadd line beside the verdict
            command::bash_proc bash;
            bash.cmd.c = "ssh-add -q - 2>&1";
            bash.fstdin = "|";
            bash.fstdout = "|";
            int rc = command::bash_Start(bash);
            ssize_t nwrite = rc == 0 ? write(bash.to_stdin.value, key.ch_elems, key.ch_n) : -1;
            if (rc == 0) {
                algo_lib::Close(bash.to_stdin);
            }
            algo::cstring said;
            if (rc == 0) {
                ind_beg(algo::FileLine_curs, line, bash.from_stdout) {
                    said << line << eol;
                }ind_end;
            }
            command::bash_Wait(bash);
            ok = rc == 0 && nwrite == ssize_t(key.ch_n) && algo::WaitStatusToExitCode(bash.status) == 0;
            ind_beg(algo::Line_curs, line, said) if (!ok && ch_N(line) > 0) {
                prerr("credd.sshadd" << Keyval("cred", cred.cred) << Keyval("text", line));
            }ind_end;
            if (!ok) {
                reason << "ssh-add refused the key, exiting " << algo::WaitStatusToExitCode(bash.status);
                prerr("credd.addfail" << Keyval("cred", cred.cred) << Keyval("status", bash.status)
                      << Keyval("comment", reason));
            } else {
                verblog("credd.loaded" << Keyval("cred", cred.cred));
            }
        }
        if (cred.cred == want) {
            ret = ok;
            why = reason;
        }
    }ind_end;
    return ret;
}

// Hold the credential SEED brings for as long as this daemon runs, and write the
// reply into OUT; REQ is the request's type tag, returned in the reply.
// The secret is sealed under the daemon's own random key, so the row matches one
// read from a store and the agent reload feeds it through the same code.  Seeding
// a name twice replaces its secret; a different kind is refused.  No public half
// is derived, because that needs a file holding the private key.
static void SeedCred(lib_cred::SeedReq &seed, algo::strptr req, algo::cstring &out) {
    lib_cred::Error error;
    credd::FKind *kind = credd::ind_kind_Find(seed.kind);
    credd::FCred *held = credd::ind_cred_Find(seed.name);
    if (!credd::_db.cmdline.nostore) {
        error.msg << "this daemon holds a store; add a credential with credd -add, which seals it on disk";
        out << error;
    } else if (!kind) {
        error.msg << "no such kind";
        out << error;
    } else if (algo::Trimmed(seed.secret) == "") {
        error.msg << "no secret was given";
        out << error;
    } else if (held && held->kind != kind->kind) {
        error.msg << "that name is already held, under kind " << held->kind;
        out << error;
    } else {
        credd::FCred *cred = held;
        bool ok = true;
        if (!cred) {
            cred = &credd::cred_Alloc();
            cred->cred = seed.name;
            cred->kind = kind->kind;
            ok = credd::cred_XrefMaybe(*cred);
        }
        ok = ok && credd::Seal(credd::_db.key, seed.secret, cred->secret);
        bool loaded = false;
        algo::cstring why;
        if (ok) {
            cred->created = credd::NowSec();
            loaded = LoadAgent(seed.name, why);
        }
        if (!ok) {
            error.msg << "the credential could not be held; " << algo_lib::_db.errtext;
            out << error;
        } else if (!loaded) {
            error.msg << "the agent did not take this credential: " << why;
            out << error;
        } else {
            lib_cred::Done done;
            done.req = req;
            out << done;
            prlog("credd.seed" << Keyval("client", seed.client) << Keyval("name", seed.name)
                  << Keyval("kind", cred->kind) << Keyval("n_cred", credd::cred_N()));
        }
    }
}

// Empty the agent, stop it, and remove its socket.
static void StopAgent() {
    if (credd::_db.agent_pid > 0) {
        (void)algo::SysCmd("ssh-add -q -D 2>/dev/null", FailokQ(true));
        (void)kill(credd::_db.agent_pid, SIGTERM);
        credd::_db.agent_pid = 0;
    }
    (void)unlink(Zeroterm(credd::AgentSock()));
}

// Answer request LINE with one reply tuple in OUT: show opens a credential or its
// link target; status reports counts; reload reads the store and reloads the agent;
// seed hands the daemon a credential to hold; stop answers, then closes the socket
// and exits.  Anything else is an error.
static void Answer(algo::strptr line, algo::cstring &out) {
    lib_cred::ShowReq show;
    lib_cred::StatusReq status;
    lib_cred::ReloadReq reload;
    lib_cred::SeedReq seed;
    lib_cred::StopReq stop;
    lib_cred::Error error;
    if (lib_cred::ShowReq_ReadStrptrMaybe(show, line)) {
        credd::FCred *cred = credd::Target(show.name);
        lib_cred::Value value;
        bool ok = cred && credd::Unseal(credd::_db.key, cred->secret, value.value);
        verblog("credd.show" << Keyval("client", show.client) << Keyval("name", show.name) << Keyval("ok", ok));
        if (ok) {
            value.name = show.name;
            out << value;
        } else {
            error.msg << (cred ? "the secret does not open under the master key" : "no such credential");
            out << error;
        }
    } else if (lib_cred::StatusReq_ReadStrptrMaybe(status, line)) {
        lib_cred::Status reply;
        reply.dir = credd::_db.dir;
        reply.agent = credd::AgentSock();
        reply.n_cred = credd::cred_N();
        reply.build = algo::gitinfo_Get();
        out << reply;
    } else if (lib_cred::ReloadReq_ReadStrptrMaybe(reload, line)) {
        // a storeless daemon has no files to read, and a reload would empty the agent and
        // lose the seeded credentials
        if (credd::_db.cmdline.nostore) {
            error.msg << "this daemon holds no store; there is nothing to reload";
            out << error;
        } else {
            try {
                credd::LoadStore();
                algo::cstring why;
                (void)LoadAgent("", why);
                lib_cred::Done done;
                done.req = algo::GetTypeTag(line);
                out << done;
            } catch (algo_lib::ErrorX &x) {
                error.msg << x.str;
                out << error;
            }
        }
    } else if (lib_cred::SeedReq_ReadStrptrMaybe(seed, line)) {
        SeedCred(seed, algo::GetTypeTag(line), out);
    } else if (lib_cred::StopReq_ReadStrptrMaybe(stop, line)) {
        lib_cred::Done done;
        done.req = algo::GetTypeTag(line);
        out << done;
        credd::_db.stop = true;
    } else {
        error.msg << "unknown request";
        out << error;
    }
}

// True when the peer of FD runs as this user; another uid, root included, gets no
// answer.  This guards a socket whose directory mode was loosened.
static bool PeerIsSelfQ(int fd) {
    bool ok = false;
#if defined(SO_PEERCRED)
    struct ucred cred;
    socklen_t len = sizeof(cred);
    ok = getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &cred, &len) == 0 && cred.uid == getuid();
#else
    uid_t uid = 0;
    gid_t gid = 0;
    ok = getpeereid(fd, &uid, &gid) == 0 && uid == getuid();
#endif
    return ok;
}

// Accept every connection waiting on the edge-triggered listening socket and answer
// each with one line.  Another user's connection, a client silent for two seconds
// and one sending over 64K are closed unanswered.  After a stop request the
// listening socket leaves the loop, which ends the daemon.
static void Accept() {
    bool more = true;
    while (more) {
        int fd = accept(credd::_db.listen.fildes.value, NULL, NULL);
        if (fd < 0) {
            more = false;
        } else {
            (void)fcntl(fd, F_SETFD, FD_CLOEXEC);
            // on BSD and macOS a connection inherits the non-blocking mode of the listening
            // socket, so make it blocking for the read under the receive timeout
            algo::SetBlockingMode(algo::Fildes(fd), true);
            struct timeval tv;
            tv.tv_sec = 2;
            tv.tv_usec = 0;
            (void)setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
            (void)setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
            bool ok = PeerIsSelfQ(fd);
            algo::tempstr line;
            bool reading = ok;
            while (reading) {
                char buf[4096];
                ssize_t n = read(fd, buf, sizeof(buf));
                if (n <= 0) {
                    reading = false;
                    ok = false;
                } else {
                    line << algo::strptr(buf, n);
                    reading = memchr(buf, '\n', n) == NULL && ch_N(line) < 65536;
                    ok = memchr(buf, '\n', n) != NULL;
                }
            }
            if (ok) {
                algo::tempstr reply;
                Answer(algo::Trimmed(algo::Pathcomp(line, "\nLL")), reply);
                reply << eol;
                ssize_t nwrite = write(fd, reply.ch_elems, reply.ch_n);
                if (nwrite != ssize_t(reply.ch_n)) {
                    int err = errno;
                    prerr("credd.peergone" << Keyval("errno", strerror(err))
                          << Keyval("comment", "the peer closed before reading its reply; the daemon goes on"));
                }
            }
            close(fd);
            if (credd::_db.stop) {
                more = false;
                algo_lib::IohookRemove(credd::_db.listen);
                close(credd::_db.listen.fildes.value);
                credd::_db.listen.fildes = algo::Fildes();
            }
        }
    }
}

// Treat SIGTERM and SIGINT as a stop request that arrived from outside.
static void OnSignal(int) {
    algo_lib::ReqExitMainLoop();
}

// Serve the store on its socket, with the master key in _db.key, until a stop
// request or a signal.  The process refuses dumps and locks its memory, so the key
// stays out of core files and swap; on exit the agent stops, the socket goes and
// the key is overwritten.
void credd::RunDaemon() {
    vrfy(ValidQ(credd::_db.lock.fd), tempstr() << "credd.nolock" << Keyval("dir", credd::_db.dir));
#if defined(PR_SET_DUMPABLE)
    (void)prctl(PR_SET_DUMPABLE, 0);
#endif
    if (mlockall(MCL_CURRENT | MCL_FUTURE) != 0) {
        verblog("credd.nomlock" << Keyval("errno", strerror(errno)));
    }
    // a peer can be gone by the time its reply is written, and SIGPIPE would kill the
    // process that holds every key, so block it and let each write site report EPIPE
    algo_lib::BlockSigpipe();
    algo::tempstr sock = credd::DaemonSock();
    struct sockaddr_un addr;
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    vrfy(ch_N(sock) < int(sizeof(addr.sun_path)), tempstr() << "credd.longpath" << Keyval("sock", sock));
    memcpy(addr.sun_path, sock.ch_elems, sock.ch_n);
    (void)unlink(Zeroterm(sock));
    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    errno_vrfy_(fd >= 0);
    (void)fcntl(fd, F_SETFD, FD_CLOEXEC);
    mode_t oldmask = umask(077);
    int rc = bind(fd, (struct sockaddr*)&addr, sizeof(addr));
    umask(oldmask);
    errno_vrfy_(rc == 0);
    errno_vrfy_(listen(fd, 16) == 0);
    algo::SetBlockingMode(algo::Fildes(fd), false);
    StartAgent();
    algo::cstring why;
    (void)LoadAgent("", why);
    credd::_db.listen.fildes = algo::Fildes(fd);
    callback_Set0(credd::_db.listen, Accept);
    algo::IOEvtFlags flags;
    read_Set(flags, true);
    algo_lib::IohookAdd(credd::_db.listen, flags);
    signal(SIGTERM, OnSignal);
    signal(SIGINT, OnSignal);
    prlog("credd.listen" << Keyval("sock", sock) << Keyval("agent", credd::AgentSock())
          << Keyval("n_cred", credd::cred_N()));
    credd::MainLoop();
    if (ValidQ(credd::_db.listen.fildes)) {
        algo_lib::IohookRemove(credd::_db.listen);
        close(credd::_db.listen.fildes.value);
    }
    StopAgent();
    (void)unlink(Zeroterm(sock));
    memset(credd::_db.key.ch_elems, 0, credd::_db.key.ch_n);
    credd::_db.key = "";
    prlog("credd.exit" << Keyval("sock", sock));
}
