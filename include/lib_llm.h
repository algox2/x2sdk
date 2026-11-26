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
// Target: lib_llm (lib) -- Hold a model session and run each AiEval as a turn on it
// Exceptions: yes
// Header: include/lib_llm.h
//

#include "include/gen/lib_llm_gen.h"
#include "include/gen/lib_llm_gen.inl.h"

namespace lib_llm { // update-hdr
    // Dear human:
    //     Text from here to the closing curly brace was produced by scanning
    //     source files. Editing this text is futile.
    //     To refresh the contents of this section, run 'update-hdr'.
    //     To convert this section to a hand-written section, remove the word 'update-hdr' from namespace line.

    // -------------------------------------------------------------------
    // cpp/lib_llm/lib_llm.cpp
    //

    // Create a session with a fresh uuid and return it.  The caller sets the fields that shape
    // its turns (dir, claude, model, settings, ...) before the first StartEval, and when done
    // runs StopEval, which kills every process of a turn still in flight, then deletes the
    // record with session_Delete, which kills claude's process group alone.
    lib_llm::FSession &CreateSession();

    // Start the next turn of SESSION as SESSION.proc; return true when it started.  The prompt
    // is read from IN_FILE, the answer written to OUT_FILE as claude's json result, claude's
    // complaints to ERR_FILE.  A non-empty SCHEMA is the json schema the answer must fit.  The
    // first turn names the session (`--session-id`), each later one resumes it (`--resume`).
    // Under _db.dry_run the command is printed as `lib_llm.dry_run` and nothing starts.
    //
    // The process runs in its own process group, so one signal asks claude to stop.  Claude
    // Code starts each Bash-tool command in a group of its own; each command inherits claude's
    // environment, which carries `LLM_SESSION=<session>`, so the session's processes are those
    // whose environment names it (see KillSession).  The environment also carries
    // `LLM_TOOL=<program>` (see GetTool), which a hook reads.  The command is bash, which sets
    // the mark and becomes SESSION.claude, so the pid is claude's.  Task, wake-up and timer tools are
    // withheld, since a turn ends with its answer.  Only the command line's settings apply
    // (see GetTurnSettings); MCP servers and slash commands are off.
    bool StartEval(lib_llm::FSession &session, algo::strptr in_file, algo::strptr out_file, algo::strptr err_file, algo::strptr schema);

    // Send SIG to process group PGID, and to nobody when PGID is not a group id, since 0 would
    // name the caller's own group.
    void SignalGroup(int pgid, int sig);

    // SIGKILL every process of session SESSION: claude and each command it started, wherever
    // claude put it (see StartEval).  The mark in a process's environment survives its parent,
    // so the call reaches the commands of a session whose owner died, by id alone.  It returns
    // once no process carries the mark, or after a second, so a lock a killed command held is
    // free.  A kill that found a process logs `lib_llm.kill`.  An empty SESSION kills nobody,
    // and neither does a call under _db.dry_run, which prints the session it would kill.
    void KillSession(algo::strptr session);

    // End the turn of SESSION and everything it started.  A claude still running is asked to
    // stop through its process group and given ten seconds; then every process of the session
    // is killed (see KillSession), since a command can outlive claude, and SESSION.proc is
    // reaped.  Call it after a turn ends by itself too: it clears what the turn left behind.
    // A session that started no turn has nothing to kill.
    void StopEval(lib_llm::FSession &session);

    // Read the answer of SESSION's last turn from OUT_FILE, where StartEval had claude write
    // it.  SESSION.subtype gets the answer's `subtype` (`success`, or why not; empty when the
    // file holds no whole answer), SESSION.answer its `structured_output` as one line of json,
    // or its `result` text when the turn had no schema, SESSION.is_error whether the answer is
    // an error (claude answers an API error with subtype `success`), and SESSION.refused whether
    // the API refused the turn (see RefusedQ).  Claude answers a resumed session with the totals
    // of the whole session, its earlier turns included, so an answer that names its cost sets
    // SESSION's dollars and the tokens of every model, subagents included.  Its models join
    // SESSION.model_list.  A cut answer, or one with no cost, leaves the totals as they were.
    // First, the person's async Stop hooks run once more (RunStopHooks).
    void FinishEval(lib_llm::FSession &session, algo::strptr out_file);

    // Run one turn of SESSION to its end: ask PROMPT, with the answer fitting SCHEMA when it is
    // not empty, and wait up to SECS seconds; a turn past them is stopped.  The turn's files
    // are STEM.prompt, STEM.json (claude's answer) and STEM.err.  The answer and its cost are
    // on SESSION afterwards (see FinishEval); the turn answered when SESSION.subtype is
    // `success` and SESSION.is_error is false.
    // For a caller that does nothing else meanwhile; a caller with its own loop calls
    // StartEval, reaps SESSION.proc, then StopEval and FinishEval.
    void Eval(lib_llm::FSession &session, algo::strptr prompt, algo::strptr schema, int secs, algo::strptr stem);
}
