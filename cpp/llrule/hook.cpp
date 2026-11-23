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
// root, an edit those of the root and of the file it names, and a call that edits no
// file, such as Bash, selects nothing and passes at once.  The session file records the
// rulesets that reached the model; a ruleset the session lacks goes to the model whole.
// It records the files whose header comment reached the model too, so an edit carries
// its file's header comment once.  Before an edit, the hook refuses the call, with the
// rules as the reason, so the model issues it again with the rules in view.  The refusal
// marks the rulesets sent and records the hash of the call (tool name and input) with
// the rulesets it sent or named: the model reads a refusal only after its turn, so every
// other call that selects a sent ruleset, such as a later call of the same turn, is
// refused too, until that refused call comes again, which shows the model read the
// refusals, and marks the rulesets of its record loaded.  At a start the rules go in as
// context, which Claude Code cuts at 10,000 characters, so the hook adds whole rulesets
// up to the cap and keeps the rest pending for the next edit.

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

// Return whether event ROOT is the call of a tool that edits no file, such as Bash or Read:
// running or reading changes nothing in the tree, so the call loads no rules.
static bool NoeditCallQ(lib_json::FNode *root) {
    return lib_json::strptr_Get(root, "hook_event_name") == "PreToolUse" && !EditToolQ(lib_json::strptr_Get(root, "tool_name"));
}

// Load the tables of the checkout of the event at ROOT and select the rulesets the event
// loads: the root's, then those of the file an edit names, every link resolved.  A start
// selects the root's alone, and a call that edits no file selects nothing (see
// NoeditCallQ).  The checkout is the one that holds the edited file, else the one
// that holds the event's directory, else _db.home, the checkout that holds the llrule
// binary, else the one -in names, so a session that stands outside every checkout gets
// the rulesets of the hook's own.  _db.home is the checkout of the binary's real path, else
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
    bool edit = EditToolQ(tool);
    strptr name = file != "" ? file : notebook;
    tempstr path(edit ? llrule::ResolvePath(name, cwd) : tempstr());
    strptr argv0 = algo_lib::_db.argc > 0 ? strptr(algo_lib::_db.argv[0]) : strptr();
    tempstr startdir(algo::StartsWithQ(argv0, "/") ? llrule::GetParentDir(argv0) : tempstr());
    llrule::_db.home = llrule::FindTop(llrule::GetParentDir(algo::GetExePath()),
                                       startdir != "" ? llrule::FindTop(startdir, "") : tempstr());
    tempstr fallback(llrule::FindTop(cwd, llrule::_db.home != "" ? llrule::_db.home
                                     : llrule::GetParentDir(algo::GetFullPath(llrule::_db.cmdline.in))));
    llrule::LoadTables(edit ? llrule::FindTop(llrule::GetParentDir(path), fallback) : fallback);
    if (edit) {
        llrule::SelectFile(name, cwd);
    } else if (!NoeditCallQ(root)) {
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

// Return the session file of the event at ROOT, beside its transcript:
// <session>/llrule.ssim, or <session>/subagents/agent-<id>.llrule.ssim, under the
// directory of the transcript.  A subagent's event may name the subagent's own
// transcript, agent-<id>.jsonl, which lies in that subagents directory already.  Claude
// Code deletes the directory with the transcript.
static tempstr GetSessPath(lib_json::FNode *root) {
    strptr tpath = lib_json::strptr_Get(root, "transcript_path");
    vrfy(algo::EndsWithQ(tpath, ".jsonl"), "the event names no transcript_path, beside which the session's rulesets are kept");
    strptr stem = algo::ch_FirstN(tpath, ch_N(tpath) - ch_N(strptr(".jsonl")));
    strptr base = algo::StripDirName(stem);
    tempstr session(GetSafeName(lib_json::strptr_Get(root, "session_id")));
    tempstr agent(GetSafeName(lib_json::strptr_Get(root, "agent_id")));
    tempstr dir(algo::DirFileJoin(llrule::GetParentDir(tpath), session != "" ? strptr(session) : base));
    tempstr ret;
    if (algo::StartsWithQ(base, "agent-")) {
        ret << stem << ".llrule.ssim";
    } else if (agent != "") {
        ret << dir << "/subagents/agent-" << agent << ".llrule.ssim";
    } else {
        ret << dir << "/llrule.ssim";
    }
    return ret;
}

// Open session file PATH into SESSFILE, creating it, and lock it until SESSFILE closes,
// so the runs of one session's parallel tool calls take turns.  The wait for the lock
// lasts -lockwait seconds at most, then fails as llrule.lockwait: a holder runs src_ed
// and a recipe per ruleset it sends, each for up to _db.timeout seconds, so the calls
// of a batch could queue past Claude Code's hook timeout, which drops their answer
// unannounced, where a failure reaches the model by name.  Mark each ruleset the file
// holds as loaded, pending or sent, keep the row of a ruleset the loaded checkout lacks in
// SESSFILE.other, since an event in another checkout loaded it, add each file whose
// header comment it holds to sesssrc, and each refused call it holds to sesscall.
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
        llrule::Sesscall callrow;
        bool sessrs = llrule::Sessruleset_ReadStrptrMaybe(row, line);
        llrule::FLlruleset *rs = sessrs ? llrule::ind_llruleset_Find(row.llruleset) : NULL;
        if (rs) {
            rs->sent = row.sent;
            rs->pending = row.pending && !row.sent;
            rs->loaded = !row.pending && !row.sent;
        } else if (sessrs) {
            sessfile.other << line << eol;
        } else if (llrule::Sesssrc_ReadStrptrMaybe(srcrow, line) && srcrow.src != "") {
            llrule::ind_sesssrc_GetOrCreate(srcrow.src);
        } else if (llrule::Sesscall_ReadStrptrMaybe(callrow, line) && callrow.call != "") {
            llrule::ind_sesscall_GetOrCreate(callrow.call).rulesets = callrow.rulesets;
        }
    }ind_end;
}

