// Copyright (C) 2026 AlgoX2 Corp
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
// Target: lib_llp (lib) -- The llp file: a tool asks its reqs there, a harness answers them, checked
// Exceptions: yes
// Header: include/lib_llp.h
//

#include "include/gen/lib_llp_gen.h"
#include "include/gen/lib_llp_gen.inl.h"

namespace lib_llp { // update-hdr
    // Dear human:
    //     Text from here to the closing curly brace was produced by scanning
    //     source files. Editing this text is futile.
    //     To refresh the contents of this section, run 'update-hdr'.
    //     To convert this section to a hand-written section, remove the word 'update-hdr' from namespace line.

    // -------------------------------------------------------------------
    // cpp/lib_llp/file.cpp
    //

    // Return REQ, folded from its rows, as one llp.req row: each attribute that
    // holds a value, the key, to and text always, and the state last.
    tempstr GetRow(lib_llp::FReq &req);

    // Return the name of the invocation whose file is PATH: the file name with
    // no directory and no .llp, which is the key of its head req.
    tempstr GetName(strptr path);

    // Return the path of the file of the child procedure that the to:proc req
    // KEY of the file PATH starts: <name>.<key>.llp beside PATH.  The name is a
    // function of the parent's, so a harness that restarts finds the same child.
    tempstr GetChildPath(strptr path, strptr key);

    // Start the run of the tool on the llp file PATH, the value of its -llp flag:
    // take the file's run lock, creating the file when missing, and read its
    // reqs.  Another run that holds the lock fails this one as llp.busy, naming
    // its pid, and this run writes nothing.  The lock lasts until Close or exit.
    void Open(strptr path);

    // End the run of the tool: drop the run lock and the reqs, so the process may
    // open another file.  An exit ends the run as well.
    void Close();

    // Return the req KEY of this run's file, posting it when the file lacks it:
    // a question for TO (model, agent, user, tool:<name>, proc) with TEXT and
    // ATTRS, ssim attributes among schema, chain and model.  The run waits on it:
    // while its state is open, PendingQ is true.  A rerun gets the same req, with
    // the answer the harness wrote; a key the file holds with another question
    // fails as llp.mismatch.  The reference lasts until Close.
    lib_llp::FReq &Ask(strptr key, strptr to, strptr text, strptr attrs = "");

    // Post TEXT for the user as the req KEY, to:tell, which the run never waits
    // on; the harness shows it once and sets it ok, so a rerun shows it no more.
    // Its own to value tells it from a to:user question, which the run waits on.
    void Tell(strptr key, strptr text);

    // Keep VALUE under KEY in this run's file, a req no one but the tool answers:
    // the tool's memory across runs, which a later run reads with ind_req_Find.
    // A value the file holds already writes nothing.
    void Note(strptr key, strptr value);

    // Say whether the procedure holds the land slot of the worktree of BRANCH,
    // ON, as the req hold, to:hold, which the tool writes ok itself, so no harness
    // answers it; an empty BRANCH names the harness's own worktree.  A harness
    // with a land slot (lltui) lets no work but the procedure's own sub-tasks land
    // in that worktree while the last hold says Y and the head is open (HoldQ); a
    // harness with none reads past it.  A value the file holds already, or a
    // release of a file with no hold, writes nothing.
    void Hold(bool on, strptr branch = "");

    // True when the procedure of the file Load or Open read holds the land slot of
    // the worktree its req hold names: that req says Y (Hold) and its head is open.
    bool HoldQ();

    // True when a req this run asked for is open: the tool returns from Main, and
    // the harness runs it again once it answers.
    bool PendingQ();

    // Answer the head of this run's file with RESULT: the procedure ended, ok
    void Return(strptr result);

    // Answer the head of this run's file with WHY: the procedure failed
    void Fail(strptr why);

    // Read the llp file PATH into the reqs, each folded from its rows, in the
    // order of their first rows: the harness's view of an invocation.  A process
    // that holds a run lock reads its own file at Open, and loads no file.
    void Load(strptr path);

    // Make PATH the file of an invocation that runs CMD, the harness's part of a
    // start: append the head req, to:proc with CMD as its text, unless the file
    // holds that head.  A head with another command fails as llp.mismatch.
    void Create(strptr path, strptr cmd);

    // Write the harness's answer to the req KEY of the file PATH: STATE (ok,
    // err, or open to ask again) and RESP, the answer or the error.  An ok
    // answer to a req with a schema must follow it, and no answer may hold a
    // secret (CheckAnswer); an open state writes RESP only when it holds one, the
    // error of the answer the harness asks again for (RetryQ).
    void Fill(strptr path, strptr key, llp::State state, strptr resp);

    // Return the pid of the run that holds the lock of the llp file PATH, 0 when
    // none does or the file is missing; this process's own lock names its pid.
    i32 HolderPid(strptr path);

    // Load the llp file PATH and return what its harness does next: done once
    // the head holds its answer; answer while a req besides the head is open;
    // wait while a run holds the lock; else run the head's command (GetRunCmd).
    // A file with no head fails as llp.nohead.
    lib_llp::Next GetNext(strptr path);

    // Return the command that runs the invocation of the llp file PATH, which
    // Load read: the text of its head with -llp:PATH after it.  Its stdin is
    // /dev/null, since the tool reads every answer from the file.
    tempstr GetRunCmd(strptr path);

    // -------------------------------------------------------------------
    // cpp/lib_llp/lib_llp.cpp
    //

    // Split SPEC, a model spec <model>[.<level>] (opus55.4), into MODEL, an
    // lltdb.model id or short name, and LEVEL, the digits after its last dot, an
    // lltdb.effort level; LEVEL is empty when the spec ends in no dot and digits.
    // The caller resolves both against its tables, so llt, lltui and every tool
    // that passes a spec on read one syntax.
    void SplitModelSpec(strptr spec, strptr &model, strptr &level);

    // Return TEXT with a sentence asking for JSON that follows SCHEMA after it,
    // or TEXT itself when SCHEMA is empty.
    tempstr AddSchema(strptr text, strptr schema);

    // Return the text a harness sends a model for a to:model req with TEXT and
    // SCHEMA (AddSchema), after the line naming RESP, the error of its last
    // answer, when the harness asks the req again (an open req whose resp holds
    // the error, RetryQ); a req on its first ask has an empty RESP.
    tempstr AskText(strptr text, strptr schema, strptr resp);

    // True when a harness asks a req to TO, whose resp holds RESP, once more after
    // its answer failed with ERR, instead of filling it err: a to:model req whose
    // answer broke its schema (lib_llp.schema) on its first ask (RESP empty).  The
    // harness writes the req open with ERR as its resp, which AskText sends.
    bool RetryQ(strptr to, strptr resp, strptr err);

    // Check ANSWER, the answer to a request with SCHEMA (empty for none), and
    // return the error, a tuple, or empty when it passes.  An answer to a
    // request with a schema must parse as JSON that follows it, and becomes the
    // JSON text alone: a reply that fences its JSON in ``` lines loses the
    // fence.  No answer may hold the value of a variable a dev.cred row names;
    // the error names the variable, never the value.
    tempstr CheckAnswer(strptr schema, cstring &answer);
}
