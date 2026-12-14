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
// Target: llrule (exe) -- Select the agent rulesets of a path or target, print them, and load them into a session
// Exceptions: yes
// Source: cpp/llrule/hook.cpp
//
// This file answers a Claude Code hook event: session start, a subagent's start, and a
// tool call.  Rules govern changes to the tree, so a start selects the rulesets of the
// root, an edit that has run (PostToolUse, which Claude Code sends only after a call
// that succeeded) those of the root and of the file it names, a call whose input names
// a target (tool_input.target, a harness's run of a tool, as lltui's intend sends)
// those linked to the target, and any other call, such as Bash or an edit's
// PreToolUse, selects nothing and passes at once.  An edit's PreToolUse comes before
// the permission prompt and before the edit, which may never run, so rules sent then
// would count as delivered for an edit that did not happen.  A start selects ruleset claudecode too, the rules of a Claude Code session,
// which no link names, since only Claude Code sends a start: lltui, which answers its
// own edits through -hook, never gets it.  The session file records the rulesets that
// reached the model; a ruleset the session lacks goes to the model whole.  It records
// the files whose header comment reached the model too, so an edit carries its file's
// header comment once.  Every answer is context, and the hook never refuses a call:
// after an edit it attaches the rules, so the model checks the edit and patches what
// breaks a rule, where a refusal would make it write the whole edit again.  The rulesets an answer carries count as loaded at once.  At a start the
// rules go in as context, which Claude Code cuts at 10,000 characters: a start whose
// context passes _db.cap fails as llrule.startcap, which reaches the model and the user
// by name, and marks nothing loaded.

#include "include/algo.h"
#include "include/llrule.h"
#include <sys/file.h>

// Read the Claude Code hook event json on stdin into PARSER; refuse text that is no json.
void llrule::ParseEvent(lib_json::FParser &parser) {
    tempstr text(algo::FdToString(algo::Fildes(0)));
    lib_json::JsonParse(parser, text);
    lib_json::JsonParse(parser, "");
    vrfy(parser.root_node != NULL, "the hook event on stdin is no json");
}

// Return whether hook event tool TOOL edits the file its input names.
static bool EditToolQ(strptr tool) {
    return tool == "Edit" || tool == "Write" || tool == "MultiEdit" || tool == "NotebookEdit";
}

// Return whether event ROOT is a tool call that loads no rules: it names no target and
// is no edit that has run, such as Bash or Read, whose run or read changes nothing in the
// tree, or an edit's PreToolUse, which comes before the permission prompt and the edit.
static bool NoeditCallQ(lib_json::FNode *root) {
    strptr name = lib_json::strptr_Get(root, "hook_event_name");
    bool edited = name == "PostToolUse" && EditToolQ(lib_json::strptr_Get(root, "tool_name"));
    return (name == "PreToolUse" || name == "PostToolUse") && !edited && lib_json::strptr_Get(root, "tool_input.target") == "";
}

