// Copyright (C) 2026 AlgoX2 Corp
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
// Target: gcache (exe) -- Compiler cache
// Exceptions: yes
// Source: cpp/gcache/gcache.cpp
//
// The compiler cache: wrap one compile, key it by the preprocessing command and text, serve
// the object from the cache or compile and publish it, and administer the cache directory.
// A coverage key adds the working directory, so a coverage entry serves the checkout that
// wrote it and a bare object entry serves every checkout.
// The exit code is a sum: the wrapped compiler's status, plus one for each failure that keeps
// the run from delivering its object, so neither hides the other.  A failed publish costs the
// next build a miss and is a gcache.warning; a failed restore is a gcache.error.
// An entry is a hit only when it is a regular file with bytes in it, and a publish skips an
// object of no bytes, because a hit writes nothing back.
//

#include "include/algo.h"
#include "include/gcache.h"

//------------------------------------------------------------------------------

static bool Flock(Fildes fd, int flags) {
    return  ValidQ(fd) && flock(fd.value,flags)==0;
}

// -----------------------------------------------------------------------------

// SIGALRM action of FlockWait: the signal exists only to interrupt the blocking flock.
static void FlockWaitAlarm(int) {
}

// Take lock FLAGS (LOCK_SH or LOCK_EX) on FD, blocking for up to TIMEOUT_SEC seconds,
// and return true when the lock is held.  A one-shot timer interrupts the wait: its
// SIGALRM action has no SA_RESTART, so flock returns EINTR.  The kernel releases a
// flock when its holder exits, so a holder that is killed ends the wait at once.  The
// previous SIGALRM action and timer are back in place at the return.
static bool FlockWait(Fildes fd, int flags, int timeout_sec) {
    struct sigaction act;
    memset(&act,0,sizeof(act));
    act.sa_handler = FlockWaitAlarm;
    sigemptyset(&act.sa_mask);
    struct sigaction oldact;
    struct itimerval timer;
    memset(&timer,0,sizeof(timer));
    timer.it_value.tv_sec = timeout_sec;
    struct itimerval oldtimer;
    bool ok = ValidQ(fd);
    if (ok) {
        ok = sigaction(SIGALRM,&act,&oldact)==0;
    }
    if (ok) {
        ok = setitimer(ITIMER_REAL,&timer,&oldtimer)==0;
        if (ok) {
            ok = flock(fd.value,flags)==0;
            int err = errno;
            (void)setitimer(ITIMER_REAL,&oldtimer,NULL);
            errno = err;
        }
        (void)sigaction(SIGALRM,&oldact,NULL);
    }
    return ok;
}

// -----------------------------------------------------------------------------

static void ShowStats(algo::strptr dir) {
    prlog("cache directory: " <<dir);
    prlog("# files: "<<SysEval(tempstr()<<"find "<<dir<<" -type f | wc -l",FailokQ(true)));
    SysCmd(tempstr()<<"du -sh "<<dir);
}

// -----------------------------------------------------------------------------

// Give the file open as FD, named PATH for the report, the mode WANT when it holds
// another, and return false when the mode could not be set.  A file of another user
// is no failure.  The mode changes through FD, so a name swapped after the open
// changes nothing.
static bool ShareFd(int fd, strptr path, u32 want) {
    struct stat st;
    bool ok = fstat(fd, &st) == 0;
    if (ok && (st.st_mode & 07777) != want) {
        ok = fchmod(fd, want) == 0 || errno == EPERM;
    }
    if (!ok) {
        algo::PrerrFileFail("gcache.error", path, "cache mode could not be set");
    }
    return ok;
}

// -----------------------------------------------------------------------------

// Give entry NAME of directory DFD, named PATH for the report, the mode gcache writes
// when it is a directory or a regular file whose mode ST differs, and return false
// when the mode could not be set.  fchmodat changes no link, so a name another job
// swaps for a link after fstatat changes nothing; nor does a name that vanished or
// belongs to another user count as a failure.  A mode with no read bit is fixed too.
static bool ShareEntry(int dfd, strptr name, strptr path, struct stat &st) {
    u32 want = S_ISDIR(st.st_mode) ? 02775 : 0664;
    bool ok = (st.st_mode & 07777) == want;
    if (!ok) {
        ok = fchmodat(dfd, Zeroterm(tempstr(name)), want, AT_SYMLINK_NOFOLLOW) == 0
            || errno == ENOENT || errno == EPERM || errno == EOPNOTSUPP;
    }
    if (!ok) {
        algo::PrerrFileFail("gcache.error", path, "cache mode could not be set");
    }
    return ok;
}

// -----------------------------------------------------------------------------

