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
