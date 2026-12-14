// Copyright (C) 2026 AlgoX2 Corp
// Copyright (C) 2023-2024 AlgoRND
// Copyright (C) 2020-2021 Astra
// Copyright (C) 2017-2019 NYSE | Intercontinental Exchange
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
// Target: lib_git (lib) -- Helpful git wrappers
// Exceptions: yes
// Source: cpp/lib/lib_git.cpp
//
// Side checkouts: a side checkout is a clone a tool keeps of another repository beside
// the code (a dataset of rows, a knowledge base of pages).  The tool owns the clone:
// it makes it, and brings it to its remote branch by moving it there.  GetCloneCredOpt,
// CloneRepo, GetDefaultBranch, RebasingQ, GetLostCommits, GetKeptBranches and MoveClone
// are the git steps every such tool takes; each tool decides what a refusal says.
// InstallMergeDriver routes a side checkout's ssimfiles through acr_dm before a merge.
//
// Generated files: a file under a directory that a dev.gendir row names is generated;
// FindGendir is the one test every tool makes, so the set of generated directories is
// one table.
//

#include "include/algo.h"
#include "include/lib_git.h"

// Return current git ref, e.g. ac18e6cb142a86136b58561f2f1d63e3ff4b749e
// Any error output is suppressed.
tempstr lib_git::CurrentRef() {
    return tempstr(Trimmed(SysEval("git rev-parse HEAD 2>/dev/null", FailokQ(false))));
}

// -----------------------------------------------------------------------------

// Return symbolic name for current branch, e.g. AB-12345
// Any error output is suppressed.
tempstr lib_git::CurrentBranch() {
    return tempstr(Trimmed(SysEval("git symbolic-ref --short -q HEAD 2>/dev/null", FailokQ(false))));
}

// -----------------------------------------------------------------------------

// Return date + gitref string describing most recent commit, e.g. 2017-05-24.21f8ce8
// The date is the committer date, which survives a rebase; the author date does
// not move with one and would read stale after a merge.
tempstr lib_git::ShortRef() {
    return tempstr(Trimmed(SysEval("git log --pretty=format:'%cd.%h' --date=short -1",FailokQ(false))));
}

// -----------------------------------------------------------------------------

// Return most recent log entry.  A merge describes 2 or more commits; a straight
// commit describes 1 (compare git log -1).
tempstr lib_git::LastCommitLog() {
    return tempstr(SysEval("git log HEAD~..HEAD",FailokQ(true)));
}

// -----------------------------------------------------------------------------

// Return the raw newline-separated output of `git ls-files -m` for DIR, empty if
// the tree is clean.  The output is untruncated because atf_ci's modfiles
// tracking needs every line.
tempstr lib_git::GitModifiedFiles(strptr dir) {
    return tempstr(SysEval(tempstr()<<"git ls-files -m "<<dir, FailokQ(false)));
}

// -----------------------------------------------------------------------------

// Check that DIR is free of git modifications.  If not, throw an exception with MSG.
void lib_git::CheckGitCleanX(strptr dir, strptr msg) {
    tempstr mod = lib_git::GitModifiedFiles(dir);
    vrfy(mod=="", tempstr()<<msg<<Keyval("modified_files",mod));
}

// -----------------------------------------------------------------------------

// Return TRUE if REMOTE is a valid git remote
bool lib_git::GitRemoteExistsQ(strptr remote) {
    tempstr git_rem = SysEval("git remote 2>&1", FailokQ(false));
    ind_beg(algo::Line_curs, str, git_rem) {
        if (str == remote) {
            return true;
        }
    }ind_end;
    return false;
}

// -----------------------------------------------------------------------------

// Return TRUE if BRANCH names a local branch, that is when refs/heads/BRANCH exists
bool lib_git::GitBranchExistsQ(strptr branch) {
    tempstr cmd;
    cmd << "git show-ref --verify --quiet " << algo::strptr_ToBash(tempstr() << "refs/heads/" << branch);
    return algo::SysCmd(cmd, FailokQ(true)) == 0;
}

// -----------------------------------------------------------------------------

// Get configured user: name <email>
tempstr lib_git::GetUser() {
    tempstr ret;
    tempstr name(Trimmed(SysEval("git config user.name 2>/dev/null", FailokQ(true))));
    tempstr email(Trimmed(SysEval("git config user.email 2>/dev/null", FailokQ(true))));
    if (ch_N(name)) {
        ret << name;
        if (ch_N(email)) {
            ret << " <" << email << ">";
        }
    }
    return ret;
}

