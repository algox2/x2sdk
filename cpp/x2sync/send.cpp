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
// Target: x2sync (exe) -- X2 - Sync append-only files between a local directory and x2 streams
// Exceptions: yes
// Source: cpp/x2sync/send.cpp
//
// The send direction: local files to x2 streams.  Every regular file under the local
// root gets a row.  inotify reports new names, growth and a writer's close, and each
// report puts the file on cd_file_send, whose step publishes the bytes past the
// file's offset as x2.FileBlock messages of -block_kb.  A shorter block goes out only
// when no more bytes are expected soon: the writer closed the file, the file has not
// grown for -idle_sec, or the run is -follow:N.  Before publishing, the stream is
// created, opened append and its last block read back; that block's offset and length
// say how much x2 holds, so a restart resumes with no local state, and append mode
// drops a block whose seq already landed.

#include "include/algo.h"
#include "include/x2sync.h"
#include "include/lib_x2cli.h"
#include <sys/inotify.h>

// True when RELPATH can be carried in an x2 path: a component holds no ':', '%' or '@'.
bool x2sync::SendNameOkQ(algo::strptr relpath) {
    return algo::FindChar(relpath, ':') == -1
        && algo::FindChar(relpath, '%') == -1
        && algo::FindChar(relpath, '@') == -1;
}

// Begin FILE on the current connection by asking for its stream to be created with
// any missing parent directories.  An existing stream is left alone, so the same
// request serves a first run and a restart.
void x2sync::SendStartFile(x2sync::FFile &file) {
    cd_file_send_Remove(file);
    SetStream(file, x2::StreamId());
    SetRequest(file, NextRequestId());
    file.state = x2sync::FileState(x2sync_FileState_wait_create);
    tempstr cmd;
    cmd << "path " << strptr_ToSsim(GetStreamName(file)) << " -create -p";
    UGCmdMsg_FmtByteAry(_db.msgbuf, file.request_id, ams::ProcId(), cmd);
    WriteRequest(_db.msgbuf);
}

// Mark FILE idle (it has not grown for -idle_sec), so its short tail may go out.
// Bound as the file's idle timer.
void x2sync::SendIdle(x2sync::FFile &file) {
    file.idle = true;
    if (file.state == x2sync_FileState_live) {
        cd_file_send_Insert(file);
    }
}

// Note that FILE just grew: it is no longer idle, and its idle timer restarts.
void x2sync::SendGrow(x2sync::FFile &file) {
    file.idle = false;
    if (_db.cmdline.idle_sec > 0) {
        algo_lib::ThScheduleIn(file.th_idle, algo::ToSchedTime(_db.cmdline.idle_sec));
    }
}

// The row of the local file RELPATH, created on first sight, or NULL when no stream
// can carry the name.  A new row opens the file for reading, arms its idle timer, and
// starts at once if the connection is up; otherwise the next authentication starts it.
x2sync::FFile *x2sync::SendAddFile(algo::strptr relpath) {
    x2sync::FFile *ret = ind_file_Find(relpath);
    if (ret == NULL && !SendNameOkQ(relpath)) {
        prerr("x2sync.badname"
              <<Keyval("relpath",relpath)
              <<Keyval("comment","an x2 path component may not contain : % or @; file skipped"));
    } else if (ret == NULL) {
        x2sync::FFile &file = file_Alloc();
        file.relpath = relpath;
        hook_Set1(file.th_idle, file, SendIdle);
        vrfy_(file_XrefMaybe(file));
        ret = &file;
        SetRequest(file, NoRequest());
        file.fd.fd = algo::OpenRead(GetLocalPath(relpath));
        SendGrow(file);
        if (!ValidQ(file.fd.fd)) {
            FailFile(file, "cannot open the local file for reading");
        } else if (ConnReadyQ()) {
            SendStartFile(file);
        }
    }
    return ret;
}

// Watch the local directory RELDIR and queue it for a scan.  The watch goes on before
// the scan, so a file created between the two is reported; a path has one row, so
// seeing it both ways is harmless.  A directory already watched is skipped.
void x2sync::SendWatchDir(algo::strptr reldir) {
    tempstr path = GetLocalPath(reldir);
    u32 mask = IN_CREATE | IN_MODIFY | IN_CLOSE_WRITE | IN_MOVED_TO | IN_ONLYDIR;
    int wd = inotify_add_watch(_db.inotify.fildes.value, Zeroterm(path), mask);
    if (wd < 0) {
        prerr("x2sync.watch_fail"
              <<Keyval("dir",path)
              <<Keyval("err",algo::FromErrno(errno)));
        algo_lib::_db.exit_code = 1;
    } else if (ind_watch_Find(wd) == NULL) {
        x2sync::FWatch &watch = watch_Alloc();
        watch.wd = wd;
        watch.reldir = reldir;
        vrfy_(watch_XrefMaybe(watch));
        zd_watch_scan_Insert(watch);
    }
}

