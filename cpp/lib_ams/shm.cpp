// Copyright (C) 2025-2026 AlgoX2 Corp
// Copyright (C) 2023-2024 AlgoRND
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
// Source: cpp/lib_ams/shm.cpp
//
// The ring: making, committing, mapping, sweeping and closing a segment, the write
// budget and the write path, the member table, and the poll step that reads every
// inbound ring.  A segment is a file in the segment directory (algo_lib::ShmDir),
// /dev/shm on Linux and a RAM disk at /Volumes/shm on macOS, so its pages are
// committed against memory and a full filesystem answers ENOSPC.  It holds a control
// header of whole pages (ams.Shmhdr, its member slots, its channel slots) and a
// power-of-two body that message offsets wrap inside, written by one writer.
//
// ams.Shmhdr carries no padding: each field falls on its natural alignment, and a
// change to its field list or order, or to ams.Shmember or ams.Shmchannel, bumps its
// magic, so a process refuses a segment an older build laid out.
//
// A reader stores its consume offset only after a barrier that orders every load of
// the messages the store releases, and the writer fences after it loads the offsets
// and before it reuses the bytes they free; the pairing covers the ring body and every
// board chunk a lane references.

#include "include/lib_ams.h"
#ifndef WIN32
#include <sys/stat.h>// fstat
#include <sys/statvfs.h>
#include <fcntl.h>
#include <sys/mman.h>// mlock
#endif

// -----------------------------------------------------------------------------

// Return the free bytes on the filesystem under the segment directory
// (algo_lib::ShmDir), or INT64_MAX on statvfs failure, which callers read as no
// limit, so a chroot without the directory does not fail them.
i64 lib_ams::GetShmAvail() {
    i64 ret = INT64_MAX;
#ifndef WIN32
    struct statvfs vfs;
    if (statvfs(Zeroterm(tempstr() << algo_lib::ShmDir()), &vfs) == 0) {
        // f_bavail is counted in f_frsize (fragment) units, not f_bsize.
        ret = i64(vfs.f_bavail) * i64(vfs.f_frsize);
    }
#endif
    return ret;
}

// Return the size in bytes of the filesystem under the segment directory, or 0
// when statvfs cannot answer, so a reserve derived from it is zero.
i64 lib_ams::GetShmTotal() {
    i64 ret = 0;
#ifndef WIN32
    struct statvfs vfs;
    if (statvfs(Zeroterm(tempstr() << algo_lib::ShmDir()), &vfs) == 0) {
        ret = i64(vfs.f_blocks) * i64(vfs.f_frsize);
    }
#endif
    return ret;
}

// Return the file name of the segment of group GRP_ID: the file prefix that
// separates one instance's segments from another's, the group id, and the suffix.
// The file lives in the segment directory (ShmPath).
static algo::tempstr ShmFileName(ams::GrpId grp_id) {
    algo::tempstr ret;
    ret << lib_ams::_db.file_prefix << (lib_ams::_db.file_prefix=="" ? "" : "-") << grp_id << ".ams";
    return ret;
}

// Return the path of the segment file FILENAME: the segment directory, then the
// name.  Every segment is a file there on every platform.  A FILENAME that is
// already a path is its own answer, which is how a bridged child reads a file
// prefix that names the directory too (ChildProcStr).
algo::tempstr lib_ams::ShmPath(algo::strptr filename) {
    algo::tempstr ret;
    if (!StartsWithQ(filename, "/")) {
        ret << algo_lib::ShmDir() << "/";
    }
    ret << filename;
    return ret;
}

// Return the bytes the segment of GRP_ID already occupies on the tmpfs, or zero
// when it does not exist yet; lib_x2's open reads a nonzero answer as a board the
// supervisor placed.  It counts the space consumed (st_blocks) rather than the size
// declared, because a fresh tmpfs segment stands at its full length while holding
// almost no blocks.
i64 lib_ams::ShmExistingSize(ams::GrpId grp_id) {
    i64 ret = 0;
#ifndef WIN32
    tempstr filename(lib_ams::ShmPath(ShmFileName(grp_id)));
    struct stat st;
    if (stat(Zeroterm(filename), &st) == 0) {
        ret = i64(st.st_blocks) * 512;
    }
#endif
    return ret;
}

// Return TRUE when the segment of group GRP_ID exists on this node's tmpfs,
// whoever made it and whether or not this process has opened it.
bool lib_ams::ShmExistsQ(ams::GrpId grp_id) {
    bool ret = false;
#ifndef WIN32
    tempstr filename(lib_ams::ShmPath(ShmFileName(grp_id)));
    struct stat st;
    ret = stat(Zeroterm(filename), &st) == 0;
#endif
    return ret;
}

#ifndef WIN32
// Take every page of board segment SHM from the tmpfs now, lock them in memory,
// and return TRUE when the pages are committed.  A tmpfs file takes pages when
// first touched, so a board that fit the free space when made can still fault
// later: three nodes of a development topology on one host each size a board to
// their own budget, and the first store past the filesystem's capacity dies of
// SIGBUS.  Committing makes the filesystem answer here with ENOSPC, the creator
// leaves the segment unmade (lib_ams.board_too_big), and the txn answers with a
// board of its own memory.  Locking keeps the pages from being paged out under a
// reader holding a reference.  A lock the memlock limit refuses leaves the board
// committed and counts in n_board_unlocked, logged at verbose level only, since
// the default 8MB limit is below every topology's board.  A segment with no file
// behind it is committed by its allocation.
//
// The board leaves a tenth of the tmpfs free, since segments made later (a
// userproc's rings, a bridge's) would otherwise fail against a filesystem the
// node reports full.  A board that would leave less is refused with the same
// report as one the filesystem cannot hold.
static bool BoardCommit(lib_ams::FShm &shm) {
    bool ret = true;
    if (ValidQ(shm.shm_file.fd)) {
        i64 size = i64(shm.shm_region.n_elems);
        i64 avail = lib_ams::GetShmAvail();
        i64 reserve = lib_ams::GetShmTotal() / 10;
        int err = avail - size < reserve ? ENOSPC : algo::AllocateFileSpace(shm.shm_file.fd, 0, 0, size);
        ret = err == 0;
        if (!ret) {
            prerr("lib_ams.board_too_big"
                  <<Keyval("grp",shm.grp_id)
                  <<Keyval("size",size)
                  <<Keyval("shm_avail",avail)
                  <<Keyval("shm_reserve",reserve)
                  <<Keyval("err",algo::FromErrno(err))
                  <<Keyval("comment","the segment directory cannot commit the board's pages and keep a tenth free; enlarge its filesystem or shrink the board"));
        } else if (mlock(shm.shm_region.elems, size_t(shm.shm_region.n_elems)) != 0) {
            lib_ams::_db.trace.n_board_unlocked++;
            verblog("lib_ams.board_unlocked"
                    <<Keyval("grp",shm.grp_id)
                    <<Keyval("size",shm.shm_region.n_elems)
                    <<Keyval("err",algo::FromErrno(errno))
                    <<Keyval("comment","the board's pages are committed but not locked; raise the memlock limit (ulimit -l) to lock them"));
        }
    }
    return ret;
}

// Take every page of ring segment SHM from the tmpfs now; return TRUE when the
// pages are committed.  A supervisor makes a userproc's rings while the node runs
// and zeroes every byte, so on a full tmpfs the stores would die of SIGBUS and
// take the node with them, for a request it should have refused.  The only moment
// a segment can be refused is when it is made, so the commit runs before the first
// store, and a filesystem that cannot hold the pages answers ENOSPC: the segment
// is not made (lib_ams.shm_full), and the step that asked fails with its reason on
// the proc row.  A signal that interrupts the commit makes AllocateFileSpace take
// the pages again.  After the commit no store into the ring can fault.  A ring
// keeps no reserve of its own, since it is small and made on demand.  A segment
// with no file behind it is committed by its allocation.
static bool RingCommit(lib_ams::FShm &shm) {
    bool ret = true;
    if (ValidQ(shm.shm_file.fd)) {
        i64 size = i64(shm.shm_region.n_elems);
        int err = algo::AllocateFileSpace(shm.shm_file.fd, 0, 0, size);
        ret = err == 0;
        if (!ret) {
            prerr("lib_ams.shm_full"
                  <<Keyval("grp",shm.grp_id)
                  <<Keyval("size",size)
                  <<Keyval("shm_avail",lib_ams::GetShmAvail())
                  <<Keyval("err",algo::FromErrno(err))
                  <<Keyval("comment","the segment directory cannot commit the ring's pages; the segment is not made"));
        }
    }
    return ret;
}

