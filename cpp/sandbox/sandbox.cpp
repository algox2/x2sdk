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
// Target: sandbox (exe) -- Make, reset, run and delete sandboxes: scratch copies of the checkout under temp/sandbox/
// Exceptions: yes
// Source: cpp/sandbox/sandbox.cpp
//
// A sandbox is a scratch copy of the checkout sandbox runs in, its uncommitted edits and build
// included, at temp/sandbox/<name>: a git worktree detached at -ref with a baseline commit of
// sandbox's own, or with cow:Y and cowdancer on the host, a hardlink farm whose in-place writes
// libcowdancer deflects.  A dev.sandbox row names a sandbox a tool reuses; a name no row holds
// makes an unregistered one.  A sandbox holds no work of its own, so a reset discards what it
// held.  Every checkout has its own temp/sandbox/, a branch worktree and a sandbox included, so
// sandboxes nest; branch worktrees are wt's (txt/exe/wt/README.md).
// A worktree sandbox links each dataset attached under run/ at every reset, as wt links a
// branch worktree's (algo_lib::LinkRunMaybe), so a tool there reads the inventory at its default
// -invdir, and a write to an attached dataset lands in the checkout's dataset, as in a branch
// worktree.  A farm links nothing: its rsync already holds run/, a dataset directory as
// hardlinks whose in-place writes libcowdancer deflects, a dataset symlink as the same link.
// Every operation runs its commands directly, in order; -verbose echoes each.  A command run
// inside a sandbox sets sandbox's exit code.

#include "include/algo.h"
#include "include/sandbox.h"

// -----------------------------------------------------------------------------

// Execute a shell command; return true if it exited 0
static bool Run(strptr cmd) {
    return algo::SysCmd(cmd, FailokQ(true)) == 0;
}

// -----------------------------------------------------------------------------

// Run rsync command CMD; return true when it exits 0, or 24, rsync's code for a source file
// that vanished during the copy.  A build in the current directory deletes its temp files
// while a reset copies build/, and a file deleted during the copy is a deletion, the same as
// one deleted before it started (--ignore-missing-args).  SysCmd returns the raw wait status.
static bool RunRsync(strptr cmd) {
    int status = algo::SysCmd(cmd, FailokQ(true));
    return status == 0 || (WIFEXITED(status) && WEXITSTATUS(status) == 24);
}

// -----------------------------------------------------------------------------

// Return what git ARGS prints, run in the checkout at DIR, trimmed; empty when git fails.
static tempstr GitEval(strptr dir, strptr args) {
    tempstr cmd;
    cmd << "git -C " << algo::strptr_ToBash(dir) << " " << args << " 2>/dev/null";
    return tempstr() << Trimmed(algo::SysEval(cmd, FailokQ(true)));
}

// -----------------------------------------------------------------------------

// Return the SHA that -ref resolves to
static tempstr RefSha() {
    return tempstr() << Trimmed(algo::SysEval(tempstr()<<"git rev-parse "<<algo::strptr_ToBash(sandbox::_db.cmdline.ref), FailokQ(false)));
}

// -----------------------------------------------------------------------------

// Return the path of the libcowdancer preload library (COWDANCER_SO overrides)
static tempstr FarmSo() {
    const char *env = getenv(algo_lib::dev_envvar_COWDANCER_SO);
    return tempstr() << (env ? strptr(env) : strptr("/usr/lib/cowdancer/libcowdancer.so"));
}

// -----------------------------------------------------------------------------

// Create the parent directory of DIR (with .ffskip so ff skips it)
static bool AddParentDir(strptr dir) {
    tempstr parent(Pathcomp(dir,"/RL"));
    bool ok = Run(tempstr()<<"mkdir -p "<<algo::strptr_ToBash(parent));
    ok = ok && Run(tempstr()<<"touch "<<algo::strptr_ToBash(tempstr()<<parent<<"/.ffskip"));
    return ok;
}

// -----------------------------------------------------------------------------