// Give directory DFD, named PATH, and every name below it the mode gcache writes:
// 2775 for a directory, 0664 for a file.  Return false when a mode could not be set.
// The walk reaches each entry relative to its parent's descriptor, sets its mode with
// fchmodat, which changes no link, and descends through an open that follows no link,
// so a concurrent job that swaps a directory for a link changes none of its target.
// Links are left alone; a name that vanished or that this user may not open is no failure.
static bool ShareTree(int dfd, strptr path) {
    bool ok = ShareFd(dfd, path, 02775);
    DIR *dir = fdopendir(dup(dfd));
    struct dirent *ent = dir ? readdir(dir) : NULL;
    while (ent) {
        strptr name(ent->d_name);
        struct stat st;
        bool want = name != "." && name != ".."
            && fstatat(dfd, ent->d_name, &st, AT_SYMLINK_NOFOLLOW) == 0
            && (S_ISDIR(st.st_mode) || S_ISREG(st.st_mode));
        if (want) {
            ok = ShareEntry(dfd, name, DirFileJoin(path, name), st) && ok;
        }
        algo_lib::FFildes sub;
        if (want && S_ISDIR(st.st_mode)) {
            sub.fd.value = openat(dfd, ent->d_name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
        }
        if (ValidQ(sub.fd)) {
            ok = ShareTree(sub.fd.value, DirFileJoin(path, name)) && ok;
        }
        ent = readdir(dir);
    }
    if (dir) {
        closedir(dir);
    }
    return ok;
}

// -----------------------------------------------------------------------------

// Set the cache directory up as the command line asks and resolve _db.dir.
// -install creates, marks and shares -dir and implies -enable; -enable links
// .gcache to it; -disable removes the link.  A failed step is reported once as a
// gcache.error and reaches the exit code, and a bad -dir leaves a working link.
// -install refuses a -dir that is a link.
void gcache::ManageCacheDir() {
    tempstr linkfile(".gcache");
    bool ok = true;
    if (_db.cmdline.disable) {
        // A link that is already gone is the state -disable asks for; any other failure is
        // reported.
        if (!DeleteFile(linkfile) && errno != ENOENT) {
            algo::PrerrFileFail("gcache.error",linkfile,"cache link could not be removed");
            ok = false;
        }
    }
    if (_db.cmdline.install) {
        _db.cmdline.enable=true;
        prlog("setting up gcache...");
        algo::CreateDirRecurse(_db.cmdline.dir, false, 0775);
        // A -dir that another account planted as a link gets no mark and no mode, and
        // enables nothing, so the checkout keeps its link.
        algo_lib::FFildes top;
        top.fd.value = open(Zeroterm(_db.cmdline.dir), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
        if (!ValidQ(top.fd)) {
            algo::PrerrFileFail("gcache.error", _db.cmdline.dir, "cache directory could not be opened; a -dir that is a link is refused");
            ok = false;
            _db.cmdline.enable = false;
        } else {
            ok = algo::SaveFile(".",DirFileJoin(_db.cmdline.dir,".keep"),"gcache.error","cache directory marker could not be written");
        }
        if (ok) {
            // Group writable, with the group inherited below, over the files this user owns.
            // The walk sets a mode only where it differs, because every CI job runs -install.
            ok = ShareTree(top.fd.value, _db.cmdline.dir);
        }
    }
    if (_db.cmdline.enable) {
        if (DirectoryQ(_db.cmdline.dir)) {
            DeleteFile(linkfile);// replace the soft link; a failure here is reported by the symlink that follows
            if (symlink(Zeroterm(_db.cmdline.dir),Zeroterm(linkfile)) != 0) {
                algo::PrerrFileFail("gcache.error",linkfile,"cache link could not be created");
                ok = false;
            }
        } else if (!_db.cmdline.install) {
            // under -install, the marker write has already reported the
            // directory that could not be created
            prlog("cache directory "<<_db.cmdline.dir<<" doesn't exist. try with -install option");
            ok = false;
        }
    }
    if (_db.cmdline.install && ok) {
        prlog("done");
    }
    algo_lib::_db.exit_code += !ok;
    tempstr linktarget = ReadLink(linkfile);
    if (_db.cmdline.stats) {
        // display stats for the enabled cache
        if (DirectoryQ(linktarget)) {
            ShowStats(tempstr()<<linkfile<<"/");
        } else if (DirectoryQ(_db.cmdline.dir)) {
            prlog("gcache is not enabled. displaying stats for "<<_db.cmdline.dir);
            ShowStats(_db.cmdline.dir);
        }
    }
    _db.dir = GetFullPath(ch_N(linktarget)?linktarget:linkfile);
    if (!DirectoryQ(_db.dir)) {
        ch_RemoveAll(_db.dir);
    }
}

//------------------------------------------------------------------------------

// Walk the cache under DIR: delete each entry older than DEL_THRESH (every entry when it is
// zero), count entries newer than ACCESS_THRESH as recent, and enter the rest in bh_cachefile
// for EvictToBudget.  SUBDIR is false at the cache's top, whose files (the log, gc.time)
// are no entries.  A held precompiled header is kept.  No directory is deleted: a compile
// makes its entry's directory (CachedFile) before it compiles and publishes into it after.
void gcache::RemoveOldFilesRecurse(strptr dir, algo::UnTime del_thresh, algo::UnTime access_thresh, bool subdir DFLTVAL(false)) {
    ind_beg(algo::Dir_curs,E,DirFileJoin(dir,"*")) {
        if (E.is_dir) {
            RemoveOldFilesRecurse(E.pathname, del_thresh, access_thresh,true);
        } else if (subdir) {
            strptr name = Pathcomp(E.pathname,".LL");
            cstring lock = tempstr() << name << ".lock";
            algo_lib::FFildes lockfd;
            if (name == E.pathname || !ValidQ(lockfd.fd = OpenRead(lock)) || Flock(lockfd.fd,LOCK_EX|LOCK_NB)) {
                _db.cleanreport.n_cachefile++;
                if (!del_thresh.value || E.mtime < del_thresh) {
                    _db.cleanreport.n_cachefile_del++;
                    (void)algo::DeleteFile(E.pathname);
                } else {
                    _db.cleanreport.n_cachefile_recent += E.mtime >= access_thresh;
                    _db.cleanreport.new_cachesize_mb += E.size;// count bytes, later will divide
                    gcache::FCachefile &cachefile = cachefile_Alloc();
                    cachefile.pathname = E.pathname;
                    cachefile.mtime = E.mtime;
                    cachefile.size = E.size;
                    (void)cachefile_XrefMaybe(cachefile);// enters bh_cachefile (ordered by last use)
                }
            }
        }
    }ind_end;
}

// -----------------------------------------------------------------------------

// Make the file at PATH in the cache group-writable, whatever the umask.  Only a user
// who may write a file can refresh its time, which the cleanup reads.
static void ShareFile(strptr path) {
    (void)chmod(Zeroterm(tempstr(path)), 0664);
}

// -----------------------------------------------------------------------------

// Remove log entries older than THRESH
void gcache::CleanLog(algo::UnTime thresh) {
    algo_lib::FFildes out;
    tempstr temp;
    out.fd=CreateReplacementFile(_db.logfname,temp,0644);
    ind_beg(algo::FileLine_curs,line,_db.logfname) {
        report::gcache report;
        if (report::gcache_ReadStrptrMaybe(report,line)) {
            _db.cleanreport.n_logline++;
            if (report.starttime >= thresh) {
                // Refresh the times of the entry and its precompiled header through the path, which fails on
                // a gone entry; opening for write would recreate it empty.  gcache.EmptyEntry pins this.
                (void)utimensat(AT_FDCWD,Zeroterm(report.cached_file),NULL,0);
                (void)utimensat(AT_FDCWD,Zeroterm(report.pch_file),NULL,0);
                WriteFileX(out.fd,strptr_ToMemptr(tempstr()<<report<<eol));
            } else {
                _db.cleanreport.n_logline_del++;
            }
        }
    }ind_end;
    if (rename(Zeroterm(temp),Zeroterm(_db.logfname)) != 0) {
        // The old log stands, so one pruning is lost and the next cleanup repeats it.
        algo::PrerrFileFail("gcache.warning",_db.logfname,"log file could not be rewritten; the old log stands");
        DeleteFile(temp);
    } else {
        ShareFile(_db.logfname);
    }
}

//------------------------------------------------------------------------------

// Delete cache files, oldest last-use first, until the cache fits the -maxmb budget.
// The age pass does not bound bytes.  The mtime ranks last use, because CleanLog
// refreshed every file the access log saw used within two days.
static void EvictToBudget() {
    i64 budget = gcache::_db.cmdline.maxmb * i64(1024*1024);
    while (gcache::_db.cleanreport.new_cachesize_mb > budget && !gcache::bh_cachefile_EmptyQ()) {
        gcache::FCachefile &cachefile = *gcache::bh_cachefile_RemoveFirst();
        (void)algo::DeleteFile(cachefile.pathname);
        gcache::_db.cleanreport.new_cachesize_mb -= cachefile.size;
        gcache::_db.cleanreport.n_cachefile_evict++;
    }
}

//------------------------------------------------------------------------------

// cache administration
void gcache::Clean() {
    if (ch_N(_db.dir)) {
        algo::UnTime gc_thresh = _db.report.starttime - algo::UnDiffHMS(1*24,0,0);
        algo::UnTime log_thresh = _db.report.starttime - algo::UnDiffHMS(2*24,0,0);
        algo::UnTime file_thresh = _db.cmdline.clean ? algo::UnTime() :_db.report.starttime - algo::UnDiffHMS(7*24,0,0);
        cstring gctime_file = DirFileJoin(_db.dir,"gc.time");
        bool requested = _db.cmdline.clean || _db.cmdline.gc;
        if (requested || algo::ModTime(gctime_file) < gc_thresh) {
            (void)close(OpenWrite(gctime_file).value);// update gc.time modification time
            ShareFile(gctime_file);
            CleanLog(log_thresh);
            RemoveOldFilesRecurse(_db.dir,file_thresh,log_thresh);
            EvictToBudget();
            _db.cleanreport.new_cachesize_mb /= 1024*1024;
        }
        // don't print cleanreport if the garbage collection
        // was triggered in the middle of a build (i.e. not requested by a command-line flag)
        if (requested) {
            prlog(_db.cleanreport);
        }
    }
}

// -----------------------------------------------------------------------------

static bool SourceQ(strptr fname) {
    strptr ext=GetFileExt(fname);
    return !StartsWithQ(fname,"-") && (ext==".h" || ext==".hpp" || ext==".cpp" || ext==".c" || ext==".c++"|| ext==".cc");
}

// Whether ARG is an option whose next argument names a header the preprocessor reads
// before the source (-include <header>), an argument that is never the source.
static bool HeaderOptQ(strptr arg) {
    return arg == "-include" || arg == "-imacros";
}

//------------------------------------------------------------------------------

// Derive the .gcno notes path of a compile whose object file is O_TARGET.  gcc
// replaces the object's extension, or appends one when there is none, and the name
// follows the output name even for `-c -o h.h.gch`.  gcache.CoverageFlag pins x.obj,
// foo and h.h.gch.
static tempstr GcnoSibling(strptr o_target) {
    tempstr ret;
    ret << StripExt(o_target) << ".gcno";
    return ret;
}

//------------------------------------------------------------------------------

// Clear the path of cache entry CACHE_FNAME of anything a publish cannot replace.  A
// rename cannot replace the directory that an old per-file format left there, and
// the key would miss on every build.
static void DropStaleEntry(strptr cache_fname) {
    if (DirectoryQ(cache_fname)) {
        RemDirRecurse(cache_fname, true);
    }
}

//------------------------------------------------------------------------------

// Publish a --coverage compile's object O_FNAME and notes GCNO_FNAME as one cache
// file CACHE_FNAME: an 8-byte offset to the .gcno, the .o bytes, then the .gcno bytes.
// One atomic rename keeps the pair consistent, and a half that reads as empty is
// reported and not stored.
static void FilesToBlob(strptr o_fname, strptr gcno_fname, const strptr &cache_fname) {
    algo_lib::MmapFile o_file;
    algo_lib::MmapFile gcno_file;
    bool o_ok = MmapFile_Load(o_file, o_fname) && o_file.text.n_elems > 0;
    bool gcno_ok = FileQ(gcno_fname) && MmapFile_Load(gcno_file, gcno_fname) && gcno_file.text.n_elems > 0;
    if (!o_ok || !gcno_ok) {
        prerr("gcache.warning"
              <<Keyval("o_file",o_fname)
              <<Keyval("gcno_file",gcno_fname)
              <<Keyval("comment","cache entry not published: a coverage entry needs both halves"));
    } else {
        u64 gcno_off = sizeof(gcno_off) + u64(o_file.text.n_elems);
        cstring blob;
        blob << strptr((char*)&gcno_off, sizeof(gcno_off));
        blob << o_file.text;
        blob << gcno_file.text;
        DropStaleEntry(cache_fname);
        // A failed publish costs the next build a miss and is reported; the compile still counts as
        // successful.  The entry is written fresh.
        if (algo::SaveFileFresh(blob, cache_fname, "gcache.warning", "cache entry could not be published", 0644)) {
            ShareFile(cache_fname);
        }
    }
}

//------------------------------------------------------------------------------

// Split a cached coverage blob read through FROM into the object O_FNAME and its
// .gcno sibling GCNO_FNAME.  Return false unless the bytes hold two non-empty halves,
// so the caller recompiles.
static bool BlobToFiles(algo::Fildes from, strptr o_fname, strptr gcno_fname) {
    bool ret = false;
    cstring blob;
    char buf[BUFSIZ];
    int size;
    while ((size = read(from.value, buf, sizeof buf)) > 0) {
        blob << strptr(buf, size);
    }
    u64 gcno_off = 0;
    if (size == 0 && ch_N(blob) >= int(sizeof(gcno_off))) {
        memcpy(&gcno_off, blob.ch_elems, sizeof(gcno_off));
    }
    // The offset must leave bytes on both sides, or the entry restores one half of a
    // pair.  Such an entry counts as a miss.
    if (gcno_off > sizeof(gcno_off) && gcno_off < u64(ch_N(blob))) {
        strptr o_bytes = ch_GetRegion(blob, sizeof(gcno_off), gcno_off - sizeof(gcno_off));
        strptr gcno_bytes = ch_GetRegion(blob, gcno_off, u64(ch_N(blob)) - gcno_off);
        // A failed restore fails the run, because a missing object breaks the link.  Write the notes
        // after the object, and remove an object that outlives a failed notes write.  Each half is
        // written fresh.  gcache.HitMtime pins this.
        bool o_ok = algo::SaveFileFresh(o_bytes, o_fname, "gcache.error", "cached object file could not be restored", 0644);
        bool gcno_ok = true;
        if (o_ok) {
            gcno_ok = algo::SaveFileFresh(gcno_bytes, gcno_fname, "gcache.error", "cached coverage notes could not be restored", 0644);
        }
        if (o_ok && !gcno_ok) {
            bool del_ok = DeleteFile(o_fname);
            if (!del_ok) {
                algo::PrerrFileFail("gcache.error", o_fname, "restored object file could not be removed after its notes write failed");
            }
        }
        if (!o_ok || !gcno_ok) {
            algo_lib::_db.exit_code += 1;
        }
        ret = true;
    }
    return ret;
}

//------------------------------------------------------------------------------

// Whether the cache entry held open on FD holds bytes a compile can be served from:
// a regular file that is not empty.  An empty file or a leftover directory would
// restore an object never written, and a hit does not republish.  gcache.EmptyEntry
// pins both.
static bool UsableEntryQ(algo::Fildes fd) {
    struct stat st;
    bool ret = ValidQ(fd) && fstat(fd.value,&st)==0 && S_ISREG(st.st_mode) && st.st_size > 0;
    return ret;
}

//------------------------------------------------------------------------------

// Whether the wrapped gcc invocation writes coverage notes next to its object.  It
// selects the cache format: a blob for a compile with notes and a bare object
// otherwise.  The notes-writing spellings are -ftest-coverage, --test-coverage,
// --coverage and -coverage; -fprofile-arcs writes none.  gcache.CoverageSpelling
// pins every one.
static bool CoverageQ() {
    bool ret = false;
    ind_beg(command::gcache_cmd_curs, arg, gcache::_db.cmdline) {
        ret = ret
            || arg == "--coverage"
            || arg == "-coverage"
            || arg == "-ftest-coverage"
            || arg == "--test-coverage";
    }ind_end;
    return ret;
}

//------------------------------------------------------------------------------

// Process command line
void gcache::ProcessCommandLine() {
    bool is_target(false);
    bool is_header(false);
    if (ch_N(_db.dir) && cmd_N(_db.cmdline) >=1) {
        ind_beg(command::gcache_cmd_curs,arg,_db.cmdline) {
            if (bool_Update(is_target,false)) {
                _db.target = arg;
            } else if (bool_Update(is_header,false)) {
                // the header of -include, which the source is not
            } else {
                _db.do_not_compile  |= arg == "-E";
                _db.do_not_assemble |= arg == "-S";
                _db.do_not_link     |= arg == "-c";
                is_target            = arg == "-o";
                is_header            = HeaderOptQ(arg);
                if (SourceQ(arg)) {
                    _db.report.source = arg;
                }
            }
        }ind_end;
    }
}

//------------------------------------------------------------------------------

// Name the language the compiler is to read this input as.  FROM is the original
// language, PRECOMP says the compile makes a precompiled header, and CPPOUT says the
// input is preprocessed.  The -x form works on clang, which refuses -fpreprocessed.
static tempstr ConvertLang(strptr from, bool precomp, bool cppout) {
    tempstr to(from);
    if (from == "c" || from == "c++") {
        if (precomp) {
            to << "-header";
        } else if (cppout) {
            // gcc spells the preprocessed form of c as cpp-output, with no c- in
            // front of it, and the preprocessed form of c++ as c++-cpp-output
            to = from == "c" ? "cpp-output" : "c++-cpp-output";
        }
    }
    return to;
}

//------------------------------------------------------------------------------

// Transform the compilation command.  The target suffix gives the phase: .ii replaces
// -c by -E, and .gch replaces -x lang by -x lang-header.  SOURCE, TARGET and FLAGS
// replace the source and target and add flags; the header of -include stays as given.
tempstr gcache::MakeCmd(strptr source DFLTVAL(""), strptr target DFLTVAL(""), strptr flags DFLTVAL("")) {
    tempstr cmd;
    algo::ListSep ls(" ");
    bool is_target(false);
    bool is_lang(false);
    bool is_header(false);
    bool preproc = EndsWithQ(target,".ii");
    bool precomp = EndsWithQ(target,".gch");
    // A .ii source means the preprocessor has already run.
    bool cppout = EndsWithQ(source,".ii");
    ind_beg(command::gcache_cmd_curs,arg,_db.cmdline) {
        tempstr new_arg;
        if (bool_Update(is_target,false)) {
            new_arg << (ch_N(target) ? target : arg);
        } else if (bool_Update(is_lang,false)) {
            new_arg << ConvertLang(arg,precomp,cppout);
        } else if (bool_Update(is_header,false)) {
            new_arg << arg;
        } else if (arg == "-c" && preproc) {
            new_arg << "-E";
        } else if (SourceQ(arg)) {
            new_arg << (ch_N(source) ? source : arg);
        } else {
            new_arg << arg;
            if (arg == "-o") {
                is_target = true;// expect target name
            } else if (arg == "-x") {
                is_lang = true;// expect lang
            } else if (HeaderOptQ(arg)) {
                is_header = true;// expect a header, kept as given
            }
        }
        cmd << ls << algo::strptr_ToBash(new_arg);
    }ind_end;
    if (ch_N(flags)) {
        cmd << ls << flags;
    }
    return cmd;
}

//------------------------------------------------------------------------------

// run specified cmd under bash, return exit code
int gcache::RunCmd(strptr cmd) {
    command::bash_proc bash;
    bash.cmd.c = cmd;
    int rc = bash_Exec(bash);
    // Decode the raw wait status: an exit code, or 128 plus the signal.  A child that
    // never started is 127, the shell's code for a command that did not run.
    return rc == -1 ? 127 : algo::WaitStatusToExitCode(rc);
}

//------------------------------------------------------------------------------

// Compute SHA1 digest from concatenation of str1 and str2
// return lowercase hex string
static tempstr Sha1(strptr str1, strptr str2) {
    Sha1Ctx sha1ctx;
    Update(sha1ctx,strptr_ToMemptr(str1));
    Update(sha1ctx,strptr_ToMemptr(str2));
    Finish(sha1ctx);
    return tempstr() << GetDigest(sha1ctx);
}

//------------------------------------------------------------------------------

// Compose cached file name from sha1 hash, making the two directories above it.  A
// directory made here gets 2775 at once, so another user sharing the cache can store
// an entry in it.
tempstr gcache::CachedFile(strptr sha1) {
    tempstr out;
    out = DirFileJoin(_db.dir,ch_FirstN(sha1,2));
    if (mkdir(Zeroterm(out), 0775) == 0) {
        (void)chmod(Zeroterm(out), 02775);
    }
    out = DirFileJoin(out,ch_GetRegion(sha1,2,2));
    if (mkdir(Zeroterm(out), 0775) == 0) {
        (void)chmod(Zeroterm(out), 02775);
    }
    out = DirFileJoin(out,sha1);
    return out;
}

//------------------------------------------------------------------------------

// The program the compile command names: the word itself when it holds a slash,
// else the first executable of that name on PATH, with links resolved.  Empty
// when there is none.
static tempstr CompilerPath() {
    tempstr ret;
    strptr name = cmd_qFind(gcache::_db.cmdline, 0);
    if (algo::FindChar(name, '/') != -1) {
        ret = name;
    } else {
        const char *path = getenv("PATH");
        ind_beg(algo::Sep_curs, dir, path ? path : "", ':') if (ret == "") {
            tempstr cand = algo::DirFileJoin(dir, name);
            if (access(Zeroterm(cand), X_OK) == 0) {
                ret = cand;
            }
        }ind_end;
    }
    char resolved[PATH_MAX];
    if (ret != "" && realpath(Zeroterm(ret), resolved)) {
        ret = resolved;
    }
    return ret;
}

// Return true when the compiler on the command line is clang, read from its
// predefined macros, because macOS installs clang as g++.  The answer is kept in the
// cache, keyed by the command's compiler name and the resolved program's path, size
// and time, and a failed probe keeps nothing.
static bool ProbeClang() {
    bool ret = false;
    if (cmd_N(gcache::_db.cmdline) >= 1) {
        tempstr compiler = CompilerPath();
        struct stat st;
        bool known = compiler != "" && stat(Zeroterm(compiler), &st) == 0;
        tempstr memo;
        if (known) {
            memo = gcache::CachedFile(Sha1(tempstr() << "compiler " << cmd_qFind(gcache::_db.cmdline, 0) << " " << compiler
                                           << " " << st.st_size << " " << st.st_mtime, ""));
        }
        tempstr answer = known ? tempstr() << algo::FileToString(memo, algo::FileFlags()) : tempstr();
        if (answer == "clang" || answer == "gcc") {
            ret = answer == "clang";
            (void)utimensat(AT_FDCWD,Zeroterm(memo),NULL,0);
        } else {
            tempstr probe;
            probe << algo::strptr_ToBash(cmd_qFind(gcache::_db.cmdline, 0)) << " -dM -E -x c++ /dev/null 2>/dev/null";
            tempstr macros = algo::SysEval(probe, algo::FailokQ(true), 1024*1024);
            ret = algo::FindStr(macros, "__clang__") != -1;
            // every C++ compiler predefines __cplusplus, so a probe whose output
            // lacks it never ran the compiler, and its answer is not kept
            if (known && algo::FindStr(macros, "__cplusplus") != -1) {
                if (algo::SafeStringToFile(ret ? "clang" : "gcc", memo)) {
                    ShareFile(memo);
                }
            }
        }
    }
    return ret;
}

//------------------------------------------------------------------------------

// Copy the contents of file descriptor FROM to file TO_FNAME through a temporary
// file renamed into place.  A failure deletes the temporary file.
bool gcache::FdToFile(algo::Fildes from, algo::cstring &to_fname) {
    bool ret = true;
    algo_lib::FFildes to;
    algo::tempstr temp;
    to.fd = CreateReplacementFile(to_fname,temp,0644);
    if (ValidQ(to.fd)) {
        bool ok =false;
#ifdef __linux__
        // try using in-kernel copy
        struct stat stat;
        errno_vrfy(fstat(from.value, &stat)==0,"fstat");
        ssize_t res= copy_file_range(from.value, NULL, to.fd.value, NULL, stat.st_size, 0);
        ok = res==stat.st_size;
        if (ok) {
            _db.report.copy_file_range=true;
        }
#endif
        // try the old-fashioned way
        if (!ok) {
            char buf[BUFSIZ];
            int size;
            while ((size = read(from.value,buf,sizeof buf)) > 0) {
                if (!(write(to.fd.value,buf,size) == size)) {
                    ret=false;
                    break;
                }
            }
            if (size!=0) {
                ret=false;// last read must be a zero-byte read
            }
        }
        if (ret) {
            // the cleanup deletes no directory, so a publish finds the one
            // CachedFile made before the compile
            ret = rename(Zeroterm(temp),Zeroterm(to_fname))==0;
        }
    } else {
        ret=false;
    }
    // The caller reports a failure, since it knows the cost: an error for the restore,
    // a warning for the publish.
    if (!ret) {
        DeleteFile(temp);
    }
    return ret;
}

//------------------------------------------------------------------------------

// Append report to log file
void gcache::Log() {
    if (ch_N(_db.dir) && cmd_N(_db.cmdline) > 0 && _db.cached != "") {
        algo_lib::FFildes logfile;
        logfile.fd=OpenWrite(DirFileJoin(_db.dir,"log.ssim"),algo_FileFlags_append);
        ShareFile(DirFileJoin(_db.dir,"log.ssim"));
        tempstr out;
        out<<_db.report<<eol;
        WriteFile(logfile.fd, (u8*)out.ch_elems, out.ch_n);
    }
}

// -----------------------------------------------------------------------------

void gcache::Report() {
    if (_db.cmdline.report) {
        prlog(_db.report);
    } else if (algo_lib::_db.cmdline.verbose) {
        verblog(_db.report);
    }
    if (_db.cmdline.hitrate && ch_N(_db.dir)) {
        int nrun=0;
        int nhit=0;
        int npchhit=0;
        ind_beg(algo::FileLine_curs,line,_db.logfname) {
            report::gcache report;
            if (report::gcache_ReadStrptrMaybe(report,line)) {
                if (report.starttime >= _db.cmdline.after) {
                    nrun++;
                    nhit+=report.hit;
                    npchhit+=report.pch_hit;
                }
            }
        }ind_end;
        report::gcache_hitrate rep;
        rep.hitrate = tempstr() << nhit*100/i32_Max(nrun,1)<<"%";
        rep.pch_hitrate = tempstr() << npchhit*100/i32_Max(nrun,1)<<"%";
        prlog(rep);
    }
}

//------------------------------------------------------------------------------

// Precompile the header of the preprocessed file.  It indexes the `# linenum
// filename flags` markers, and the directive `void __gcache_pragma_pch_preprocess();`
// marks a file eligible when no meaningful line precedes it, the latest such file
// winning.  The marker is a prototype that no file defines, because it passes the
// preprocessor as it is and may repeat, so any number of headers carry it.  It rewrites _db.preproc_file to read the precompiled header, which only
// gcc supports.  A header that fails to build leaves the file as it was.
// One compile builds a missing header under the exclusive lock of <sha1>.lock; a
// compile that finds the lock taken waits up to 120 s for a shared lock, which the
// builder's unlock or exit grants, then uses the header if the builder wrote it.
// Under -force the compile builds the header itself or goes without it.
void gcache::Pch() {
    FHeader &root = header_Alloc(); // entire preproc_file
    FHeader *cur = &root;
    FHeader *pch = NULL;
    int mlines(0); // C++ meaningful lines
    int line_begin(0);
    ind_beg(algo::Line_curs,line,_db.preproc_text) {
        int line_end = ind_curs(line).contents.index;
        algo::StringIter it(line);
        if (SkipChar(it,'#')) {
            u32 lineno(0);
            cstring file;
            u32 flag(0);
            bool ok = TryParseU32(it, lineno)
                && algo::cstring_ReadCmdarg(file,it.Ws(),true);
            while (ok && TryParseU32(it,flag)) {
                if (flag==1) {
                    FHeader *parent = cur;
                    cur = &header_Alloc();
                    cur->parent = parent;
                    cur->name = file;
                    cur->begin = line_begin;
                    cur->mlines_before = mlines;
                } else if (flag==2) {
                    cur->inner_end = line_begin;
                    cur->outer_end = line_end;
                    verblog(*cur);
                    cur = cur->parent;
                    if (!cur) {
                        pch = NULL;
                        break;
                    }
                }
            }
        } else {
            mlines += ch_N(Trimmed(line)) ? 1 : 0;
            if (SkipStrptr(it.Ws(),"void")
                && SkipStrptr(it.Ws(),"__gcache_pragma_pch_preprocess")
                && SkipChar(it.Ws(),'(')
                && SkipChar(it.Ws(),')')
                && SkipChar(it.Ws(),';')) {
                if (!cur->mlines_before) {
                    pch = cur;
                }
            }
        }
        line_begin = line_end;
    }ind_end;
    if (cur != &root) {
        prlog(cur);
        prerr(_db.preproc_file<<": gcache warning: File nesting problem");
        pch = NULL;
    }
    if (pch && pch != &root) {
        strptr  text   = ch_GetRegion(_db.preproc_text,pch->begin,pch->inner_end-pch->begin);
        // The key has no directory, since a header compiles to no object and names no
        // profile file.
        cstring sha1   = Sha1(MakeCmd(pch->name,tempstr()<<pch->name<<".gch"),text);
        cstring base   = CachedFile(sha1);
        // .hpp and not .h, because clang++ obeys the suffix and warns about a C header
        // when it reads a .h.
        cstring h      = tempstr() << base << ".hpp";
        cstring gch    = tempstr() << base << ".gch";
        cstring tmp    = tempstr() << base << ".tmp.gch";
        cstring lock   = tempstr() << base << ".lock";
        _db.lockfd.fd  = OpenWrite(lock);
        ShareFile(lock);
        // First try to acquire exclusive lock, build gch if does not exist.
        bool missing = !FileQ(gch);
        bool build = (missing || _db.cmdline.force) && Flock(_db.lockfd.fd,LOCK_EX|LOCK_NB);
        if (!build && missing && !_db.cmdline.force && ValidQ(_db.lockfd.fd)) {
            // Another compile holds the exclusive lock and builds the gch: wait for it to finish
            // or exit.  120 s lies well above a header's build time (4-40 s).
            if (!FlockWait(_db.lockfd.fd,LOCK_SH,120)) {
                prerr("gcache.warning"
                      <<Keyval("gch",gch)
                      <<Keyval("comment",tempstr()<<"no lock on the precompiled header within 120 s ("
                               <<strerror(errno)<<"); compiling without it"));
            }
        }
        if (build) {
            StringToFile(text,h);
            // The text is preprocessed, so gcc needs -fpreprocessed or -Wpedantic -Werror fails
            // the line markers.
            int rc = RunCmd(MakeCmd(h,tmp,"-fpreprocessed"));
            DeleteFile(h);
            if (rc) {
                // A precompiled header is an optimization, so a failed build deletes the gch and the
                // compile proceeds without it.
                prerr("gcache.warning"
                      <<Keyval("gch",gch)
                      <<Keyval("comment","precompiled header did not build; compiling without it"));
                DeleteFile(tmp);
                DeleteFile(gch);
            } else if (rename(Zeroterm(tmp),Zeroterm(gch))!=0){
                DeleteFile(tmp);
                prerr("gcache.warning"
                      <<Keyval("from",tmp)
                      <<Keyval("to",gch)
                      <<Keyval("comment",tempstr()<<"rename FROM->TO failed: "<<strerror(errno)));
            } else {
                ShareFile(gch);
            }
            Flock(_db.lockfd.fd,LOCK_UN);
        }
        // The shared lock protects the gch from deletion.
        bool use = FileQ(gch) && (!_db.cmdline.force || build) && Flock(_db.lockfd.fd,LOCK_SH|LOCK_NB);
        if (use) {
            FHeader *top = pch;
            for(; top->parent != &root; top = top->parent) {}
            cstring ii;
            ii << ch_FirstN(_db.preproc_text,top->begin);
            ii << "#pragma GCC pch_preprocess \"" << gch << "\"" << eol;
            ii << ch_GetRegion(_db.preproc_text,top->begin,pch->begin-top->begin);
            ii << ch_RestFrom(_db.preproc_text,pch->outer_end);
            StringToFile(ii,_db.preproc_file);
        }
        _db.report.pch_hit = !build && use;
        _db.report.pch_file = gch;
        _db.report.pch_source = pch->name;
    } else {
        // this is annoying in compilation log, move to gcache log
        // prerr(_db.preproc_file<<": gcache notice: Could not determine header to precompile");
    }
}

//------------------------------------------------------------------------------

// main routine
void gcache::Main() {
    _db.report.starttime=algo::CurrUnTime();
    ManageCacheDir();
    _db.logfname=DirFileJoin(_db.dir,"log.ssim");
    Clean();
    ProcessCommandLine();
    bool runnable = cmd_N(_db.cmdline);
    bool cacheable = runnable
        && ch_N(_db.dir)
        && !_db.do_not_compile
        && !_db.do_not_assemble
        && _db.do_not_link
        && ch_N(_db.target);
    if (cacheable) {
        _db.preproc_file = tempstr() << _db.target << ".ii";// g++ needs to recognize this as a c++ file
        cstring preproc_cmd = MakeCmd("",_db.preproc_file);// preprocessing command line
        int preproc_rc = RunCmd(preproc_cmd);
        algo_lib::_db.exit_code += preproc_rc;
        if (!preproc_rc) {
            ch_Reserve(_db.preproc_text,GetFileSize(_db.preproc_file));
            _db.preproc_text = FileToString(_db.preproc_file);
            _db.report.preproc_size = ch_N(_db.preproc_text);
            bool coverage = CoverageQ();
            // The key is the preprocessing command and text.  A coverage compile adds its working
            // directory, because the object carries the profile path.  gcache.CoverageCwd pins it.
            cstring key;
            key << preproc_cmd;
            if (coverage) {
                key << eol << algo::GetCurDir();
            }
            cstring sha1 = Sha1(key,_db.preproc_text);
            _db.cached = CachedFile(sha1);
            _db.report.cached_file=_db.cached;
            // A coverage compile caches the .o and .gcno as one blob (FilesToBlob) in one
            // rename, so gcov never meets a .o beside a stale .gcno.  Other entries stay a bare .o.
            tempstr gcno_target = GcnoSibling(_db.target);
            // hold the cached fd open so its contents stay readable even if the
            // file is deleted while this function runs
            algo_lib::FFildes from;
            from.fd = OpenRead(_db.cached,algo::FileFlags());
            // An entry is a hit only when UsableEntryQ accepts it, and a coverage hit must split
            // into (.o, .gcno), or the compile reruns.
            bool hit = !_db.cmdline.force && UsableEntryQ(from.fd);
            if (hit && coverage) {
                hit = BlobToFiles(from.fd, _db.target, gcno_target);
            } else if (hit) {
                if (!FdToFile(from.fd, _db.target)) {
                    prerr("gcache.error"
                          <<Keyval("from",_db.cached)
                          <<Keyval("to",_db.target)
                          <<Keyval("comment","copying cached file to target failed"));
                    algo_lib::_db.exit_code += 1;
                }
            }
            if (hit) {
                _db.report.hit=true; // cache hit
            } else {
                // gcc compiles the preprocessed text, which allows a precompiled header.  clang compiles from
                // the source, because a .ii has lost name origins and -Wshadow -Werror fails it.
                bool clang = ProbeClang();
                bool from_source = clang && !EndsWithQ(_db.target, ".gch");
                if (!clang) {
                    Pch();
                }
                int compile_rc = RunCmd(from_source ? MakeCmd()
                                        : MakeCmd(_db.preproc_file, "", clang ? "-Wno-unused-command-line-argument" : ""));
                algo_lib::_db.exit_code += compile_rc;
                // A compile from the source reads files after the key's text was taken, so preprocess again
                // and publish only when the text is unchanged.
                bool stale = !compile_rc && from_source
                    && (RunCmd(preproc_cmd) != 0 || FileToString(_db.preproc_file) != _db.preproc_text);
                if (stale) {
                    prerr("gcache.warning"
                          <<Keyval("o_file",_db.target)
                          <<Keyval("comment","cache entry not published: the source changed while it compiled"));
                } else if (!compile_rc && coverage) {
                    FilesToBlob(_db.target, gcno_target, _db.cached);
                } else if (!compile_rc) {
                    // The object gets a handle of its own, because the cached fd holds the entry's
                    // contents.
                    algo_lib::FFildes object;
                    object.fd = OpenRead(_db.target,algo::FileFlags());
                    // An empty target is not published, as on a hit.  A compile writing to /dev/null
                    // reaches this, and it is a warning with the compile still successful.
                    bool empty = ValidQ(object.fd) && algo::GetFileSize(object.fd) == 0;
                    if (empty) {
                        prerr("gcache.warning"
                              <<Keyval("o_file",_db.target)
                              <<Keyval("comment","cache entry not published: an object file of no bytes"));
                    } else if (ValidQ(object.fd)) {
                        // the coverage publish clears the path the same way, and for
                        // the same reason: a rename cannot replace a directory
                        DropStaleEntry(_db.cached);
                        // same policy as the coverage publish in FilesToBlob:
                        // report and let the successful compile stand
                        if (!FdToFile(object.fd, _db.cached)) {
                            prerr("gcache.warning"
                                  <<Keyval("from",_db.target)
                                  <<Keyval("to",_db.cached)
                                  <<Keyval("comment","cache entry could not be published"));
                        } else {
                            ShareFile(_db.cached);
                        }
                    }
                }
            }
            DeleteFile(_db.preproc_file);
        } // else preproc failed
    } else if (runnable) {
        algo_lib::_db.exit_code += RunCmd(MakeCmd());
    }

    _db.report.elapsed_sec=algo::ToSecs(algo::CurrUnTime()-_db.report.starttime);
    Log();
    Report();
}