// Populate this process's page tables over the whole of board SHM, so no store or
// read into the board takes a page fault later.  FLAGS are the open's: a writer
// populates for stores, a reader, whose mapping is read-only, for loads.
// Committing fills the tmpfs and
// leaves each mapping process a minor fault on every 4K page; a txn filling a 6 GB
// board took about 600K faults inside the pass that reads the fabric.  This call
// moves them to startup.  A private board (BoardCreatePrivate) has no file but the
// same first-touch cost: a txn filling its 4.2 GB private board took ~590K
// faults/s over its first three benchmark runs, so it is populated too.  A
// kernel that refuses the advice leaves the board to fault on first touch, counted
// in n_board_unpopulated and logged at verbose level.
void lib_ams::BoardPopulate(lib_ams::FShm &shm, ams::ShmFlags flags) {
    int rc = 0;
    if (ValidQ(shm.shm_file.fd) || shm.privateq) {
        rc = madvise(shm.shm_region.elems, size_t(shm.shm_region.n_elems), write_Get(flags) ? MADV_POPULATE_WRITE : MADV_POPULATE_READ);
    }
    if (rc != 0) {
        lib_ams::_db.trace.n_board_unpopulated++;
        verblog("lib_ams.board_unpopulated"
                <<Keyval("grp",shm.grp_id)
                <<Keyval("size",shm.shm_region.n_elems)
                <<Keyval("err",algo::FromErrno(errno))
                <<Keyval("comment","the kernel refused to populate the board's page tables; each page faults on first touch"));
    }
}

// Return TRUE when the segment named PATH (open on FD) is a reclaimable orphan.
// For a segment this host can attribute to a process, the answer rests on a proof
// that some process is gone, never on the segment's age.
//
// Any starting process scans every segment in the segment directory, and a free
// write lock looks like an abandoned ring.  But a ring is routinely created for a
// writer in another process (a userproc's rings are made by its supervisor before
// the fork), and the lock is taken only when that writer opens the ring, so a live
// segment sits unlocked for the whole handover.  A metrics ring stays unlocked for
// the life of a child that publishes no sample.  Judging those by a timeout would
// unlink the file under a running cluster.
//
// A writer records its pid only once it holds LOCK_EX, so a header that names a
// writer whose lock is now free proves the writer exited, and the ring is dead
// however recently it died.  Before any writer claims the ring, its creator, the
// process that owns the segment's existence and unlinks the file, protects it
// while it runs.  So a claimed ring is freed by its writer's departure, and an
// unclaimed one is held by a living creator.  Only a segment whose header names no
// creator, such as a file another program left under this suffix, falls back to an
// age, so that short-lived clusters cannot pile up unreclaimable files.
static bool OrphanSegmentQ(int fd, algo::strptr path) {
    bool ret = false;
    ams::Shmhdr hdr;
    ams::Shmhdr dflt;
    bool readable = pread(fd, &hdr, sizeof(hdr), 0) == (ssize_t)sizeof(hdr)
        && hdr.magic == dflt.magic;
    bool claimed = readable && hdr.writer_pid != 0;
    bool named = readable && hdr.creator_pid != 0;
    bool creator_gone = named && algo_lib::HostPidGoneQ(hdr.creator_pid);
    bool unattributed_old = !named
        && algo::ToSecs(algo::CurrUnTime() - algo::ModTime(path)) > 30;
    if ((claimed || creator_gone || unattributed_old) && flock(fd, LOCK_EX|LOCK_NB) == 0) {
        ret = true;
    }
    return ret;
}
#endif

// TRUE when ST, the status of an open segment file, is a regular file that the effective
// user owns and no other account may read or write.  The segment directory is open to every
// account, so a file another account planted under a segment's name would let it read the
// ring or feed it records, and a FIFO or device there would block or misbehave on use.
#ifndef WIN32
static bool OwnSegmentQ(struct stat &st) {
    return S_ISREG(st.st_mode) && st.st_uid == geteuid() && (st.st_mode & 077) == 0;
}
#endif

