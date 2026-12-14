// Copyright (C) 2025-2026 AlgoX2 Corp
// Copyright (C) 2023-2024 AlgoRND
// Copyright (C) 2020-2023 Astra
// Copyright (C) 2013-2019 NYSE | Intercontinental Exchange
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
// Source: cpp/lib/algo/file.cpp -- File functions
//
// read/write instead of sendfile(), which failed at random.

#include "include/algo.h"

#ifndef WIN32
#include <fcntl.h>// fallocate, posix_fallocate
#include <fnmatch.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <limits.h>// OPEN_MAX
#include <sys/statvfs.h>
#include <sys/syscall.h>
#include <sched.h>
#endif

#ifdef WIN32
#include <aclapi.h>
#endif

// -----------------------------------------------------------------------------

inline char *ToCstr(char *to, const strptr &x) {
    memcpy(to,x.elems,x.n_elems);
    to[x.n_elems]=0;
    return to;
}

// function to convert strptr X to a nul-terminated char*
// uses alloca
#define TOCSTR(x) ToCstr((char*)alloca((x).n_elems+1),(x))

// -----------------------------------------------------------------------------

#if defined(__MACH__) || __FreeBSD__>0 || defined(__CYGWIN__) || defined(WIN32)
// replacement for missing lseek64
static i64 lseek64(int fd, i64 off, int whence) {
#ifdef WIN32
    return _lseeki64(fd,off,whence);
#else
    return lseek(fd,off,whence);
#endif
}
#endif

// -----------------------------------------------------------------------------

// Copy file FROM to file TO, creating the file if necessary
// with mode MODE.
// Throw exception on failure.
void algo::CopyFileX(strptr from, strptr to, int mode) {
    algo_lib::FFildes in;
    in.fd = OpenRead(from, algo_FileFlags__throw);
    algo_lib::FFildes out;
    // make sure to supply O_TRUNC.
    out.fd = Fildes(open(TOCSTR(to), O_WRONLY | O_CREAT | O_TRUNC, mode));
    (void)algo_lib::fildes_XrefMaybe(in);
    (void)algo_lib::fildes_XrefMaybe(out);
    errno_vrfy(ValidQ(out.fd),tempstr()<< "open ["<<to<<"]");
    char buf[4096];
    ssize_t nread;
    do {
        nread = read(in.fd.value, buf, sizeof(buf));
        errno_vrfy(nread >=0, "read");
        if (nread) errno_vrfy(write(out.fd.value, buf, nread)==nread, "write");
    } while (nread != 0);
}

// -----------------------------------------------------------------------------

// Read all bytes from IN_FD and copy them to OUT_FD, using read/write.
// Return success status.
bool algo::CopyFd(Fildes in_fd, Fildes out_fd) NOTHROW {
    char buf[4096];
    ssize_t nread;
    bool success = true;
    (void)SeekFile(in_fd, 0);
    do {
        nread = read(in_fd.value, buf, sizeof(buf));
        success = success && nread >=0;// -1 = error, 0=eof
        if (nread>0) {
            success = success && write(out_fd.value, buf, nread)==nread;
        }
    } while (nread > 0 && success);
    return success;
}

// -----------------------------------------------------------------------------

// Test whether FNAME refers to a valid filesystem entity (file, directory, or special file)
// If FNAME is a soft link, then TRUE is returned even if the link points to
// a non-existent location.
bool algo::FileObjectExistsQ(strptr fname) NOTHROW {
    StatStruct fst;
    return 0==lstat(TOCSTR(fname), &fst);
}

// -----------------------------------------------------------------------------

// Test whether PATH is an existing directory
bool algo::DirectoryQ(strptr path) NOTHROW {
    StatStruct fst;
    return 0==stat(TOCSTR(path), &fst) && S_ISDIR(fst.st_mode);
}

// -----------------------------------------------------------------------------

// Test whether directory PATH grants search (execute) permission to the real user id.
// Read permission is a separate bit and is not consulted.
bool algo::DirSearchableQ(strptr path) NOTHROW {
    return 0==access(TOCSTR(path), X_OK);
}

// -----------------------------------------------------------------------------

// Test whether PATH is a mount point: a filesystem is mounted there, so PATH's device id differs
// from its parent's.  PATH may end in a separator, which is stripped before taking the parent.
bool algo::MountpointQ(strptr path) NOTHROW {
    StatStruct fst;
    StatStruct pst;
    strptr dir = path;
    while (elems_N(dir) > 1 && algo_lib::DirSepQ(dir[elems_N(dir)-1])) {
        dir = FirstN(dir, elems_N(dir)-1);
    }
    strptr parent = GetDirName(dir);
    bool ret = 0==stat(TOCSTR(path), &fst) && 0==stat(TOCSTR(parent), &pst) && fst.st_dev != pst.st_dev;
    return ret;
}

// -----------------------------------------------------------------------------

// Read the filesystem PATH resolves on: fill TOTAL, USED and AVAIL (unprivileged) in bytes, and
// return the errno, 0 when it answered.  TOTAL stays zero for a filesystem reporting no blocks.
// The call waits for the device, tens of seconds on a failing one, so no bounded pass may make it.
int algo::ReadVolSpace(strptr path, u64 &total, u64 &used, u64 &avail) NOTHROW {
    int ret = ENOSYS;
#ifndef WIN32
    struct statvfs vfs;
    memset(&vfs, 0, sizeof(vfs));
    ret = statvfs(TOCSTR(path), &vfs) == 0 ? 0 : errno;
    if (ret == 0 && vfs.f_blocks > 0) {
        // f_blocks, f_bfree and f_bavail are counted in f_frsize (fragment)
        // units, not f_bsize
        total = u64(vfs.f_blocks) * vfs.f_frsize;
        used = u64(vfs.f_blocks - vfs.f_bfree) * vfs.f_frsize;
        avail = u64(vfs.f_bavail) * vfs.f_frsize;
    }
#endif
    return ret;
}

// -----------------------------------------------------------------------------

// Test if F refers to an existing regular file (i.e. not a special file or directory)
bool algo::FileQ(strptr fname) NOTHROW {
    StatStruct fst;
    int rc = stat(TOCSTR(fname), &fst);
    return rc==0 && S_ISREG(fst.st_mode);
}

// -----------------------------------------------------------------------------

// Test if FNAME refers to a path that can be opened and read as a stream of bytes:
// a regular file, a FIFO/socket, a character/block device, or a /dev/fd/N pipe
// produced by bash <(...) process substitution. Returns false for directories
// and for paths that don't exist.
bool algo::FileLikeQ(strptr fname) NOTHROW {
    StatStruct fst;
    return 0==stat(TOCSTR(fname), &fst) && !S_ISDIR(fst.st_mode);
}