// Load the tables of the checkout of the event at ROOT and select the rulesets the event
// loads: the root's, then those of the file an edit names, every link resolved.  A call
// whose tool_input names a target selects the rulesets linked to that target, by its exact
// name, and refuses a name no target has (llrule.nomatch).  A start selects ruleset
// claudecode and the root's, and any other call selects nothing (see NoeditCallQ).  The checkout is the one -in names, as a harness names its own; with no
// -in, the one that holds the edited file, else the one that holds the event's
// directory, else _db.home, the checkout that holds the llrule binary, else the event's
// directory, so a session that stands outside every checkout gets the rulesets of the
// hook's own.  An edited file selects by its path in its own checkout (see SelectFile),
// whichever checkout the tables come from.  _db.home is the checkout of the binary's real path, else
// of the absolute path it was started by, as settings.json's $CLAUDE_PROJECT_DIR/bin/llrule;
// a binary that neither places, as one copied out of every checkout, leaves it empty, and
// then no tool or recipe runs.  The tools and recipes that run come from _db.home alone,
// never the checkout of the event or of the cwd, and no PATH entry steers them (see SetToolEnv).
void llrule::SelectEvent(lib_json::FNode *root) {
    strptr evcwd = lib_json::strptr_Get(root, "cwd");
    tempstr cwd(algo::GetFullPath(evcwd != "" ? evcwd : strptr(algo::GetCurDir())));
    strptr tool = lib_json::strptr_Get(root, "tool_name");
    strptr file = lib_json::strptr_Get(root, "tool_input.file_path");
    strptr notebook = lib_json::strptr_Get(root, "tool_input.notebook_path");
    strptr target = lib_json::strptr_Get(root, "tool_input.target");
    bool edit = EditToolQ(tool);
    strptr name = file != "" ? file : notebook;
    tempstr path(edit ? llrule::ResolvePath(name, cwd) : tempstr());
    strptr argv0 = algo_lib::_db.argc > 0 ? strptr(algo_lib::_db.argv[0]) : strptr();
    tempstr startdir(algo::StartsWithQ(argv0, "/") ? llrule::GetParentDir(argv0) : tempstr());
    llrule::_db.home = llrule::FindTop(llrule::GetParentDir(algo::GetExePath()),
                                       startdir != "" ? llrule::FindTop(startdir, "") : tempstr());
    tempstr intop(llrule::GetInTop());
    tempstr fallback(llrule::FindTop(cwd, llrule::_db.home != "" ? llrule::_db.home : cwd));
    llrule::LoadTables(intop != "" ? intop : edit ? llrule::FindTop(llrule::GetParentDir(path), fallback) : fallback);
    if (edit) {
        llrule::SelectFile(name, cwd);
    } else if (target != "") {
        llrule::FTarget *ftarget = llrule::ind_target_Find(target);
        vrfy(ftarget, tempstr() << "llrule.nomatch" << Keyval("target", target) << Keyval("comment", "no target of this name"));
        ind_beg(llrule::target_c_llruleset_curs, rs, *ftarget) {
            llrule::SelectRuleset(rs);
        }ind_end;
    } else if (!NoeditCallQ(root)) {
        // a start is Claude Code's alone (lltui sends edits), so it carries ruleset
        // claudecode, and the root's, which govern deciding a change and every text,
        // before any edit
        llrule::FLlruleset *claudecode = llrule::ind_llruleset_Find("claudecode");
        if (claudecode) {
            llrule::SelectRuleset(*claudecode);
        }
        llrule::SelectPath("", true);
    }
}

// Return S with each character outside [A-Za-z0-9_.-] replaced by _, safe as a file name.
static tempstr GetSafeName(strptr s) {
    tempstr ret;
    frep_(k, s.n_elems) {
        char c = s.elems[k];
        ret << (algo_lib::IdentCharQ(c) || c == '_' || c == '.' || c == '-' ? c : '_');
    }
    return ret;
}

// Return the directory of the session of event ROOT, beside its transcript: the
// session id under the transcript's directory, else the transcript's name.
static tempstr GetSessionDir(lib_json::FNode *root) {
    strptr tpath = lib_json::strptr_Get(root, "transcript_path");
    strptr stem = algo::EndsWithQ(tpath, ".jsonl") ? algo::ch_FirstN(tpath, ch_N(tpath) - ch_N(strptr(".jsonl"))) : tpath;
    tempstr session(GetSafeName(lib_json::strptr_Get(root, "session_id")));
    return tempstr(algo::DirFileJoin(llrule::GetParentDir(tpath), session != "" ? strptr(session) : algo::StripDirName(stem)));
}

