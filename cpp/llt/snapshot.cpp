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
// Target: llt (exe) -- Large language tool
// Exceptions: yes
// Source: cpp/llt/snapshot.cpp
//
// Snapshots of a worktree at each prompt.  Claude Code's UserPromptSubmit hook
// runs -snapshot as the user submits a prompt: it commits the worktree as it
// stands, with every change and untracked file, in a commit that no branch
// holds, and leaves the commit pending for the session.  The proxy then binds
// it: the first call of the session whose new messages hold the prompt is the
// turn the prompt starts, and the snapshot segment takes that turn's parent,
// the end of the conversation the user saw.  So a snapshot pairs a tree with
// a conversation, and a worktree made from its commit continues from there.

#include "include/algo.h"
#include "include/llt.h"

#include "include/lib_json.h"
#include "include/lib_prefix.h"

#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>

// True when SESSION is a session id that names a file and a ref: non-empty,
// one path component, and valid in ref snap/<session>.
static bool SessionNameQ(strptr session) {
    return session != "" && algo::FindChar(session, '/') == -1 && lib_prefix::RefNameQ(tempstr() << "snap/" << session);
}

// Return the path of the pending snapshot of session SESSION in the repo.
static tempstr GetPendingPath(strptr session) {
    tempstr ret(algo::DirFileJoin(algo::DirFileJoin(llt::_db.cmdline.repo, "pending"), session));
    return ret;
}

// Run the git command CMD and return its output, trimmed.  OK becomes false
// when it already was or the command exits nonzero.
static tempstr RunGit(strptr cmd, bool &ok) {
    int status = 0;
    tempstr ret;
    if (ok) {
        ret = algo::Trimmed(algo::SysEval(tempstr() << cmd << " 2>/dev/null", algo::FailokQ(true), 1 << 24, false, &status));
    }
    ok = ok && status == 0;
    return ret;
}

// Commit the worktree whose top is TOP and whose git dir is GIT_DIR, for
// session SESSION, and return the commit, or an empty string when a git step
// fails.  The commit holds the tree that `git add -A` makes from a copy of the
// worktree's index, so the index, HEAD and every branch stay as they were.  The
// copy keeps the index's modification time, so git re-reads each file it
// would re-read with the index itself.
// Its parent is HEAD, none when HEAD is unborn.  Ref refs/llt/<commit> keeps
// it from git's garbage collection.
static tempstr CommitWorktree(strptr top, strptr git_dir, strptr session) {
    tempstr dir(algo::DirFileJoin(git_dir, "llt"));
    algo::CreateDirRecurse(dir, false, 0700);
    tempstr index(algo::DirFileJoin(dir, tempstr() << "snapshot.index." << getpid()));
    tempstr real(algo::DirFileJoin(git_dir, "index"));
    struct stat real_stat;
    if (stat(Zeroterm(real), &real_stat) == 0) {
        algo::CopyFileX(real, index, 0600);
        // git re-reads a file whose index entry is as new as the index file;
        // a copy dated now would hide a same-second, same-size edit
#if defined(__MACH__)
        struct timespec times[2] = {real_stat.st_atimespec, real_stat.st_mtimespec};
#else
        struct timespec times[2] = {real_stat.st_atim, real_stat.st_mtim};
#endif
        (void)utimensat(AT_FDCWD, Zeroterm(index), times, 0);
    }
    tempstr git;
    git << "git -C " << algo::strptr_ToBash(top);
    bool ok = true;
    (void)RunGit(tempstr() << "GIT_INDEX_FILE=" << algo::strptr_ToBash(index) << " " << git << " add -A", ok);
    tempstr tree(RunGit(tempstr() << "GIT_INDEX_FILE=" << algo::strptr_ToBash(index) << " " << git << " write-tree", ok));
    bool born = true;
    tempstr head(RunGit(tempstr() << git << " rev-parse -q --verify HEAD", born));
    tempstr parent;
    if (born && head != "") {
        parent << " -p " << head;
    }
    tempstr message;
    message << "llt snapshot " << session;
    tempstr commit(RunGit(tempstr() << git << " commit-tree " << tree << parent << " -m " << algo::strptr_ToBash(message), ok));
    (void)RunGit(tempstr() << git << " update-ref refs/llt/" << commit << " " << commit, ok);
    (void)algo::DeleteFile(index);
    tempstr ret;
    if (ok) {
        ret = commit;
    }
    return ret;
}