// Remove the tree at PATH; return true when rm succeeds.  The owner gets write and search
// on every directory first, since a test's chmod 0500 left in a sandbox makes rm fail with
// EACCES; the tree goes whole, so the wider mode reaches no reader.  Only directories change
// mode: a farm's files are hardlinks into the checkout.  find runs chmod on a directory
// before it reads it, so a directory that denied search opens too.
static bool RemoveTree(strptr path) {
    (void)Run(tempstr()<<"find "<<algo::strptr_ToBash(path)<<" -type d ! -perm -u=rwx -exec chmod u+rwx {} ';' 2>/dev/null");
    return Run(tempstr()<<"rm -rf "<<algo::strptr_ToBash(path));
}

// -----------------------------------------------------------------------------

// Remove the directory DIR and prune git's registration of each worktree it held.
static bool RemoveDir(strptr dir) {
    bool ok = RemoveTree(dir);
    ok = Run("git worktree prune") && ok;
    return ok;
}

// -----------------------------------------------------------------------------

// Remove a copy of SANDBOX at wt/<name>, the directory of a branch worktree, when the copy is a
// sandbox: a farm (.ilist), or a worktree detached at a baseline commit signed wt.  A branch
// worktree of that name stays, and so does a copy a process works in, with a sandbox.keep line.
// TODO: drop once no checkout holds a sandbox under wt/.
static void RemoveLegacy(sandbox::FSandbox &sandbox) {
    tempstr dir(algo::DirFileJoin("wt", sandbox.sandbox));
    bool farm = FileQ(algo::DirFileJoin(dir, ".ilist"));
    bool worktree = !farm && FileQ(algo::DirFileJoin(dir, ".git"));
    tempstr branch(worktree ? GitEval(dir, "symbolic-ref -q HEAD") : tempstr());
    tempstr author(worktree ? GitEval(dir, "log -1 --format=%an HEAD") : tempstr());
    bool legacy = farm || (worktree && branch == "" && author == "wt");
    tempstr holder(legacy ? algo_lib::GetHolder(dir, true) : tempstr());
    if (holder != "") {
        prlog("sandbox.keep"<<Keyval("dir",dir)<<"  "<<Pathcomp(holder, "\nLL")
              <<Keyval("comment","a process works in the old copy; kept"));
    }
    if (legacy && holder == "") {
        if (!sandbox::_db.cmdline.q) {
            prlog("sandbox.migrate"<<Keyval("sandbox",sandbox.sandbox)<<Keyval("dir",dir)
                  <<Keyval("comment","a sandbox lives under temp/sandbox/; its copy under wt/ is removed"));
        }
        RemoveDir(dir);
    }
}

// -----------------------------------------------------------------------------

// Create the sandbox worktree at DIR, detached at -ref
static bool AddSandbox(strptr dir) {
    bool ok = AddParentDir(dir);
    ok = ok && Run(tempstr()<<"git worktree add -q --detach "<<algo::strptr_ToBash(dir)<<" "<<RefSha());
    return ok;
}

// -----------------------------------------------------------------------------

// Remove from the sandbox worktree at DIR the git state a killed command left in the worktree's
// own admin dir (.git/worktrees/<name>): every lock file (algo_lib::ListGitLocks), and the
// state of an interrupted rebase or sequence, which git reset --hard keeps (it clears merge,
// cherry-pick and revert state).  A
// sandbox holds no work of its own and its caller reaps what runs in it, so nothing owns that
// state at a reset, while a stale lock fails the next git command that takes it (git commit
// takes MERGE_RR.lock under rerere.enabled).  The admin dir counts as the sandbox's own only
// when it is a linked worktree's (it holds commondir) and its gitdir file names DIR's .git; the
// common dir, whose locks other worktrees use, is never touched.  Each removal prints a
// sandbox.clean line unless -q.
static void CleanGitState(strptr dir) {
    tempstr admin(GitEval(dir, "rev-parse --absolute-git-dir"));
    tempstr gitdir(admin != "" ? tempstr() << Trimmed(algo::FileToString(algo::DirFileJoin(admin, "gitdir"))) : tempstr());
    bool own = admin != "" && FileQ(algo::DirFileJoin(admin, "commondir"))
        && gitdir != "" && algo::GetFullPath(gitdir) == algo::GetFullPath(algo::DirFileJoin(dir, ".git"));
    algo::StringAry paths;
    if (own) {
        ind_beg(algo::Word_curs, name, "REBASE_HEAD rebase-merge rebase-apply sequencer") {
            tempstr path(algo::DirFileJoin(admin, name));
            if (FileQ(path) || DirectoryQ(path)) {
                algo::ary_Alloc(paths) = path;
            }
        }ind_end;
        algo_lib::ListGitLocks(admin, paths);
    }
    // insertion sort: readdir's order is the directory's
    for (int i = 1; i < ary_N(paths); i++) {
        for (int j = i; j > 0 && strptr(ary_qFind(paths, j)) < strptr(ary_qFind(paths, j - 1)); j--) {
            algo::TSwap(ary_qFind(paths, j), ary_qFind(paths, j - 1));
        }
    }
    ind_beg(algo::StringAry_ary_curs, path, paths) {
        if (!sandbox::_db.cmdline.q) {
            prlog("sandbox.clean"<<Keyval("path",path)<<Keyval("comment","git state a killed command left"));
        }
        if (DirectoryQ(path)) {
            (void)algo::RemDirRecurse(path, true);
        } else {
            (void)algo::DeleteFile(path);
        }
    }ind_end;
}