// Replace the text of open session file SESSFILE with a row per ruleset loaded, pending
// and sent, the rows of the rulesets the loaded checkout lacks, as read, then a row per
// file whose header comment reached the model and a row per refused call whose reissue
// has not come, with the rulesets it would mark loaded.  The file
// is rewritten in place, since a rename would leave a waiting run holding the lock of a
// file that is gone.
void llrule::WriteSessfile(llrule::FSessfile &sessfile) {
    tempstr text;
    frep_(pass, 3) {
        ind_beg(llrule::_db_llruleset_curs, rs, llrule::_db) {
            if (pass == 0 ? rs.loaded : pass == 1 ? rs.pending : rs.sent) {
                llrule::Sessruleset row;
                row.llruleset = rs.llruleset;
                row.pending = pass == 1;
                row.sent = pass == 2;
                text << row << eol;
            }
        }ind_end;
    }
    text << sessfile.other;
    ind_beg(llrule::_db_sesssrc_curs, sesssrc, llrule::_db) {
        llrule::Sesssrc row;
        row.src = sesssrc.src;
        text << row << eol;
    }ind_end;
    ind_beg(llrule::_db_sesscall_curs, sesscall, llrule::_db) {
        if (sesscall.rulesets != "") {
            llrule::Sesscall row;
            row.call = sesscall.call;
            row.rulesets = sesscall.rulesets;
            text << row << eol;
        }
    }ind_end;
    vrfy(algo::TruncateFile(sessfile.fd.fd, 0), tempstr() << "the session file could not be rewritten: " << sessfile.path);
    algo::WriteFileX(sessfile.fd.fd, algo::strptr_ToMemptr(text));
}

// Return whether every ruleset that RS depends on reached the model.
static bool DepsLoadedQ(llrule::FLlruleset &rs) {
    bool ret = true;
    ind_beg(llrule::llruleset_c_llrulesetdep_curs, dep, rs) {
        ret = ret && dep.p_dep->loaded;
    }ind_end;
    return ret;
}

// Return whether ruleset RS, as text ONE, goes to the model after TEXT: always in a
// refusal (DENY), and at a start when the two fit the cap and every ruleset RS depends on
// reached the model.
static bool FitQ(bool deny, strptr text, strptr one, llrule::FLlruleset &rs) {
    return deny || (ch_N(text) + ch_N(one) <= llrule::_db.cap && DepsLoadedQ(rs));
}