// -----------------------------------------------------------------------------

// Wrapper for c library realpath function.
// On Windows: read path and expand all soft links along the way; Also eat ..'s.
tempstr algo::GetFullPath(strptr path) NOTHROW {
    tempstr ret;
#ifdef WIN32
    tempstr link;
    tempstr newlink;
    while (path.n_elems) {
        strptr nextcomp = Pathcomp(path,"/LL");
        path=Pathcomp(path,"/LR");
        if (nextcomp == "..") {
            ret.ch_n = TRevFind(ret, '/').beg;
        } else if (nextcomp != "") {
            ret << algo::MaybeDirSep << nextcomp;
            newlink = algo::ReadLink(ret);
            if (newlink != "") {
                if (AbsolutePathQ(newlink)) {
                    ret = newlink;
                } else {
                    if (path.n_elems) {
                        newlink << algo::MaybeDirSep << path;
                    }
                    link = newlink;
                    path = link;
                    ret.ch_n = TRevFind(ret, '/').beg;
                }
            }
        }
    }
#else
    char buf[PATH_MAX];
    if (NULL != realpath(TOCSTR(path),buf)) {
        ret << strptr(buf);
    }
#endif
    return ret;
}

// -----------------------------------------------------------------------------

// Return the real path of PATH, taken relative to the current directory unless
// absolute, whether or not the file exists (realpath -m).  The walk goes one
// component at a time, as the kernel's does: a link is followed to its target, a
// dangling one included; .. takes the parent of the path resolved so far; a component
// that does not exist is kept as named.  A check of a file about to be created (a
// write's scope, the rules of its path) needs this, since GetFullPath answers empty
// for it.  Return empty past 40 links, the kernel's bound, as a link loop has.
tempstr algo::GetFullPathMissing(strptr path) NOTHROW {
    algo::cstring rest(StartsWithQ(path, "/") ? tempstr(path) : DirFileJoin(GetCurDir(), path));
    algo::cstring ret;
    algo::cstring cand;
    int nlink = 0;
    while (ch_N(rest) > 0 && nlink <= 40) {
        tempstr name(Pathcomp(rest, "/LL"));
        tempstr tail(Pathcomp(rest, "/LR"));
        ch_RemoveAll(rest);
        rest << tail;
        if (name == "" || name == ".") {
        } else if (name == "..") {
            tempstr up(Pathcomp(ret, "/RL"));
            ch_RemoveAll(ret);
            ret << up;
        } else {
            ch_RemoveAll(cand);
            cand << ret << "/" << name;
            tempstr link(ReadLink(cand));
            if (link != "") {
                nlink++;
                tempstr next;
                next << link << "/" << rest;
                ch_RemoveAll(rest);
                rest << next;
                if (StartsWithQ(link, "/")) {
                    ch_RemoveAll(ret);
                }
            } else {
                ch_RemoveAll(ret);
                ret << cand;
            }
        }
    }
    tempstr out;
    if (nlink <= 40) {
        out << (ch_N(ret) > 0 ? strptr(ret) : strptr("/"));
    }
    return out;
}

// -----------------------------------------------------------------------------

// Delete file F.
// Return success code.
bool algo::DeleteFile(strptr f) NOTHROW {
    bool ret = elems_N(f) > 0;
    tempstr fname(f);
    // Dubious work-around for Windows: files created read-only cannot be deleted.
#ifdef WIN32
    (void)SetFileAttributes(Zeroterm(fname), FILE_ATTRIBUTE_NORMAL);
#endif
    ret = ret && unlink(Zeroterm(fname)) == 0;
    return ret;
}

// -----------------------------------------------------------------------------

// Remove everything up to and including the last slash in A,
// and return that. This is equivalent to Pathcomp(A,"/RR");
strptr algo::StripDirName(strptr a) NOTHROW {
    int i = elems_N(a);
    for ( ; i>0 && !algo_lib::DirSepQ(a[i-1]); i--) {
    }
    return RestFrom(a,i);
}

// -----------------------------------------------------------------------------

// Strip last slash and everything after it in A,
// and return that. This is equivalent to Pathcomp(A,"/RL");
strptr algo::GetDirName(strptr a) NOTHROW {
    int i=elems_N(a);
    for (; i>0 && !algo_lib::DirSepQ(a[i-1]); i--) {
    }
    return FirstN(a,i);
}

// -----------------------------------------------------------------------------

// Recursively create directory S and all of its components with mode MODE.
// Throw on failure when DO_THROW, else return success.
// TODO: test on windows
bool algo::CreateDirRecurse(strptr s, bool do_throw DFLTVAL(true), u32 mode DFLTVAL(0755)) {
    if (!elems_N(s))           return false;
    if (DirectoryQ(s)) return true;
    strptr base = StripDirComponent(s);
    if (elems_N(base) && !CreateDirRecurse(base, do_throw, mode)) return false;
    bool ok = mkdir(TOCSTR(s),mode)==0;
    ok     |= errno == EEXIST;
    errno_vrfy(!do_throw || ok,tempstr()<< "create dir ["<<s<<"]");
    return ok;
}

// -----------------------------------------------------------------------------

// Strip last component of a path.
// If the path ends in a slash, the slash is stripped as well.
// So, StripDirComponent("abcde/d/") -> abcde/
// So, StripDirComponent("abcde/d") -> abcde/
strptr algo::StripDirComponent(strptr a) NOTHROW {
    int len = elems_N(a);
    while (len>0 && algo_lib::DirSepQ(a[len-1])) len--;
    int i=len;
    for (; i>0 && !algo_lib::DirSepQ(a[i-1]); i--) {}
    return FirstN(a,i);
}

// -----------------------------------------------------------------------------

// Combine paths A and B, placing a slash in the middle if necessary.
// If B is already an absolute pathname, just return that.
tempstr algo::DirFileJoin(strptr a, strptr b) NOTHROW {
    tempstr result;
    if (elems_N(a)>0 && !AbsolutePathQ(b)) {
        result<<a;
        result<<MaybeDirSep;
    }
    result<<b;
    return result;
}

// -----------------------------------------------------------------------------

// Remove pathname A with any extension stripped.
// StripExt("abcd/e.txt") -> "abcd/e"
// StripExt("abcd/e.txt/f") -> "abcd/e/f"
strptr algo::StripExt(strptr a) NOTHROW {
    for (int i=elems_N(a)-1; i>=0; i--) {
        if (algo_lib::DirSepQ(a[i])) {
            return a;
        }
        if (a[i]=='.') {
            return FirstN(a,i);
        }
    }
    return a;
}