// -----------------------------------------------------------------------------

// Bring the sandbox worktree at DIR to a clean checkout of -ref, first clearing the git state a
// killed command left (CleanGitState); false when DIR is not a usable worktree, so the caller
// re-creates it.  git clean leaves a nested sandbox, a directory with a .git of its own, in place.
static bool SyncSandbox(strptr dir) {
    tempstr dirq(algo::strptr_ToBash(dir));
    bool ok = FileQ(tempstr()<<dir<<"/.git");
    if (ok) {
        CleanGitState(dir);
    }
    ok = ok && Run(tempstr()<<"git -C "<<dirq<<" reset --hard -q");
    ok = ok && Run(tempstr()<<"git -C "<<dirq<<" clean --exclude=build --exclude=.gcache -fxq .");
    ok = ok && Run(tempstr()<<"git -C "<<dirq<<" checkout -q --detach "<<RefSha());
    return ok;
}

// -----------------------------------------------------------------------------

// Append to PATHS each tracked path whose file in the current directory differs from HEAD,
// staged or not, a deleted file included, and return true when git succeeds.  git diff HEAD
// compares the working tree with the commit, so an edit staged with git add or a removal
// staged with git rm counts as one left unstaged does.
static bool ReadChangedFilesMaybe(algo::StringAry &paths) {
    int status = 0;
    tempstr out(algo::SysEval("git diff --name-only --no-renames -z HEAD --", FailokQ(true), 1<<28, false, &status));
    int start = 0;
    for (int i = 0; i < ch_N(out); i++) {
        if (out.ch_elems[i] == 0) {
            algo::ary_Alloc(paths) = ch_GetRegion(out, start, i - start);
            start = i + 1;
        }
    }
    return status == 0;
}

// -----------------------------------------------------------------------------

