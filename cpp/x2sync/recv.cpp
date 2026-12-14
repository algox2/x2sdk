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
// Source: cpp/x2sync/recv.cpp
//
// The receive direction: x2 streams to local files.  One read open of <prefix>/%%
// lists every stream under the prefix at any depth; with -follow a watch on the path
// table reports streams created later.  Every stream is read from its first message,
// and each x2.FileBlock is written at its offset into the file of the same relative
// path under the local root.  Bytes below the local file's size are skipped, so a
// restart resumes with no local state.  A block that starts past the written end
// means a gap, and the file fails rather than grow a hole.

#include "include/algo.h"
#include "include/x2sync.h"
#include "include/lib_x2cli.h"
#include "include/gen/x2db_gen.h"
#include "include/gen/x2db_gen.inl.h"

// Set up the receive direction into the local directory LOCAL, creating it if absent.
void x2sync::RecvInit(algo::strptr local) {
    _db.root = local;
    algo::CreateDirRecurse(local);
}

// True when every /-separated component of REL is a name: not empty, '.' or '..', and REL
// holds no NUL, which would cut a component short where openat reads it.  A stream name
// comes from the gateway's answer and becomes a path under the local root.
static bool RelpathQ(algo::strptr rel) {
    bool ret = ch_N(rel) > 0 && algo::FindChar(rel, '\0') == -1;
    ind_beg(algo::Sep_curs, comp, rel, '/') {
        ret = ret && comp != "" && comp != "." && comp != "..";
    }ind_end;
    return ret;
}

// The row of the stream at RELPATH under the prefix, created in state wait_conn.  A
// RELPATH that RelpathQ refuses fails its new row at once: only a forged gateway answer
// carries one, so the run reports it and exits nonzero, and its row keeps the verdict.
x2sync::FFile &x2sync::RecvAddFile(algo::strptr relpath) {
    x2sync::FFile *ret = ind_file_Find(relpath);
    if (ret == NULL) {
        x2sync::FFile &file = file_Alloc();
        file.relpath = relpath;
        vrfy_(file_XrefMaybe(file));
        ret = &file;
        if (RelpathQ(relpath)) {
            SetRequest(file, NoRequest());
        } else {
            FailFile(file, "the stream name holds an empty, . or .. component or a NUL under the prefix; no file is made");
        }
    }
    return *ret;
}

// The path of a stream relative to the prefix, or empty for a path outside it.
static tempstr GetRelpath(algo::strptr path) {
    tempstr dir;
    dir << x2sync::_db.prefix << "/";
    tempstr ret(StartsWithQ(path, dir) ? ch_RestFrom(path, ch_N(dir)) : algo::strptr());
    return ret;
}

// The connection authenticated: list the streams under the prefix with one read open,
// and when following, watch the path table for later streams.  Every unfinished file
// returns to wait_conn, since a request sent on the previous connection is lost.
void x2sync::RecvStart() {
    ind_beg(_db_zd_file_curs, file, _db) {
        if (file.state != x2sync_FileState_fail && file.state != x2sync_FileState_done) {
            SetRequest(file, NoRequest());
            file.state = x2sync::FileState(x2sync_FileState_wait_conn);
        }
    }ind_end;
    _db.discover_done = false;
    _db.discover_id = NextRequestId();
    UGOpenStreamMsg_FmtByteAry(_db.msgbuf, _db.discover_id, x2::Openmode(x2_Openmode_read), 'A', tempstr() << _db.prefix << "/%%");
    WriteRequest(_db.msgbuf);
    if (_db.cmdline.follow) {
        UGWatchMsg_FmtByteAry(_db.msgbuf, NextRequestId(), x2::Watchverb(x2_Watchverb_add), x2::Watchtype(x2_Watchtype_ssim), 0, tempstr() << "x2db.path:" << _db.prefix << "/");
        WriteRequest(_db.msgbuf);
    }
}

// One stream the listing open matched.  The file records the stream's id and eof and
// waits for the listing to end before its read starts.
void x2sync::RecvListStream(x2::GUOpenStreamResponseMsg &msg) {
    tempstr rel = GetRelpath(name_Getary(msg));
    x2sync::FFile *file = ch_N(rel) > 0 ? &RecvAddFile(rel) : NULL;
    if (file != NULL && file->state == x2sync_FileState_wait_conn) {
        SetStream(*file, msg.stream_id);
        file->end_seq = u64(msg.end_seq);
        file->state = x2sync::FileState(x2sync_FileState_wait_open);
    }
}

// The listing open ended.  Every file it answered for starts its read.  Any other
// file (reported first by the watch, or known from a previous connection) is opened
// by name, and a gone stream fails through that open's refusal.
void x2sync::RecvListEnd() {
    _db.discover_done = true;
    ind_beg(_db_zd_file_curs, file, _db) {
        if (file.state == x2sync_FileState_wait_open && file.request_id.value == 0) {
            RecvFetch(file);
        } else if (file.state == x2sync_FileState_wait_conn) {
            RequestOpen(file, x2::Openmode(x2_Openmode_read));
        }
    }ind_end;
}