// -----------------------------------------------------------------------------

// Return extension of pathname A, including the dot.
// GetFileExt("abcd/e.txt") -> ".txt"
// GetFileExt("abcd/e.txt/f") -> ""
// This function is equivalent to Pathcomp(A,"/RR.RR")
strptr algo::GetFileExt(strptr a) NOTHROW {
    for (int i=elems_N(a)-1; i>=0; i--) {
        if (algo_lib::DirSepQ(a[i])) {
            return strptr();
        }
        if (a[i]=='.') {
            return RestFrom(a,i);
        }
    }
    return strptr();
}

// -----------------------------------------------------------------------------

// Check if path PATH is an absolute pathname, meaning that it starts with / or ~
// On windows, a second character : (e.g. c:\blah) also marks an absolute path.
bool algo::AbsolutePathQ(strptr path) NOTHROW {
    bool ret = elems_N(path) > 0 && (path[0]=='/' || path[0]=='~');
#ifdef WIN32
    ret = ret || (elems_N(path) > 1 && (path[1]==':'));
#endif
    return ret;
}

// -----------------------------------------------------------------------------

// Replace extension in pathname A with string B.
tempstr algo::ReplaceExt(strptr a, strptr b) NOTHROW {
    tempstr result;
    result<<StripExt(a);
    result<<StripDirName(b);
    return result;
}

// -----------------------------------------------------------------------------

// Return current directory name.
tempstr algo::GetCurDir() NOTHROW {
    tempstr ret;
#ifdef __linux__
    char *p = get_current_dir_name();
    ret<<p;
    free(p);
#else
    char buf[BUFSIZ];
    ret << strptr(getcwd(buf,sizeof(buf)-1));
#endif
    return ret;
}

// -----------------------------------------------------------------------------

// Change current directory to DIR and return success status
// errno is set as witih chdir() call
bool algo::SetCurDir(strptr in_dir) NOTHROW {
    return chdir(TOCSTR(in_dir))==0;
}

// -----------------------------------------------------------------------------