// Reset SANDBOX's worktree to a clean checkout of -ref plus the current directory's tracked
// files that differ from HEAD, staged or not (copied in, or deleted when gone), dev.sbpath
// extras and a link to each dataset under run/ (algo_lib::LinkRunMaybe), and commit that as the baseline git diff compares against, so the sandbox starts
// clean and its diff holds only what changed after the reset.
// A sandbox that does not sync is made again from nothing, whatever state its registration
// is in, since the directory is sandbox's own.
static bool ResetSandbox(sandbox::FSandbox &sandbox) {
    if (!sandbox::_db.cmdline.q) {
        prlog("sandbox.reset"<<Keyval("sandbox",sandbox.sandbox)<<Keyval("dir",sandbox.dir));
    }
    bool ok = SyncSandbox(sandbox.dir);
    // Make an unsyncable sandbox again.  A killed job can leave a registration lock with no
    // directory, and prune keeps a locked worktree, so release the lock before the prune.
    if (!ok) {
        ok = RemoveTree(sandbox.dir);
        ok = ok && Run(tempstr()<<"git worktree unlock "<<algo::strptr_ToBash(sandbox.dir)<<" 2>/dev/null || true");
        ok = ok && Run("git worktree prune");
        ok = ok && AddSandbox(sandbox.dir);
    }
    // The copy compares each file's size and mtime to the nanosecond and reads no content, so a
    // reset takes seconds less than a checksum of build/.
    algo::StringAry modified;
    algo::StringAry deleted;
    ok = ok && ReadChangedFilesMaybe(modified);
    // A changed path gone from the current directory is a deletion, which rsync skips.
    ind_beg(algo::StringAry_ary_curs,path,modified) if (!algo::FileObjectExistsQ(path)) {
        algo::ary_Alloc(deleted) = path;
    }ind_end;
    tempstr rsync;
    rsync << "rsync --relative --ignore-missing-args -a --modify-window=-1";
    tempstr add;
    add << "git -C " << algo::strptr_ToBash(sandbox.dir) << " add -A --";
    int nsource = 0;
    ind_beg(algo::StringAry_ary_curs,path,modified) {
        rsync << " " << algo::strptr_ToBash(path);
        add << " " << algo::strptr_ToBash(path);
        nsource += algo::FileObjectExistsQ(path) ? 1 : 0;
    }ind_end;
    ind_beg(sandbox::_db_sbpath_curs,sbpath,sandbox::_db) {
        rsync << " " << sbpath.sbpath;
        nsource += algo::FileObjectExistsQ(sbpath.sbpath) ? 1 : 0;
    }ind_end;
    rsync << " " << algo::strptr_ToBash(tempstr()<<sandbox.dir<<"/");
    // rsync takes tens of milliseconds to start, so a tree with nothing to copy runs none
    ok = ok && (nsource == 0 || RunRsync(rsync));
    ind_beg(algo::StringAry_ary_curs,path,deleted) {
        (void)algo::DeleteFile(algo::DirFileJoin(sandbox.dir, path));
    }ind_end;
    ok = ok && (algo::ary_N(modified) == 0 || Run(add));
    // git clean dropped the run/ links, and run/ is gitignored, so the baseline holds none
    ok = ok && algo_lib::LinkRunMaybe(sandbox.dir);
    // The baseline is sandbox's own commit, signed wt, the author RemoveLegacy reads, since a
    // host with no git identity refuses an unsigned one.
    ok = ok && Run(tempstr()<<"git -C "<<algo::strptr_ToBash(sandbox.dir)<<" -c user.name=wt -c user.email=wt@sandbox commit --allow-empty -m baseline -q");
    return ok;
}

// -----------------------------------------------------------------------------

// Reset SANDBOX's cow farm: a hardlink copy of the current directory (rsync --link-dest) with
// a fresh private .git and an empty temp/, wt/ excluded.  Create .ilist, the inodes
// libcowdancer protects; a reset computes it, since a reset alone creates hardlinks.
// The private .git keeps a staging command off the real index, and has no baseline commit,
// so -diff refuses a farm.  The caller guarantees cowdancer is present.
static bool ResetCow(sandbox::FSandbox &sandbox) {
    tempstr dirq(algo::strptr_ToBash(sandbox.dir));
    if (!sandbox::_db.cmdline.q) {
        prlog("sandbox.reset"<<Keyval("sandbox",sandbox.sandbox)<<Keyval("dir",sandbox.dir)<<Keyval("cow","Y"));
    }
    bool ok = AddParentDir(sandbox.dir);
    tempstr rsync;
    rsync << "rsync -a --delete --link-dest=\"$PWD\"";
    rsync << " --exclude /wt --exclude /.git --exclude /temp ./ " << algo::strptr_ToBash(tempstr()<<sandbox.dir<<"/");
    ok = ok && RunRsync(rsync);
    ok = ok && RemoveTree(tempstr()<<sandbox.dir<<"/temp");
    ok = ok && RemoveTree(tempstr()<<sandbox.dir<<"/.git");
    ok = ok && RemoveTree(tempstr()<<sandbox.dir<<"/.ilist");
    ok = ok && Run(tempstr()<<"mkdir -p "<<dirq<<"/temp");
    ok = ok && Run(tempstr()<<"git -C "<<dirq<<" init -q");
    tempstr ilist;
    ilist << "cd " << dirq;
    ilist << " && cowdancer-ilistcreate .ilist " << algo::strptr_ToBash("find . -xdev \\( -type l -o -type f \\) -a -links +1 -print0 | xargs -0 stat --format '%d %i '");
    ok = ok && Run(ilist);
    return ok;
}

// -----------------------------------------------------------------------------

