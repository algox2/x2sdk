// Copyright (C) 2026 AlgoX2 Corp
// Copyright (C) 2023-2024 AlgoRND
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
// Header: include/lib_git.h
//

#include "include/algo.h"
#include "include/gen/dev_gen.h"
#include "include/gen/dev_gen.inl.h"
#include "include/gen/lib_git_gen.h"
#include "include/gen/lib_git_gen.inl.h"

namespace lib_git { // update-hdr
    // Dear human:
    //     Text from here to the closing curly brace was produced by scanning
    //     source files. Editing this text is futile.
    //     To refresh the contents of this section, run 'update-hdr'.
    //     To convert this section to a hand-written section, remove the word 'update-hdr' from namespace line.

    // -------------------------------------------------------------------
    // cpp/lib/lib_git.cpp
    //

    // Return current git ref, e.g. ac18e6cb142a86136b58561f2f1d63e3ff4b749e
    // Any error output is suppressed.
    tempstr CurrentRef();

    // Return symbolic name for current branch, e.g. AB-12345
    // Any error output is suppressed.
    tempstr CurrentBranch();

    // Return date + gitref string describing most recent commit, e.g. 2017-05-24.21f8ce8
    // The date is the committer date, which survives a rebase; the author date does
    // not move with one and would read stale after a merge.
    tempstr ShortRef();

    // Return most recent log entry.  A merge describes 2 or more commits; a straight
    // commit describes 1 (compare git log -1).
    tempstr LastCommitLog();

    // Return the raw newline-separated output of `git ls-files -m` for DIR, empty if
    // the tree is clean.  The output is untruncated because atf_ci's modfiles
    // tracking needs every line.
    tempstr GitModifiedFiles(strptr dir);

    // Check that DIR is free of git modifications.  If not, throw an exception with MSG.
    void CheckGitCleanX(strptr dir, strptr msg);

    // Return TRUE if REMOTE is a valid git remote
    bool GitRemoteExistsQ(strptr remote);

    // Return TRUE if BRANCH names a local branch, that is when refs/heads/BRANCH exists
    bool GitBranchExistsQ(strptr branch);

    // Get configured user: name <email>
    tempstr GetUser();

    // Get year of latest commit of given file
    u32 GetLastCommitYear(strptr file);

    // The main checkout of the current directory: the directory holding the
    // repository's common git dir, which a worktree shares with its checkout.  Empty
    // outside a repository, and under a git too old to answer --path-format.
    tempstr ReadCheckout();

    // Return the name of the remote that BRANCH of the checkout at DIR tracks, else
    // the checkout's one remote, else origin.  An empty DIR is the current
    // directory.  A checkout may call its remote origin, upstream or after the
    // project, so every tool that fetches or pushes reads the name here.
    tempstr GetRemote(strptr dir, strptr branch);

    // Return the remote that the local master branch tracks, by the rule of
    // GetRemote.
    tempstr GetMasterRemote();

    // Return the identity of the tree in the current directory, whose ssim data is under
    // DATADIR, as the gitinfo, gitref and commitdate of a dev.gitinfo row.  Every
    // field is empty when the tree names no commit.
    // A release tarball has no .git, and an apm -build tree holds a commit of its
    // own, so the tree's DATADIR/dev/gitinfo.ssim names the commit when it holds a
    // row, and outranks git.  A checkout leaves the file empty, and git answers.  A
    // failing git is ordinary, since a machine may have none.
    // The commit moment comes from git as seconds, because a rendered date would
    // have to be parsed back and agree about the timezone.
    dev::Gitinfo GetTreeGitinfo(strptr datadir);
}