// Return the session file of the event at ROOT, beside its transcript:
// <session>/llrule.ssim, or <session>/subagents/agent-<id>.llrule.ssim, under the
// directory of the transcript.  A subagent's event may name the subagent's own
// transcript, agent-<id>.jsonl, which lies in that subagents directory already.  Claude
// Code deletes the directory with the transcript.  -sess names the file in place of
// these, for a harness that keeps a chain's session file itself, as lltui does.
static tempstr GetSessPath(lib_json::FNode *root) {
    if (llrule::_db.cmdline.sess != "") {
        return tempstr(llrule::_db.cmdline.sess);
    }
    strptr tpath = lib_json::strptr_Get(root, "transcript_path");
    vrfy(algo::EndsWithQ(tpath, ".jsonl"), "the event names no transcript_path, beside which the session's rulesets are kept");
    strptr stem = algo::ch_FirstN(tpath, ch_N(tpath) - ch_N(strptr(".jsonl")));
    tempstr agent(GetSafeName(lib_json::strptr_Get(root, "agent_id")));
    tempstr ret;
    if (algo::StartsWithQ(algo::StripDirName(stem), "agent-")) {
        ret << stem << ".llrule.ssim";
    } else if (agent != "") {
        ret << GetSessionDir(root) << "/subagents/agent-" << agent << ".llrule.ssim";
    } else {
        ret << GetSessionDir(root) << "/llrule.ssim";
    }
    return ret;
}

// Open session file PATH into SESSFILE, creating it, and lock it until SESSFILE closes,
// so the runs of one session's parallel tool calls take turns.  The wait for the lock
// lasts -lockwait seconds at most, then fails as llrule.lockwait: a holder runs src_ed
// and a recipe per ruleset it sends, each for up to _db.timeout seconds, so the calls
// of a batch could queue past Claude Code's hook timeout, which drops their answer
// unannounced, where a failure reaches the model by name.  Mark each ruleset the file
// holds as loaded, keep the row of a ruleset the loaded checkout lacks in
// SESSFILE.other, since an event in another checkout loaded it, with each skill row
// (llrule.Sessskill, which lltui writes), and add each file whose header comment it
// holds to sesssrc.
void llrule::OpenSessfile(llrule::FSessfile &sessfile, strptr path) {
    algo::CreateDirRecurse(llrule::GetParentDir(path), true, 0700);
    sessfile.path = path;
    sessfile.fd.fd = algo::OpenFile(path, algo::FileFlags(algo_FileFlags_read | algo_FileFlags_append | algo_FileFlags__throw));
    // the lock belongs to this run alone: a child (src, a recipe) that outlives its
    // timeout must not hold it and stall every later event of the session
    vrfy(fcntl(sessfile.fd.fd.value, F_SETFD, FD_CLOEXEC) == 0, tempstr() << "the session file could not be made close-on-exec: " << path);
    int rc = flock(sessfile.fd.fd.value, LOCK_EX | LOCK_NB);
    for (int k = 0; rc != 0 && errno == EWOULDBLOCK && k < llrule::_db.cmdline.lockwait * 50; k++) {
        usleep(20000);
        rc = flock(sessfile.fd.fd.value, LOCK_EX | LOCK_NB);
    }
    vrfy(rc == 0 || errno != EWOULDBLOCK, tempstr() << "llrule.lockwait" << Keyval("path", path)
         << Keyval("lockwait", llrule::_db.cmdline.lockwait)
         << Keyval("comment", "another llrule run of this session held the session file's lock that long"));
    vrfy(rc == 0, tempstr() << "the session file could not be locked: " << path);
    tempstr text(algo::FdToString(sessfile.fd.fd));
    ind_beg(algo::Line_curs, line, text) {
        llrule::Sessruleset row;
        llrule::Sesssrc srcrow;
        llrule::Sessskill skillrow;
        // an older llrule wrote pending:Y for a ruleset a start selected and left for the
        // next edit; it never reached the model.  The reader ignores the attr it no longer
        // knows, so the row parses; it is dropped here, matching no branch below, and the
        // ruleset counts as not loaded and goes whole to the model at the next event that
        // selects it.  An older llrule refused an edit and wrote sent:Y for a ruleset whose
        // text the refusal carried, which reached the model: that row reads as loaded.  Its
        // llrule.Sesscall rows, one per turn of refused calls, match no row type and are
        // dropped
        algo::Tuple tuple;
        bool older = false;
        if (algo::GetTypeTag(line) == "llrule.Sessruleset") {
            bool parsed = algo::Tuple_ReadStrptrMaybe(tuple, line);
            older = parsed && algo::attr_GetString(tuple, "pending") == "Y";
        }
        bool sessrs = false;
        if (!older) {
            sessrs = llrule::Sessruleset_ReadStrptrMaybe(row, line);
        }
        llrule::FLlruleset *rs = sessrs ? llrule::ind_llruleset_Find(row.llruleset) : NULL;
        if (rs) {
            rs->loaded = true;
        } else if (sessrs || llrule::Sessskill_ReadStrptrMaybe(skillrow, line)) {
            sessfile.other << line << eol;
        } else if (llrule::Sesssrc_ReadStrptrMaybe(srcrow, line) && srcrow.src != "") {
            llrule::ind_sesssrc_GetOrCreate(srcrow.src);
        }
    }ind_end;
}