// Reset SANDBOX by its registered materialization.  cow:Y needs cowdancer (the ilist tool
// and the preload library); a host without either uses a worktree, with a slower reset.
static bool Reset(sandbox::FSandbox &sandbox) {
    RemoveLegacy(sandbox);
    bool farm = sandbox.cow;
    farm = farm && Run("command -v cowdancer-ilistcreate >/dev/null");
    farm = farm && FileQ(FarmSo());
    return farm ? ResetCow(sandbox) : ResetSandbox(sandbox);
}

// -----------------------------------------------------------------------------

// Run the cmdline's command inside SANDBOX and return its exit code.  One element is a bash
// -c line, several are argv.  A hardlink farm (.ilist) runs it under libcowdancer and is
// refused without the library, since a write would reach the checkout.
static int ExecCmd(sandbox::FSandbox &sandbox) {
    int rc = 0;
    bool ilist = FileQ(tempstr()<<sandbox.dir<<"/.ilist");
    tempstr so(FarmSo());
    if (ilist && !FileQ(so)) {
        prerr("sandbox.nocowdancer"
              <<Keyval("dir",sandbox.dir)
              <<Keyval("comment","farm is a hardlink copy but cowdancer is missing; -reset rebuilds the sandbox as a worktree"));
        rc = 1;
    } else {
        tempstr script;
        script << "cd " << algo::strptr_ToBash(sandbox.dir);
        script << " &&";
        if (ilist) {
            script << " LD_PRELOAD=" << algo::strptr_ToBash(so) << " COWDANCER_ILISTFILE=\"$PWD/.ilist\"";
        }
        if (cmd_N(sandbox::_db.cmdline) == 1) {
            script << " bash -c " << algo::strptr_ToBash(cmd_qFind(sandbox::_db.cmdline,0));
        } else {
            ind_beg(command::sandbox_cmd_curs,cmd,sandbox::_db.cmdline) {
                script << " " << algo::strptr_ToBash(cmd);
            }ind_end;
        }
        int status = algo::SysCmd(script, FailokQ(true));
        rc = WIFEXITED(status) ? WEXITSTATUS(status) : 1;
    }
    return rc;
}

// -----------------------------------------------------------------------------