// A row of the path table from the watch.  A stream under the prefix with no file
// gets one, opened by name once the listing has ended unless RecvAddFile failed it.
void x2sync::RecvWatchRow(x2::GUSsimMsg &msg) {
    x2db::Path path;
    bool ok = msg.verb != x2_SsimVerb_del && x2db::Path_ReadStrptrMaybe(path, data_Getary(msg));
    tempstr rel = ok && path.pathtype == "stream" ? GetRelpath(path.path) : tempstr();
    bool known = ch_N(rel) > 0 && ind_file_Find(rel) != NULL;
    if (ch_N(rel) > 0 && !known) {
        x2sync::FFile &file = RecvAddFile(rel);
        if (_db.discover_done && file.state == x2sync_FileState_wait_conn) {
            RequestOpen(file, x2::Openmode(x2_Openmode_read));
        }
    }
}

// Open RELPATH under the local root for reading and writing, creating it and its
// directories if absent; an invalid descriptor on failure.  Each component opens
// relative to its parent with O_NOFOLLOW, so a symlink under the root fails the open.
static algo::Fildes OpenUnderRoot(algo::strptr relpath) {
    int dirfd = open(Zeroterm(tempstr() << x2sync::_db.root), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    ind_beg(algo::Sep_curs, comp, algo::Pathcomp(relpath, "/RL"), '/') if (dirfd >= 0 && comp != "") {
        tempstr name(comp);
        (void)mkdirat(dirfd, Zeroterm(name), 0755);
        int subfd = openat(dirfd, Zeroterm(name), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
        close(dirfd);
        dirfd = subfd;
    }ind_end;
    algo::Fildes ret;
    if (dirfd >= 0) {
        tempstr name(algo::Pathcomp(relpath, "/RR"));
        ret.value = openat(dirfd, Zeroterm(name), O_RDWR | O_CREAT | O_NOFOLLOW | O_CLOEXEC, 0644);
        close(dirfd);
    }
    return ret;
}

// Start reading FILE's stream from its first message into the local file, opened
// without truncation and created with its directories if absent.  The file's offset
// starts at the local size.  A following run reads without end; otherwise the read
// stops at the eof the open answered.
void x2sync::RecvFetch(x2sync::FFile &file) {
    if (!ValidQ(file.fd.fd)) {
        file.fd.fd = OpenUnderRoot(file.relpath);
    }
    if (!ValidQ(file.fd.fd)) {
        FailFile(file, "cannot open the local file for writing");
    } else {
        file.off = u64(algo::GetFileSize(file.fd.fd));
        file.state = x2sync::FileState(x2sync_FileState_live);
        SetRequest(file, NextRequestId());
        u64 end = _db.cmdline.follow ? u64(INT64_MAX) : file.end_seq;
        verblog("x2sync.fetch"
                <<Keyval("relpath",file.relpath)
                <<Keyval("stream_id",file.stream_id)
                <<Keyval("end_seq",end)
                <<Keyval("off",file.off));
        x2::FetchFlags flags;
        lib_x2cli::Fetch(file.request_id, file.stream_id, 0, end, flags);
    }
}

// Write BLOCK into FILE.  The part below the file's offset is on disk and skipped;
// the rest goes at the offset, which moves to the block's end.  A block that starts
// past the offset fails the file.
void x2sync::RecvBlock(x2sync::FFile &file, x2::FileBlock &block) {
    algo::aryptr<char> payload = algo::memptr_ToStrptr(payload_Getary(block));
    u64 nbyte = u64(payload.n_elems);
    u64 end = block.offset + nbyte;
    if (block.offset > file.off) {
        FailFile(file, tempstr() << "the stream has a gap: a block starts at " << block.offset << " and the file ends at " << file.off);
    } else if (end > file.off) {
        u64 skip = file.off - block.offset;
        ssize_t nwrite = pwrite(file.fd.fd.value, payload.elems + skip, size_t(nbyte - skip), off_t(file.off));
        if (nwrite != ssize_t(nbyte - skip)) {
            FailFile(file, "short write to the local file");
        } else {
            file.off = end;
        }
    }
}

// A bounded read of FILE ended: every block up to the eof is on disk.
void x2sync::RecvFetchEnd(x2sync::FFile &file) {
    SetRequest(file, NoRequest());
    file.state = x2sync::FileState(x2sync_FileState_done);
}

// End a -follow:N receive once the listing has ended and every file has been read to
// its eof or has failed.
void x2sync::RecvExitMaybe() {
    bool busy = !_db.discover_done;
    ind_beg(_db_zd_file_curs, file, _db) {
        busy = busy || (file.state != x2sync_FileState_done && file.state != x2sync_FileState_fail);
    }ind_end;
    if (!busy) {
        algo_lib::ReqExitMainLoop();
    }
}