// Replace the text of open session file SESSFILE with a row per ruleset loaded, the rows
// of the rulesets the loaded checkout lacks, as read, then a row per file whose header
// comment reached the model.  The file is rewritten in place, since a rename would leave
// a waiting run holding the lock of a file that is gone.
void llrule::WriteSessfile(llrule::FSessfile &sessfile) {
    tempstr text;
    ind_beg(llrule::_db_llruleset_curs, rs, llrule::_db) if (rs.loaded) {
        llrule::Sessruleset row;
        row.llruleset = rs.llruleset;
        text << row << eol;
    }ind_end;
    text << sessfile.other;
    ind_beg(llrule::_db_sesssrc_curs, sesssrc, llrule::_db) {
        llrule::Sesssrc row;
        row.src = sesssrc.src;
        text << row << eol;
    }ind_end;
    vrfy(algo::TruncateFile(sessfile.fd.fd, 0), tempstr() << "the session file could not be rewritten: " << sessfile.path);
    algo::WriteFileX(sessfile.fd.fd, algo::strptr_ToMemptr(text));
}

// Return the hook answer to an event as -f asks: json for Claude Code, LEAD then TEXT as
// additionalContext of event NAME, the event's hook_event_name, and never a
// permissionDecision; with -f:name the line BRIEF, "context", the rulesets and the header
// comment's file, as a test reads it; with -f:pc that line, then TEXT, the rules alone,
// for a harness that answers the call itself and words its own lead-in from BRIEF
// (lltui's GetLead).
static tempstr GetAnswer(strptr name, strptr lead, strptr text, strptr brief) {
    tempstr ret;
    if (llrule::_db.cmdline.f == command_llrule_f_name) {
        ret << brief;
    } else if (llrule::_db.cmdline.f == command_llrule_f_pc) {
        ret << brief << "\n" << text;
    } else {
        ret << "{\"hookSpecificOutput\":{\"hookEventName\":";
        lib_json::JsonSerializeString(name, ret);
        ret << ",\"additionalContext\":";
        lib_json::JsonSerializeString(tempstr() << lead << text, ret);
        ret << "}}";
    }
    return ret;
}