// Return the disk usage of DIR in du's human-readable form, or N/A when DIR is absent.
static tempstr GetSize(strptr dir) {
    tempstr ret("N/A");
    if (DirectoryQ(dir)) {
        ret = Trimmed(algo::SysEval(tempstr()<<"du -sh "<<algo::strptr_ToBash(dir)<<" 2>/dev/null | awk '{print $1}'", FailokQ(true)));
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Print the tuples _db.out holds as -f asks, as gli, llt and wt do.  Under ssim each call
// prints them and empties _db.out, so a listing streams its rows while du measures the next;
// a table waits for the ISFINAL call, then prints an aligned table, an empty cell printed as -.
static void FlushOut(bool isfinal) {
    bool astable = sandbox::_db.cmdline.f == command_sandbox_f_table;
    tempstr table;
    if (astable && isfinal) {
        algo_lib::SsimToTable(sandbox::_db.out, "-", table);
    }
    strptr out(astable ? strptr(table) : strptr(sandbox::_db.out));
    prlog_(out);
    if (!astable || isfinal) {
        algo::Refurbish(sandbox::_db.out);
    }
}

// -----------------------------------------------------------------------------

// Append to _db.out, and flush, a sandbox.Sandbox tuple per selected sandbox: name, cow flag,
// path, comment, and under -size the disk usage, measured just before the row prints.
static void ListSandboxes() {
    ind_beg(sandbox::_db_sandbox_curs,sandbox,sandbox::_db) if (sandbox.select) {
        if (sandbox::_db.cmdline.size && sandbox.size == "") {
            sandbox.size = GetSize(sandbox.dir);
        }
        sandbox::Sandbox row;
        row.sandbox = sandbox.sandbox;
        row.cow = sandbox.cow;
        row.path = sandbox.dir;
        row.size = sandbox.size;
        row.comment = sandbox.comment;
        sandbox::_db.out << row << eol;
        FlushOut(false);
    }ind_end;
}

// -----------------------------------------------------------------------------

// Read each directory under temp/sandbox/ that no row names into the sandbox table as an
// unregistered sandbox (anon), so -list, -create and -del reach it; a farm, which holds .ilist,
// reads cow.  Dot entries and files stay out.
static void LoadAnon() {
    ind_beg(algo::Dir_curs, entry, "temp/sandbox/*") if (entry.is_dir && !StartsWithQ(entry.filename, ".")) {
        bool registered = sandbox::ind_sandbox_Find(entry.filename) != NULL;
        sandbox::FSandbox &sandbox = sandbox::ind_sandbox_GetOrCreate(entry.filename);
        if (!registered) {
            sandbox.anon = true;
            sandbox.cow = FileQ(algo::DirFileJoin(entry.pathname, ".ilist"));
        }
    }ind_end;
}

// -----------------------------------------------------------------------------

// True when the command line asks for an action inside the sandbox, which makes it first
// when its directory is absent.
static bool InsideQ() {
    return sandbox::_db.cmdline.reset || sandbox::_db.cmdline.create
        || sandbox::_db.cmdline.diff || sandbox::_db.cmdline.pull
        || cmd_N(sandbox::_db.cmdline) > 0;
}

// -----------------------------------------------------------------------------

// True when NAME can name a sandbox: one directory below temp/sandbox/.  A pattern would name
// a row after itself, and a '/' or a leading '.' (.., .git) a directory outside temp/sandbox/,
// which -reset deletes when it holds no sandbox.
static bool SandboxNameQ(strptr name) {
    return name != "" && !algo_lib::PatternQ(name) && algo::FindChar(name, '/') < 0
        && name[0] != '.';
}

// -----------------------------------------------------------------------------

// Return the git diff command of -diff for the sandbox at DIR, narrowed to -files when given.
static tempstr GetDiffCmd(strptr dir) {
    tempstr ret;
    ret << "git -C " << algo::strptr_ToBash(dir) << " diff";
    if (files_N(sandbox::_db.cmdline) > 0) {
        ret << " --";
    }
    ind_beg(command::sandbox_files_curs,file,sandbox::_db.cmdline) {
        ret << " " << algo::strptr_ToBash(file);
    }ind_end;
    return ret;
}

// -----------------------------------------------------------------------------

// Move the directory of the sandbox -reuse names to SANDBOX, which has none, with git worktree
// move, so the reset that follows copies only the files that differ.  The source must be an
// unregistered worktree sandbox that no process works in, since a registered one is a tool's;
// a source with no directory moves nothing, and the reset makes SANDBOX afresh.  Return false
// with sandbox.reuse when the source cannot move.
static bool Reuse(sandbox::FSandbox &sandbox) {
    strptr name(sandbox::_db.cmdline.reuse);
    sandbox::FSandbox *from = sandbox::ind_sandbox_Find(name);
    bool ok = true;
    if (from && DirectoryQ(from->dir)) {
        strptr why = from == &sandbox ? strptr("it is the sandbox itself")
            : !from->anon ? strptr("a dev.sandbox row registers it")
            : from->cow ? strptr("it is a cow farm, which git worktree move cannot move")
            : algo_lib::GetHolder(from->dir, false) != "" ? strptr("a process works in it")
            : strptr();
        ok = why == "";
        ok = ok && AddParentDir(sandbox.dir);
        ok = ok && Run(tempstr()<<"git worktree move "<<algo::strptr_ToBash(from->dir)<<" "<<algo::strptr_ToBash(sandbox.dir));
        if (!ok) {
            prerr("sandbox.reuse"<<Keyval("sandbox",sandbox.sandbox)<<Keyval("reuse",name)
                  <<Keyval("comment",why != "" ? why : strptr("git worktree move failed")));
        } else if (!sandbox::_db.cmdline.q) {
            prlog("sandbox.reuse"<<Keyval("sandbox",sandbox.sandbox)<<Keyval("from",name));
        }
    }
    return ok;
}

// -----------------------------------------------------------------------------

// Perform the requested actions on SANDBOX in the documented order: -create (when FRESH, a name
// no row held), -reset (or reset on first use), the command, -diff, -pull, -clean, -del.
// Return false when one fails.  -create and -del edit the dev.sandbox row, and the directory
// follows it; -clean strips the directory (algo_lib::StripCheckout) and keeps the sandbox.
static bool DoSandbox(sandbox::FSandbox &sandbox, bool fresh) {
    bool ok = true;
    if (sandbox::_db.cmdline.create && fresh) {
        dev::Sandbox out;
        sandbox_CopyOut(sandbox, out);
        ok = Run(tempstr()<<"echo "<<algo::strptr_ToBash(tempstr()<<out)<<" | acr -insert -write");
    }
    bool reset = sandbox::_db.cmdline.reset || sandbox::_db.cmdline.create || !DirectoryQ(sandbox.dir);
    if (ok && InsideQ() && reset && sandbox::_db.cmdline.reuse != "" && !DirectoryQ(sandbox.dir)) {
        ok = Reuse(sandbox);
    }
    if (ok && InsideQ() && reset) {
        ok = Reset(sandbox);
    }
    if (ok && cmd_N(sandbox::_db.cmdline) > 0) {
        int rc = ExecCmd(sandbox);
        algo_lib::_db.exit_code = i32_Max(algo_lib::_db.exit_code, rc);
        ok = rc == 0;
    }
    if (ok && sandbox::_db.cmdline.diff && sandbox.cow) {
        // a farm has no baseline commit to diff against
        prerr("sandbox.diff"<<Keyval("comment","not supported for a cow sandbox"));
    } else if (ok && sandbox::_db.cmdline.diff) {
        ok = Run(GetDiffCmd(sandbox.dir));
    }
    if (ok && sandbox::_db.cmdline.pull) {
        ok = Run(tempstr()<<"git pull --no-edit "<<algo::strptr_ToBash(sandbox.dir)<<" HEAD");
    }
    if (ok && sandbox::_db.cmdline.clean && DirectoryQ(sandbox.dir)) {
        algo_lib::StripCheckout(sandbox.dir, "sandbox");
    }
    if (sandbox::_db.cmdline.del) {
        dev::Sandbox out;
        sandbox_CopyOut(sandbox, out);
        ok = RemoveDir(sandbox.dir) && ok;
        ok = Run(tempstr()<<"echo "<<algo::strptr_ToBash(tempstr()<<"acr.delete "<<out)<<" | acr -insert -write") && ok;
    }
    if (ok && sandbox::_db.cmdline.del) {
        prlog("sandbox.del"<<Keyval("sandbox",sandbox.sandbox)<<Keyval("dir",sandbox.dir));
    }
    return ok;
}

// -----------------------------------------------------------------------------

// Select sandboxes by the name regex and perform the requested actions on each; -list prints
// the surviving state, and is the action of a run that names none.  A name no sandbox holds makes an unregistered sandbox for an action
// inside it.  -del acts on one sandbox named exactly, and a run with no name deletes nothing; a
// pattern prints a single-sandbox -del per sandbox, which | bash runs, and deletes nothing itself.
void sandbox::Main() {
    // A run that asks for no action lists, so a bare sandbox lists every sandbox
    bool action = InsideQ() || _db.cmdline.i || _db.cmdline.shell
        || _db.cmdline.clean || _db.cmdline.del;
    _db.cmdline.list = _db.cmdline.list || !action;
    // A listing or a clean without a name selects every sandbox; a deletion names its sandbox
    if ((_db.cmdline.list || _db.cmdline.clean) && _db.cmdline.name.expr == "") {
        Regx_ReadAcr(_db.cmdline.name, "%", true);
    }
    vrfy(_db.cmdline.name.expr != "", "sandbox: a name is required: sandbox <name> ... (see -help)");
    // The script comes from stdin only when -i asks, because a guessed read hung every caller
    // that forked sandbox while holding a stdin that never closes.
    if (_db.cmdline.i) {
        algo::ListSep sep("\n");
        tempstr script;
        ind_beg(algo::FileLine_curs, line, algo::Fildes(0)) {
            script << sep << line;
        }ind_end;
        if (ch_N(script)) {
            cmd_Alloc(_db.cmdline) = script;
        }
    }
    if (_db.cmdline.shell) {
        cmd_RemoveAll(_db.cmdline);
        cmd_Alloc(_db.cmdline)="bash";
        cmd_Alloc(_db.cmdline)="-l";
    }
    LoadAnon();
    // -create registers a name no row holds, an unregistered directory's included; -cow sets
    // the row's materialization
    sandbox::FSandbox *found = ind_sandbox_Find(_db.cmdline.name.expr);
    bool fresh = _db.cmdline.create && (!found || found->anon)
        && SandboxNameQ(_db.cmdline.name.expr);
    if (fresh && !found) {
        dev::Sandbox row;
        row.sandbox = _db.cmdline.name.expr;
        row.cow = _db.cmdline.cow;
        sandbox_InsertMaybe(row);
    } else if (fresh) {
        found->anon = false;
        found->cow = _db.cmdline.cow;
    }
    int nsel = 0;
    ind_beg(_db_sandbox_curs,sandbox,_db) {
        sandbox.dir = algo_lib::SandboxDir(sandbox.sandbox);
        sandbox.select = Regx_Match(_db.cmdline.name,sandbox.sandbox);
        nsel += sandbox.select;
    }ind_end;
    // A name matching no sandbox names an unregistered one for an action that enters it; -cow
    // selects its materialization.  A pattern names none, and -del never makes one.
    bool anon = nsel == 0 && InsideQ() && SandboxNameQ(_db.cmdline.name.expr);
    bool badname = nsel == 0 && InsideQ() && !anon;
    if (badname) {
        prerr("sandbox.badname"
              <<Keyval("name",_db.cmdline.name.expr)
              <<Keyval("comment","no sandbox matches, and a new one needs a name with no %, / or leading ."));
    }
    if (anon) {
        sandbox::FSandbox &sandbox = ind_sandbox_GetOrCreate(_db.cmdline.name.expr);
        sandbox.select = true;
        sandbox.cow = _db.cmdline.cow;
        sandbox.dir = algo_lib::SandboxDir(sandbox.sandbox);
        nsel = 1;
    }
    if (anon && !_db.cmdline.q) {
        prlog("sandbox.anon"
              <<Keyval("sandbox",_db.cmdline.name.expr)
              <<Keyval("dir",algo_lib::SandboxDir(_db.cmdline.name.expr)));
    }
    // A pattern such as % selects every sandbox, so -del acts on one sandbox named exactly
    sandbox::FSandbox *named_del = _db.cmdline.del ? ind_sandbox_Find(_db.cmdline.name.expr) : NULL;
    bool exact = nsel == 1 && named_del && named_del->select;
    bool printdel = _db.cmdline.del && nsel > 0 && !exact;
    ind_beg(_db_sandbox_curs,sandbox,_db) if (printdel && sandbox.select) {
        command::sandbox one;
        one.in = _db.cmdline.in;
        Regx_ReadLiteral(one.name, sandbox.sandbox);
        one.del = true;
        prlog(command::sandbox_ToCmdline(one));
    }ind_end;
    if (printdel) {
        prerr("sandbox.print"
              <<Keyval("comment","printing commands for safety, pipe to |bash to execute"));
    }
    bool nodel = _db.cmdline.del && nsel == 0;
    if (nodel) {
        prerr("sandbox.nomatch"
              <<Keyval("name",_db.cmdline.name.expr)
              <<Keyval("comment","no sandbox of this name exists; nothing deleted (sandbox -list shows them)"));
    }
    // A sandbox's edits are throwaway, but a process working in one, the caller's shell
    // included, would lose its directory
    tempstr holder(exact && DirectoryQ(named_del->dir) ? algo_lib::GetHolder(named_del->dir, false) : tempstr());
    if (holder != "") {
        prerr("sandbox.keep"
              <<Keyval("sandbox",named_del->sandbox)
              <<"  "<<Pathcomp(holder, "\nLL")
              <<Keyval("comment","a process works in the sandbox; nothing removed"));
    }
    // Each selected sandbox is independent: one that fails is recorded, and the rest still run.
    bool refused = badname || nodel || holder != "";
    bool ok = !refused;
    ind_beg(_db_sandbox_curs,sandbox,_db) if (sandbox.select && !refused && !printdel) {
        ok = DoSandbox(sandbox, fresh) && ok;
    }ind_end;
    if (!ok) {
        algo_lib::_db.exit_code = i32_Max(algo_lib::_db.exit_code, 1);
    }
    // List the selection after the operations, so the listing shows the state they left.
    if (_db.cmdline.list) {
        ListSandboxes();
        FlushOut(true);
    }
}