// Get year of latest commit of given file
u32 lib_git::GetLastCommitYear(strptr file) {
    cstring cmd = tempstr() << "git log -1 --pretty=format:%ci " << file;
    tempstr date(Trimmed(SysEval(cmd, FailokQ(false))));
    return ParseU32(date,0);
}

// -----------------------------------------------------------------------------

// The main checkout of the current directory: the directory holding the
// repository's common git dir, which a worktree shares with its checkout.  Empty
// outside a repository, and under a git too old to answer --path-format.
tempstr lib_git::ReadCheckout() {
    tempstr gitdir(Trimmed(SysEval("git rev-parse --path-format=absolute --git-common-dir 2>/dev/null",FailokQ(true))));
    return tempstr(gitdir == "" ? strptr() : Pathcomp(gitdir,"/RL"));
}

// -----------------------------------------------------------------------------

// Return the directory of the worktree of the current directory's repository whose HEAD
// is refs/heads/BRANCH, the whole ref compared; empty when no worktree checks BRANCH
// out, and outside a repository.  A tool run from one checkout reaches the work of
// another branch there.
tempstr lib_git::FindWorktree(strptr branch) {
    tempstr list(SysEval("git worktree list --porcelain 2>/dev/null",FailokQ(true)));
    tempstr want(tempstr() << "branch refs/heads/" << branch);
    tempstr path;
    tempstr ret;
    ind_beg(algo::Line_curs,line,list) {
        if (StartsWithQ(line,"worktree ")) {
            path = ch_RestFrom(line,ch_N(strptr("worktree ")));
        } else if (branch != "" && line == strptr(want) && ret == "") {
            ret = path;
        }
    }ind_end;
    return ret;
}

// -----------------------------------------------------------------------------

// Return the name of the remote that BRANCH of the checkout at DIR tracks, else
// the checkout's one remote, else origin.  An empty DIR is the current
// directory.  A checkout may call its remote origin, upstream or after the
// project, so every tool that fetches or pushes reads the name here.
tempstr lib_git::GetRemote(strptr dir, strptr branch) {
    tempstr git("git");
    if (dir != "") {
        git << " -C " << strptr_ToBash(dir);
    }
    tempstr key(tempstr() << "branch." << branch << ".remote");
    tempstr tracked(Trimmed(SysEval(tempstr() << git << " config --get " << strptr_ToBash(key) << " 2>/dev/null",FailokQ(true),1024)));
    tempstr remotes(Trimmed(SysEval(tempstr() << git << " remote 2>/dev/null",FailokQ(true),64*1024)));
    bool one = remotes != "" && FindChar(remotes,'\n') == -1;
    return tempstr(tracked != "" ? strptr(tracked) : one ? strptr(remotes) : strptr("origin"));
}

// -----------------------------------------------------------------------------

// Return the remote that the local master branch tracks, by the rule of
// GetRemote.
tempstr lib_git::GetMasterRemote() {
    return GetRemote("","master");
}

// -----------------------------------------------------------------------------