// Scan every watched directory not scanned yet.  Each regular file becomes a row;
// unless the source is a single file, each subdirectory is watched and queued, so the
// walk covers any depth without recursion.
void x2sync::SendScan() {
    bool single = ch_N(_db.only) > 0;
    while (x2sync::FWatch *watch = zd_watch_scan_First()) {
        zd_watch_scan_Remove(*watch);
        ind_beg(algo::Dir_curs, entry, DirFileJoin(GetLocalPath(watch->reldir), "*")) {
            tempstr rel = JoinRel(watch->reldir, entry.filename);
            bool dotdir = entry.filename == "." || entry.filename == "..";
            if (entry.is_dir && !single && !dotdir) {
                SendWatchDir(rel);
            } else if (S_ISREG(entry.mode) && (!single || entry.filename == _db.only)) {
                SendAddFile(rel);
            }
        }ind_end;
    }
}

// Apply one inotify report: watch descriptor WD, event MASK, and NAME of the entry.
// A new subdirectory is watched and scanned.  A file gets a row, and growth and a
// writer's close are noted; a live file goes on the send list.
void x2sync::SendApplyEvent(i32 wd, u32 mask, algo::strptr name) {
    x2sync::FWatch *watch = ind_watch_Find(wd);
    bool dir = (mask & IN_ISDIR) != 0;
    bool single = ch_N(_db.only) > 0;
    if (watch == NULL || ch_N(name) == 0) {
        // the watch itself went away, or the report names no entry
    } else if (dir && !single) {
        SendWatchDir(JoinRel(watch->reldir, name));
        SendScan();
    } else if (!dir && (!single || name == _db.only)) {
        x2sync::FFile *file = SendAddFile(JoinRel(watch->reldir, name));
        if (file != NULL && (mask &IN_CLOSE_WRITE) != 0 && _db.cmdline.close) {
            file->closed = true;
        }
        if (file != NULL && (mask &(IN_MODIFY | IN_CREATE | IN_MOVED_TO)) != 0) {
            SendGrow(*file);
        }
        if (file != NULL && file->state == x2sync_FileState_live) {
            cd_file_send_Insert(*file);
        }
    }
}

// Read every inotify report waiting on the descriptor and apply each.  Bound as the
// descriptor's iohook; it reads until the descriptor is empty, so no report waits for
// a wakeup that will not come.
void x2sync::SendInotifyRead() {
    char buf[1 << 16];
    ssize_t n = read(_db.inotify.fildes.value, buf, sizeof(buf));
    while (n > 0) {
        ssize_t i = 0;
        while (i < n) {
            inotify_event *event = (inotify_event*)(buf + i);
            algo::strptr name = event->len > 0 ? algo::strptr(event->name) : algo::strptr();
            SendApplyEvent(event->wd, event->mask, name);
            i += ssizeof(inotify_event) + event->len;
        }
        n = read(_db.inotify.fildes.value, buf, sizeof(buf));
    }
}

// Set up the send direction for LOCAL, a directory or a single file.  A directory is
// the root and everything under it is synced; a file is synced alone with its
// directory as root, so its stream is <prefix>/<name>.  The root is watched and
// scanned here, so rows exist before the connection does; only a following run listens
// for later reports.
void x2sync::SendInit(algo::strptr local) {
    bool dir = algo::DirectoryQ(local);
    vrfy(dir || algo::FileQ(local)
         ,tempstr()<<"x2sync.badarg"
         <<Keyval("src",local)
         <<Keyval("comment","the source is neither a directory nor a file"));
    _db.root = dir ? tempstr() << local : tempstr() << algo::GetDirName(local);
    _db.only = dir ? tempstr() : tempstr() << algo::StripDirName(local);
    if (_db.root == "") {
        _db.root = ".";
    }
    int fd = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
    errno_vrfy(fd >= 0, "inotify_init1");
    _db.inotify.fildes = algo::Fildes(fd);
    if (_db.cmdline.follow) {
        callback_Set0(_db.inotify, SendInotifyRead);
        algo::IOEvtFlags flags;
        read_Set(flags, true);
        algo_lib::IohookAdd(_db.inotify, flags);
    }
    SendWatchDir("");
    SendScan();
}

// The connection authenticated: start every file that has not failed.  A -follow:N run
// can lose its connection after sending the close round, and the closes sent on the
// lost connection are never confirmed.  So every authentication forgets the round, and
// SendExitMaybe sends it again once every file is live.
void x2sync::SendStart() {
    _db.closing = false;
    while (x2sync::FFile *closing = zd_file_close_First()) {
        zd_file_close_Remove(*closing);
    }
    ind_beg(_db_zd_file_curs, file, _db) {
        if (file.state != x2sync_FileState_fail) {
            SendStartFile(file);
        }
    }ind_end;
    ExitMaybe();
}

// FILE's position in x2 is known: check that the local file still holds that much,
// and start publishing what lies past it.
void x2sync::SendLive(x2sync::FFile &file) {
    i64 size = algo::GetFileSize(file.fd.fd);
    SetRequest(file, NoRequest());
    if (size < i64(file.off)) {
        FailFile(file, "the local file is shorter than its stream; it was truncated or replaced");
    } else {
        file.state = x2sync::FileState(x2sync_FileState_live);
        cd_file_send_Insert(file);
    }
}