// Calculate size of file referred to by FILENAME.
// If file is not found or an error occurs, 0 is returned.
i64 algo::GetFileSize(strptr filename) NOTHROW {
    i64 ret = 0;
    StatStruct s;
    if (stat(TOCSTR(filename),&s) == 0) {
        ret = s.st_size;
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Return size of file referred to by FD.
// On error, return zero.
i64 algo::GetFileSize(Fildes fd) NOTHROW {
    StatStruct buf;
    ZeroBytes(buf);
    (void)fstat(fd.value, &buf);
    return buf.st_size;
}

// -----------------------------------------------------------------------------

// Strip extension from PATH, then strip directory name from PATH,
// and return the remainder.
// c.d      -> c
// /a/b/c.d -> c
strptr algo::GetFileName(const strptr& path) NOTHROW {
    return StripDirName(StripExt(path));
}

// -----------------------------------------------------------------------------

// F  ("a.txt","b") -> "b.txt";
// F  ("a.txt","/b.jpg") -> "b.jpg.txt"
tempstr algo::ReplaceFileName(const strptr& a, const strptr& b) {
    tempstr str;
    str << GetDirName(a);
    str << MaybeDirSep;
    str << StripDirName(b) << GetFileExt(a);
    return str;
}

// -----------------------------------------------------------------------------

// Return modification time of file FILENAME
// If file is not found or is not accessible, return 0.
algo::UnTime algo::ModTime(strptr filename) {
    StatStruct S;
    UnTime ret;
    if (stat(TOCSTR(filename), &S)==0) {
        ret = ToUnTime(UnixTime(S.st_mtime));
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Return the modification time of ST to the nanosecond.
// Darwin names the field st_mtimespec, Linux st_mtim.
algo::UnTime algo::StatModTime(struct stat &st) {
#if defined(__MACH__)
    struct timespec ts = st.st_mtimespec;
#else
    struct timespec ts = st.st_mtim;
#endif
    return algo::UnTime(i64(ts.tv_sec) * 1000000000 + ts.tv_nsec);
}

// -----------------------------------------------------------------------------

// Set the access and modification times of file PATH to those of ST, to the
// nanosecond; return false and leave errno when the call failed.
// Darwin names the fields st_atimespec and st_mtimespec, Linux st_atim and st_mtim.
bool algo::SetFileTimeMaybe(strptr path, struct stat &st) {
#if defined(__MACH__)
    struct timespec times[2] = {st.st_atimespec, st.st_mtimespec};
#else
    struct timespec times[2] = {st.st_atim, st.st_mtim};
#endif
    return utimensat(AT_FDCWD, Zeroterm(tempstr(path)), times, 0) == 0;
}

// -----------------------------------------------------------------------------

// Rename FROM to TO only when TO does not exist, in one system call, so two
// processes racing to create TO never overwrite each other; return false and
// leave errno (EEXIST when TO exists).  Linux calls renameat2 with
// RENAME_NOREPLACE, Darwin renamex_np with RENAME_EXCL; elsewhere a hard link
// and an unlink of FROM give the same outcome, in two calls.
bool algo::RenameNoReplaceMaybe(strptr from, strptr to) {
    tempstr from_z(from);
    tempstr to_z(to);
#if defined(__linux__)
    bool ret = renameat2(AT_FDCWD, Zeroterm(from_z), AT_FDCWD, Zeroterm(to_z), RENAME_NOREPLACE) == 0;
#elif defined(__MACH__)
    bool ret = renamex_np(Zeroterm(from_z), Zeroterm(to_z), RENAME_EXCL) == 0;
#else
    bool ret = link(Zeroterm(from_z), Zeroterm(to_z)) == 0;
    ret = ret && unlink(Zeroterm(from_z)) == 0;
#endif
    return ret;
}

// -----------------------------------------------------------------------------

// Flush to the device every file and folder written on the file system that
// holds open file FD; return false and leave errno when it failed.  Linux
// calls syncfs, one flush for the whole file system; elsewhere sync flushes
// every file system.
bool algo::SyncFsMaybe(algo::Fildes fd) {
#if defined(__linux__)
    bool ret = syncfs(fd.value) == 0;
#else
    (void)fd;
    sync();
    bool ret = true;
#endif
    return ret;
}

// -----------------------------------------------------------------------------

// Remove directory.
// Return TRUE if operaiton succeeds
// The function will fail if the directory is not empty. For that case,
// use RemDirRecurse.
bool algo::RemDir(strptr name) {
    bool ok = rmdir(TOCSTR(name))==0;
    return ok;
}

// -----------------------------------------------------------------------------

// Destroy directory NAME, and any subdirectories.
// If REMOVE_TOPMOST is specified, delete the directory as well,
// (otherwise, only the contents are deleted).
// If filesystem entry exists and is NOT a directory, return true.
bool algo::RemDirRecurse(strptr name, bool remove_topmost) {
    bool ret = true;
    if (DirectoryQ(name)) {
        ind_beg(Dir_curs,E, DirFileJoin(name,"*")) {
            if( E.is_dir ){
                RemDirRecurse(E.pathname, true);
            } else {
                (void)algo::DeleteFile(E.pathname);
            }
        }ind_end;
        if (remove_topmost) {
            RemDir(name);
        }
    }
    return ret;
}

// -----------------------------------------------------------------------------

// User-defined cleanup trigger for dir_handle field of ctype:algo.DirEntry
void algo::dir_handle_Cleanup(algo::DirEntry &dir_entry) {
    if (dir_entry.dir_handle) {
        closedir(dir_entry.dir_handle);
    }
}

// -----------------------------------------------------------------------------

// User-defined cleanup trigger fildes field of ctype:algo_lib.FLockfile
// With KEEP set, the file survives: the flock alone was the lock, and its content stays as a
// record.  The mtime is refreshed on release, so a reader can judge how long ago the holder let go.
void algo_lib::fildes_Cleanup(algo_lib::FLockfile &lockfile) {
    if (ValidQ(lockfile.fildes.fd)) {
        if (lockfile.keep) {
            (void)futimens(lockfile.fildes.fd.value, NULL);
        }
        // unlink while the lock holds, so a waiter that takes the lock next finds the name gone
        // and reopens it (LockFileInit); an unlink after the unlock would delete the file a
        // waiter had just locked.  Only a holder deletes the file.
        if (!lockfile.keep) {
            unlink(Zeroterm(lockfile.filename));
        }
        (void)flock(lockfile.fildes.fd.value, LOCK_UN);
        algo::Refurbish(lockfile.fildes);
    }
}

// -----------------------------------------------------------------------------

// On Windows, open() ignores POSIX permissions and inherits them from the parent, so clear the
// ACL and set the owner, group and world permissions.  Best effort: exits silently on any error.
#ifdef WIN32
static void WinChmod644(char *filename) {
    // get owner and group
    PSID owner(NULL);
    PSID group(NULL);
    PSECURITY_DESCRIPTOR sd(NULL); // used as storage for owner and group SID
    if (GetNamedSecurityInfo(filename, SE_FILE_OBJECT,
                             OWNER_SECURITY_INFORMATION | GROUP_SECURITY_INFORMATION,
                             &owner, &group, NULL, NULL, &sd)!=ERROR_SUCCESS && sd) {
        LocalFree(sd);
        sd = NULL;
        owner = NULL;
        group = NULL;
    }

    // create new ACL
    PACL acl(NULL);
    if (owner && group) {
        // create explicit access for owner
        EXPLICIT_ACCESS ea[3];
        ZeroMemory(&ea,sizeof ea);
        // owner
        ea[0].grfAccessPermissions = STANDARD_RIGHTS_ALL | GENERIC_READ | GENERIC_WRITE;
        ea[0].grfAccessMode = SET_ACCESS;
        ea[0].grfInheritance = NO_INHERITANCE;
        BuildTrusteeWithSid(&ea[0].Trustee,owner);
        // group
        ea[1].grfAccessPermissions = GENERIC_READ;
        ea[1].grfAccessMode = SET_ACCESS;
        ea[1].grfInheritance = NO_INHERITANCE;
        BuildTrusteeWithSid(&ea[1].Trustee,group);
        // world
        ea[2].grfAccessPermissions = GENERIC_READ;
        ea[2].grfAccessMode = SET_ACCESS;
        ea[2].grfInheritance = NO_INHERITANCE;
        BuildTrusteeWithName(&ea[2].Trustee,"Everyone");

        if (SetEntriesInAcl(_array_count(ea),ea,NULL,&acl)!=ERROR_SUCCESS && acl) {
            LocalFree(acl);
            acl = NULL;
        }
    }

    // apply ACL
    if (acl) {
        SetNamedSecurityInfo(filename, SE_FILE_OBJECT,
                             DACL_SECURITY_INFORMATION | PROTECTED_DACL_SECURITY_INFORMATION,
                             NULL, NULL, acl, NULL);
    }

    // cleanup
    if (acl) {
        LocalFree(acl);
    }
    if (sd) {
        LocalFree(sd);
    }
}
#endif

// -----------------------------------------------------------------------------

// Open file FILENAME with flags FLAGS, return resulting file descriptor
// Possible flags:
// write   -> open file for writing, create file if missing
//  if write is specified, and append is not, then file is truncated upon opening
// append  -> open file in append mode (automatically sets 'write' flag)
//  in append mode the file is opened O_APPEND, so every write lands at its end
// read    -> open flag in read-only mode
// _throw  -> throw exception if an error occurs
// NOTE: on NFS, O_APPEND is not atomic between clients, so two hosts appending to
//   one file can overwrite each other.
algo::Fildes algo::OpenFile(const strptr& filename, algo::FileFlags flags) {
    tempstr fn;
    fn<<filename;
    int os_flags = 0;
    // append implies write
    if (append_Get(flags)) {
        write_Set(flags, true);
    }
    if (append_Get(flags)) {
        os_flags = O_APPEND | O_RDWR | O_CREAT;
    } else if (write_Get(flags) && read_Get(flags)) { // read+write = no truncate
        os_flags = O_RDWR | O_CREAT;
    } else if (write_Get(flags)) { // write = truncate
        os_flags = O_RDWR | O_CREAT | O_TRUNC;
    } else if (read_Get(flags)) {
        os_flags = O_RDONLY;
    }
#ifdef WIN32
    // windows: prevent interpretation of file contents!:
    (void)_set_fmode(_O_BINARY);
    if (linear_Get(flags)) {
        os_flags |= O_SEQUENTIAL;
    }
    os_flags |= _O_BINARY;
    // if (algo::temp_Get(flags)) {
    //     os_flags |= _O_TEMPORARY;
    // }
    // O_TMPFILE makes an anonymous file in the directory the path names, so it is ignored here.

    // O_EXCL tells whether the file was newly created, which the win ACL needs.
    if ((os_flags & O_CREAT)) {
        os_flags |= O_EXCL;
    }
#endif
    Fildes fd(open(Zeroterm(fn), os_flags, 0644));
#ifdef WIN32
    if (!ValidQ(fd) && (os_flags & O_EXCL)) {
        // drop O_EXCL and reopen file
        os_flags &= ~int(O_EXCL);
        fd = Fildes(open(Zeroterm(fn), os_flags, 0644));
    }
#endif
    if (!ValidQ(fd) && printerr_Get(flags)) {
        prerr("open ["<<filename<<"]: "<<strerror(errno));
    }
    errno_vrfy(ValidQ(fd) || !(_throw_Get(flags))
               ,tempstr()<< "open ["<<filename<<"]");
#ifdef WIN32
    if (ValidQ(fd) && (os_flags & O_EXCL)) {
        // file was created, apply ACL
        WinChmod644(Zeroterm(fn));
    }
#endif
    if (ValidQ(fd) && append_Get(flags)) {
        (void)SeekFile(fd,GetFileSize(fd));
    }
    return fd;
}

// -----------------------------------------------------------------------------

// Write BYTES to file FD; throw on error.  A non-blocking FD may fail.
void algo::WriteFileX(Fildes fd, memptr bytes) {
    while (bytes.n_elems) {
        int n=write(fd.value, bytes.elems, bytes.n_elems);
        errno_vrfy(n>0, "write()");
        bytes = RestFrom(bytes, n);
    }
}

// -----------------------------------------------------------------------------

// Set file position of FD to OFF
// Return success status
bool algo::SeekFile(Fildes fd, i64 off) {
    bool ok = lseek64(fd.value, off, SEEK_SET) == (i64)off;
    return ok;
}

// -----------------------------------------------------------------------------

// Return current file position on FD; only the offset is returned, with no error code.
i64 algo::GetPos(Fildes fd) {
    return lseek64(fd.value, 0, SEEK_CUR);
}

// -----------------------------------------------------------------------------

// Truncate file indicated by FD to size SIZE.
// Return success status
// TODO: Test on windows
bool algo::TruncateFile(Fildes fd, i64 size) {
    return ftruncate(fd.value, size)==0;
}

// -----------------------------------------------------------------------------

// Allocate LEN bytes of backing store for file FD from OFFSET so no later store can fail for lack
// of space; return 0 or the error number.  MODE is a fallocate mode (KEEP_SIZE keeps the length).
// An EINTR is retried, and the range is taken a megabyte at a time so each retry moves forward,
// because a tmpfs gives back everything an interrupted call took.  The answer is about space
// alone: a signal never surfaces as an error.
int algo::AllocateFileSpace(algo::Fildes fd, int mode, i64 offset, i64 len) {
    i64 piece = i64(1) << 20;
    i64 done = 0;
    int err = 0;
    while (err == 0 && done < len) {
        i64 n = i64_Min(piece, len - done);
        int rc = mode == 0
            ? posix_fallocate(fd.value, off_t(offset + done), off_t(n))
            : (fallocate(fd.value, mode, off_t(offset + done), off_t(n)) == 0 ? 0 : errno);
        if (rc == 0) {
            done += n;
        } else if (rc != EINTR) {
            err = rc;
        }
    }
    return err;
}

// -----------------------------------------------------------------------------

// Append the bytes of FD to OUT until a read returns no bytes, and return 0.  A partial read
// is no end of file (a /proc file returns one), and a read that a signal interrupts (EINTR)
// is made again.  Return the error number of a failed read (EAGAIN for a drained non-blocking
// FD), or EFBIG once OUT holds more than MAX_N bytes; OUT keeps the bytes read before.
int algo::ReadToEnd(algo::Fildes fd, cstring &out, i64 max_n) {
    char buf[4096];
    int err = 0;
    ssize_t nread = -1;
    while (err == 0 && nread != 0) {
        nread = read(fd.value, buf, sizeof(buf));
        if (nread > 0) {
            out << strptr(buf, i32(nread));
        }
        if (nread < 0 && errno != EINTR) {
            err = errno;
        } else if (ch_N(out) > max_n) {
            err = EFBIG;
        }
    }
    return err;
}

// -----------------------------------------------------------------------------

// Create a pipe whose two ends already carry FLAGS, as Linux's pipe2 does.
// FD receives the read end, then the write end.  Return 0, or -1 with errno set and
// no descriptor left open.
// Darwin's pipe2 exists only from macOS 27, and a build whose SDK declares it with a
// lower deployment target refuses an unguarded call, so Darwin takes pipe then fcntl.
// That leaves a window where a forking thread hands the child the write end, which
// holds the reader open so a read never sees eof; the window shrinks to the two fcntl
// calls below.  FLAGS takes O_CLOEXEC and O_NONBLOCK on both ends; any other bit fails
// with EINVAL, because a dropped flag reopens the window.
int algo::Pipe2(int fd[2], int flags) {
#if defined(__MACH__)
    int ret = -1;
    int fdflags = (flags & O_CLOEXEC) != 0 ? FD_CLOEXEC : 0;
    int stflags = flags & O_NONBLOCK;
    if ((flags & ~(O_CLOEXEC | O_NONBLOCK)) != 0) {
        errno = EINVAL;
    } else if (pipe(fd) == 0) {
        ret = 0;
        for (int i = 0; i < 2 && ret == 0; i++) {
            if (fcntl(fd[i], F_SETFD, fdflags) == -1) {
                ret = -1;
            } else if (stflags != 0 && fcntl(fd[i], F_SETFL, stflags) == -1) {
                ret = -1;
            }
        }
        if (ret == -1) {
            int err = errno;
            (void)close(fd[0]);
            (void)close(fd[1]);
            errno = err;
        }
    }
    return ret;
#else
    return pipe2(fd, flags);
#endif
}

// -----------------------------------------------------------------------------

// Return every byte of file FNAME, zero bytes included, or an empty string when
// the file cannot be opened (FLAGS with algo_FileFlags__throw throws instead).
// Read until a read returns no bytes, so a pipe or /proc file reads whole.
const tempstr algo::FileToBytes(const strptr& fname, algo::FileFlags flags DFLTVAL(algo::FileFlags())) {
    algo_lib::FFildes fd;
    tempstr ret;
    fd.fd = OpenRead(fname,flags);
    if (ValidQ(fd.fd)) {
        errno = ReadToEnd(fd.fd, ret, INT_MAX);
        errno_vrfy(errno == 0 || !(flags & algo_FileFlags__throw),tempstr()<< "read "<<fname);
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Return the text of file FNAME: its bytes (see FileToBytes) up to the first zero byte.
// A /proc file is zero-terminated or zero-separated; a data file is read with FileToBytes.
// Todo: test on windows
const tempstr algo::FileToString(const strptr& fname, algo::FileFlags flags DFLTVAL(algo::FileFlags())) {
    tempstr ret(FileToBytes(fname, flags));
    ret.ch_n = ch_FindFirst(ret,0).beg;
    return ret;
}

// -----------------------------------------------------------------------------

// Read all bytes from IN_FD as a string; NUL characters appear in the string.
// A non-blocking IN_FD ends at the first EAGAIN, and an error returns the data read before it.
// TODO: add option to sanitize string
const tempstr algo::FdToString(Fildes in_fd) NOTHROW {
    // ignore result, file may not support it
    (void)SeekFile(in_fd, 0);
    tempstr resp_body;
    (void)ReadToEnd(in_fd, resp_body, INT_MAX);
    resp_body << eol;
    return resp_body;
}

// -----------------------------------------------------------------------------

static i64 GetMode(char *fname, int dflt) {
    StatStruct st;
    algo::ZeroBytes(st);
    int rc=stat(fname,&st);
    return rc==-1 ? dflt : st.st_mode;
}

// -----------------------------------------------------------------------------

algo::Fildes algo::CreateReplacementFile(cstring &oldfname, cstring &newfname, int dfltmode) {
    ch_RemoveAll(newfname);
    newfname << oldfname << "-XXXXXX";
    mode_t old_mask = umask(033);
    algo::Fildes fd(mkstemp((char*)Zeroterm(newfname)));
    (void)umask(old_mask);
    if (ValidQ(fd)) {
        // mkstemp creates a file with mode 0600 --
        // preserve old file's mode or use 0644
        (void)fchmod(fd.value,GetMode((char*)Zeroterm(oldfname),dfltmode));
    }
    return fd;
}

// -----------------------------------------------------------------------------

// Atomically UPDATE file FILENAME with STR through a tempfile when its contents differ, which
// makes a new inode.  Throw nothing; check errno.  New files get mode DFLTMODE, replaced files keep theirs.
// With CHECK_SAME false the file is always replaced, so its modification time moves.
bool algo::SafeStringToFile(const strptr& str, const strptr& filename, int dfltmode, bool check_same DFLTVAL(true)){
    bool ok = true;
    bool attempt_write=false;
    if (!ch_N(filename)) {
        errno = EINVAL;
        ok = false;
    } else if (!check_same) {
        attempt_write = true;
    } else {
        algo_lib::MmapFile file;
        ok = MmapFile_Load(file, filename);// does not throw
        // if file does not exist, try to create it
        attempt_write = !ok || !(str == file.text);
    }
    if (attempt_write) {
        tempstr oldfile(filename);
        tempstr newfile;
        algo::Fildes fd = CreateReplacementFile(oldfile,newfile,dfltmode);
        bool created = ValidQ(fd);// the tempfile exists on disk only if mkstemp succeeded
        if (!created) {
            ok=false;
        } else {
            ok=WriteFile(fd, (u8*)str.elems, str.n_elems);// does not throw
            // A filesystem may report the write error from close(), as NFS and quota mounts do, so the
            // close joins the write in deciding whether STR reached disk.  The close runs unconditionally.
            int closerc = close(fd.value);
            ok = ok && closerc==0;
        }
        bool target_gone = false;// the target itself was unlinked before the rename
        if (ok) {
#ifdef WIN32
            // Windows cannot rename onto an existing file, so unlink the target first; the tempfile
            // then holds the only copy.
            target_gone = unlink(Zeroterm(oldfile))==0;
#endif
            ok=rename(Zeroterm(newfile),Zeroterm(oldfile))==0;
        }
        if (!ok && created && !target_gone) {
            // a failed write or rename leaves the tempfile beside the target, so remove it, unless the
            // target was already unlinked, when the tempfile is the only copy and is kept for recovery
            int savederr=errno;
            unlink(Zeroterm(newfile));
            errno=savederr;// ignore unlink error -- previous error is what counts
        }
        if (ok) {
            algo_lib::_db.stringtofile_nwrite++;// count the completed write; readers derive files-modified counts from this
        }
    }
    return ok;
}

// -----------------------------------------------------------------------------

bool algo::SafeStringToFile(const strptr& str, const strptr& filename) {
    return SafeStringToFile(str,filename,0644);
}

// -----------------------------------------------------------------------------

// Report a file operation that failed with errno: print TAG to stderr, naming FILE, the decoded
// errno, and COMMENT.  The caller decides how the failure affects the run.
void algo::PrerrFileFail(algo::strptr tag, algo::strptr file, algo::strptr comment) {
    prerr(tag
          <<Keyval("file",file)
          <<Keyval("err",algo::FromErrno(errno))
          <<Keyval("comment",comment));
}

// -----------------------------------------------------------------------------

// Save STR to file FNAME, rewriting only when the contents differ.  A failed write is reported
// to stderr under TAG with COMMENT; return success.  DFLTMODE is the mode of a new file.
bool algo::SaveFile(algo::strptr str, algo::strptr fname, algo::strptr tag, algo::strptr comment, int dfltmode DFLTVAL(0644)) {
    bool ok = SafeStringToFile(str,fname,dfltmode);
    if (!ok) {
        PrerrFileFail(tag,fname,comment);
    }
    return ok;
}

// -----------------------------------------------------------------------------

// Save STR to file FNAME as SaveFile does, but replace the file even when it holds STR.
// Use it where something else reads the modification time of FNAME.
bool algo::SaveFileFresh(algo::strptr str, algo::strptr fname, algo::strptr tag, algo::strptr comment, int dfltmode DFLTVAL(0644)) {
    bool ok = SafeStringToFile(str,fname,dfltmode,false);
    if (!ok) {
        PrerrFileFail(tag,fname,comment);
    }
    return ok;
}

// -----------------------------------------------------------------------------

// Replace contents of file FILENAME with string STR.
// If CHECK_SAME is specified, first compare contents and do not perform a write
// if the contents are the same.
// FLAGS may specify algo_FileFlags__throw, in which case an exception is thrown on error
bool algo::StringToFile(const strptr& str, const strptr& filename, algo::FileFlags flags DFLTVAL(algo_FileFlags__throw), bool check_same DFLTVAL(true)){
    bool dowrite = elems_N(filename)>0;
    if (dowrite && check_same) {
        algo_lib::MmapFile file;
        bool ok = MmapFile_Load(file, filename);// does not throw
        dowrite = !ok || !(str == file.text);// compare
    }
    if (dowrite) {
        algo_lib::FFildes fildes;
        fildes.fd = OpenWrite(filename,flags); // file is automatically truncated
        bool write_ok=WriteFile(fildes.fd, (u8*)str.elems, str.n_elems);// does not throw
        errno_vrfy(!(flags & algo_FileFlags__throw) || write_ok, "write");
    }
    return dowrite;
}

// -----------------------------------------------------------------------------

algo::Fildes algo::OpenWrite(const strptr& filename, algo::FileFlags flags DFLTVAL(algo::FileFlags())) {
    write_Set(flags, true);
    return OpenFile(filename,flags);
}

// -----------------------------------------------------------------------------

algo::Fildes algo::OpenRead(const strptr& filename, algo::FileFlags flags DFLTVAL(algo::FileFlags())) {
    read_Set(flags, true);
    return OpenFile(filename,flags);
}

// -----------------------------------------------------------------------------

// Write NWRITE bytes starting at START to file descriptor FILDES until all are written or an
// error occurs; a non-blocking FILDES is spun on.  Return true if all bytes were written.
bool algo::WriteFile(algo::Fildes fildes, u8 *start, i64 nwrite) {
    bool ok = true;
    while (nwrite > 0 && ok) {
        i64 nwritten = write(fildes.value, start, nwrite);
        if (nwritten<0) {
            ok = errno==EAGAIN; // spin
        } else {// >=0
            nwrite -= nwritten;
            start += nwritten;
        }
    }
    return ok;
}

// -----------------------------------------------------------------------------

void algo::Dir_curs_Next(Dir_curs &curs) NOTHROW {
    (void)curs;
    do {
        algo::DirEntry &E = curs.E;
        struct dirent *dir_ent = readdir(curs.E.dir_handle);
        curs.E.eof     = dir_ent == NULL;
        bool match = false;
        if (!E.eof) {
            E.filename = strptr(dir_ent->d_name);
            E.pathname.ch_n =  ch_N(E.dirname);
            E.pathname << algo::MaybeDirSep << E.filename;
            StatStruct st;
            if (0 == lstat(Zeroterm(E.pathname), &st)) {
                E.is_dir = S_ISDIR(st.st_mode) != 0;
                E.mode   = st.st_mode;
                // can we grab the nanosecs too?
                E.mtime  = ToUnTime(algo::UnixTime(st.st_mtime));
                E.ctime  = ToUnTime(algo::UnixTime(st.st_ctime));
                E.size   = st.st_size;
                match    = E.filename != "." && E.filename != ".."; // never pass these back to user
                match = match && fnmatch(Zeroterm(E.pattern), Zeroterm(E.filename), FNM_FILE_NAME)==0;
            }
        }
        E.match = match;
    } while (!curs.E.eof && !curs.E.match);
}

// -----------------------------------------------------------------------------

// Begin scanning files matching shell pattern PATTERN.
void algo::Dir_curs_Reset(Dir_curs &curs, strptr pattern) NOTHROW {
    strptr dirname = GetDirName(pattern);
    if (!elems_N(dirname)) {
        dirname =".";
    }
    strptr mask = StripDirName(pattern);
    curs.E.dirname     = dirname;
    // empty dirname == current directory
    if (!ch_N(curs.E.dirname)) {
        curs.E.dirname << "./";
    }
    curs.E.pathname    = curs.E.dirname;
    curs.E.pattern     = mask;
    curs.E.dir_handle  = opendir(Zeroterm(curs.E.dirname));
    curs.E.eof         = curs.E.dir_handle == NULL;
    if (curs.E.dir_handle) {
        Dir_curs_Next(curs);
    }
}

bool algo::Dir_curs_ValidQ(Dir_curs &curs) NOTHROW {
    return !curs.E.eof;
}

algo::DirEntry &algo::Dir_curs_Access(Dir_curs &curs) NOTHROW {
    return curs.E;
}

// -----------------------------------------------------------------------------

// Set blocking mode on file descriptor FD to BLOCKING
// Return result of FCNTL (0==success)
int algo::SetBlockingMode(Fildes fildes, bool blocking) NOTHROW {
    int ret = -1;
#ifdef WIN32
    // todo: move this to win32.cpp and implement fcntl
    HANDLE h = ValidQ(fildes) ? (HANDLE)_get_osfhandle(fildes.value) : NULL;
    if (h && GetFileType(h) == FILE_TYPE_PIPE) {
        DWORD flags = blocking ? PIPE_WAIT : PIPE_NOWAIT;
        if (SetNamedPipeHandleState(h, &flags, NULL, NULL)) {
            ret=0;
        }
    }
#else
    int flags = fcntl(fildes.value, F_GETFL);
    int fl    = blocking ? (flags & ~O_NONBLOCK) : (flags | O_NONBLOCK);
    ret = fcntl(fildes.value, F_SETFL, fl);
#endif
    return ret;
}

// -----------------------------------------------------------------------------

// If PATH is an existing path, leave it unchanged
// On Windows, If PATH.EXE is an existing path, return that
// Return true if file exists
bool algo_lib::TryExeSuffix(algo::cstring &path) {
    bool ret = FileQ(path);
#ifdef WIN32
    if (!ret && ReadLink(path)=="") {
        int n = path.ch_n;
        path << ".exe";
        ret = FileQ(path) && ReadLink(path)=="";
        if (!ret) {
            path.ch_n=n;
        }
    }
#endif
    return ret;
}

// -----------------------------------------------------------------------------

// Return the first file named FNAME in a directory of the PATH, in PATH order, or an
// empty string when no directory holds one.  A relative PATH entry yields a relative
// path, and the current directory is searched only where the PATH names it, as a
// shell's lookup of a command name does.  Use it to ask whether a program is installed.
tempstr algo_lib::PathSearch(strptr fname) {
    strptr path_first = ":LL";
    strptr path_rest  = ":LR";
#ifdef WIN32
    path_first = ";LL";
    path_rest  = ";LR";
#endif
    tempstr ret;
    for (strptr path=getenv(algo_lib::dev_envvar_PATH); path != ""; path = Pathcomp(path,path_rest)) {
        strptr left = Pathcomp(path,path_first);
        tempstr candidate(DirFileJoin(left,fname));
        if (algo_lib::TryExeSuffix(candidate)) {
            ret=candidate;
            break;
        }
    }
    return ret;
}

// Update FNAME to be a filename that can be passed to Unix exec call.
// An absolute FNAME is kept; a relative one names a file of the current directory when
// one exists, else the first file PathSearch finds, else it is kept.
void algo_lib::ResolveExecFname(algo::cstring &fname) {
    if (!AbsolutePathQ(fname)) {
        if (algo_lib::TryExeSuffix(fname)) {
            // all good
        } else {
            tempstr found(algo_lib::PathSearch(fname));
            if (ch_N(found) > 0) {
                fname = found;
            }
        }
    }
}

// -----------------------------------------------------------------------------

// Read soft link PATH and return its target as written; empty when PATH is no link.
// GetFullPath resolves a link fully.
tempstr algo::ReadLink(strptr path) {
    tempstr ret;
    char buf[4096];
    int n=readlink(TOCSTR(path),buf,sizeof(buf));
    if (n>0) {
        ret << strptr(buf,n);
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Close every descriptor above stderr but KEEP, leaving an exec'd program its
// three standard streams and nothing else.  Call this in the child, after the
// fork and before the exec.  A KEEP of -1 keeps none; a child keeps the pipe it
// reports a failed exec through, which closes at the exec itself.
//
// A command that inherits a descriptor holds what the descriptor holds for as
// long as it runs, without knowing it: a listening socket keeps its port
// bound, an unlinked file keeps its blocks, a lock keeps its holder alive.  A
// gateway's port outliving the gateway and reappearing as "address already in
// use" under an unrelated process name is this leak read from the far end.
// The child inherits whatever the parent had open, so the close belongs in one
// place rather than at each parent that happens to hold something.
//
// close_range does it in one syscall and skips no descriptor; walking the
// table one close at a time stops at the first hole unless it is bounded by
// the limit instead, which is what a kernel without the syscall gets.
void algo_lib::CloseInheritedFd(int keep DFLTVAL(-1)) {
    int rc = -1;
#ifdef SYS_close_range
    // the range below KEEP, then the range above it
    rc = keep > 3 ? int(syscall(SYS_close_range, 3, unsigned(keep - 1), 0)) : 0;
    if (rc == 0) {
        rc = int(syscall(SYS_close_range, keep >= 3 ? unsigned(keep + 1) : 3U, ~0U, 0));
    }
#endif
    if (rc == -1) {
        struct rlimit rlim;
        u64 nfd = getrlimit(RLIMIT_NOFILE, &rlim) == 0 ? u64(rlim.rlim_cur) : 1024;
        for (u64 i = 3; i < nfd && i < 65536; i++) {
            if (int(i) != keep) {
                (void)close(int(i));
            }
        }
    }
}

// -----------------------------------------------------------------------------

// Raise this process's soft limit on open descriptors to its hard limit, and return the soft
// limit in force.  Call it once at start from a process that holds a descriptor per resource.
// Darwin stops at OPEN_MAX.
u64 algo_lib::RaiseFdLimit() {
    struct rlimit rlim;
    u64 ret = 0;
    if (getrlimit(RLIMIT_NOFILE, &rlim) == 0) {
        rlim_t want = rlim.rlim_max;
#ifdef OPEN_MAX
        want = want < rlim_t(OPEN_MAX) ? want : rlim_t(OPEN_MAX);
#endif
        if (want > rlim.rlim_cur) {
            struct rlimit raised = rlim;
            raised.rlim_cur = want;
            if (setrlimit(RLIMIT_NOFILE, &raised) == 0) {
                rlim = raised;
            }
        }
        ret = u64(rlim.rlim_cur);
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Cores this process may run on: the affinity mask, falling back to the machine's online
// count where the kernel refuses it.  A container or cpuset narrows what lscpu reports.
i32 algo::GetNcore() {
    i32 ret = 0;
#ifdef __linux__
    cpu_set_t set;
    CPU_ZERO(&set);
    if (sched_getaffinity(0, sizeof(set), &set) == 0) {
        ret = i32(CPU_COUNT(&set));
    }
#endif
    if (ret <= 0) {
        long online = sysconf(_SC_NPROCESSORS_ONLN);
        ret = online > 0 ? i32(online) : 1;
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Return how many jobs a tool runs at once on a machine of NCPU CPUs that many users
// share: 4 for each tier of CPUs NCPU fills completely, the tiers taking 8, 16, 32, ...
// CPUs, each twice the last, and never fewer than 4.  8 CPUs give 4, 24 give 8, 56 give 12.
i32 algo::GetSharedJobs(i32 ncpu) {
    i32 ntier = 0;
    i64 tier = 8;
    i64 filled = tier;
    while (filled <= ncpu) {
        ntier++;
        tier *= 2;
        filled += tier;
    }
    return i32_Max(4, 4 * ntier);
}

// -----------------------------------------------------------------------------

// Return the target of the /proc link PATH, such as /proc/<pid>/exe or /proc/<pid>/cwd,
// or empty when it cannot be read.  A file or directory removed while a process holds it
// makes the kernel read the link as "<path> (deleted)"; the answer is the path.
tempstr algo::ReadProcLink(strptr path) {
    tempstr ret(ReadLink(path));
    strptr suffix(" (deleted)");
    if (EndsWithQ(ret, suffix)) {
        ret=tempstr(FirstN(strptr(ret), ch_N(ret) - ch_N(suffix)));
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Return the path of GNU timeout, for a process that narrows PATH to the system's directories:
// /usr/bin/timeout on Linux, Homebrew coreutils' gtimeout on macOS, which has none; else
// "timeout", which PATH resolves.
tempstr algo::GnuTimeoutPath() {
    tempstr ret("timeout");
    ind_beg(algo::Word_curs, path, "/usr/bin/timeout /opt/homebrew/bin/gtimeout /usr/local/bin/gtimeout") {
        if (ret == "timeout" && algo::FileQ(path)) {
            ret = path;
        }
    }ind_end;
    return ret;
}

// -----------------------------------------------------------------------------

// Return the path of the binary this process is running, symlinks resolved; empty only where
// the kernel refuses to say.  Linux reads /proc/self/exe, Darwin resolves _NSGetExecutablePath,
// and argv[0] is the last resort.  A binary installed over the running one makes the Linux link
// read "<path> (deleted)"; the answer is the path, which names the binary installed there now.
tempstr algo::GetExePath() {
    tempstr ret;
#ifdef __MACH__
    char buf[4096];
    u32 size=sizeof(buf);
    if (_NSGetExecutablePath(buf,&size)==0) {
        ret=GetFullPath(strptr(buf,strlen(buf)));
    }
#else
    ret=ReadProcLink("/proc/self/exe");
#endif
    if (ch_N(ret)==0 && algo_lib::_db.argv) {
        ret=algo_lib::_db.argv[0];
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Return the license that the header of the file at PATH names on a "License: <license>" line
// after the comment leader within its first twenty lines, or the empty string.  A line with a
// letter, digit or underscore before "License:" is prose and names none.
tempstr algo::GetHeaderLicense(strptr path) {
    tempstr ret;
    int nline = 0;
    ind_beg(algo::FileLine_curs, line, path) {
        int pos = algo::FindStr(line, "License: ");
        bool header = pos >= 0;
        for (int i = 0; header && i < pos; i++) {
            header = !algo_lib::IdentCharQ(line[i]);
        }
        if (header) {
            ret = algo::Trimmed(algo::ch_RestFrom(line, pos + 9));
        }
        nline++;
        if (header || nline == 20) {
            break;
        }
    }ind_end;
    return ret;
}