// Return the hook answer to an event as -f asks: json for Claude Code, or with -f:name a
// line with the decision and the rulesets, as a test reads it.  NAME is the event's
// hook_event_name; DENY says the answer refuses the call; TEXT is the reason or context.
static tempstr GetAnswer(strptr name, bool deny, strptr text, strptr brief) {
    tempstr ret;
    if (llrule::_db.cmdline.f == command_llrule_f_name) {
        ret << brief;
    } else {
        ret << "{\"hookSpecificOutput\":{\"hookEventName\":";
        lib_json::JsonSerializeString(name, ret);
        ret << (deny ? ",\"permissionDecision\":\"deny\",\"permissionDecisionReason\":" : ",\"additionalContext\":");
        lib_json::JsonSerializeString(text, ret);
        ret << "}}";
    }
    return ret;
}

// Return the key under which the session file records the tool call of event ROOT: the
// hash, in hex, of what the call does: its tool name and its tool input as json.  Two
// hashes, CRC-32 and CRC-32C, make 64 bits.
static tempstr GetCallKey(lib_json::FNode *root) {
    tempstr call(lib_json::strptr_Get(root, "tool_name"));
    lib_json::FNode *input = lib_json::node_Find(root, "tool_input");
    call << "\n";
    if (input) {
        lib_json::JsonSerialize(input, call);
    }
    const u8 *data = (const u8*)call.ch_elems;
    u64 hash = (u64(algo::CRC32IEEE(0, data, ch_N(call))) << 32) | algo::CRC32Step(0, data, ch_N(call));
    tempstr ret;
    u64_PrintHex(hash, ret, 16, false, false);
    return ret;
}