// Answer the event at ROOT and return the answer, or "" when the session has every
// ruleset the event selects and the header comment of the file an edit names.  Every
// answer is context and marks its rulesets loaded at once.  A start's is the rulesets;
// it carries no header comment, since it names no file, and one whose context passes
// _db.cap fails as llrule.startcap.  A call's (an edit that has run, or a run of a
// target) is the rulesets, then the header comment; an edit's json leads with a
// sentence naming them that asks the model to check the edit and correct what breaks
// a rule.  A session start after /clear or a
// compaction forgets the session's rulesets and header comments, since those drop them
// from the model's context.
static tempstr AnswerEvent(lib_json::FNode *root) {
    strptr name = lib_json::strptr_Get(root, "hook_event_name");
    strptr source = lib_json::strptr_Get(root, "source");
    tempstr sesspath(GetSessPath(root));
    llrule::SelectEvent(root);
    llrule::FSessfile sessfile;
    llrule::OpenSessfile(sessfile, sesspath);
    llrule::SetToolEnv();
    bool reset = name == "SessionStart" && (source == "compact" || source == "clear");
    bool ran = name == "PostToolUse";
    bool call = ran || name == "PreToolUse";
    bool edit = ran && EditToolQ(lib_json::strptr_Get(root, "tool_name"));
    ind_beg(llrule::_db_llruleset_curs, rs, llrule::_db) {
        rs.loaded = rs.loaded && !reset;
    }ind_end;
    llrule::OrderSelection(true);
    tempstr text;
    algo::ListSep ls_now(", ");
    tempstr now;
    tempstr sent;
    ind_beg(llrule::_db_c_want_curs, rs, llrule::_db) {
        now << ls_now << rs.llruleset;
        sent << " " << rs.llruleset;
        llrule::PutPc(rs, true, text);
        rs.loaded = true;
    }ind_end;
    // a start's context past the cap would be cut by Claude Code; the error leaves the
    // session file as it was, so nothing counts as loaded (agents.bound)
    vrfy(call || ch_N(text) <= llrule::_db.cap, tempstr() << "llrule.startcap" << Keyval("size", ch_N(text))
         << Keyval("cap", llrule::_db.cap) << Keyval("rulesets", algo::Trimmed(sent))
         << Keyval("comment", "the context of a start exceeds the cap; Claude Code cuts it at 10,000 characters"));
    if (reset) {
        llrule::sesssrc_RemoveAll();
        ch_RemoveAll(sessfile.other);
    }
    tempstr header(call ? llrule::GetHeaderComment(true) : tempstr());
    if (header != "") {
        llrule::ind_sesssrc_GetOrCreate(llrule::GetSrcKey());
    }
    bool answer = sent != "" || header != "";
    llrule::WriteSessfile(sessfile);
    tempstr lead;
    tempstr brief;
    brief << "context" << sent;
    // the lead-in of Claude Code's json alone: a target's call comes only from a harness,
    // whose -f:pc answer drops it and which words its own (lltui's GetLead)
    if (edit) {
        lead << (now != "" ? tempstr() << "Rulesets " << now << " apply to this edit, which has run.  " : tempstr());
        lead << (header != "" ? tempstr() << "The header comment of " << llrule::_db.src << " states rules for that file.  " : tempstr());
        lead << "They follow.  Check the edit against them and correct the file where it breaks one.\n\n";
    }
    if (call) {
        text << header;
        brief << (header != "" ? tempstr() << " header " << llrule::_db.src : tempstr());
    }
    return answer ? GetAnswer(name, lead, text, brief) : tempstr();
}

// Answer the Claude Code hook event on stdin: print the hook json, or nothing when the
// session has every ruleset the event selects.  A call that loads no rules (see
// NoeditCallQ) passes at once and leaves the session file as it was.  The hook never fails a
// session: an error reaches the model and the user as a message that names it, and
// llrule exits 0.
void llrule::RunHook() {
    lib_json::FParser parser;
    tempstr out;
    try {
        llrule::ParseEvent(parser);
        if (!NoeditCallQ(parser.root_node)) {
            out = AnswerEvent(parser.root_node);
        }
    } catch (algo_lib::ErrorX &x) {
        strptr name = parser.root_node ? lib_json::strptr_Get(parser.root_node, "hook_event_name") : strptr();
        tempstr msg;
        msg << "llrule failed: " << x.str << ".  The rulesets of this event may be missing: run"
            << " bin/llrule -path:<file> for each file you change and bin/llrule -target:<tool> for each tool you run, and bin/llrule claudecode -path:. at a start.";
        tempstr json;
        json << "{\"systemMessage\":";
        lib_json::JsonSerializeString(msg, json);
        if (name != "") {
            json << ",\"hookSpecificOutput\":{\"hookEventName\":";
            lib_json::JsonSerializeString(name, json);
            json << ",\"additionalContext\":";
            lib_json::JsonSerializeString(msg, json);
            json << "}";
        }
        json << "}";
        out = llrule::_db.cmdline.f == command_llrule_f_name ? tempstr("error")
            : llrule::_db.cmdline.f == command_llrule_f_pc ? tempstr() << "error\n" << msg : json;
    }
    if (out != "") {
        prlog(out);
    }
}
