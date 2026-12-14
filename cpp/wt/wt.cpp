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
// Target: wt (exe) -- Manage branches and their worktrees: list, create, prune, delete
// Exceptions: yes
// Source: cpp/wt/wt.cpp
//
// wt manages the local branches of the repository and their worktrees: each branch (wt.FBranch)
// other than master, with the worktree git registers for it under wt/ of the main checkout, or
// none.  wt runs in the main checkout from any checkout of the repository, so every checkout
// sees the same branches.  The name selects branches.  A run that names no action lists: a
// wt.Branch tuple per branch through _db.out, as ssim or aligned tables (-f), with -size and
// -verdict as enrichments.  -del deletes one branch with its worktree, whatever they hold, and
// on several prints a single-branch -del per branch for | bash.  -rename moves one branch, its
// worktree with the worktrees nested in it, and its branch file to a new name.  -prune removes what git holds
// elsewhere: each idle worktree (no untracked file, no edit the upstream branch lacks, no
// process), and each branch merged into the upstream branch (master@{u}) by tip or by change
// once its worktree is gone; Claude Code's remove hook prunes its one worktree.  A worktree
// nests in no other checkout; scratch copies of a checkout are sandbox's
// (txt/exe/sandbox/README.md), and nest.
// Every operation runs its commands directly, in order; -verbose echoes each.

#include "include/algo.h"
#include "include/wt.h"
#include "include/lib_llp.h"
#include "include/lib_git.h"
#include "include/lib_json.h"
#include <algorithm>

// -----------------------------------------------------------------------------

// Execute a shell command; return true if it exited 0
static bool Run(strptr cmd) {
    return algo::SysCmd(cmd, FailokQ(true)) == 0;
}

// -----------------------------------------------------------------------------

// Return the SHA that -ref resolves to
static tempstr RefSha() {
    return tempstr() << Trimmed(algo::SysEval(tempstr()<<"git rev-parse "<<algo::strptr_ToBash(wt::_db.cmdline.ref), FailokQ(false)));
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

// Seed DIR's build directories: empty build/<cfg> with abt, gcache, llt, wt and acr_dm
// linked from the main checkout, and the compiler cache enabled, so the first build is
// cache-served.  The acr_dm link serves git's ssimfile merge driver, llt the status line
// (llt -status reads only its stdin), and wt Claude Code's worktree hooks.  A build in DIR replaces a link with its own
// file.  The cppcheck build dirs under temp/ are copied, since each run writes into its own.
static bool WireBuild(strptr dir) {
    tempstr script;
    script << "dir=" << algo::strptr_ToBash(dir) << "\n";
    script << R"BASH(for cc in temp/cppcheck.*; do
  [ -d "$cc" ] || continue
  mkdir -p "$dir/temp"
  cp -r "$cc" "$dir/temp/"
done
for cfg in release coverage debug profile; do
  link=$(readlink "build/$cfg" 2>/dev/null) || continue
  name=$(basename "$link")
  [ -d "build/$name" ] || continue
  mkdir -p "$dir/build/$name"
  for tool in abt gcache llt wt acr_dm; do
    [ -x "build/$name/$tool" ] && ln -sfn "$(pwd -P)/build/$name/$tool" "$dir/build/$name/$tool"
  done
  ln -sfn "$name" "$dir/build/$cfg"
done
cachedir="${GCACHE_DIR:-/tmp/gcache}"
if [ -d "$cachedir" ]; then
  (cd "$dir" && bin/gcache -enable -dir "$cachedir" >/dev/null 2>&1) || true
else  # ignore:hanging_else
  (cd "$dir" && bin/gcache -install -dir "$cachedir" >/dev/null 2>&1) || true
fi)BASH";
    return Run(script);
}

// -----------------------------------------------------------------------------

// Give DIR the llt repo link of the checkout it was cut from: a .llt that is a
// link, or a directory, makes DIR/.llt a link to the directory it resolves to.
// Answers true whether or not there was one to copy.
//
// .llt is gitignored, so a fresh worktree has none, and the first llt command
// there would link the default ~/llt.  A checkout whose .llt names another
// repo would then see its worktrees write into a different one.  The link is
// resolved, as algo_lib::LinkRunMaybe resolves run/, so a relative target serves too.  A .llt
// the worktree already holds is left alone, and a .llt of the checkout that
// names no directory gives nothing: llt -install in the worktree links it.
static bool WireLlt(strptr dir) {
    tempstr script;
    script << "dir=" << algo::strptr_ToBash(dir) << "\n";
    script << R"BASH(target=$(readlink -f .llt)
if [ -n "$target" ] && [ -d "$target" ] && [ ! -e "$dir/.llt" ] && [ ! -L "$dir/.llt" ]; then
  ln -sfn "$target" "$dir/.llt"
fi)BASH";
    return Run(script);
}