// FILE's append open answered.  An empty stream starts the file at byte 0.  Otherwise
// read back the last block, whose offset and length say how far the file stands in x2;
// the offset is left at a value no block produces, so an end with no block is told apart.
// The read takes the block whole, because the gateway trims a header-only message's
// payload length, and the block's end is its offset plus that length.
void x2sync::SendOpenEnd(x2sync::FFile &file) {
    if (file.end_seq == 0) {
        file.off = 0;
        SendLive(file);
    } else {
        file.off = ULLONG_MAX;
        SetRequest(file, NextRequestId());
        file.state = x2sync::FileState(x2sync_FileState_wait_last);
        x2::FetchFlags flags;
        lib_x2cli::Fetch(file.request_id, file.stream_id, file.end_seq - 1, file.end_seq, flags);
    }
}

// The read of FILE's last block ended.  With the block the file goes live; without it
// the position is unknown and the file fails rather than publish at a guess.
void x2sync::SendLastEnd(x2sync::FFile &file) {
    if (file.off == ULLONG_MAX) {
        FailFile(file, "the stream's last block could not be read back");
    } else {
        SendLive(file);
    }
}

// Publish the next block of FILE, or take the file off the send list when it has none.
// A full block always goes.  A short one goes only when the writer closed the file, the
// file has been idle for -idle_sec, or the run is -follow:N; otherwise it waits for the
// next inotify report or the idle timer, which puts the file back.
void x2sync::SendBlock(x2sync::FFile &file) {
    i64 size = algo::GetFileSize(file.fd.fd);
    i64 avail = size - i64(file.off);
    i64 nblock = i64(_db.cmdline.block_kb) << 10;
    i64 nbyte = i64_Min(i64_Max(avail, 0), nblock);
    bool tail = file.closed || file.idle || !_db.cmdline.follow;
    if (avail < 0) {
        FailFile(file, "the local file shrank below what was sent; it was truncated or replaced");
    } else if (nbyte == 0 || (nbyte < nblock && !tail)) {
        cd_file_send_Remove(file);
    } else {
        ary_RemoveAll(_db.readbuf);
        algo::aryptr<u8> buf = ary_AllocN(_db.readbuf, nbyte);
        ssize_t nread = pread(file.fd.fd.value, buf.elems, size_t(nbyte), off_t(file.off));
        if (nread != nbyte) {
            FailFile(file, "short read from the local file");
        } else {
            x2::FileBlock *block = FileBlock_FmtByteAry(_db.blockbuf, file.off, ary_Getary(_db.readbuf));
            lib_x2cli::PublishSeqmsg(*lib_x2cli::_db.cur_conn, _db.msgbuf, lib_x2cli::Postincr(file.next_id), &x2::Castbase(*block));
            file.off += u64(nbyte);
        }
        if (file.off == u64(size)) {
            file.closed = false;
        }
    }
    ExitMaybe();
}

// Publish one block of the file at the head of cd_file_send while the connection's out
// buffer has room, so a backlog stays on disk; the step runs again on the next pass.
// With no authenticated connection the list is emptied, and the next authentication
// restarts every file.
void x2sync::cd_file_send_Step() {
    x2sync::FFile *file = cd_file_send_First();
    if (file != NULL && !ConnReadyQ()) {
        cd_file_send_Remove(*file);
    } else if (file != NULL && lib_x2cli::out_N(*lib_x2cli::_db.cur_conn) < (64 << 20)) {
        file = cd_file_send_RotateFirst();
        SendBlock(*file);
    }
}

// End a -follow:N send once every file has published what it holds: close each stream
// and leave once the gateway has confirmed every close.  The gateway confirms a close
// after this connection's publishes reached the txn, so no block is left on the gateway.
void x2sync::SendExitMaybe() {
    bool busy = !ConnReadyQ() || cd_file_send_N() > 0;
    ind_beg(_db_zd_file_curs, file, _db) {
        busy = busy || (file.state != x2sync_FileState_live && file.state != x2sync_FileState_fail);
    }ind_end;
    if (!busy && !_db.closing) {
        _db.closing = true;
        ind_beg(_db_zd_file_curs, file, _db) {
            if (file.state == x2sync_FileState_live) {
                ary_RemoveAll(_db.msgbuf);
                UGCloseStreamMsg_FmtAlloc(ary_GetAlloc(_db.msgbuf), NextRequestId(), file.next_id.stream_id);
                WriteRequest(_db.msgbuf);
                zd_file_close_Insert(file);
            }
        }ind_end;
    }
    if (_db.closing && zd_file_close_EmptyQ()) {
        algo_lib::ReqExitMainLoop();
    }
}

// Report every stream whose close never came back confirmed, and fail the run.  Call
// after the main loop.
void x2sync::SendReportUnclosed() {
    ind_beg(_db_zd_file_close_curs, file, _db) {
        prerr("x2sync.close_unconfirmed"
              <<Keyval("relpath",file.relpath)
              <<Keyval("stream",GetStreamName(file))
              <<Keyval("comment","close never confirmed; the last blocks may not have reached the txn"));
        algo_lib::_db.exit_code = 1;
    }ind_end;
}