// Return the identity of the tree in the current directory, whose ssim data is under
// DATADIR, as the gitinfo, gitref and commitdate of a dev.gitinfo row.  Every
// field is empty when the tree names no commit.
// A release tarball has no .git, and an apm -build tree holds a commit of its
// own, so the tree's DATADIR/dev/gitinfo.ssim names the commit when it holds a
// row, and outranks git.  A checkout leaves the file empty, and git answers.  A
// failing git is ordinary, since a machine may have none.
// The commit moment comes from git as seconds, because a rendered date would
// have to be parsed back and agree about the timezone.
dev::Gitinfo lib_git::GetTreeGitinfo(strptr datadir) {
    dev::Gitinfo ret;
    dev::Gitinfo row;
    bool from_file = dev::Gitinfo_ReadStrptrMaybe(row, Trimmed(FileToString(DirFileJoin(datadir, "dev/gitinfo.ssim"), algo::FileFlags())))
        && ch_N(row.gitref) > 0;
    if (from_file) {
        ret.gitinfo = row.gitinfo;
        ret.gitref = row.gitref;
        ret.commitdate = row.commitdate;
    } else {
        tempstr out = SysEval("git log -1 --date=short --format=%ad.%h%n%H%n%ct 2>/dev/null", algo::FailokQ(true));
        int line_n = 0;
        ind_beg(algo::Line_curs,line,out) {
            u64 secs = 0;
            if (line_n == 0) {
                ret.gitinfo = line;
            } else if (line_n == 1) {
                ret.gitref = line;
            } else if (line_n == 2 && u64_ReadStrptrMaybe(secs, line)) {
                ret.commitdate = algo::UnTime(i64(secs) * algo::UNTIME_PER_SEC);
            }
            line_n++;
        }ind_end;
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Return the git options that give a new clone the credential of this machine, or an
// empty string when it holds none.  CREDFILE names a credential file the caller holds;
// when empty, ~/.git-credentials is used when it exists.
// A CI runner writes its per-job token into ~/.git-credentials keyed by host alone, so
// the lookup has to match by host and path (useHttpPath) or it answers with the runner's
// token.  The options go on the clone, which records them in its own config, so every
// later fetch, pull and push uses them and the user's global git config is untouched.
tempstr lib_git::GetCloneCredOpt(strptr credfile) {
    tempstr home(strptr(getenv(algo_lib::dev_envvar_HOME)));
    tempstr helper;
    if (credfile != "") {
        helper<<"store --file="<<credfile;
    } else if (algo::FileQ(algo::DirFileJoin(home,".git-credentials"))) {
        helper<<"store";
    }
    tempstr ret;
    if (helper != "") {
        ret<<" -c "<<algo::strptr_ToBash(tempstr()<<"credential.helper="<<helper)<<" -c credential.useHttpPath=true";
    }
    return ret;
}

// -----------------------------------------------------------------------------

// Clone SRC into DIR on branch REF, or on the remote's default branch when REF is empty,
// with the credential options of GetCloneCredOpt(CREDFILE), and return git's exit
// status.  A REF the remote lacks fails the clone and leaves nothing behind.  DRY prints
// the clone instead of running it.
int lib_git::CloneRepo(strptr src, strptr dir, strptr ref, strptr credfile, bool dry) {
    tempstr cmd;
    cmd<<"git clone -q"<<GetCloneCredOpt(credfile);
    if (ref != "") {
        cmd<<" -b "<<algo::strptr_ToBash(ref);
    }
    cmd<<" "<<algo::strptr_ToBash(src)<<" "<<algo::strptr_ToBash(dir);
    return algo::SysCmd(cmd,algo::FailokQ(true),algo::DryrunQ(dry));
}

// -----------------------------------------------------------------------------

// Return the default branch of REMOTE as the checkout at DIR records it, or empty when it
// records none.  The remote's name may hold a slash, so the branch follows the whole
// prefix.
tempstr lib_git::GetDefaultBranch(strptr dir, strptr remote) {
    tempstr prefix(tempstr()<<"refs/remotes/"<<remote<<"/");
    tempstr cmd;
    cmd<<"git -C "<<algo::strptr_ToBash(dir)<<" symbolic-ref -q "<<algo::strptr_ToBash(tempstr()<<prefix<<"HEAD")<<" 2>/dev/null";
    tempstr ref(algo::Trimmed(algo::SysEval(cmd,algo::FailokQ(true),1024,false)));
    return tempstr(algo::StartsWithQ(ref,prefix) ? strptr(algo::ch_RestFrom(ref,ch_N(prefix))) : strptr());
}

// -----------------------------------------------------------------------------

// True when the checkout at DIR is in the middle of a rebase, where a replay that hit a
// conflict leaves it.  Git is asked where each of the two rebase state directories would
// live, one question per directory, since --git-path resolves a single path and a second
// name in one call reads as a revision and fails with "ambiguous argument".
bool lib_git::RebasingQ(strptr dir) {
    bool ret = false;
    tempstr git(tempstr()<<"git -C "<<algo::strptr_ToBash(dir));
    ind_beg(algo::Sep_curs, state, "rebase-merge rebase-apply", ' ') {
        tempstr path(algo::Trimmed(algo::SysEval(tempstr()<<git<<" rev-parse --git-path "<<state<<" 2>/dev/null",algo::FailokQ(true),4096,false)));
        if (path != "" && !algo::StartsWithQ(path,"/")) {
            path = algo::DirFileJoin(dir,path);
        }
        ret = ret || (path != "" && algo::DirectoryQ(path));
    }ind_end;
    return ret;
}

// -----------------------------------------------------------------------------

// Return the commits, one line each, that moving the clone at DIR to branch REF loses:
// those on the local branch REF, which the move resets, and those on a detached HEAD,
// which the move leaves, when no remote has them.
tempstr lib_git::GetLostCommits(strptr dir, strptr ref) {
    tempstr git(tempstr()<<"git -C "<<algo::strptr_ToBash(dir));
    tempstr head(tempstr()<<"refs/heads/"<<ref);
    bool have = algo::SysCmd(tempstr()<<git<<" rev-parse -q --verify "<<algo::strptr_ToBash(head)<<" >/dev/null",algo::FailokQ(true)) == 0;
    bool attached = algo::SysCmd(tempstr()<<git<<" symbolic-ref -q HEAD >/dev/null",algo::FailokQ(true)) == 0;
    tempstr ret;
    if (have) {
        ret<<algo::SysEval(tempstr()<<git<<" log --oneline "<<algo::strptr_ToBash(head)<<" --not --remotes",algo::FailokQ(true),64*1024,false);
    }
    if (!attached) {
        ret<<algo::SysEval(tempstr()<<git<<" log --oneline HEAD --not --branches --remotes",algo::FailokQ(true),64*1024,false);
    }
    return tempstr(algo::Trimmed(ret));
}

// -----------------------------------------------------------------------------

// Return a line "<branch> <count>" for each local branch of the clone at DIR other than
// REF that holds commits no remote has.  Moving the clone to REF leaves such a branch as
// it is, and the caller tells its owner to push it.
tempstr lib_git::GetKeptBranches(strptr dir, strptr ref) {
    tempstr git(tempstr()<<"git -C "<<algo::strptr_ToBash(dir));
    tempstr branches(algo::SysEval(tempstr()<<git<<" for-each-ref --format='%(refname:short)' refs/heads",algo::FailokQ(true),64*1024,false));
    tempstr ret;
    ind_beg(algo::Line_curs,branch,branches) {
        tempstr count;
        if (branch != "" && branch != ref) {
            count<<algo::Trimmed(algo::SysEval(tempstr()<<git<<" rev-list --count "<<algo::strptr_ToBash(tempstr()<<"refs/heads/"<<branch)<<" --not --remotes",algo::FailokQ(true),1024,false));
        }
        if (count != "" && count != "0") {
            ret<<branch<<" "<<count<<eol;
        }
    }ind_end;
    return ret;
}

// -----------------------------------------------------------------------------

// Move the clone at DIR to REMOTE's branch REF: discard its uncommitted changes and
// untracked files, and point the local branch REF at the remote branch.  Return git's
// exit status.  DRY prints the move instead of running it.  The caller first saves what
// the clone holds that it wants to keep, and refuses a clone whose commits the move
// loses (GetLostCommits).
int lib_git::MoveClone(strptr dir, strptr remote, strptr ref, bool dry) {
    tempstr git(tempstr()<<"git -C "<<algo::strptr_ToBash(dir));
    tempstr cmd;
    cmd<<git<<" reset -q --hard && "<<git<<" clean -qfd"
       <<" && "<<git<<" checkout -q -B "<<algo::strptr_ToBash(ref)<<" "<<algo::strptr_ToBash(tempstr()<<remote<<"/"<<ref);
    return algo::SysCmd(cmd,algo::FailokQ(true),algo::DryrunQ(dry));
}

// -----------------------------------------------------------------------------

// Return the merge.acr_dm.driver line that runs bin/acr_dm-merge of the code checkout at
// TOP, an absolute path, from any working directory.  When the script is gone (the
// checkout was deleted) the line merges the file as text with markers, names the remedy
// in an acr_dm-merge.missing line, and reports a conflict, as bin/gitconfig-setup's
// line does.  Git substitutes each %-placeholder as a single-quoted word, so every
// placeholder stands outside double quotes, where the shell expands nothing in a file name.
tempstr lib_git::GetMergeDriverLine(strptr top) {
    tempstr ret;
    ret<<"t="<<algo::strptr_ToBash(top)<<"; if [ -x \"$t/bin/acr_dm-merge\" ]; then exec \"$t/bin/acr_dm-merge\" %O %A %B %L %P;"
       <<" else echo \"acr_dm-merge.missing  path:\"%P\"  comment:\\\"$t/bin/acr_dm-merge is gone, so the ssimfile is merged as text;"
       <<" rerun the tool that merged from the top of a built code checkout, which writes this line again\\\"\" >&2;"
       <<" git merge-file -L ours -L base -L theirs %A %O %B; false; fi";
    return ret;
}

// Set the local git config key KEY of the checkout at DIR to VALUE when it holds another
// value, and return git's exit status, 0 when nothing was written.  Worktrees share one
// config file, and each write takes its lock, so an equal value is never written again.
static int SetConfigKey(strptr dir, strptr key, strptr value) {
    tempstr git(tempstr()<<"git -C "<<algo::strptr_ToBash(dir)<<" config");
    tempstr cur(algo::SysEval(tempstr()<<git<<" --get "<<algo::strptr_ToBash(key)<<" 2>/dev/null",algo::FailokQ(true),64*1024,false));
    int ret = 0;
    if (algo::Trimmed(cur) != value) {
        ret = algo::SysCmd(tempstr()<<git<<" "<<algo::strptr_ToBash(key)<<" "<<algo::strptr_ToBash(value),algo::FailokQ(true));
    }
    return ret;
}

// Route every *.ssim merge in the dataset checkout at DIR through acr_dm, row by row:
// append the attribute "*.ssim merge=acr_dm" to the info/attributes of DIR's common git
// directory, which every worktree of the dataset reads, and set merge.acr_dm.driver to the
// line of GetMergeDriverLine for the code checkout in the working directory, which every
// tool runs from (txt/rule/acr_dm.md, Driver and inputs).  Each write happens only when
// the value differs.  Every tool step that merges in a dataset checkout calls this first.
// A working directory without bin/acr_dm-merge, or DIR outside any git checkout, changes
// nothing; a failed write prints lib_git.merge_driver, and the merge goes on as text.
void lib_git::InstallMergeDriver(strptr dir) {
    tempstr top(algo::GetCurDir());
    tempstr common(algo::Trimmed(algo::SysEval(tempstr()<<"git -C "<<algo::strptr_ToBash(dir)<<" rev-parse --path-format=absolute --git-common-dir 2>/dev/null"
                                               ,algo::FailokQ(true),4096,false)));
    if (common != "" && algo::FileQ(algo::DirFileJoin(top,"bin/acr_dm-merge"))) {
        strptr attr("*.ssim merge=acr_dm");
        tempstr attrfile(algo::DirFileJoin(common,"info/attributes"));
        tempstr attrs(algo::FileToString(attrfile,algo::FileFlags()));
        bool ok = true;
        if (algo::FindStr(tempstr()<<"\n"<<attrs, tempstr()<<"\n"<<attr<<"\n") == -1) {
            algo::CreateDirRecurse(algo::GetDirName(attrfile));
            tempstr text;
            text<<attrs<<(attrs == "" || algo::EndsWithQ(attrs,"\n") ? "" : "\n")<<attr<<"\n";
            ok = algo::SafeStringToFile(text,attrfile);
        }
        ok = ok && SetConfigKey(dir,"merge.acr_dm.driver",GetMergeDriverLine(top)) == 0;
        ok = ok && SetConfigKey(dir,"merge.acr_dm.name","Resolve conflicts in ssim files") == 0;
        if (!ok) {
            prerr("lib_git.merge_driver"
                  <<Keyval("dir",dir)
                  <<Keyval("comment","the dataset's ssimfiles merge as text, since the acr_dm driver could not be installed")
                  <<Keyval("hint",tempstr()<<"check "<<attrfile<<" and git -C "<<dir<<" config merge.acr_dm.driver"));
        }
    }
}

// -----------------------------------------------------------------------------

// Return the dev.gendir row of the nearest directory above the checkout file PATH, or NULL
// when no tool writes a directory above it.  A tool that loads dev.gendir (each tool that
// links lib_git) tells a generated file by this lookup; each ancestor is looked up whole.
lib_git::FGendir *lib_git::FindGendir(strptr path) {
    lib_git::FGendir *ret = NULL;
    for (int i = ch_N(path) - 1; i > 0 && !ret; i--) {
        if (path[i] == '/') {
            ret = lib_git::ind_gendir_Find(FirstN(path,i));
        }
    }
    return ret;
}