// The relative path from the branch worktree named NAME up to the main
// checkout: one step for wt/, one for the worktree's own directory, and one
// per slash in the name, so that a nested name such as team/x climbs out of
// team/ too.
static tempstr UpToCheckout(strptr name) {
    tempstr ret;
    ret << "../../";
    frep_(i, ch_N(name)) {
        if (name[i] == '/') {
            ret << "../";
        }
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Return the path of BRANCH's branch file, `.llt/branch/<name>.md`.  wt runs in the main
// checkout, and each worktree's `.llt` is a link to the main checkout's llt repo (WireLlt), so
// the path names one file from every checkout.
static tempstr GetBranchFile(wt::FBranch &branch) {
    return tempstr() << ".llt/branch/" << branch.name << ".md";
}

// True when PATH names a symbolic link, dangling or not.
static bool SymlinkQ(strptr path) {
    struct stat st;
    return lstat(Zeroterm(tempstr(path)), &st) == 0 && S_ISLNK(st.st_mode);
}

// Return the text of the symbolic link PATH, or an empty string when PATH is no link.
static tempstr ReadLinkText(strptr path) {
    char buf[4096];
    ssize_t n = readlink(Zeroterm(tempstr(path)), buf, sizeof(buf));
    tempstr ret;
    if (n > 0 && n < ssize_t(sizeof(buf))) {
        ret << strptr(buf, int(n));
    }
    return ret;
}

// Move file or link FROM to TO and return true on success.  rename(2) moves within one
// filesystem; a wt/ mounted elsewhere answers EXDEV, and mv copies across.
static bool MoveFile(strptr from, strptr to) {
    bool ok = rename(Zeroterm(tempstr(from)), Zeroterm(tempstr(to))) == 0;
    if (!ok && errno == EXDEV) {
        ok = Run(tempstr()<<"mv -T "<<algo::strptr_ToBash(from)<<" "<<algo::strptr_ToBash(to));
    }
    return ok;
}

// Take back DIR/.branch when it is a directory, the branch directory of the layout before
// .llt/branch, and return false when that failed.  DIR is the main checkout (".") or a
// worktree.  The directory gives back every file in it, each to the same path under
// .llt/branch, over a link there, and is removed once empty; a file .llt/branch holds with
// different text is refused, both are kept, and nothing moves.  wt moves the files itself, one
// MoveFile each, so the shell step stays one size however many files there are.  A .branch
// that is a link is left alone (WireBranchDir).
static bool ReclaimBranchDir(strptr dir) {
    bool ok = true;
    tempstr old(algo::DirFileJoin(dir, ".branch"));
    tempstr oq(algo::strptr_ToBash(old));
    if (algo::DirectoryQ(old) && !SymlinkQ(old)) {
        tempstr list(algo::SysEval(tempstr() << "find " << oq << " -mindepth 1 \\( -type f -o -type l \\) -printf '%P\\n' | sort", FailokQ(false)));
        // every file is checked before any moves, so a refusal moves nothing
        ind_beg(algo::Line_curs, rel, list) if (rel != "") {
            tempstr inner(algo::DirFileJoin(old, rel));
            tempstr main(algo::DirFileJoin(".llt/branch", rel));
            bool mainfile = algo::FileQ(main) && !SymlinkQ(main);
            if (mainfile && algo::FileToBytes(main) != algo::FileToBytes(inner)) {
                prerr("wt.branchfile"
                      <<Keyval("main",main)
                      <<Keyval("old",inner)
                      <<Keyval("comment","two branch files differ; merge them into .llt/branch, remove the other, and rerun"));
                ok = false;
            }
        }ind_end;
        // a file .llt/branch holds with the same text is dropped; any other moves over a link
        ind_beg(algo::Line_curs, rel, list) if (ok && rel != "") {
            tempstr inner(algo::DirFileJoin(old, rel));
            tempstr main(algo::DirFileJoin(".llt/branch", rel));
            bool mainfile = algo::FileQ(main) && !SymlinkQ(main);
            if (mainfile) {
                ok = algo::DeleteFile(inner);
            } else {
                ok = algo::CreateDirRecurse(algo::GetDirName(main), false);
                ok = ok && (algo::DeleteFile(main) || errno == ENOENT);
                ok = ok && MoveFile(inner, main);
            }
            if (!ok) {
                prerr("wt.branchfile"
                      <<Keyval("main",main)
                      <<Keyval("old",inner)
                      <<Keyval("comment",tempstr()<<"could not move the file to .llt/branch: "<<strerror(errno)));
            }
        }ind_end;
        ok = ok && Run(tempstr() << "find " << oq << " -depth -type d -empty -delete");
    }
    return ok;
}

// True when a worktree under wt/ holds the .branch link wt made there before .llt/branch,
// whose text climbs to the main checkout's .branch.
static bool BranchLinkQ() {
    bool ret = false;
    ind_beg(wt::_db_branch_curs, branch, wt::_db) if (branch.dir != "") {
        tempstr link(algo::DirFileJoin(branch.dir, ".branch"));
        ret = ret || (SymlinkQ(link) && ReadLinkText(link) == tempstr() << UpToCheckout(branch.name) << ".branch");
    }ind_end;
    return ret;
}

// Give BRANCH its branch directory, and return false when that failed: make .llt/branch when
// it is missing; give the worktree its .llt link (WireLlt), through which it reads .llt/branch;
// take back a .branch directory of the main checkout or of the worktree
// (ReclaimBranchDir); and remove a link at the branch file that dangles, which an earlier
// layout left pointing into a worktree.  .llt/branch holds the files of every branch, as .git
// holds every branch, and they outlive the worktree.
// The .branch links of the layout before .llt/branch go in two steps.  A worktree's link stays
// until wt removes the worktree, since the worktree's own checkout, until it rebases, still
// reads its branch file through it.  The main checkout's .branch directory, once taken back,
// becomes a link to .llt/branch while a worktree's link reaches it, and the link goes once
// none does.  A main checkout's .branch that is any other
// link is no file of wt's: it stays, and wt prints a wt.branchdir line naming the remedy.
static bool WireBranchDir(wt::FBranch &branch) {
    bool ok = algo::CreateDirRecurse(".llt/branch", false, 0700);
    if (!ok) {
        prerr("wt.branchdir"
              <<Keyval("dir",".llt/branch")
              <<Keyval("comment",tempstr()<<"could not make the branch directory: "<<strerror(errno)));
    }
    ok = ok && ReclaimBranchDir(".");
    // a worktree's .branch link of that layout climbs to the checkout's .branch, so the
    // directory taken back there becomes a link to .llt/branch while such a link remains
    if (ok && !SymlinkQ(".branch") && !algo::FileObjectExistsQ(".branch") && BranchLinkQ()) {
        ok = symlink(".llt/branch", ".branch") == 0;
        if (!ok) {
            prerr("wt.branchdir"
                  <<Keyval("dir",".branch")
                  <<Keyval("comment",tempstr()<<"could not link the checkout's .branch to .llt/branch: "<<strerror(errno)));
        }
    }
    if (ok && algo::DirectoryQ(branch.dir)) {
        ok = ReclaimBranchDir(branch.dir);
        ok = ok && WireLlt(branch.dir);
    }
    if (ok && SymlinkQ(".branch")) {
        tempstr text(ReadLinkText(".branch"));
        if (text != ".llt/branch") {
            prerr("wt.branchdir"
                  <<Keyval("dir",".branch")
                  <<Keyval("link",text)
                  <<Keyval("comment","branch files live in .llt/branch; move the branch files this link reaches there and remove it"));
        } else if (!BranchLinkQ() && !algo::DeleteFile(".branch")) {
            prerr("wt.branchdir"
                  <<Keyval("dir",".branch")
                  <<Keyval("comment",tempstr()<<"could not remove the link: "<<strerror(errno)));
            ok = false;
        }
    }
    tempstr file(GetBranchFile(branch));
    if (ok && SymlinkQ(file) && !algo::FileObjectExistsQ(file) && !algo::DeleteFile(file)) {
        prerr("wt.branchfile"
              <<Keyval("main",file)
              <<Keyval("comment",tempstr()<<"could not remove the dangling link: "<<strerror(errno)));
        ok = false;
    }
    return ok;
}

// Return the branch of the remote wt fetches from that REF names, as <remote>/<branch> or
// master@{u} names it, or "" for a local branch, a sha or another remote's branch.  A
// <remote>/<branch> that no fetch has brought yet is read from the name.
static tempstr GetRemoteBranch(strptr ref) {
    tempstr ret;
    tempstr full(Trimmed(algo::SysEval(tempstr()<<"git rev-parse --symbolic-full-name "<<algo::strptr_ToBash(ref)
                                       <<" 2>/dev/null", FailokQ(true))));
    tempstr tracking(tempstr()<<"refs/remotes/"<<wt::_db.remote<<"/");
    tempstr named(tempstr()<<wt::_db.remote<<"/");
    if (StartsWithQ(full, tracking)) {
        ret << ch_RestFrom(full, ch_N(tracking));
    } else if (StartsWithQ(ref, named)) {
        ret << ch_RestFrom(ref, ch_N(named));
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Create BRANCH's branch worktree at DIR: new branch named after it, a `.llt` link to the main
// checkout's llt repo, which holds its branch file (WireBranchDir), scratch symlink,
// cache-backed build, and the inventory.
// A -ref that names a branch of the remote is fetched first, so the branch starts at the
// remote's tip; a failed fetch leaves the tip the last fetch brought.  wt prompts for nothing,
// so a fetch that needs a credential fails at once.
//
// scratch/ is the gitignored directory under the main checkout for files that outlive a
// worktree, so every worktree links the one directory.
static bool AddBranch(wt::FBranch &branch) {
    if (!wt::_db.cmdline.q) {
        prlog("wt.branch"<<Keyval("branch",branch.name)<<Keyval("dir",branch.dir));
    }
    tempstr remote_branch(GetRemoteBranch(wt::_db.cmdline.ref));
    if (remote_branch != "") {
        Run(tempstr()<<"GIT_TERMINAL_PROMPT=0 git fetch -q "<<algo::strptr_ToBash(wt::_db.remote)
            <<" "<<algo::strptr_ToBash(remote_branch));
    }
    tempstr dirq(algo::strptr_ToBash(branch.dir));
    tempstr nameq(algo::strptr_ToBash(branch.name));
    tempstr up(UpToCheckout(branch.name));
    bool ok = AddParentDir(branch.dir);
    ok = ok && Run(tempstr()<<"git worktree add -q "<<dirq<<" -b "<<nameq<<" "<<RefSha()<<" 2>/dev/null"
                   <<" || git worktree add -q "<<dirq<<" "<<nameq);
    ok = ok && WireBranchDir(branch);
    ok = ok && Run(tempstr()<<"mkdir -p scratch && [ -e "<<dirq<<"/scratch ] || ln -sfn "<<up<<"scratch "<<dirq<<"/scratch");
    ok = ok && WireBuild(branch.dir);
    ok = ok && algo_lib::LinkRunMaybe(branch.dir);
    return ok;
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

// Print the tuples _db.out holds as -f asks, as gli and llt do.  Under ssim each call prints
// them and empties _db.out, so a listing streams its rows while du measures the next; a table
// waits for the ISFINAL call, then prints aligned tables, one per run of a row type, an empty
// cell printed as -.
static void FlushOut(bool isfinal) {
    bool astable = wt::_db.cmdline.f == command_wt_f_table;
    tempstr table;
    if (astable && isfinal) {
        algo_lib::SsimToTable(wt::_db.out, "-", table);
    }
    strptr out(astable ? strptr(table) : strptr(wt::_db.out));
    prlog_(out);
    if (!astable || isfinal) {
        algo::Refurbish(wt::_db.out);
    }
}

// -----------------------------------------------------------------------------

// Return one wt.busy line per process keeping a selected worktree busy, with its parent pid and
// age so a session and a stale test tell apart.  wt kills none.
static tempstr GetBusy() {
    tempstr ret;
    ind_beg(wt::_db_branch_curs,branch,wt::_db) if (branch.select && branch.idle == "busy") {
        ind_beg(algo::Line_curs, process, branch.holder) {
            ret << "wt.busy"<<Keyval("worktree",branch.name)<<"  "<<process<<eol;
        }ind_end;
    }ind_end;
    return ret;
}

// -----------------------------------------------------------------------------

// Return the names of the selected branches, separated by commas
static tempstr GetSelectName() {
    tempstr ret;
    algo::ListSep sep(",");
    ind_beg(wt::_db_branch_curs,branch,wt::_db) if (branch.select) {
        ret << sep << branch.name;
    }ind_end;
    return ret;
}

// -----------------------------------------------------------------------------

// Return one line per branch worktree git registers: path, tab, branch.  A detached worktree
// (a conflicted rebase, a bisect) counts under its path below the last wt/ only while a branch
// of that name exists (wt/team/x is branch team/x).
static tempstr GetBranchWorktree() {
    tempstr ret;
    tempstr list(algo::SysEval("git worktree list --porcelain", FailokQ(true)));
    cstring path;
    ind_beg(algo::Line_curs, line, list) {
        if (StartsWithQ(line, "worktree ")) {
            path = Pathcomp(line, " LR");
        } else if (StartsWithQ(line, "branch refs/heads/")) {
            ret << path << "\t" << ch_RestFrom(line, ch_N(strptr("branch refs/heads/"))) << eol;
        } else if (line == "detached") {
            strptr name(path);
            i32 at = algo::FindStr(name, "/wt/");
            while (at >= 0) {
                name = ch_RestFrom(name, at + 4);
                at = algo::FindStr(name, "/wt/");
            }
            if (name != strptr(path) && lib_git::GitBranchExistsQ(name)) {
                ret << path << "\t" << name << eol;
            }
        }
    }ind_end;
    return ret;
}

// -----------------------------------------------------------------------------

// Read each local branch other than master into the branch table, with the directory of the
// worktree under wt/ that checks it out: one git read for the worktrees and one for the refs,
// so a plain listing is cheap.  A worktree names its branch by its path below wt/, so -del and
// -create find one whose HEAD a rebase detached (GetBranchWorktree).  A branch that a
// worktree outside wt/ checks out (the main checkout's, a harness's) stays out, since wt made no
// such directory.  Run in the main checkout, where wt/ holds every branch worktree.
static void LoadBranches() {
    tempstr top(Trimmed(algo::SysEval("git rev-parse --show-toplevel", FailokQ(true))));
    tempstr prefix(tempstr()<<top<<"/wt/");
    tempstr worktree(GetBranchWorktree());
    ind_beg(algo::Line_curs, line, worktree) {
        tempstr path(Pathcomp(line, "\tLL"));
        tempstr name(StartsWithQ(path, prefix) ? tempstr(ch_RestFrom(path, ch_N(prefix))) : tempstr());
        if (name != "" && !wt::ind_branch_Find(name)) {
            wt::ind_branch_GetOrCreate(name).dir = algo_lib::WtDir(name);
        }
    }ind_end;
    tempstr refs(algo::SysEval("git for-each-ref --format='%(worktreepath)%09%(refname)' refs/heads", FailokQ(true)));
    ind_beg(algo::Line_curs, line, refs) {
        tempstr name(ch_RestFrom(Pathcomp(line, "\tLR"), ch_N(strptr("refs/heads/"))));
        bool bare = Pathcomp(line, "\tLL") == "" && name != "master" && !wt::ind_branch_Find(name);
        if (bare) {
            wt::ind_branch_GetOrCreate(name);
        }
    }ind_end;
}

// -----------------------------------------------------------------------------

// Return what git ARGS prints, run in the checkout at DIR, trimmed; empty when git fails.
static tempstr GitEval(strptr dir, strptr args) {
    tempstr cmd;
    cmd << "git -C " << algo::strptr_ToBash(dir) << " " << args << " 2>/dev/null";
    return tempstr() << Trimmed(algo::SysEval(cmd, FailokQ(true)));
}

// -----------------------------------------------------------------------------

// True when MASTER landed the change of BRANCH, whose tip is REV, under another sha, as a squash
// or a server-side rebase does: a MASTER commit since the fork names BRANCH in its footer
// `closes #<iid> (<branch>)`, and merging REV into MASTER, in the checkout at DIR, leaves
// MASTER's tree, so rebasing REV onto MASTER would leave no diff.  The footer search takes
// milliseconds where the merge takes seconds, so the merge runs only for a named branch.
// git merge-tree merges without a worktree, a conflict yields another tree, and attributes
// come from the empty tree, so the merge is git's own: the repo's merge driver for ssim files
// (acr_dm) took 20 seconds a branch, and a landed change merges cleanly without it.
static bool ChangeLandedQ(strptr dir, strptr branch, strptr rev, strptr master) {
    tempstr base(GitEval(dir, tempstr()<<"merge-base "<<algo::strptr_ToBash(master)<<" "<<algo::strptr_ToBash(rev)));
    tempstr named;
    if (branch != "" && base != "") {
        named = GitEval(dir, tempstr()<<"log -F --format=%H -1 --grep="<<algo::strptr_ToBash(tempstr()<<"("<<branch<<")")
                        <<" "<<algo::strptr_ToBash(tempstr()<<base<<".."<<master));
    }
    // merge-tree prints a tree even for a conflicted merge, and exits 1 then
    bool ret = false;
    if (named != "") {
        int status = 0;
        tempstr merged(algo::SysEval(tempstr()<<"git -C "<<algo::strptr_ToBash(dir)
                                     <<" --attr-source=4b825dc642cb6eb9a060e54bf8d69288fbee4904 merge-tree --write-tree "
                                     <<algo::strptr_ToBash(master)<<" "<<algo::strptr_ToBash(rev)<<" 2>/dev/null",
                                     FailokQ(true), 1 << 24, false, &status));
        tempstr tree(GitEval(dir, tempstr()<<"rev-parse "<<algo::strptr_ToBash(tempstr()<<master<<"^{tree}")));
        ret = status == 0 && tree != "" && Pathcomp(merged, "\nLL") == strptr(tree);
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Order paths for EditLandedQ's sort and search
static bool PathLt(const algo::cstring &a, const algo::cstring &b) {
    return algo::strptr_Lt(a, b);
}

// -----------------------------------------------------------------------------

// True when each file the worktree at DIR changed since HEAD matches its copy in MASTER, so its
// uncommitted edits are in the upstream branch already: no path git diff HEAD names is one
// git diff MASTER names.  Two listings, intersected here, keep the command line one size however
// many files changed.  A git that fails, or prints more than SysEval takes, reads as unlanded.
// A rename lists both its paths, so the deleted source is compared too.
static bool EditLandedQ(strptr dir, strptr master) {
    tempstr diff(tempstr()<<"git -C "<<algo::strptr_ToBash(dir)<<" diff --no-renames --name-only -z ");
    int status_changed = 0;
    int status_differ = 0;
    tempstr changed(algo::SysEval(tempstr()<<diff<<"HEAD 2>/dev/null", FailokQ(true), 1 << 24, false, &status_changed));
    tempstr differ(algo::SysEval(tempstr()<<diff<<algo::strptr_ToBash(master)<<" 2>/dev/null", FailokQ(true), 1 << 24, false, &status_differ));
    algo::StringAry sorted;
    ind_beg(algo::Sep_curs, file, differ, '\0') if (file != "") {
        ary_Alloc(sorted) = file;
    }ind_end;
    std::sort(sorted.ary_elems, sorted.ary_elems + sorted.ary_n, PathLt);
    bool ret = status_changed == 0 && status_differ == 0;
    ind_beg(algo::Sep_curs, file, changed, '\0') if (ret && file != "") {
        ret = !std::binary_search(sorted.ary_elems, sorted.ary_elems + sorted.ary_n, algo::cstring(file), PathLt);
    }ind_end;
    return ret;
}

// -----------------------------------------------------------------------------

// True when DIR is a directory that git reads as a checkout of its own: its top is DIR itself.
// git -C in a worktree that lost its .git file walks up into the main checkout, whose answers
// (branch master, wt/ ignored) say nothing about the worktree.
static bool OwnTopQ(strptr dir) {
    return DirectoryQ(dir) && GitEval(dir, "rev-parse --show-toplevel") == algo::GetFullPath(dir);
}

// -----------------------------------------------------------------------------

// Return Y when the upstream branch holds the change of BRANCH, so deleting the branch loses no
// commit, else N; record in gitbranch the branch judged, the one its worktree checks out.  The
// upstream branch holds it when the tip is in it, as for a branch merged fast-forward or one
// that never committed, or when the change is (ChangeLandedQ), as after a squash.  A worktree
// that is no checkout of its own (OwnTopQ) is judged by its branch's name.
static tempstr GetMerged(wt::FBranch &branch) {
    bool bare = branch.dir == "" || !OwnTopQ(branch.dir);
    strptr dir(bare ? strptr(".") : strptr(branch.dir));
    tempstr rev(bare ? tempstr()<<"refs/heads/"<<branch.name : tempstr("HEAD"));
    tempstr master(tempstr()<<wt::_db.remote<<"/master");
    branch.gitbranch = bare ? tempstr(branch.name) : GitEval(dir, "symbolic-ref -q --short HEAD");
    bool landed = Run(tempstr()<<"git -C "<<algo::strptr_ToBash(dir)<<" merge-base --is-ancestor "
                      <<algo::strptr_ToBash(rev)<<" "<<algo::strptr_ToBash(master)<<" 2>/dev/null");
    if (!landed) {
        landed = ChangeLandedQ(dir, branch.gitbranch, rev, master);
    }
    return tempstr(landed ? "Y" : "N");
}

// -----------------------------------------------------------------------------

// Return Y when removing the worktree of BRANCH loses nothing git lacks, else the reason: dirty
// (an untracked file, an edit the upstream branch lacks, a commit at HEAD that no branch, tag
// or remote branch holds, as a rebase stop or a bisect leaves, or a directory that is no
// checkout of its own) or busy (a process works in it; the holder names each).  With
// SKIP_CALLER, wt and the processes above it count as none, since they asked for the removal.
// Empty with no worktree; a registered worktree whose directory is gone reads Y.  Git-ignored
// files (build/, temp/) go with the worktree.
static tempstr GetIdle(wt::FBranch &branch, bool skip_caller) {
    tempstr ret;
    bool hasdir = branch.dir != "" && DirectoryQ(branch.dir);
    bool own = hasdir && OwnTopQ(branch.dir);
    if (hasdir && !own) {
        ret = "dirty";
    } else if (own && GitEval(branch.dir, "ls-files --others --exclude-standard") != "") {
        ret = "dirty";
    } else if (own && GitEval(branch.dir, "rev-list -1 HEAD --not --branches --tags --remotes") != "") {
        ret = "dirty";
    } else if (own && !EditLandedQ(branch.dir, tempstr()<<wt::_db.remote<<"/master")) {
        ret = "dirty";
    } else if (branch.dir != "") {
        ret = "Y";
    }
    branch.holder = ret == "Y" && hasdir ? algo_lib::GetHolder(branch.dir, skip_caller) : tempstr();
    if (branch.holder != "") {
        ret = "busy";
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Append to _db.out, and flush, a wt.Branch tuple per selected branch: name, worktree, and
// the enrichments asked for: the disk usage (-size; N/A with no worktree) and
// the verdict (-verdict): whether the branch merged and whether its worktree is idle.  Each
// row is judged and measured just before it prints, so -f:ssim streams; then a wt.busy line
// per process keeping one busy.
static void ListBranches() {
    ind_beg(wt::_db_branch_curs,branch,wt::_db) if (branch.select) {
        if (wt::_db.cmdline.verdict && branch.merged == "") {
            branch.merged = GetMerged(branch);
            branch.idle = GetIdle(branch, false);
        }
        if (wt::_db.cmdline.size && branch.size == "") {
            branch.size = GetSize(branch.dir);
        }
        wt::Branch row;
        row.name = branch.name;
        row.worktree = branch.dir;
        row.size = branch.size;
        row.merged = branch.merged;
        row.idle = branch.idle;
        wt::_db.out << row << eol;
        FlushOut(false);
    }ind_end;
    wt::_db.out << GetBusy();
}

// -----------------------------------------------------------------------------

// Return the first line git status prints for the worktree at DIR (an edited, staged,
// deleted or untracked file), or "".  A git error is returned too, so an unreadable
// worktree counts as holding work.
static tempstr GetUncommitted(strptr dir) {
    tempstr cmd;
    cmd << "git -C " << algo::strptr_ToBash(dir) << " status --porcelain 2>&1 | head -1";
    return tempstr() << Trimmed(algo::SysEval(cmd, FailokQ(true)));
}

// -----------------------------------------------------------------------------

// Return the key-value pairs saying why the remove hook keeps the worktree of BRANCH, which
// GetIdle judged: the first uncommitted file git status prints, else the first working process
// by pid, ppid, age and cmd; "" when the worktree is idle.
static tempstr GetKeep(wt::FBranch &branch) {
    tempstr ret;
    if (branch.idle == "dirty") {
        algo::PrintAttrSpace(ret, "status", GetUncommitted(branch.dir));
        algo::PrintAttrSpace(ret, "comment", "the worktree holds uncommitted work; nothing removed");
    } else if (branch.idle == "busy") {
        ret << "  " << Pathcomp(branch.holder, "\nLL");
        algo::PrintAttrSpace(ret, "comment", "a process works in the worktree; nothing removed");
    }
    return ret;
}

// -----------------------------------------------------------------------------

// True when the current directory lies in a linked worktree, whose git directory differs
// from the repository's common one.  wt asks git, since a main checkout may lie under a path
// that holds /wt/, as a comptest's scratch checkout does.
static bool LinkedWorktreeQ() {
    tempstr gitdir(Trimmed(algo::SysEval("git rev-parse --path-format=absolute --git-dir 2>/dev/null", FailokQ(true))));
    tempstr commondir(Trimmed(algo::SysEval("git rev-parse --path-format=absolute --git-common-dir 2>/dev/null", FailokQ(true))));
    return gitdir != "" && gitdir != commondir;
}

// -----------------------------------------------------------------------------

// True when the command line asks for an action in the worktree, which makes it first when
// its directory is absent.
static bool InsideQ() {
    return wt::_db.cmdline.create;
}

// -----------------------------------------------------------------------------

// Remove the worktree directory of BRANCH and prune git's registration of each worktree it held.
// The branch file outlives a worktree, so a worktree that cannot give it back stays.  Return
// false when a step fails.
static bool RemoveWorktreeDir(wt::FBranch &branch) {
    bool ok = true;
    if (DirectoryQ(branch.dir)) {
        ok = WireBranchDir(branch);
    }
    if (ok) {
        ok = Run(tempstr()<<"rm -rf "<<algo::strptr_ToBash(branch.dir));
        ok = Run("git worktree prune") && ok;
    }
    return ok;
}

// -----------------------------------------------------------------------------

// Delete local branch BRANCH whether or not it merged: a squash leaves merged work under another
// sha, so git branch -d would refuse it, and the caller printed the sha it held.  master stays.
// Return false when git fails.
static bool DeleteBranch(strptr branch) {
    bool ok = true;
    if (branch != "" && branch != "master") {
        ok = Run(tempstr()<<"git branch -q -D "<<algo::strptr_ToBash(branch));
    }
    return ok;
}

// -----------------------------------------------------------------------------

// Return the local branch that the worktree of BRANCH has checked out, or for a worktree a
// rebase left detached, whose directory is gone or that is no checkout of its own (OwnTopQ),
// the branch named like it; empty when there is none.
static tempstr GetWtBranch(wt::FBranch &branch) {
    tempstr ret(OwnTopQ(branch.dir) ? GitEval(branch.dir, "symbolic-ref -q --short HEAD") : tempstr());
    if (ret == "" && lib_git::GitBranchExistsQ(branch.name)) {
        ret = branch.name;
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Perform the requested actions on BRANCH in the documented order: -create, -del or -prune.  Return false when one fails.  An action inside a branch with no worktree
// checks it out into wt/<name>.  -del removes the branch and its worktree, whatever they hold.
// -prune removes the worktree when GetIdle judged it idle, and then the branch when GetMerged
// judged it merged.  A wt.del line names what went, and the commit a deleted branch held, as
// git branch -D does, so git branch <name> <sha> brings it back.
static bool DoBranch(wt::FBranch &branch) {
    bool ok = true;
    if (InsideQ() && branch.dir == "") {
        branch.dir = algo_lib::WtDir(branch.name);
    }
    bool hasdir = branch.dir != "";
    // a worktree holding a .branch of the layout before .llt/branch gives it back on its next
    // -create and before a session starts in it
    if (InsideQ() && !DirectoryQ(branch.dir)) {
        ok = AddBranch(branch);
    } else if (InsideQ()) {
        ok = WireBranchDir(branch);
    }
    bool del = wt::_db.cmdline.del;
    bool pruned = wt::_db.cmdline.prune && (!hasdir || branch.idle == "Y");
    bool rmdir = hasdir && (del || pruned);
    tempstr delbranch;
    if (del) {
        delbranch = !hasdir ? tempstr(branch.name) : GetWtBranch(branch);
    } else if (pruned && branch.merged == "Y") {
        delbranch = branch.gitbranch;
    }
    tempstr was(delbranch != "" ? GitEval(".", tempstr()<<"rev-parse --short "<<algo::strptr_ToBash(tempstr()<<"refs/heads/"<<delbranch)) : tempstr());
    if (rmdir) {
        ok = RemoveWorktreeDir(branch) && ok;
    }
    if (ok) {
        ok = DeleteBranch(delbranch);
    }
    if (ok && (rmdir || delbranch != "")) {
        tempstr line;
        line << "wt.del"<<Keyval("name",branch.name)<<Keyval("worktree",branch.dir);
        if (delbranch != "") {
            line << Keyval("branch",delbranch) << Keyval("was",was);
        }
        prlog(line);
    }
    return ok;
}

// -----------------------------------------------------------------------------

// Return the worktrees git registers inside the worktree directory DIR of the main checkout,
// such as the sandboxes under its temp/sandbox, a path each line below DIR, so a move of DIR
// can name their new paths.
static tempstr GetNestedWorktree(strptr dir) {
    tempstr top(Trimmed(algo::SysEval("git rev-parse --show-toplevel", FailokQ(true))));
    tempstr prefix(tempstr() << top << "/" << dir << "/");
    tempstr list(algo::SysEval("git worktree list --porcelain", FailokQ(true)));
    tempstr ret;
    ind_beg(algo::Line_curs, line, list) if (StartsWithQ(line, "worktree ")) {
        strptr path(Pathcomp(line, " LR"));
        if (StartsWithQ(path, prefix)) {
            ret << ch_RestFrom(path, ch_N(prefix)) << eol;
        }
    }ind_end;
    return ret;
}

// Return why -rename of BRANCH, the one branch the name selects, to NEWNAME refuses, as a
// prerr tag and its attributes, empty when it may run: git refuses NEWNAME as a branch name;
// NEWNAME is a branch, or its worktree directory or branch file exists, which the rename
// would take; BRANCH's worktree checks out another branch or none, as in a rebase,
// whose state names the old branch; or a process other than wt and its callers works in the
// worktree or a sandbox nested in it, whose directory the move would take away.  A wt.busy
// line per such process follows the refusal.
static tempstr GetRenameRefusal(wt::FBranch &branch, strptr newname) {
    tempstr newdir(algo_lib::WtDir(newname));
    tempstr holder(branch.dir != "" && DirectoryQ(branch.dir) ? algo_lib::GetHolder(branch.dir, true) : tempstr());
    tempstr newfile(tempstr() << ".llt/branch/" << newname << ".md");
    tempstr checked(branch.dir != "" && OwnTopQ(branch.dir) ? GitEval(branch.dir, "symbolic-ref -q --short HEAD") : tempstr(branch.name));
    tempstr ret;
    if (!Run(tempstr() << "git check-ref-format --branch " << algo::strptr_ToBash(newname) << " >/dev/null 2>&1")) {
        ret << "wt.badname" << Keyval("new", newname) << Keyval("comment", "git refuses this branch name; pick another");
    } else if (lib_git::GitBranchExistsQ(newname) || wt::ind_branch_Find(newname)) {
        ret << "wt.exists" << Keyval("new", newname) << Keyval("comment", "a branch of this name exists; pick another name or delete it (wt <new> -del)");
    } else if (algo::FileObjectExistsQ(newdir) || SymlinkQ(newdir)) {
        ret << "wt.exists" << Keyval("dir", newdir) << Keyval("comment", "the directory exists; pick another name or remove it");
    } else if (algo::FileObjectExistsQ(newfile)) {
        ret << "wt.exists" << Keyval("file", newfile) << Keyval("comment", "the branch file exists and the rename would take its name; move it or pick another name");
    } else if (checked != branch.name) {
        ret << "wt.head" << Keyval("name", branch.name) << Keyval("head", checked)
            << Keyval("comment", "the worktree checks out no branch of its name, as in a rebase; finish it, then rename");
    } else if (holder != "") {
        ret << "wt.refuse" << Keyval("name", branch.name)
            << Keyval("comment", "a process works in the worktree or a sandbox in it; stop it, then rename");
        ind_beg(algo::Line_curs, process, holder) {
            ret << eol << "wt.busy" << Keyval("worktree", branch.name) << "  " << process;
        }ind_end;
    }
    return ret;
}

// Rename BRANCH to NEWNAME: the branch (git branch -m, which moves the HEAD of the worktree
// checking it out), its worktree directory to wt/<new> (git worktree move), every worktree
// nested in it, whose registration git leaves at the old path until git worktree repair, the
// worktree's scratch link, whose relative target climbs one step per level of the name, and
// its branch file.  Print a wt.rename line; return false when a step fails, the steps
// before it staying done.
static bool RenameBranch(wt::FBranch &branch, strptr newname) {
    tempstr newdir(branch.dir != "" ? tempstr(algo_lib::WtDir(newname)) : tempstr());
    tempstr nested(branch.dir != "" ? GetNestedWorktree(branch.dir) : tempstr());
    tempstr repair;
    ind_beg(algo::Line_curs, line, nested) if (line != "") {
        repair << " " << algo::strptr_ToBash(tempstr() << newdir << "/" << line);
    }ind_end;
    tempstr file(GetBranchFile(branch));
    tempstr newfile(tempstr() << ".llt/branch/" << newname << ".md");
    tempstr scratch(tempstr() << newdir << "/scratch");
    bool ok = Run(tempstr() << "git branch -m " << algo::strptr_ToBash(branch.name) << " " << algo::strptr_ToBash(newname));
    if (ok && newdir != "") {
        ok = AddParentDir(newdir);
        ok = ok && Run(tempstr() << "git worktree move " << algo::strptr_ToBash(branch.dir) << " " << algo::strptr_ToBash(newdir));
    }
    if (ok && repair != "") {
        ok = Run(tempstr() << "git worktree repair" << repair << " 2>/dev/null");
    }
    if (ok && newdir != "" && SymlinkQ(scratch)) {
        ok = Run(tempstr() << "ln -sfn " << algo::strptr_ToBash(tempstr() << UpToCheckout(newname) << "scratch") << " " << algo::strptr_ToBash(scratch));
    }
    if (ok && algo::FileObjectExistsQ(file)) {
        ok = algo::CreateDirRecurse(algo::GetDirName(newfile), false);
        ok = ok && MoveFile(file, newfile);
    }
    if (ok) {
        prlog("wt.rename" << Keyval("name", branch.name) << Keyval("new", newname) << Keyval("worktree", newdir));
    }
    return ok;
}

// -----------------------------------------------------------------------------

// Turn -hook:create, -hook:remove or -hook:sessionstart into the command line it stands for,
// which Manage runs in the main checkout.
//
// Claude Code runs wt as its WorktreeCreate and WorktreeRemove hook, with the event JSON on
// stdin: `name` for a create and `worktree_path` for a remove.  A create is
// `wt <name> -create -ref:<remote>/master` after a fetch, and answers with the worktree's
// absolute path as the last line of stdout; an existing worktree stays as it is.  A remove is
// `wt <name> -prune` and acts on that one worktree, named by its path below wt/: it keeps a
// worktree that holds work, and a branch the upstream branch lacks, since nobody reads the
// hook's output to bring a deleted branch back.  The name
// `<name>--<ref>` starts the branch at REF, a remote branch, local branch or sha.  The name is
// read literally, since as SQL a `_` would match any character.  As the SessionStart hook
// it titles a session started in a branch worktree with the worktree's name, unless it has a
// title or is a resumed or forked session, since a fork titled like its parent makes two
// sessions of one name.  The title is the one /rename sets.
static void ReadHook() {
    bool create = wt::_db.cmdline.hook == "create";
    bool remove = wt::_db.cmdline.hook == "remove";
    bool start = wt::_db.cmdline.hook == "sessionstart";
    vrfy(create || remove || start, tempstr()<<"wt.badhook"<<Keyval("hook",wt::_db.cmdline.hook)
         <<Keyval("comment","-hook takes create, remove or sessionstart"));
    tempstr json;
    ind_beg(algo::FileLine_curs, line, algo::Fildes(0)) {
        json << line << eol;
    }ind_end;
    lib_json::FParser parser;
    bool parsed = lib_json::JsonParse(parser, json) && parser.root_node;
    vrfy(parsed, tempstr()<<"wt.badhook"<<Keyval("hook",wt::_db.cmdline.hook)
         <<Keyval("comment","the hook's JSON on stdin did not parse"));
    tempstr checkout(lib_git::ReadCheckout());
    vrfy(checkout != "", tempstr()<<"wt.badhook"<<Keyval("hook",wt::_db.cmdline.hook)
         <<Keyval("comment","the current directory is not in a git checkout"));
    tempstr prefix(tempstr()<<checkout<<"/wt/");
    tempstr name;
    cstring prefix_remote(tempstr() << wt::_db.remote << "/");
    tempstr ref(tempstr() << prefix_remote << "master");
    if (create) {
        strptr full(lib_json::strptr_Get(parser.root_node, "name"));
        int at = FindStr(full, "--");
        name << (at >= 0 ? FirstN(full, at) : full);
        if (at >= 0) {
            ref = RestFrom(full, at + 2);
        }
        vrfy(at < 0 || ref != "", tempstr()<<"wt.badhook"<<Keyval("hook",wt::_db.cmdline.hook)
             <<Keyval("name",full)<<Keyval("comment","nothing follows the -- that names the ref"));
    } else if (remove) {
        strptr path(lib_json::strptr_Get(parser.root_node, "worktree_path"));
        vrfy(StartsWithQ(path, prefix) && ch_N(path) > ch_N(prefix), tempstr()<<"wt.badhook"
             <<Keyval("hook",wt::_db.cmdline.hook)<<Keyval("worktree_path",path)
             <<Keyval("comment","not a branch worktree under wt/ of the main checkout"));
        name << ch_RestFrom(path, ch_N(prefix));
    } else {
        strptr source(lib_json::strptr_Get(parser.root_node, "source"));
        bool untitled = source == "startup" && lib_json::strptr_Get(parser.root_node, "session_title") == "";
        wt::_db.compact = source == "compact";
        if (untitled || wt::_db.compact) {
            strptr cwd(lib_json::strptr_Get(parser.root_node, "cwd"));
            tempstr top(Trimmed(algo::SysEval(tempstr()<<"git -C "<<algo::strptr_ToBash(cwd)
                                              <<" rev-parse --show-toplevel 2>/dev/null", FailokQ(true))));
            if (StartsWithQ(top, prefix) && ch_N(top) > ch_N(prefix)) {
                name << ch_RestFrom(top, ch_N(prefix));
            }
        }
    }
    vrfy(name != "" || start, tempstr()<<"wt.badhook"<<Keyval("hook",wt::_db.cmdline.hook)
         <<Keyval("comment","the hook's JSON names no worktree"));
    algo_lib::Regx_ReadLiteral(wt::_db.cmdline.name, name);
    wt::_db.cmdline.create = create;
    wt::_db.cmdline.prune = remove;
    wt::_db.cmdline.q = true;
    wt::_db.cmdline.ref = ref;
}

// -----------------------------------------------------------------------------

// Move the model session that runs wt into branch worktree wt/<name> through the llp file -llp
// names, and hand it the -task.  Each run reads where the session's shell stands, which the
// tools EnterWorktree and ExitWorktree move, and asks for at most one move: a shell in another
// worktree leaves it (req exit, to:tool:ExitWorktree); a shell outside every worktree enters
// wt/<name> (req enter, to:tool:EnterWorktree: its create hook makes a missing worktree, and the
// name <name>--<ref> starts the branch at REF).  The harness answers the move and runs the same
// command again where the move left the shell.  In wt/<name>, a run after a move tells the user
// the /rename that titles the session (tell rename), since EnterWorktree fires no SessionStart,
// and a -task becomes the to:model req task, whose answer answers the file's head.  A run after a
// move that finds the shell in another worktree stops with wt.enter, so a procedure makes two
// moves at most.
void wt::Enter() {
    vrfy(ch_N(_db.cmdline.llp) > 0, tempstr()<<"wt.enter"
         <<Keyval("comment","-enter asks the model session that runs wt for its moves through an llp file; add -llp:<file>"));
    strptr full(_db.cmdline.name.expr);
    bool valid = ch_N(full) > 0 && ch_N(full) <= 64;
    frep_(i, ch_N(full)) {
        valid = valid && (algo_lib::IdentCharQ(full[i]) || algo::FindChar("./-", full[i]) >= 0);
    }
    vrfy(valid, tempstr()<<"wt.enter"<<Keyval("name",full)
         <<Keyval("comment","-enter names one worktree as EnterWorktree takes it: up to 64 letters, digits, _ . - and /"));
    command::wt expect;
    expect.in = _db.cmdline.in;
    expect.enter = true;
    expect.task = _db.cmdline.task;
    expect.llp = _db.cmdline.llp;
    command::name_ReadStrptrMaybe(expect, _db.cmdline.name.expr);
    tempstr given_argv;
    tempstr expect_argv;
    command::wt_PrintArgv(_db.cmdline, given_argv);
    command::wt_PrintArgv(expect, expect_argv);
    vrfy(given_argv == expect_argv, tempstr()<<"wt.enter"<<Keyval("argv",given_argv)
         <<Keyval("comment","-enter takes only -task, -llp and -in"));
    i32 at = algo::FindStr(full, "--");
    tempstr name(at >= 0 ? FirstN(full, at) : strptr(full));
    tempstr checkout(lib_git::ReadCheckout());
    vrfy(checkout != "", tempstr()<<"wt.enter"<<Keyval("comment","the current directory is not in a git checkout"));
    lib_llp::Open(_db.cmdline.llp);
    lib_llp::FReq *enter = lib_llp::ind_req_Find("enter");
    lib_llp::FReq *exit = lib_llp::ind_req_Find("exit");
    bool moved = (enter && enter->state == llp_State_ok) || (exit && exit->state == llp_State_ok);
    tempstr top(Trimmed(algo::SysEval("git rev-parse --show-toplevel 2>/dev/null", FailokQ(true))));
    bool here = top == algo::DirFileJoin(checkout, algo_lib::WtDir(name));
    bool away = !here && LinkedWorktreeQ();
    vrfy(!(away && moved), tempstr()<<"wt.enter"<<Keyval("worktree",name)<<Keyval("dir",top)
         <<Keyval("comment","after the move the shell stands in another worktree: one the session was launched in,"
                  " which it leaves only by ending (start a session in the target worktree instead), or one EnterWorktree"
                  " made without wt's create hook (txt/exe/wt/README.md)"));
    if (away) {
        (void)lib_llp::Ask("exit", "tool:ExitWorktree", "action:keep");
    } else if (!here) {
        (void)lib_llp::Ask("enter", "tool:EnterWorktree", tempstr()<<"name:"<<full);
    }
    if (here && moved) {
        lib_llp::Tell("rename", tempstr()<<"/rename "<<name<<" titles this session after its worktree wt/"<<name);
    }
    lib_llp::FReq *task = NULL;
    if (here && _db.cmdline.task != "") {
        task = &lib_llp::Ask("task", "model", tempstr()<<"Read AGENTS.md and .llt/branch/"<<name<<".md, then carry out this task in wt/"
                             <<name<<" by the repo's rules: "<<_db.cmdline.task);
    }
    bool failed = task && task->state == llp_State_err;
    tempstr result(task ? tempstr(task->resp) : tempstr()<<"the session works in wt/"<<name);
    if (here && !lib_llp::PendingQ() && failed) {
        lib_llp::Fail(result);
    } else if (here && !lib_llp::PendingQ()) {
        lib_llp::Return(result);
    }
}

// -----------------------------------------------------------------------------

// Select branches by the name regex and perform the requested actions on each;
// -list prints the surviving state.  Under -hook the selection and action come from Claude
// Code's JSON.  wt runs in the main checkout, wherever it starts: its wt/ holds every branch
// worktree, since a worktree nests in no checkout, so each checkout sees the same branches.
void wt::Manage() {
    vrfy(_db.cmdline.task == "", tempstr()<<"wt.task"
         <<Keyval("comment","-task goes with -enter"));
    tempstr checkout(lib_git::ReadCheckout());
    vrfy(checkout != "", "wt: the current directory is not in a git checkout");
    // HEAD is the one ref each worktree holds its own of, so it resolves where wt started: to
    // the ref it names (HEAD@{u}, which AddBranch then fetches), else to its sha (HEAD, HEAD~1)
    bool headref = StartsWithQ(_db.cmdline.ref, "HEAD");
    tempstr full(headref ? GitEval(".", tempstr()<<"rev-parse --symbolic-full-name "<<algo::strptr_ToBash(_db.cmdline.ref)) : tempstr());
    tempstr head(headref && !StartsWithQ(full, "refs/") ? GitEval(".", tempstr()<<"rev-parse --verify -q "<<algo::strptr_ToBash(_db.cmdline.ref)) : tempstr());
    if (StartsWithQ(full, "refs/")) {
        _db.cmdline.ref = full;
    } else if (head != "") {
        _db.cmdline.ref = head;
    }
    algo_lib::PushDir(checkout);
    LoadBranches();
    // -create of a new name makes a branch and its worktree.  A directory that no branch owns
    // (wt/team above wt/team/x) is no worktree git registers.
    wt::FBranch *named = ind_branch_Find(_db.cmdline.name.expr);
    bool fresh = _db.cmdline.create && !named;
    bool notwt = fresh && DirectoryQ(algo_lib::WtDir(_db.cmdline.name.expr));
    if (notwt) {
        prerr("wt.notworktree"
              <<Keyval("dir",algo_lib::WtDir(_db.cmdline.name.expr))
              <<Keyval("comment","the directory is no branch worktree that git registers; nothing created"));
    }
    if (fresh && !notwt) {
        ind_branch_GetOrCreate(_db.cmdline.name.expr).dir = algo_lib::WtDir(_db.cmdline.name.expr);
    }
    // A verdict compares against the upstream branch, so it uses a fresh one; a failed fetch
    // leaves an older master, which only makes fewer branches count as merged.
    if (_db.cmdline.prune || _db.cmdline.verdict) {
        Run(tempstr()<<"git fetch -q "<<algo::strptr_ToBash(_db.remote)<<" master");
    }
    // -prune judges each selected branch before it acts; the remove hook's caller, Claude Code,
    // asked for the removal, so its processes keep no worktree busy.  A listing judges each
    // row as it prints it.
    int nsel=0;
    ind_beg(_db_branch_curs,branch,_db) {
        branch.select = Regx_Match(_db.cmdline.name,branch.name);
        if (branch.select && _db.cmdline.prune) {
            branch.merged = GetMerged(branch);
            branch.idle = GetIdle(branch, _db.cmdline.hook != "");
        }
        nsel += branch.select;
    }ind_end;
    // A pattern such as % selects every branch, unmerged ones included, so -del acts on one
    // branch named exactly; a pattern prints a single-branch -del per branch, which | bash runs,
    // and deletes nothing itself, however many it found.
    wt::FBranch *named_del = _db.cmdline.del ? ind_branch_Find(_db.cmdline.name.expr) : NULL;
    bool exact = nsel == 1 && named_del && named_del->select;
    bool printdel = _db.cmdline.del && nsel > 0 && !exact;
    ind_beg(_db_branch_curs,branch,_db) if (printdel && branch.select) {
        command::wt one;
        one.in = _db.cmdline.in;
        Regx_ReadLiteral(one.name, branch.name);
        one.del = true;
        prlog(command::wt_ToCmdline(one));
    }ind_end;
    if (printdel) {
        prerr("wt.print"
              <<Keyval("comment","printing commands for safety, pipe to |bash to execute"));
    }
    bool nodel = (_db.cmdline.del || _db.cmdline.prune) && nsel == 0 && _db.cmdline.hook == "";
    if (nodel) {
        prerr("wt.nomatch"
              <<Keyval("name",_db.cmdline.name.expr)
              <<Keyval("comment","no branch of this name exists; nothing deleted (wt -list shows them)"));
    }
    // -rename acts alone, on one branch named exactly, as -del does
    bool rename = _db.cmdline.rename != "";
    bool otheraction = _db.cmdline.create || _db.cmdline.prune || _db.cmdline.del || _db.cmdline.hook != "";
    tempstr renamerefusal;
    if (rename && otheraction) {
        renamerefusal << "wt.refuse" << Keyval("name", _db.cmdline.name.expr) << Keyval("comment", "-rename goes alone: give it no other action");
    } else if (rename && nsel == 0) {
        renamerefusal << "wt.nomatch" << Keyval("name", _db.cmdline.name.expr)
                      << Keyval("comment", "no branch of this name exists; nothing renamed (wt -list shows them)");
    } else if (rename && !(nsel == 1 && named && named->select)) {
        renamerefusal << "wt.refuse" << Keyval("name", GetSelectName()) << Keyval("comment", "-rename acts on one branch named exactly; nothing renamed");
    } else if (rename) {
        renamerefusal << GetRenameRefusal(*named, _db.cmdline.rename);
    }
    if (renamerefusal != "") {
        prerr(renamerefusal);
    }
    // A remove hook naming no branch worktree fails, so Claude Code reports the removal as
    // failed; a branch with no worktree stays, since the hook removes only a worktree.
    bool noworktree = _db.cmdline.hook == "remove" && (nsel == 0 || (named && named->dir == ""));
    if (noworktree) {
        prerr("wt.badhook"
              <<Keyval("hook",_db.cmdline.hook)
              <<Keyval("worktree",_db.cmdline.name.expr)
              <<Keyval("comment","git registers no branch worktree at this path; nothing removed"));
    }
    // A -prune keeps a worktree that holds work, and that is no failure; the remove hook fails
    // then, so Claude Code reports the removal as failed and names why.
    tempstr keep(_db.cmdline.hook == "remove" && named && !noworktree ? GetKeep(*named) : tempstr());
    if (keep != "") {
        prerr("wt.badhook"<<Keyval("hook",_db.cmdline.hook)<<Keyval("name",named->name)<<keep);
    }
    // Each selected branch is independent: one that fails is recorded, and the rest still run.
    // Printing the commands of a -del of several branches succeeds and acts on none.
    bool refused = notwt || nodel || noworktree || keep != "" || renamerefusal != "";
    bool act_ok = !refused && !printdel;
    bool ok = !refused;
    if (act_ok && rename) {
        ok = RenameBranch(*named, _db.cmdline.rename);
    }
    ind_beg(_db_branch_curs,branch,_db) if (branch.select && act_ok && !rename) {
        ok = DoBranch(branch) && ok;
    }ind_end;
    if (!ok) {
        algo_lib::_db.exit_code = i32_Max(algo_lib::_db.exit_code, 1);
    }
    // A hook answers on stdout.  Claude Code reads the last line a create
    // prints as the worktree's path, so the path is the last thing it prints;
    // a session start that selected its branch worktree answers with JSON that
    // titles the session after it, and any other output would reach the
    // session as context.  After a compaction the answer is that context: the
    // summary keeps little of the branch file the session read, and the file
    // is what a fresh session of the branch knows.
    wt::FBranch *branch_start = _db.cmdline.hook == "sessionstart" && nsel == 1
        ? ind_branch_Find(_db.cmdline.name.expr) : NULL;
    tempstr branchfile(branch_start ? GetBranchFile(*branch_start) : tempstr());
    tempstr answer;
    if (ok && _db.cmdline.hook == "create") {
        answer << algo::DirFileJoin(algo::GetCurDir(), algo_lib::WtDir(_db.cmdline.name.expr));
    } else if (ok && branch_start && _db.compact && algo::FileQ(branchfile)) {
        tempstr context;
        context << "Compaction summarized this session.  The branch file "
                << GetBranchFile(*branch_start)
                << " holds the branch's goal, decisions and verification.  It reads:\n\n"
                << algo::FileToString(branchfile, algo::FileFlags());
        answer << "{\"hookSpecificOutput\":{\"hookEventName\":\"SessionStart\",\"additionalContext\":";
        lib_json::JsonSerializeString(context, answer);
        answer << "}}";
    } else if (ok && branch_start && !_db.compact) {
        answer << "{\"hookSpecificOutput\":{\"hookEventName\":\"SessionStart\",\"sessionTitle\":";
        lib_json::JsonSerializeString(_db.cmdline.name.expr, answer);
        answer << "}}";
    }
    if (answer != "") {
        prlog(answer);
    }
    // List the selection after the operations, so the listing shows the state they left.
    if (_db.cmdline.list) {
        ListBranches();
        FlushOut(true);
    }
}

// -----------------------------------------------------------------------------

// Move the model session into a branch worktree under -enter; otherwise select branches by the
// name regex and act on each; a run that names no action lists.  Under -hook the name and
// action come from Claude Code's JSON.
void wt::Main() {
    _db.remote = lib_git::GetMasterRemote();
    if (_db.cmdline.hook != "") {
        ReadHook();
    }
    // A run that asks for no action lists, so a bare wt lists every branch
    bool action = _db.cmdline.hook != "" || _db.cmdline.enter || _db.cmdline.create
        || _db.cmdline.rename != "" || _db.cmdline.prune || _db.cmdline.del;
    _db.cmdline.list = _db.cmdline.list || !action;
    // A listing, a prune or a deletion without a name selects every branch; a deletion of
    // several prints the commands and deletes nothing
    if ((_db.cmdline.list || _db.cmdline.prune || _db.cmdline.del) && _db.cmdline.name.expr == "" && _db.cmdline.hook == "") {
        Regx_ReadAcr(_db.cmdline.name, "%", true);
    }
    // The name is required, checked here once the hook's JSON is read.  A session started
    // outside a worktree names none and selects nothing.
    vrfy(_db.cmdline.name.expr != "" || _db.cmdline.hook == "sessionstart", "wt: a name is required: wt <name> ... (see -help)");
    if (_db.cmdline.enter) {
        Enter();
    } else {
        Manage();
    }
}
