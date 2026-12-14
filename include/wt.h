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
// Header: include/wt.h
//

#include "include/algo.h"
#include "include/gen/wt_gen.h"
#include "include/gen/wt_gen.inl.h"

namespace wt { // update-hdr
    // Dear human:
    //     Text from here to the closing curly brace was produced by scanning
    //     source files. Editing this text is futile.
    //     To refresh the contents of this section, run 'update-hdr'.
    //     To convert this section to a hand-written section, remove the word 'update-hdr' from namespace line.

    // -------------------------------------------------------------------
    // cpp/wt/wt.cpp
    //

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
    void Enter();

    // Select branches by the name regex and perform the requested actions on each;
    // -list prints the surviving state.  Under -hook the selection and action come from Claude
    // Code's JSON.  wt runs in the main checkout, wherever it starts: its wt/ holds every branch
    // worktree, since a worktree nests in no checkout, so each checkout sees the same branches.
    void Manage();

    // Move the model session into a branch worktree under -enter; otherwise select branches by the
    // name regex and act on each; a run that names no action lists.  Under -hook the name and
    // action come from Claude Code's JSON.
    //     (user-implemented function, prototype is in amc-generated header)
    // void Main(); // dmmeta.main:wt
}
