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

    // Return the directory of the worktree of the current directory's repository whose HEAD
    // is refs/heads/BRANCH, the whole ref compared; empty when no worktree checks BRANCH
    // out, and outside a repository.  A tool run from one checkout reaches the work of
    // another branch there.
    tempstr FindWorktree(strptr branch);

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

    // Return the git options that give a new clone the credential of this machine, or an
    // empty string when it holds none.  CREDFILE names a credential file the caller holds;
    // when empty, ~/.git-credentials is used when it exists.
    // A CI runner writes its per-job token into ~/.git-credentials keyed by host alone, so
    // the lookup has to match by host and path (useHttpPath) or it answers with the runner's
    // token.  The options go on the clone, which records them in its own config, so every
    // later fetch, pull and push uses them and the user's global git config is untouched.
    tempstr GetCloneCredOpt(strptr credfile);

    // Clone SRC into DIR on branch REF, or on the remote's default branch when REF is empty,
    // with the credential options of GetCloneCredOpt(CREDFILE), and return git's exit
    // status.  A REF the remote lacks fails the clone and leaves nothing behind.  DRY prints
    // the clone instead of running it.
    int CloneRepo(strptr src, strptr dir, strptr ref, strptr credfile, bool dry);

    // Return the default branch of REMOTE as the checkout at DIR records it, or empty when it
    // records none.  The remote's name may hold a slash, so the branch follows the whole
    // prefix.
    tempstr GetDefaultBranch(strptr dir, strptr remote);

    // True when the checkout at DIR is in the middle of a rebase, where a replay that hit a
    // conflict leaves it.  Git is asked where each of the two rebase state directories would
    // live, one question per directory, since --git-path resolves a single path and a second
    // name in one call reads as a revision and fails with "ambiguous argument".
    bool RebasingQ(strptr dir);

    // Return the commits, one line each, that moving the clone at DIR to branch REF loses:
    // those on the local branch REF, which the move resets, and those on a detached HEAD,
    // which the move leaves, when no remote has them.
    tempstr GetLostCommits(strptr dir, strptr ref);

    // Return a line "<branch> <count>" for each local branch of the clone at DIR other than
    // REF that holds commits no remote has.  Moving the clone to REF leaves such a branch as
    // it is, and the caller tells its owner to push it.
    tempstr GetKeptBranches(strptr dir, strptr ref);

    // Move the clone at DIR to REMOTE's branch REF: discard its uncommitted changes and
    // untracked files, and point the local branch REF at the remote branch.  Return git's
    // exit status.  DRY prints the move instead of running it.  The caller first saves what
    // the clone holds that it wants to keep, and refuses a clone whose commits the move
    // loses (GetLostCommits).
    int MoveClone(strptr dir, strptr remote, strptr ref, bool dry);

    // Return the merge.acr_dm.driver line that runs bin/acr_dm-merge of the code checkout at
    // TOP, an absolute path, from any working directory.  When the script is gone (the
    // checkout was deleted) the line merges the file as text with markers, names the remedy
    // in an acr_dm-merge.missing line, and reports a conflict, as bin/gitconfig-setup's
    // line does.  Git substitutes each %-placeholder as a single-quoted word, so every
    // placeholder stands outside double quotes, where the shell expands nothing in a file name.
    tempstr GetMergeDriverLine(strptr top);

    // Route every *.ssim merge in the dataset checkout at DIR through acr_dm, row by row:
    // append the attribute "*.ssim merge=acr_dm" to the info/attributes of DIR's common git
    // directory, which every worktree of the dataset reads, and set merge.acr_dm.driver to the
    // line of GetMergeDriverLine for the code checkout in the working directory, which every
    // tool runs from (txt/rule/acr_dm.md, Driver and inputs).  Each write happens only when
    // the value differs.  Every tool step that merges in a dataset checkout calls this first.
    // A working directory without bin/acr_dm-merge, or DIR outside any git checkout, changes
    // nothing; a failed write prints lib_git.merge_driver, and the merge goes on as text.
    void InstallMergeDriver(strptr dir);

    // Return the dev.gendir row of the nearest directory above the checkout file PATH, or NULL
    // when no tool writes a directory above it.  A tool that loads dev.gendir (each tool that
    // links lib_git) tells a generated file by this lookup; each ancestor is looked up whole.
    lib_git::FGendir *FindGendir(strptr path);
}