// Answer the event at ROOT and return the answer, or "" when the session has every
// ruleset the event selects and the header comment of the file an edit names.  A ruleset
// counts as loaded once its whole text reached the model: as context at a start, or,
// after a refusal that sent it, once that refused call comes again, which the model
// issues only after its turn ends and it reads the refusals.  Each refusal records its
// call with the rulesets it sent or named unread; a reissue marks those alone loaded and
// empties the record, so a repeat of a call refused long ago marks nothing.  A call that
// selects a sent ruleset is refused too, with the names of the sent rulesets alone, since
// their text is in another refusal; this covers the other calls of a turn the model
// issued before it read the first refusal, and refuses as well a changed call of a later
// turn, which the hook cannot tell from those; its own reissue passes.  A refusal carries
// the header comment after the rulesets; a start carries none, since it names no file.  A
// session start after /clear or a compaction forgets the session's rulesets, header
// comments and refused calls, since those drop them from the model's context.
static tempstr AnswerEvent(lib_json::FNode *root) {
    strptr name = lib_json::strptr_Get(root, "hook_event_name");
    strptr source = lib_json::strptr_Get(root, "source");
    tempstr sesspath(GetSessPath(root));
    llrule::SelectEvent(root);
    llrule::FSessfile sessfile;
    llrule::OpenSessfile(sessfile, sesspath);
    llrule::SetToolEnv();
    bool reset = name == "SessionStart" && (source == "compact" || source == "clear");
    bool deny = name == "PreToolUse";
    tempstr callkey(deny ? GetCallKey(root) : tempstr());
    llrule::FSesscall *again = deny ? llrule::ind_sesscall_Find(callkey) : NULL;
    ind_beg(algo::Word_curs, key, again ? strptr(again->rulesets) : strptr()) {
        llrule::FLlruleset *rs = llrule::ind_llruleset_Find(key);
        if (rs && rs->sent) {
            rs->loaded = true;
            rs->sent = false;
        }
    }ind_end;
    if (again) {
        ch_RemoveAll(again->rulesets);
    }
    ind_beg(llrule::_db_llruleset_curs, rs, llrule::_db) {
        rs.loaded = rs.loaded && !reset;
        rs.sent = rs.sent && !reset;
        rs.pending = rs.pending && !reset;
        if (rs.pending) {
            llrule::SelectRuleset(rs);
        }
    }ind_end;
    if (reset) {
        llrule::sesscall_RemoveAll();
    }
    llrule::OrderSelection(true);
    tempstr text;
    algo::ListSep ls_now(", ");
    algo::ListSep ls_start(", ");
    algo::ListSep ls_rest(", ");
    algo::ListSep ls_unread(", ");
    tempstr now;
    tempstr start;
    tempstr rest;
    tempstr unread;
    tempstr sent;
    ind_beg(llrule::_db_c_want_curs, rs, llrule::_db) {
        if (deny && rs.sent) {
            unread << ls_unread << rs.llruleset;
        } else {
            // the recipes run only for a ruleset whose text without their output fits
            tempstr bare;
            llrule::PutPc(rs, false, bare);
            bool fit = FitQ(deny, text, bare, rs);
            tempstr one;
            if (fit) {
                llrule::PutPc(rs, true, one);
            }
            bool send = fit && FitQ(deny, text, one, rs);
            if (send && rs.pending) {
                start << ls_start << rs.llruleset;
            } else if (send) {
                now << ls_now << rs.llruleset;
            } else {
                rest << ls_rest << rs.llruleset;
            }
            sent << (send ? tempstr() << " " << rs.llruleset : tempstr());
            text << (send ? strptr(one) : strptr());
            rs.loaded = send && !deny;
            rs.sent = send && deny;
            rs.pending = !send;
        }
    }ind_end;
    if (reset) {
        llrule::sesssrc_RemoveAll();
        ch_RemoveAll(sessfile.other);
    }
    tempstr header(deny ? llrule::GetHeaderComment(true) : tempstr());
    if (header != "") {
        llrule::ind_sesssrc_GetOrCreate(llrule::GetSrcKey());
    }
    bool answer = deny ? sent != "" || unread != "" || header != "" : llrule::c_want_N() > 0;
    if (deny && answer) {
        // the rulesets whose text this refusal holds or names in another of the turn
        tempstr rulesets(tempstr() << sent << " " << unread);
        algo::Replace(rulesets, ",", "");
        llrule::ind_sesscall_GetOrCreate(callkey).rulesets = algo::Trimmed(rulesets);
    }
    llrule::WriteSessfile(sessfile);
    tempstr body;
    tempstr brief;
    if (deny) {
        body << (now != "" ? tempstr() << "Rulesets " << now << " apply to this call and were not loaded.  " : tempstr());
        body << (start != "" ? tempstr() << "Rulesets " << start << " apply to every edit and did not fit the context of the start.  " : tempstr());
        body << (unread != "" ? tempstr() << "Rulesets " << unread << " apply to this call; their text is in an earlier refusal, of this turn or one before.  " : tempstr());
        body << (header != "" ? tempstr() << "The header comment of " << llrule::_db.src << " states rules for that file.  " : tempstr());
        body << (text != "" || header != "" ? "They follow.  " : "") << "Check the call against them, then issue it again.\n\n" << text << header;
        brief << "deny" << sent << (start != "" ? tempstr() << " pending " << start : tempstr());
        brief << (unread != "" ? tempstr() << " unread " << unread : tempstr());
        brief << (header != "" ? tempstr() << " header " << llrule::_db.src : tempstr());
    } else {
        body << text << (rest != "" ? tempstr() << "Rulesets " << rest << " apply too; they load whole at the next edit.\n" : tempstr());
        brief << "context" << sent << (rest != "" ? tempstr() << " pending " << rest : tempstr());
    }
    algo::Replace(brief, ",", "");
    return answer ? GetAnswer(name, deny, body, brief) : tempstr();
}

// Answer the Claude Code hook event on stdin: print the hook json, or nothing when the
// session has every ruleset the event selects.  A call that edits no file passes at once
// and leaves the session file as it was (see NoeditCallQ).  The hook never fails a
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
            << " bin/llrule -path:<file> for each file you change.";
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
        out = llrule::_db.cmdline.f == command_llrule_f_name ? tempstr("error") : json;
    }
    if (out != "") {
        prlog(out);
    }
}