// Carry out -snapshot: read the object Claude Code's UserPromptSubmit hook
// writes to stdin, and commit the worktree that holds its cwd, as
// CommitWorktree does.  Write the pending snapshot of its session,
// <repo>/pending/<session>, a json object of the commit, the worktree's top
// and the prompt, replacing the file at once.  The proxy binds it to the call
// that carries the prompt.  Attach the worktree's HEAD to ref cc/<session>, so
// HEAD follows the session that last took a prompt there, across /clear.  The run prints nothing on stdout, because Claude
// Code adds a prompt hook's output to the model's context; a failure is
// reported on stderr.  An object with no valid session or cwd, and a cwd
// outside git, leave the repo as it was.
void llt::Snapshot() {
    algo::cstring text;
    ind_beg(algo::FileLine_curs, line, algo::Fildes(0)) {
        text << line << eol;
    }ind_end;
    lib_json::FParser parser;
    lib_json::JsonParse(parser, text);
    lib_json::JsonParse(parser, "");
    lib_json::FNode *root = parser.root_node;
    tempstr session(root ? lib_json::strptr_Get(root, "session_id") : strptr());
    tempstr cwd(root ? lib_json::strptr_Get(root, "cwd") : strptr());
    bool valid = SessionNameQ(session) && cwd != "";
    tempstr cmd;
    cmd << "git -C " << algo::strptr_ToBash(cwd) << " rev-parse --path-format=absolute --git-dir --show-toplevel 2>/dev/null";
    tempstr out(valid ? algo::SysEval(cmd, algo::FailokQ(true)) : tempstr());
    algo::StringAry found;
    ind_beg(algo::Line_curs, line, out) {
        algo::ary_Alloc(found) = algo::Trimmed(line);
    }ind_end;
    bool git = valid && algo::ary_N(found) >= 2 && algo::ary_qFind(found, 1) != "";
    tempstr commit(git ? CommitWorktree(algo::ary_qFind(found, 1), algo::ary_qFind(found, 0), session) : tempstr());
    bool ok = !git || commit != "";
    if (git) {
        lib_prefix::_db.head_path = algo::DirFileJoin(algo::DirFileJoin(algo::ary_qFind(found, 0), "llt"), "HEAD");
        ok = lib_prefix::WriteHeadMaybe(tempstr() << "cc/" << session, "") && ok;
    }
    if (commit != "") {
        tempstr pending;
        pending << "{\"commit\":";
        lib_json::JsonSerializeString(commit, pending);
        pending << ",\"dir\":";
        lib_json::JsonSerializeString(algo::ary_qFind(found, 1), pending);
        pending << ",\"prompt\":";
        lib_json::JsonSerializeString(lib_json::strptr_Get(root, "prompt"), pending);
        pending << "}\n";
        tempstr path(GetPendingPath(session));
        algo::CreateDirRecurse(algo::GetDirName(path), false, 0700);
        ok = algo::SafeStringToFile(pending, path, 0600, false) && ok;
    }
    if (!ok) {
        prerr("llt.snapshot_fail" << Keyval("session", session) << Keyval("dir", cwd) << Keyval("comment", "a git step, the pending file or HEAD failed"));
    }
    verblog("llt.snapshot" << Keyval("session", session) << Keyval("commit", commit));
}

// True when the parsed segment SEGMENT holds a user message with a text block
// whose text, trimmed, is PROMPT, which is trimmed and non-empty.
static bool PromptQ(lib_json::FNode *segment, strptr prompt) {
    lib_json::FNode *messages = lib_json::node_GetArray(segment, "messages");
    bool ret = false;
    if (messages && prompt != "") {
        ind_beg(lib_json::node_c_child_curs, message, *messages) {
            lib_json::FNode *content = lib_json::node_GetArray(&message, "content");
            if (content && lib_json::strptr_Get(&message, "role") == "user") {
                ind_beg(lib_json::node_c_child_curs, block, *content) {
                    ret = ret || (lib_json::strptr_Get(&block, "type") == "text"
                                  && algo::Trimmed(lib_json::strptr_Get(&block, "text")) == prompt);
                }ind_end;
            }
        }ind_end;
    }
    return ret;
}

// Bind the pending snapshot of session SESSION to the call whose report row
// is ROW, when the call is the main call its prompt starts: ROW moved ref
// cc/<session>, and the segment ROW names holds a user text block equal to
// the prompt.  A side call, such as a prompt suggestion, can carry the prompt
// too, and is passed by.  Then write the snapshot
// segment, whose parent is the call's parent, move ref snap/<session> to it,
// and delete the pending file.  A call that holds another prompt leaves the
// pending snapshot for a later call.  -proxy calls this after each call it
// records; -import never does, since a pending snapshot belongs to a live
// session.
void llt::BindSnapshot(strptr session, report::llt_eval &row) {
    tempstr main_ref;
    main_ref << "cc/" << session;
    tempstr path(SessionNameQ(session) && row.segment != "" && row.ref == main_ref ? GetPendingPath(session) : tempstr());
    if (path != "" && algo::FileQ(path)) {
        lib_json::FParser pending;
        lib_json::JsonParse(pending, algo::FileToString(path, algo::FileFlags()));
        lib_json::JsonParse(pending, "");
        lib_json::FParser segment;
        lib_prefix::ReadSegment(row.segment, segment);
        tempstr prompt(algo::Trimmed(lib_json::strptr_Get(pending.root_node, "prompt")));
        if (PromptQ(segment.root_node, prompt)) {
            tempstr ref;
            ref << "snap/" << session;
            tempstr id;
            bool ok = lib_prefix::WriteSnapshotMaybe(row.parent, lib_json::strptr_Get(pending.root_node, "commit"),
                                                     lib_json::strptr_Get(pending.root_node, "dir"), id);
            ok = ok && lib_prefix::WriteRefMaybe(ref, id);
            ok = ok && algo::DeleteFile(path);
            if (!ok) {
                prerr("llt.snapshot_fail" << Keyval("session", session) << Keyval("segment", id) << Keyval("comment", algo::FromErrno(errno)));
            }
            verblog("llt.snapshot" << Keyval("segment", id) << Keyval("parent", row.parent) << Keyval("ref", ref)
                    << Keyval("commit", lib_json::strptr_Get(pending.root_node, "commit")));
        }
    }
}