// Open the segment file at PATH for reading, for a tool that inspects a ring, and return the
// descriptor, or -1 when the open fails or the file is not the effective user's own segment
// (OwnSegmentQ), the test ShmMap and the sweep apply.  The tool trusts the header it maps, so a
// file another account placed under a segment's name is refused, root's tool included: inspect
// a cluster as the account that runs it.  The open neither follows a link nor waits on a FIFO.
int lib_ams::SegmentOpenRead(algo::strptr path) {
    int fd = open(Zeroterm(tempstr(path)), O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
    struct stat st;
    if (fd != -1 && (fstat(fd, &st) != 0 || !OwnSegmentQ(st))) {
        close(fd);
        fd = -1;
    }
    return fd;
}

// Scan the segment directory for orphaned ams segments and unlink them.  A segment
// is an orphan when no process holds its write lock and it is no longer being
// created (OrphanSegmentQ): its writer crashed or was killed without unlinking,
// or it was created but never claimed.  Orphans are collected during the walk and
// unlinked after it, so the unlink does not mutate the directory Dir_curs is
// iterating.  A file this account does not own, or that is no regular file, is left
// alone (OwnSegmentQ), and the open neither follows a link nor waits on a FIFO.  The wake FIFOs whose rings are gone go after them (CleanOldWakeFifo).
void lib_ams::CleanOldShmFiles() {
#ifndef WIN32 // not needed on Windows as named shm segments are not persistent
    algo::cstring orphans;
    int nclean=0;
    ind_beg(algo::Dir_curs,entry,lib_ams::ShmPath("*.ams")) {
        int fd=open(Zeroterm(entry.pathname), O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
        struct stat st;
        bool own = fd != -1 && fstat(fd, &st) == 0 && OwnSegmentQ(st);
        if (fd != -1) {
            if (own && OrphanSegmentQ(fd, entry.pathname)) {
                orphans << entry.pathname << eol;
                nclean++;
            }
            close(fd);
        }
    }ind_end;
    ind_beg(algo::Line_curs,path,orphans) {
        (void)unlink(Zeroterm(tempstr() << path));
    }ind_end;
    if (nclean>0) {
        verblog("cleaned "<<nclean<<" orphaned .ams segments from "<<algo_lib::ShmDir());
    }
    lib_ams::CleanOldWakeFifo();
#endif
}

// -----------------------------------------------------------------------------

// Return TRUE if this process has segment SHM mapped.
bool lib_ams::ShmMappedQ(lib_ams::FShm &shm) {
#ifdef WIN32
    bool ret = shm.shm_handle != NULL;
#else
    bool ret = shm.shm_region.elems != NULL;
#endif
    return ret;
}

// Return TRUE when segment SHM has a file behind it, which a writer locks.  A
// process with no shm file prefix keeps its segments in its own heap.
static bool ShmFileQ(lib_ams::FShm &shm) {
#ifdef WIN32
    bool ret = shm.shm_handle != NULL;
#else
    bool ret = ch_N(lib_ams::_db.file_prefix) > 0 && shm.filename != "";
#endif
    return ret;
}

// Close this process's descriptor on segment SHM unless it holds the segment's
// write lock.  A supervisor makes about five segments per userproc, and a
// descriptor per mapping would grow every process's descriptor count with the
// userprocs until EMFILE.  A mapping outlives its descriptor, and the only later
// use of the descriptor is the writer's lock (LockWriter), which the kernel ties to
// it, so a process keeps a descriptor only on a segment it writes.
static void ShmFdRelease(lib_ams::FShm &shm) {
    if (!shm.locked) {
        algo::Refurbish(shm.shm_file);
    }
}

// -----------------------------------------------------------------------------

// Return the segment size that gives a ring a writable body of at least BODY
// bytes while carrying messages of up to MAXMSG.  A segment is a control header
// of whole pages, a power-of-two body that a message offset wraps inside, and one
// message of linear overflow past the body, so a message near the top of the body
// never straddles the end.  The size counts one header page; ShmCreate adds the
// pages a ring's declared shm channels need (ShmControlSize).
//
// The body is floored at four messages.  A writer holds two messages back from the
// slowest reader so it cannot lap that reader mid-message, so a body of two
// leaves a writable span of zero and every send reports no budget forever, and a
// body below two puts the write limit behind the reader.  Four leaves the ring
// half its body to write into.
u32 lib_ams::ShmSize(u32 body, u32 maxmsg) {
    u32 ret = 1 << algo::CeilingLog2(u32_Max(body, maxmsg * 4));
    ret += 4096;// control header
    ret += maxmsg;// linear overflow past the body
    return ret;
}

// Return the bytes the segment of a group of GRPTYPE takes for a body of BODY bytes and
// messages of up to MAXMSG: a board's chunks (BoardSize), or a ring (ShmSize).
i64 lib_ams::SegmentSize(ams::Grptype grptype, u64 body, u32 maxmsg) {
    return grptype == ams_Grptype_board ? i64(lib_ams::BoardSize(body, maxmsg)) : i64(lib_ams::ShmSize(u32(body), maxmsg));
}

// -----------------------------------------------------------------------------

// Return whether HDR, the header of a segment another process created, describes a
// layout inside the SIZE bytes this process mapped.  Every opener reads its geometry
// from HDR.  A BOARD holds a header page and chunks of max_msg_size bytes.  A ring
// holds the header, member and channel tables before datastart, then a power-of-two
// body and one max_msg_size of overflow.
bool lib_ams::ShmGeometryQ(ams::Shmhdr &hdr, i64 size, bool board) {
    u64 tables = sizeof(ams::Shmhdr) + u64(hdr.max_shmember) * sizeof(ams::Shmember) + u64(hdr.max_channel) * sizeof(ams::Shmchannel);
    u64 body = u64(hdr.offset_mask) + 1;
    bool ret = hdr.max_msg_size >= sizeof(ams::MsgHeader) && hdr.max_msg_size <= u32(INT32_MAX)
        && tables <= hdr.datastart && hdr.n_shmember <= hdr.max_shmember;
    if (board) {
        ret = ret && i64(hdr.datastart) <= size;
    } else {
        ret = ret && (body & hdr.offset_mask) == 0 && i64(hdr.datastart + body + hdr.max_msg_size) <= size;
    }
    return ret;
}

// Create (or open) and map segment SHM for reading or writing as FLAGS say, and
// return success.  The segment's descriptor stays open, so the caller can lock it
// as its writer.  A writer that fails to make or map its segment reports the step
// and its errno (lib_ams.create_error).
static bool ShmMap(lib_ams::FShm &shm, ams::ShmFlags flags) {
    i64 size = 0;
    bool ok = false;
    int err = 0;
    algo::strptr step;
#ifdef WIN32
    // create or open named shared memory segment
    shm.filename = tempstr() << "Global\\" << lib_ams::_db.file_prefix << "-" << shm.grp_id <<".ams";
    int access = write_Get(flags) ? FILE_MAP_ALL_ACCESS : FILE_MAP_READ;
    bool inherit = false;
    // try opening first
    shm.shm_handle = (u8*)OpenFileMapping(access,inherit,Zeroterm(shm.filename));
    // in write mode, try creating if needed
    if (!shm.shm_handle && write_Get(flags)) {
        shm.shm_handle = (u8*)CreateFileMapping(
                                                INVALID_HANDLE_VALUE,        // use paging file
                                                NULL,                        // default security
                                                PAGE_READWRITE,              // read/write access
                                                0,                           // maximum object size (high-order DWORD)
                                                lib_ams::_db.shmem_size,     // maximum object size (low-order DWORD)
                                                Zeroterm(shm.filename));  // name of mapping object (section name, not a file)
    }
    // CreateFileMapping() on an existing object returns the existing handle without
    // changing its size, and GetLastError() says ERROR_ALREADY_EXISTS, which avoids locks.
    ok = bool(shm.shm_handle) && (!write_Get(flags) || !GetLastError());
    // map section to virtual memory region
    if (ok) {
        shm.shm_region.elems = (u8*)MapViewOfFile(shm.shm_handle,    // handle of shm section
                                                  access,           // read/write permission
                                                  0,                                                         // file offset high
                                                  0,                                                         // file offset low
                                                  0);                                                        // length - 0 means up to end of file
        ok = shm.shm_region.elems != NULL;
    }
    // determine region size
    if (ok) {
        MEMORY_BASIC_INFORMATION mbi;
        if (VirtualQuery(shm.shm_region.elems,&mbi,sizeof mbi)==sizeof mbi) {
            size = mbi.RegionSize;
        }
    }
    // TODO move duplicate code somewhere
    // Working area mask: 1<<mask is a power-of-two region with room for 2 messages beyond it.
    ok = ok && i32(size) >= lib_ams::_db.max_msg_size*2;
    // cleanup in case of error - TBD needed?
    if (!ok && shm.shm_region.elems) {
        UnmapViewOfFile(shm.shm_region.elems);
        shm.shm_region.elems = NULL;
    }
    if (!ok && shm.shm_handle) {
        CloseHandle(shm.shm_handle);
        shm.shm_handle = NULL;
    }
#else // linux
    // A board reader has no header field to write, so it opens and maps the
    // board read-only, and a store into the board faults in the process that
    // made it.  A ring reader writes its consume offset into the header.
    bool rdonly = lib_ams::BoardQ(shm) && !write_Get(flags);
    int create_flags = write_Get(flags) ? (O_RDWR|O_CREAT) : rdonly ? O_RDONLY : O_RDWR;
    int mode = S_IRUSR | S_IWUSR;
    shm.filename = ShmFileName(shm.grp_id);
    // A ring's channel count is declared on the record only, so the creator adds the
    // header pages that the channels need; the body keeps its planned size.
    i64 extra = lib_ams::BoardQ(shm) ? 0 : i64(lib_ams::ShmControlSize(shm.max_channel)) - 4096;
    if (lib_ams::_db.file_prefix == "") {
        size = lib_ams::_db.shmem_size + extra;
        shm.shm_region = algo::memptr((u8*)algo_lib::lpool_AllocMem(size),size);
        shm.created=true;
        ok = shm.shm_region.elems != NULL;
    } else {
        // The descriptor closes on exec.  The open refuses a link (O_NOFOLLOW), because a
        // planted link in the shared directory would make this process truncate its target,
        // and does not wait on a planted FIFO (O_NONBLOCK).
        tempstr path(lib_ams::ShmPath(shm.filename));
        shm.shm_file.fd.value = open(Zeroterm(path), create_flags | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK, mode);
        ok = ValidQ(shm.shm_file.fd);
        if (!ok) {
            err = errno;
            step = "open";
        }
        // Record the file's identity, so a writer that later opens the segment by name can
        // tell whether the name still names this file.  The segment directory is open to every
        // account, so a file another account made under the name is refused (OwnSegmentQ).
        struct stat st;
        bool stat_ok = ok && fstat(shm.shm_file.fd.value, &st) == 0;
        if (stat_ok) {
            shm.file_dev = u64(st.st_dev);
            shm.file_ino = u64(st.st_ino);
        }
        if (ok && !(stat_ok && OwnSegmentQ(st))) {
            ok = false;
            err = EPERM;
            step = "owner";
            algo::Refurbish(shm.shm_file);
        }
        if (ok) {
            size = algo::GetFileSize(shm.shm_file.fd);
        }
        // Only the creator of a segment chooses its size; every other opener reads it off the
        // file.  A bridge's size belongs to the userproc.  An unsized segment takes the default.
        // A board reader that finds the file unsized came before the creator, and reads the
        // board as missing.
        if (ok && size == 0 && rdonly) {
            ok = false;
            err = ENOENT;
            step = "open";
        } else if (ok && size == 0) {
            shm.created=true;
            size = (shm.size > 0 ? shm.size : lib_ams::_db.shmem_size) + extra;
            ok = ftruncate(shm.shm_file.fd.value, size)==0;
            if (!ok) {
                err = errno;
                step = "truncate";
            }
        }
        // map the region
        if (ok) {
            int prot = rdonly ? PROT_READ : PROT_READ | PROT_WRITE;
            void *result = mmap(NULL, size, prot, MAP_SHARED, shm.shm_file.fd.value, 0);
            if (result == MAP_FAILED) {
                ok=false;
                err = errno;
                step = "map";
            } else {
                shm.shm_region = algo::memptr((u8*)result,size);
            }
        }
        // A reader opens a segment that may not exist yet, and its caller reports the
        // miss; a writer that fails here is always an error.
        if (err == ENOENT && !DirectoryQ(algo_lib::ShmDir())) {
            prerr("lib_ams.no_shmdir"
                  <<Keyval("dir",algo_lib::ShmDir())
                  <<Keyval("grp",shm.grp_id)
                  <<Keyval("comment","the segment directory does not exist; on macOS the cluster supervisor and the test runners mount it (txt/rule/lib_ams.md)"));
        } else if (err != 0 && write_Get(flags)) {
            prerr("lib_ams.create_error"
                  <<Keyval("grp",shm.grp_id)
                  <<Keyval("step",step)
                  <<Keyval("err",algo::FromErrno(err))
                  <<Keyval("comment","the segment could not be made or mapped"));
        }
    }
#endif // win/linux
    ams::Shmhdr *shmhdr = (ams::Shmhdr*)shm.shm_region.elems;
    if (shmhdr) {
        // A board is an arena of chunks with no offset mask and no reader member, and is never
        // on cd_poll_read.  Its creator writes only the header here; every mapper populates
        // its page tables below.
        bool board = lib_ams::BoardQ(shm);
        shm.c_shmhdr = shmhdr;
        // The creator declares a segment's largest message on the record and an opener reads
        // it back.  Undeclared, it takes this process's largest; a board declares its chunk size.
        if (shm.max_msg_size == 0) {
            shm.max_msg_size = lib_ams::_db.max_msg_size;
        }
        shm.offset_mask = 0;
        u32 control = board ? 4096 : lib_ams::ShmControlSize(shm.max_channel);
        if (!board) {
            i64 span = i64(size) - control - shm.max_msg_size;// what is left for the body
            shm.offset_mask = span > 0 ? (1 << algo::FloorLog2(u32(span))) - 1 : 0;
        }
        if (shm.created && board && !BoardCommit(shm)) {
            ok = false;
        } else if (shm.created && !board && !RingCommit(shm)) {
            ok = false;
        } else if (shm.created) {
            memset(shm.shm_region.elems,0,board ? 4096 : size);// touch all bytes
            new (shm.c_shmhdr) ams::Shmhdr; // defaults
            shmhdr->grp_id       = shm.grp_id;
            shmhdr->tot_size     = size;
            shmhdr->offset_mask  = shm.offset_mask;
            shmhdr->max_shmember = board ? 0 : lib_ams::RingShmemberN();
            shmhdr->datastart    = control;
            // The shm channels take the rest of the control pages after the member table, as many
            // as the creator declared and one page holds.  A board has none.
            shmhdr->max_channel  = board ? 0 : (control - lib_ams::RingChannelStart()) / u32(sizeof(ams::Shmchannel));
            shmhdr->max_msg_size = shm.max_msg_size;
            // The creator owns the segment's existence: it unlinks the file, and while it lives no
            // sweep reclaims it (OrphanSegmentQ).  A writer's pid cannot answer before it attaches.
            shmhdr->creator_pid  = algo_lib::GetHostPid();
            // Persist the writer's signaled bit, so future readers run in signaled mode and
            // park on their wake FIFOs.
            shmhdr->signaled     = signaled_Get(flags);
        }
        // The writer may rewrite the header, so the check and every bound kept below read one
        // copy, and each member or channel lookup bounds by the sizes kept here.
        ams::Shmhdr snap = *shmhdr;
        if (!shm.created) {
            ams::Shmhdr dflt;
            if (snap.magic != dflt.magic) {
                prerr(shm.grp_id<<": Invalid segment format");
                ok=false;
            } else if (!lib_ams::ShmGeometryQ(snap, size, board)) {
                prerr("lib_ams.bad_geometry"
                      <<Keyval("grp",shm.grp_id)
                      <<Keyval("size",size)
                      <<Keyval("datastart",snap.datastart)
                      <<Keyval("offset_mask",snap.offset_mask)
                      <<Keyval("max_msg_size",snap.max_msg_size)
                      <<Keyval("comment","the segment header describes a layout past the mapped file"));
                ok=false;
            }
            shm.max_msg_size = snap.max_msg_size;
            shm.offset_mask = snap.offset_mask;
        }
        shm.max_shmember = snap.max_shmember;
        shm.max_shmchannel = snap.max_channel;
        // The body must hold four of this ring's messages, whoever built the segment.  A writer
        // on an undersized ring laps its slowest reader, so refuse the attach and name the ring.
        // A board's chunk is its largest message, which an opener learns from the header.
        if (board) {
            shm.chunk_size = u32(shm.max_msg_size);
        }
        if (ok && board) {
            BoardPopulate(shm, flags);
        }
        // A board is exempt: it is not a ring, nothing wraps in it, and its offset mask of zero
        // would fail the rule every time.
        if (ok && !board && i64(shm.offset_mask) + 1 < i64(shm.max_msg_size) * 4) {
            prerr(shm.grp_id<<": segment too small for the messages it carries"
                  <<Keyval("size",size)<<Keyval("max_msg_size",shm.max_msg_size)
                  <<Keyval("body",i64(shm.offset_mask)+1)
                  <<Keyval("need",lib_ams::ShmSize(0,u32(shm.max_msg_size))));
            ok=false;
        }
        shm.c_data = shm.shm_region.elems + snap.datastart;
        //amslog((shm.created ? "initialized" : "loaded") << " ctl block "<<*shmhdr);
    }
    if (!ok) {
        lib_ams::ShmClose(shm);
    }
    ok = shm.shm_region.elems != NULL;
    return ok;
}

// Create (or open) shared memory for reading or writing as FLAGS say, and return
// success.  The mapping holds no descriptor on return (ShmFdRelease); a later
// ShmOpen for writing opens one to lock.
bool lib_ams::ShmCreate(lib_ams::FShm &shm, ams::ShmFlags flags) {
    bool ok = ShmMap(shm, flags);
    ShmFdRelease(shm);
    return ok;
}

// -----------------------------------------------------------------------------

// Claim the one writer of segment SHM with an exclusive lock on its file, and
// return whether this process holds the lock.  The kernel drops the lock when the
// writer exits however it exits, so a sweep reads a free lock as a writer that is
// gone.  The lock lives on a descriptor, and a segment mapped in an earlier call
// holds none, so the file is opened again by name.  If the supervisor restarted a
// userproc and unlinked its ring, the name leads to a new file, and a lock there
// proves nothing about the mapping this process writes into.  So the reopened file
// must match the mapped one by device and inode, and a different one is refused
// with ESTALE.
static bool LockWriter(lib_ams::FShm &shm) {
    bool same = true;
    if (!ValidQ(shm.shm_file.fd)) {
        shm.shm_file.fd.value = open(Zeroterm(tempstr() << lib_ams::ShmPath(shm.filename)), O_RDWR | O_CLOEXEC | O_NOFOLLOW);
        struct stat st;
        same = ValidQ(shm.shm_file.fd)
            && fstat(shm.shm_file.fd.value, &st) == 0
            && u64(st.st_dev) == shm.file_dev
            && u64(st.st_ino) == shm.file_ino;
    }
    bool ret = same && flock(shm.shm_file.fd.value, LOCK_EX|LOCK_NB) == 0;
    if (!same && ValidQ(shm.shm_file.fd)) {
        algo::Refurbish(shm.shm_file);
        errno = ESTALE;
    }
    return ret;
}

// Return TRUE once a writer has mapped segment SHM: the writer stamps writer_pid when it takes
// the write lock (ShmOpen), and its close leaves the stamp.  A supervisor holding an ended
// bridge's rings reads its gateway's map this way: from the map on, the gateway's mapping outlives
// the files, so the rings may go.  A reaper clears the stamp of a writer that died (ProcExit),
// which reads as never mapped.
bool lib_ams::ShmWriterMappedQ(lib_ams::FShm &shm) {
    return shm.c_shmhdr && shm.c_shmhdr->writer_pid != 0;
}

// -----------------------------------------------------------------------------

// Open shm for reading or writing (or both).  Opening for writing creates a
// missing segment; otherwise it must exist from ShmCreate.  A successful return
// means attached, and on a read it includes holding a slot in the segment's member
// table, where the ring records how far this reader has consumed.  A reader with
// no slot is delivered nothing and is invisible to the writer's budget, so such an
// open fails.  A read open of a ring whose file is gone while its tombstone stands
// (WriteTombstone) fails with no line and sets shm.retired: the ring's owner was
// reaped, and the caller reads the ring as ended.  Each of three failures names
// itself here:
//   - the segment is missing or unmappable, as when a child starts before its ring
//     exists or after it was unlinked with no tombstone (a read open never creates one);
//   - the member table has no slot for this reader, because the writer never
//     registered it or the table is full;
//   - another process holds the write lock, a live predecessor.
bool lib_ams::ShmOpen(lib_ams::FShm &shm, ams::ShmFlags flags) {
    algo::strptr step;
    algo::strptr comment;
    int err = 0;
    bool ok = ShmMappedQ(shm);
    // create if opening for writing
    bool retired = false;
    if (!ok) {
        ok = ShmMap(shm,flags);
        if (!ok) {
            step = "map";
            err = errno;
            comment = "segment is missing or cannot be mapped";
            // a missing ring with its tombstone ended at its owner's reap, and the caller reads it so
            retired = !write_Get(flags) && !lib_ams::ShmExistsQ(shm.grp_id) && lib_ams::TombstoneQ(shm.grp_id);
            shm.retired = retired;
        }
    }
    // find me in the list of readers.. and open
    if (ok && read_Get(flags) && !read_Get(shm.flags) && lib_ams::BoardQ(shm)) {
        // A board reader takes no member slot, since it has no consume position; the writer
        // learns what it finished from the lane.  The reader registers on its read channel,
        // and the member table is sized to zero.  Every read mapping passes here to be counted.
        read_Set(shm.flags,true);
        lib_ams::_db.trace.n_board_open++;
    } else if (ok && read_Get(flags) && !read_Get(shm.flags)) {
        shm.c_reader = FindReadShmember(shm,lib_ams::_db.proc_id);
        if (!shm.c_reader && shm.created) {
            // register this reader if we're also the writer
            shm.c_reader=AddReadShmember(shm,lib_ams::_db.proc_id);
        }
        if (shm.c_reader) {
            shm.c_reader->pid=algo_lib::GetHostPid();
            read_Set(shm.flags,true);
            cd_poll_read_Insert(shm);
        } else {
            bool table_full = shm.c_shmhdr && shm.c_shmhdr->n_shmember >= shm.max_shmember;
            ok = false;
            step = "read";
            comment = table_full ? "member table is full" : "the writer did not register this proc as a reader";
        }
    }
    // attach write member
    if (ok && write_Get(flags) && !shm.locked) {
        if (ShmFileQ(shm)) {
            ok = LockWriter(shm);
            if (!ok) {
                step = "write";
                err = errno;
                comment = err == ESTALE
                    ? "the segment's file was replaced since this process mapped it"
                    : "another process holds the write lock";
            }
        }
        if (ok) {
            shm.locked=true;
            shm.c_shmhdr->writer_pid = algo_lib::GetHostPid();
            write_Set(shm.flags,true);
        }
    }
    ShmFdRelease(shm);
    UpdateBudget(shm);
    if (!ok && !retired) {
        tempstr err_s;
        if (err != 0) {
            err_s << strerror(err);
        }
        prerr("lib_ams.attach_error"
              <<Keyval("proc",lib_ams::_db.proc_id)
              <<Keyval("grp",shm.grp_id)
              <<Keyval("step",step)
              <<Keyval("err",err_s)
              <<Keyval("comment",comment));
    }
    return ok;
}

// Update the budget for SHM and return TRUE if the WRITELIMIT was updated.
// WRITELIMIT is the point beyond which no message can be written without
// overwriting data that a read member has not consumed.  A board has no write
// budget, since its space is tracked by chunk in the writer's own memory.  A limit
// that advances re-arms every stdin reader a full ring stopped; it is their only
// waker.  The re-arm waits while _db.expect_str is non-empty, and no code sets
// that field, so the re-arm always runs.
bool lib_ams::UpdateBudget(lib_ams::FShm &shm) {
    bool ret=false;
    if (write_Get(shm.flags) && !lib_ams::BoardQ(shm)) {
        u64 new_offset = lib_ams::SlowestReaderOffset(shm) + lib_ams::GetDrainedBudget(shm);
        ret = u64_Update(shm.writelimit, new_offset);
        shm.n_wlim_update += ret;
        if (ret) {
            ind_beg(_db_zd_fdin_curs,fdin,lib_ams::_db) {
                if (!cd_fdin_read_InLlistQ(fdin) && ch_N(_db.expect_str)==0) {
                    cd_fdin_read_Insert(fdin);
                }
            }ind_end;
        }
    }
    return ret;
}

// Return true when SHM can be written: it is open for writing and its control
// header is mapped.  Every function that samples or charges the write budget reads
// that header, so each asks this first.  ShmClose clears both conditions, and the
// pointer matters: a closed ring keeps its shm table record and max_msg_size, so a
// stale writer's message would pass a length check and reach a budget counter
// through a null header, as a bridge ring released under a live connection does.
bool lib_ams::WritableQ(lib_ams::FShm &shm) {
    return write_Get(shm.flags) && shm.c_shmhdr != NULL;
}

// Wait for write space in SHM and return TRUE if writing can proceed.  A success
// guarantees room for a full max_msg_size message, since the ring reserves that
// slack, so there is nothing to wait for per length (WriteMsg/BeginWrite reject
// any oversize write).  With BLOCK false, sample the budget once, re-running
// UpdateBudget.  With BLOCK true and no room, re-sample this ring's budget in a
// tight loop until a reader drains it, so a blocking write never drops; the loop
// rides no list and nothing else in this process runs while it spins.  Before it
// spins it sends the wakeups the pass owes its peers (FlushWake).  A closed ring
// returns FALSE at once in blocking mode too, since no reader can drain it.
// Public so a caller can wait for room ahead of a zero-copy *_FmtShm.
bool lib_ams::WaitBudget(lib_ams::FShm &shm, bool block) {
    bool ret = false;
    if (WritableQ(shm)) {
        ret = shm.c_shmhdr->woff < shm.writelimit;
        if (!ret) {
            UpdateBudget(shm);
            ret = shm.c_shmhdr->woff < shm.writelimit;
        }
        if (!ret && block) {
            // The reader this spin waits on may be parked on a message this pass wrote with its
            // wakeup still owed; send it first, or the spin waits on a reader nobody woke.
            FlushWake();
            shm.c_shmhdr->nblock++;
            u64 i=0;
            do {
                UpdateBudget(shm);
                ret = shm.c_shmhdr->woff < shm.writelimit;
                if ((++i & ((1<<22)-1)) == 0 && algo_lib::LogcatOnQ(algo_lib_logcat_slowness)) {
                    amscat(slowness, "writing to "<<shm.grp_id<<": apparent deadlock, flags "<<shm.flags);
                }
            } while (!ret);
        }
        if (!ret) {
            shm.c_shmhdr->nnobudget++;
        }
    }
    return ret;
}

// Reserve LENGTH bytes at SHM's write offset and return where to build the
// message, or NULL when the ring refuses the length or has no room now.  This is
// the ring's own admission and the hot path of every write, so the budget check is
// inlined.  On a miss the budget is re-sampled once through UpdateBudget, and in
// signaled mode the writer then parks (ParkWriter) so a draining reader wakes it.
// Still no room bumps nnobudget.  A too-big message returns NULL without touching the
// counters, which live in the ring's header; a ring that is not writable has no header
// to count in, so the process counts it in n_write_closed.  BeginWrite is what a writer
// calls; it puts the ring's queued messages ahead of the reservation.
void *lib_ams::ReserveWrite(lib_ams::FShm &shm, int length) {
    void *ret = NULL;
    if (!WritableQ(shm)) {
        lib_ams::_db.trace.n_write_closed++;
    } else if (length <= shm.max_msg_size) {
        bool ok = shm.c_shmhdr->woff < shm.writelimit;
        if (!ok) {
            UpdateBudget(shm);
            ok = shm.c_shmhdr->woff < shm.writelimit;
        }
        if (!ok && lib_ams::_db.signaled) {
            ok = ParkWriter(shm);
        }
        if (ok) {
            ret = MsgAtOffset(shm,shm.c_shmhdr->woff);
        } else {
            shm.c_shmhdr->nnobudget++;
        }
    }
    return ret;
}

// Begin writing a message of LENGTH bytes to SHM, non-blocking: return the write
// pointer, or NULL when the ring cannot take the message now.  A ring may hold
// messages an earlier writer queued because it was full (BeginWriteQueue).  A txn
// keeps a committer's ring full while the committer reads slower than records
// arrive, and a command relayed onto that ring would wait out the whole run if
// record delivery reserved each freed slot.  So the queue is written first, the
// reservation is refused while any of it remains, and a queued message is never
// overtaken.
void *lib_ams::BeginWrite(lib_ams::FShm &shm, int length) {
    void *ret = NULL;
    if (lib_ams::zd_outmsg_N(shm) > 0) {
        lib_ams::OutmsgFlush(shm);
    }
    if (lib_ams::zd_outmsg_N(shm) == 0) {
        ret = lib_ams::ReserveWrite(shm, length);
    }
    return ret;
}

// Begin writing a message of LENGTH bytes, blocking until the ring has room.
// WaitBudget busy-waits for a max_msg_size slot; BeginWrite then returns the write
// pointer, or NULL for a too-big message.
void *lib_ams::BeginWriteBlock(lib_ams::FShm &shm, int length) {
    WaitBudget(shm, true);
    return lib_ams::BeginWrite(shm, length);
}

// Finish writing the message of length LEN and publish it: sfence so the payload
// is visible before the woff store, then re-arm the reader's poll entry.  In
// signaled mode, owe any reader parked on the ring a wakeup (WakeReader), which
// the end of the pass sends.  A ring whose c_reader is this process's own slot is
// a loopback, and its publish goes through the local wake path (UnparkReader),
// since a same-process writer sends itself no wakeup and a parked loopback ring
// would otherwise sit on the park list while polled.  UnparkReader also sets
// next_loop, so the ring is polled before the loop sleeps.
void lib_ams::EndWrite(lib_ams::FShm &shm, void *ptr, int len) {
    u64 woff = AddOffset(shm.c_shmhdr->woff, len);
    sfence();
    shm.c_shmhdr->woff = woff;
    if (shm.c_reader) {
        UnparkReader(shm);
    }
    if (lib_ams::_db.signaled) {
        WakeReader(shm);
    }
    if (algo_lib::LogcatOnQ(algo_lib_logcat_amswrite)) {
        lib_ams::TraceMsg(&algo_lib_logcat_amswrite, shm, (ams::MsgHeader*)ptr);
    }
}

// Write message MSG to SHM, non-blocking.  Return TRUE on success; FALSE when the
// ring has no budget, and the caller decides whether to retry or discard.  A
// message the ring cannot hold is copied into the writer's message board, and the
// ring carries a reference to it.  The board path answers as the ring does (FALSE
// when it cannot take the message, and the board space is given back), and a
// writer with no board rejects an oversize message and counts n_board_noboard.
bool lib_ams::WriteMsg(lib_ams::FShm &shm, ams::MsgHeader &msg) {
    bool ret = false;
    int len = msg.length;
    lib_ams::FShm *board = len > shm.max_msg_size ? lib_ams::BoardOf(shm) : NULL;
    if (len > shm.max_msg_size) {
        void *dst = board ? lib_ams::BoardAlloc(*board, len) : NULL;
        if (!board) {
            lib_ams::_db.trace.n_board_noboard++;
        }
        if (dst) {
            memcpy(dst, &msg, size_t(len));
            ret = lib_ams::BoardSend(shm, *(ams::MsgHeader*)dst);
            if (!ret) {
                lib_ams::BoardTrim(*board, dst, 0);
            }
        }
    } else if (void *ptr = lib_ams::BeginWrite(shm,len)) {
        memcpy(ptr, &msg, len);
        lib_ams::EndWrite(shm,ptr,len);
        ret = true;
    }
    return ret;
}

// Write message MSG to SHM, blocking until the ring has room: WaitBudget
// busy-waits for a max_msg_size slot, then WriteMsg writes.  Fails only for a
// too-big message or a closed ring.  Use only where dropping would be incorrect.
bool lib_ams::WriteMsgBlock(lib_ams::FShm &shm, ams::MsgHeader &msg) {
    WaitBudget(shm, true);
    return lib_ams::WriteMsg(shm, msg);
}

void lib_ams::shm_file_Cleanup(lib_ams::FShm &shm) {// fcleanup:lib_ams.FShm.shm_file
    if (shm.locked) {
        (void)flock(shm.shm_file.fd.value, LOCK_UN);
        shm.locked=false;
    }
    // unmap section from process address space for reader and writer as well
    if (shm.shm_region.elems) {
        munmap(shm.shm_region.elems, shm.shm_region.n_elems);
        Refurbish(shm.shm_region);
    }
#ifdef WIN32
    // Close the named section; it is removed with its last reference.
    if (shm.shm_handle) {
        CloseHandle(shm.shm_handle);
        shm.shm_handle = NULL;
    }
#else
    // Only the creator unlinks the file.  A shm name is stable across a userproc's
    // incarnations, so a non-creator that unlinked would remove the new incarnation's segment.
    if (shm.filename != "") {
        if (shm.created) {
            (void)unlink(Zeroterm(lib_ams::ShmPath(shm.filename)));
            lib_ams::UnlinkWakeFifo(shm.grp_id);
        }
        shm.filename = "";
    }
    // the creator retired the ring at its owner's reap (ShmRetire); a reader leaves the tombstone
    if (shm.retired && shm.created) {
        lib_ams::UnlinkTombstone(shm.grp_id);
    }
    shm.retired = false;
#endif
}

// Retire the ring SHM, whose owner this process reaped (ProcExit): send the wakeups
// owed on it, write its tombstone, then unlink its file and its wake FIFOs, and
// forget the file name.  Mappings stay valid, so a reader that mapped the ring
// earlier drains it to the eof ProcExit sets, and a reader that opens it later
// finds the tombstone and reads it as ended (ShmOpen).  The tombstone goes before
// the unlink, so no reader sees the file gone without it.  The creator unlinks the
// tombstone when it closes the ring; another reaper leaves it to the wake
// directory's sweep (CleanOldWakeFifo).
void lib_ams::ShmRetire(lib_ams::FShm &shm) {
#ifndef WIN32
    lib_ams::FlushWake();
    shm.retired = lib_ams::WriteTombstone(shm.grp_id);
    (void)unlink(Zeroterm(lib_ams::ShmPath(shm.filename)));
    lib_ams::UnlinkWakeFifo(shm.grp_id);
    shm.filename = "";
#else
    (void)shm;
#endif
}

// -----------------------------------------------------------------------------

// Close shm: unmap the region, drop the fd, and unlink the file if this process
// created it.  Send the wakeups the pass owes first, and clear the sleeping flag
// if a reader was sleeping.  The record stays in the shm table, so the next
// incarnation under the same grp reuses it.
void lib_ams::ShmClose(lib_ams::FShm &shm) {
    // Send a wakeup owed on this ring while the mapping stands, since its peer learns
    // of the last messages from nothing else.
    FlushWake();
    if (shm.c_reader && shm.c_reader->sleeping) {
        shm.c_reader->sleeping = 0;
    }
    // The wake FIFOs and descriptors belong to this mapping of the ring.
    algo::Refurbish(shm.wakefifo_reader);
    algo::Refurbish(shm.wakefifo_writer);
    algo::Refurbish(shm.wakefd_writer);
    wakefd_reader_RemoveAll(shm);
    // A channel handle points into the control page being unmapped, so it goes with
    // the mapping.
    while (lib_ams::FChannel *channel = lib_ams::zd_channel_First(shm)) {
        lib_ams::channel_Delete(*channel);
    }
    // A closing lane gives back the chunks its references hold.  A closing board forgets
    // its chunks and every lane's references into them, since the mapping is going away.
    if (lib_ams::BoardQ(shm)) {
        lib_ams::BoardReset(shm);
    } else {
        lib_ams::ChunkrefReleaseAll(shm);
    }
    shm_file_Cleanup(shm);
    algo::Refurbish(shm.shm_region);
    algo::Refurbish(shm.shm_file);
    // Creator-ship ends with the file; a reused row re-derives it at the next ShmCreate.
    shm.created=false;
    read_Set(shm.flags,false);
    write_Set(shm.flags,false);
    shm.c_shmhdr=NULL;
    shm.c_data=NULL;
    // c_reader and c_cur_msg point into the unmapped region; clear them so
    // cd_poll_read_Step and the read loop do not dereference freed memory.
    shm.c_reader=NULL;
    shm.c_cur_msg=NULL;
    // Reset cached_woff, the read-side cache of the writer offset: a stale cache would let
    // PeekMsg read past a reopened ring's write position (issue #2124).
    shm.cached_woff=0;
    cd_poll_read_Remove(shm);
    // The park list must not outlive the c_reader slot its wake path dereferences.
    zd_park_read_Remove(shm);
}

// -----------------------------------------------------------------------------

// Register PROC_ID as reader of shm SHM_ID starting at offset 0.  The writer
// does this, and the change updates shared memory (shmhdr) and is at once visible
// to clients.  The member table is fixed at creation, so registration can run out
// of room.  The registered proc cannot see that: its own open finds no slot and
// it reads a ring that never delivers.  So the writer reports the failure at the
// moment it happens and names the table's size.
ams::Shmember *lib_ams::AddReadShmember(lib_ams::FShm &shm, ams::ProcId proc_id) {
    ams::Shmember *ret=FindReadShmember(shm,proc_id);
    if (!ret && shm.c_shmhdr->n_shmember < shm.max_shmember) {
        int i = shm.c_shmhdr->n_shmember++;
        ret=shmember_Find(shm,i);
        // A fresh slot takes the ring's visit quantum and every other field's default, the
        // burst among them; a reader that reopens keeps its slot.
        ams::Shmember_Init(*ret);
        ret->quantum = shm.quantum;
        ret->grpmember_id.grp_id = shm.grp_id;
        ret->grpmember_id.proc_id = proc_id;
        r_Set(ret->grpmember_id.flags,true);
    } else if (!ret) {
        prerr("lib_ams.shmember_error"
              <<Keyval("proc",lib_ams::_db.proc_id)
              <<Keyval("grp",shm.grp_id)
              <<Keyval("reader",proc_id)
              <<Keyval("n_shmember",shm.c_shmhdr->n_shmember)
              <<Keyval("comment","member table is full; this reader gets no slot and the ring will not deliver to it"));
    }
    UpdateBudget(shm);
    return ret;
}

// -----------------------------------------------------------------------------

ams::Shmember *lib_ams::FindReadShmember(lib_ams::FShm &shm, ams::ProcId proc_id) {
    ams::Shmember *ret=NULL;
    ind_beg(shm_c_shmember_curs,shmember,shm) {
        if (shmember.grpmember_id.proc_id == proc_id) {
            ret=&shmember;
            break;
        }
    }ind_end;
    return ret;
}

// -----------------------------------------------------------------------------

// Take PROC_ID, a reader that died, off ring SHM: its slot stops holding the
// writer back (SlowestReaderOffset) and the wake step skips it.  The slot stays in
// the table, since live readers hold pointers into the table, and keeps its place
// for the next incarnation (ReaderJoin).  A ring with no slot for PROC_ID is left
// alone.  The reaper calls this; the writer sees the change at its next budget test.
void lib_ams::ReaderLeave(lib_ams::FShm &shm, ams::ProcId proc_id) {
    ams::Shmember *shmember = shm.c_shmhdr ? FindReadShmember(shm, proc_id) : NULL;
    if (shmember && r_Get(shmember->grpmember_id.flags)) {
        r_Set(shmember->grpmember_id.flags, false);
        shmember->pid = 0;
        shmember->sleeping = 0;
        lib_ams::_db.trace.n_reader_leave++;
    }
}

// Register PROC_ID as reader of ring SHM for a new incarnation: a slot a dead
// incarnation left (ReaderLeave) rejoins at the ring's write offset with no
// heartbeat yet, so the reader starts at the live position and the watchdog waits
// for its first heartbeat, and the channels it reads count the skipped bytes as read
// (ChannelSkip); a proc with no slot gets one (AddReadShmember).
// Return the slot, or NULL when the table is full.
ams::Shmember *lib_ams::ReaderJoin(lib_ams::FShm &shm, ams::ProcId proc_id) {
    ams::Shmember *ret = FindReadShmember(shm, proc_id);
    if (ret && !r_Get(ret->grpmember_id.flags)) {
        ret->offset = shm.c_shmhdr->woff;
        ret->last_hb = algo::SchedTime();
        // the bytes the dead incarnation never read are skipped, so they count as read
        lib_ams::ChannelSkip(shm, proc_id);
        // the writer counts the slot again only once it reads the new offset
        mfence();
        r_Set(ret->grpmember_id.flags, true);
        lib_ams::_db.trace.n_reader_join++;
        UpdateBudget(shm);
    } else if (!ret) {
        ret = AddReadShmember(shm, proc_id);
    }
    return ret;
}

// -----------------------------------------------------------------------------

void lib_ams::CloseAllShms() {
    ind_beg(_db_shm_curs,shm,_db) {
        ShmClose(shm);
    }ind_end;
    shm_RemoveAll();
}

// -----------------------------------------------------------------------------

// Return the current budget of SHM.  A ring that cannot be written has no budget:
// zero, with no read through its released header.
u64 lib_ams::GetBudget(lib_ams::FShm &shm) {
    return WritableQ(shm) ? algo::u64_SubClip(shm.writelimit, shm.c_shmhdr->woff) : 0;
}

// Return whether SHM has room to write at least 2 messages, plus EXTRA,
// re-sampling the current budget if needed.  A ring that cannot be written has no
// room and no header to count in, so the process counts the miss in n_write_closed.
bool lib_ams::HasBudgetQ(lib_ams::FShm &shm, u32 extra DFLTVAL(0)) {
    bool ret = false;
    if (!WritableQ(shm)) {
        lib_ams::_db.trace.n_write_closed++;
    } else {
        ret = shm.c_shmhdr->woff + extra < shm.writelimit;
        if (!ret) {
            UpdateBudget(shm);
            ret = shm.c_shmhdr->woff + extra < shm.writelimit;
        }
        if (!ret) {
            shm.c_shmhdr->nnobudget++;
        }
    }
    return ret;
}

// Return a pointer to the next message of SHM when it is open for reading and a
// message is available.  The writer copies a message in, fences, then stores woff
// (EndWrite).  The reader mirrors it: load woff, fence, then read the header and
// body.  A fence ahead of the load would leave the payload read unordered after
// the woff read, and on a weakly ordered core (aarch64, where lfence is dmb ishld)
// the reader could read the bytes the slot held before.  A reloaded woff equal to
// the cached one announces nothing new, and the fence taken when it was cached
// orders every read below it, so an idle ring skips the fence.
ams::MsgHeader *lib_ams::PeekMsg(lib_ams::FShm &shm) {
    ams::MsgHeader *ret = NULL;
    u64 roff=shm.c_reader->offset;
    u64 woff=shm.cached_woff;
    // reload woff if needed
    if (roff + sizeof(ams::MsgHeader) >= woff) {
        u64 hdr_woff = shm.c_shmhdr->woff;
        if (hdr_woff != woff) {
            lfence();
            shm.cached_woff = hdr_woff;
            woff = hdr_woff;
        }
    }
    if (roff + sizeof(ams::MsgHeader) <= woff) {
        ams::MsgHeader *msg = MsgAtOffset(shm,roff);
        // Read the length once: the writer may still change it, and the step advances by the value
        // checked here.  A length below a header advances nothing, and one past the mapping or the
        // ring's largest message reads beyond the segment, so the reader stops at either.
        u32 len = msg->length;
        u8 *end = shm.shm_region.elems + shm.shm_region.n_elems;
        bool fits = len >= sizeof(ams::MsgHeader) && i32(len) <= shm.max_msg_size && (u8*)msg + len <= end;
        if (!fits) {
            if (bool_Update(shm.error, true)) {
                _db.trace.n_badlen++;
                prerr("lib_ams.bad_msglen"
                      <<Keyval("grp",shm.grp_id)
                      <<Keyval("offset",roff)
                      <<Keyval("length",len)
                      <<Keyval("max_msg_size",shm.max_msg_size)
                      <<Keyval("comment","the ring delivers no message from this offset on"));
            }
        } else if (roff + len <= woff) {
            shm.cur_len = len;
            ret = msg;
        }
    }
    return ret;
}

// TRUE when PROC_ID names a process this process cannot trust to write well-formed messages, or
// to leave a message alone once written: a user process (a tenant's userproc) or an external
// client.  A module's ring is read in place; an untrusted writer's ring is read through CopyIn.
bool lib_ams::UntrustedQ(ams::ProcId proc_id) {
    ams::Proctype proctype = proctype_Get(proc_id);
    return proctype == ams_Proctype_user || proctype == ams_Proctype_ext;
}

// Return a private copy of SHM's current message, CUR_LEN bytes, or of the board payload it
// references; NULL for a bad reference.  The copy carries the lengths this process checked, so
// every field the hook reads holds still while it reads it, whatever the writer does to the slot.
static ams::MsgHeader *CopyIn(lib_ams::FShm &shm) {
    algo::ByteAry &buf = lib_ams::_db.copyin;
    ary_RemoveAll(buf);
    ary_Addary(buf, algo::memptr((u8*)shm.c_cur_msg, shm.cur_len));
    ams::MsgHeader *ret = (ams::MsgHeader*)buf.ary_elems;
    ret->length = shm.cur_len;
    if (ams::BoardrefMsg *boardref = ams::BoardrefMsg_Castdown(*ret)) {
        u64 offset = boardref->offset;
        u32 length = boardref->payload_length;
        ams::MsgHeader *payload = length >= sizeof(ams::MsgHeader) ? lib_ams::BoardResolve(shm, offset, length) : NULL;
        ary_RemoveAll(buf);
        ret = NULL;
        if (payload) {
            ary_Addary(buf, algo::memptr((u8*)payload, length));
            ret = (ams::MsgHeader*)buf.ary_elems;
            ret->length = length;
        }
    }
    lib_ams::_db.trace.n_copyin += ret != NULL;
    return ret;
}

// TRUE when SHM's messages reach its hook as a private copy (CopyIn): this process is a module,
// and another process for which UntrustedQ holds writes SHM.  A user or ext process acts only
// with its own principal's rights, so it reads a peer's ring in place (an ams_bridge chain).
static bool CopyInQ(lib_ams::FShm &shm) {
    ams::ProcId writer = lib_ams::LaneWriter(shm);
    return !lib_ams::UntrustedQ(lib_ams::_db.proc_id) && writer != lib_ams::_db.proc_id && lib_ams::UntrustedQ(writer);
}

// Return the message the handler receives for SHM's current message: the board payload
// that a board reference names, the message itself otherwise, or NULL for none.
// A ring that an untrusted process writes to a module (CopyInQ) hands over a private copy
// (CopyIn), and only to a hook of its own: the process's full dispatch (FDb.h_amsmsg) takes
// every message type a module may send, so a ring an untrusted process writes and that is
// bound to it delivers nothing (n_untrusted_refuse).  Every other ring hands the message in
// place.
static ams::MsgHeader *CurPayload(lib_ams::FShm &shm) {
    ams::MsgHeader *ret = NULL;
    if (!CopyInQ(shm)) {
        ams::BoardrefMsg *boardref = ams::BoardrefMsg_Castdown(*shm.c_cur_msg);
        ret = boardref ? lib_ams::BoardResolve(shm,*boardref) : shm.c_cur_msg;
        if (!ret) {
            lib_ams::_db.trace.n_board_badref++;
        }
    } else if ((void*)shm.h_amsmsg == (void*)lib_ams::_db.h_amsmsg) {
        lib_ams::_db.trace.n_untrusted_refuse++;
    } else {
        ret = CopyIn(shm);
        if (!ret) {
            lib_ams::_db.trace.n_board_badref++;
        }
    }
    return ret;
}

// Return the bytes SHM's current message costs a visit: a board reference costs the payload
// it names, read from the reference so that a message the visit leaves for the next one is
// resolved once; any other message costs the length PeekMsg checked.  The cost paces the
// visit and addresses nothing, so a writer that rewrites a reference's payload_length moves
// only its own quantum.
static u32 MsgCost(lib_ams::FShm &shm) {
    ams::BoardrefMsg *boardref = ams::BoardrefMsg_Castdown(*shm.c_cur_msg);
    return boardref ? boardref->payload_length : shm.cur_len;
}

// Give the LEN-byte message at the head of SHM back to its writer, and peek the
// next one into c_cur_msg.  Every reader of a ring consumes through here: the
// poll step after its handler, and a library that drains a ring of its own for
// an answer it waits on.  In signaled mode the writer is owed a wakeup once half
// the ring is free, because a writer woken for one message's room writes one
// message and parks again.
void lib_ams::ConsumeMsg(lib_ams::FShm &shm, u32 len) {
    lfence();
    shm.c_reader->offset = AddOffset(shm.c_reader->offset, len);
    shm.c_cur_msg = PeekMsg(shm);
    if (lib_ams::_db.signaled && HalfDrainedQ(shm)) {
        WakeWriter(shm);
    }
}

// Inline step, input band, every pass while the poll list holds a ring: read from each
// ring on cd_poll_read up to the slot's burst of messages within its visit quantum, call
// the ring's h_amsmsg hook on each message in place (a private copy when an untrusted process
// writes the ring, CurPayload), and write the reader's consume offset in the member slot.
// Every inbound ring of the process is on this one list.
//
// The offset advance is the whole write side: the writer's limit follows the slowest
// reader's offset, and BoardReap frees a board chunk once the lane's slowest offset
// passes its last reference.  An lfence between the hook and the offset store keeps
// an aarch64 core from publishing the offset while the hook's loads are pending.
//
// Arming: ShmOpen inserts the ring on a successful read open.  EndWrite re-inserts a
// loopback ring through UnparkReader.  A process that
// bridges rings re-inserts a bridge's inbound ring itself.  Disarming: a ring at eof with a drained backlog leaves for good; a
// ring this process writes itself leaves; in signaled mode an empty ring parks and
// leaves until a wakeup; ShmClose removes it.  Other rings rotate to the back.
//
// Quantum: one walk of the list (length sampled at entry).  A visit takes up to
// ams.Shmember.burst messages, default 10, while their payload bytes fit in
// ams.Shmember.quantum, default 1 MB; it reads both once per visit and always takes the
// first message.  The burst sets the visit for every lane up to 100 KB messages; the
// quantum bounds a visit on a lane of megabyte payloads to the larger of the quantum
// and the lane's largest message (`maxmsg`, or the largest board payload when the
// writer has a board).  The ring's creator writes FShm.quantum into each new slot, and
// `shm <slot> -update -burst:N -quantum:N` writes a slot on a running node.  A non-empty list
// sets next_loop to now, so the process spins; signaled mode removes the spin (see
// lib_ams.md).  A message the hook declines is retried by UnreadMsg: the one
// backpressure primitive a handler has.
//
// The hook may close the ring it runs on, which unmaps the header and takes the ring
// off the list mid-walk; a read through the ring after that touches unmapped memory.
// So the walk re-checks the list's length, and c_shmhdr after the hook and before the
// rotation; work added after the hook call keeps all three tests.
void lib_ams::cd_poll_read_Step() {
    int n=cd_poll_read_N();
    // A message handler can tear down a bridge conn, which removes shms from cd_poll_read
    // mid-walk, so re-check that the list is non-empty each iteration.
    for (int i=0; i<n && cd_poll_read_N()>0; i++) {
        lib_ams::FShm &shm = *cd_poll_read_First();
        _db.c_cur_shm=&shm;
        shm.c_cur_msg = PeekMsg(shm);
        if (shm.c_cur_msg) {
            // Another process may change the burst and quantum in this slot.  Read them once,
            // since a handler may close the ring mid-visit.
            u32 burst = shm.c_reader->burst;
            u64 quantum = shm.c_reader->quantum;
            u32 ntaken = 0;
            u64 taken = 0;
            u32 cost = MsgCost(shm);
            // The first message goes whatever its size and the burst, so a zero bound still drains.
            while (shm.c_cur_msg && (ntaken == 0 || (ntaken < burst && taken + cost <= quantum))) {
                // A board reference stands in the ring for the message it names, and the handler
                // receives the message.  The ring advances by the reference's own length.
                int len = int(shm.cur_len);
                ntaken++;
                taken += cost;
                ams::MsgHeader *payload = CurPayload(shm);
                // The trace prints a private copy as the hook receives it: the slot of an untrusted
                // writer may hold another length by now.
                ams::MsgHeader *traced = CopyInQ(shm) ? payload : shm.c_cur_msg;
                if (traced && algo_lib::LogcatOnQ(algo_lib_logcat_amsread)) {
                    TraceMsg(&algo_lib_logcat_amsread,shm,traced);
                }
                if (payload) {
                    h_amsmsg_Call(shm,*payload);
                }
                if (shm.c_shmhdr && shm.c_cur_msg) {
                    // The offset store gives the bytes back to the writer, after an lfence
                    // that orders the hook's loads first (ConsumeMsg).
                    lib_ams::ConsumeMsg(shm, len);
                } else {
                    shm.c_cur_msg = NULL;
                }
                if (shm.c_cur_msg) {
                    cost = MsgCost(shm);
                }
            }
            if (shm.c_shmhdr) {
                cd_poll_read_RotateFirst();
            }
        } else if (shm.c_shmhdr->eof) {
            // The peek loaded woff before this eof load, so a last message can land between
            // them: the ring is drained only when a peek after eof also finds it empty.
            lfence();
            if (PeekMsg(shm)) {
                cd_poll_read_RotateFirst();
            } else {
                // Stop polling for good, and stop waiting on the FIFO only that writer would have woken.
                algo::Refurbish(shm.wakefifo_reader);
                cd_poll_read_RemoveFirst();
            }
        } else if (write_Get(shm.flags)) {
            // Remove the reader from the poll loop when this process is the writer, since no
            // unsolicited message can show up.
            cd_poll_read_RemoveFirst();
        } else if (lib_ams::_db.signaled) {
            // Park this ring as its own empty poll finds it.  ParkReader re-checks under a barrier,
            // which defends against a wakeup lost between the peek and the store.
            if (ParkReader(shm)) {
                cd_poll_read_RemoveFirst();
            } else {
                cd_poll_read_RotateFirst();
            }
        } else {
            cd_poll_read_RotateFirst();
        }
        _db.c_cur_shm=NULL;
    }
}


// Return member slot I of SHM, or NULL past the live member count or the table size
// that ShmMap read once.  The writer may raise the live count, so the mapped size
// keeps the slot inside the table.
ams::Shmember *lib_ams::shmember_Find(lib_ams::FShm &shm, int i) {
    ams::Shmember *ret=NULL;
    if (u32(i) < shm.c_shmhdr->n_shmember && u32(i) < shm.max_shmember) {
        ret = ((ams::Shmember*)(shm.c_shmhdr+1)) + i;
    }
    return ret;
}

void lib_ams::shm_c_shmember_curs_Next(shm_c_shmember_curs &curs) {
    curs.index++;
}

void lib_ams::shm_c_shmember_curs_Reset(shm_c_shmember_curs &curs, lib_ams::FShm &parent) {
    curs.shm = &parent;
    curs.index = 0;
    curs.limit = curs.shm->c_shmhdr ? u32_Min(curs.shm->c_shmhdr->n_shmember, curs.shm->max_shmember) : 0;
}

bool lib_ams::shm_c_shmember_curs_ValidQ(shm_c_shmember_curs &curs) {
    return curs.index < curs.limit;
}

ams::Shmember& lib_ams::shm_c_shmember_curs_Access(shm_c_shmember_curs &curs) {
    return *shmember_Find(*curs.shm,curs.index);
}
