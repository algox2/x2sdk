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
// Source: cpp/llt/segment.cpp
//
// -show, -context, -name, -set, -list and -dump: what the segment store of
// the repo holds.  -show prints one segment's JSON; -context prints the
// context of the segment an expression names; -set writes a ref; -list prints
// every ref, newest first; -dump prints every segment and every ref of the
// repo.  Every action but -set builds the copies
// an expression makes in memory and leaves the repo as it was.

#include "include/algo.h"
#include "include/llt.h"

#include "include/lib_json.h"
#include "include/lib_prefix.h"

// Return how a row shows segment id ID: the id itself under -n or when
// empty, and otherwise its short form, as lib_prefix::GetShortId gives it,
// which names the segment in an expression.
tempstr llt::ShowId(strptr id) {
    tempstr ret;
    if (llt::_db.cmdline.n || id == "") {
        ret << id;
    } else {
        ret << lib_prefix::GetShortId(id);
    }
    return ret;
}

// Return whether NAME is the ref of a Claude Code session, cc/<session>, which
// llt -proxy moves at each call of the session and -snapshot attaches HEAD to.
bool llt::SessionRefQ(strptr name) {
    return algo::StartsWithQ(name, "cc/");
}

// Return the expression -show, -context, -name and -set act on: the
// positional argument; when it is empty, the ref that -ref names when that ref
// exists, or else HEAD, as -eval continues.
tempstr llt::GetExpr() {
    tempstr ret(command::expr_N(llt::_db.cmdline) > 0 ? strptr(command::expr_qFind(llt::_db.cmdline, 0)) : strptr());
    if (ret == "" && llt::_db.cmdline.ref != "" && lib_prefix::ReadRef(llt::_db.cmdline.ref) != "") {
        ret = llt::_db.cmdline.ref;
    }
    if (ret == "") {
        ret = "HEAD";
    }
    return ret;
}

// Print the JSON of the segment that the expression names, one key per line,
// so a person reads it and jq parses the stream.  A copy the expression makes
// is built in memory and printed as its file would hold it.  An expression
// that is one range, A..B or ..B, prints each segment of the range, oldest
// first.  Nil names no segment, so it prints nothing.
void llt::Show() {
    tempstr expr(llt::GetExpr());
    algo::StringAry id;
    if (algo::FindChar(expr, '+') == -1 && !algo::StartsWithQ(expr, "@") && algo::FindStr(expr, "..") != -1) {
        lib_prefix::ResolveRange(expr, id);
    } else {
        tempstr one(lib_prefix::ResolveExpr(expr, false));
        if (!lib_prefix::NilQ(one)) {
            algo::ary_Alloc(id) = one;
        }
    }
    ind_beg(algo::StringAry_ary_curs, segment_id, id) {
        lib_json::FParser parser;
        lib_prefix::ReadSegment(segment_id, parser);
        cstring out;
        lib_json::JsonSerialize(parser.root_node, out, 2);
        prlog(out);
    }ind_end;
}

// Print the context of the segment that the expression names, as one JSON
// object, one key per line: the root's system and tools, then the messages of
// the segment's chain from the root on.  It is the request body a turn on the
// expression sends, less the model, the limits and the new turn.  The context
// of nil is {"messages":[]}.
void llt::Context() {
    cstring root;
    cstring root_field;
    cstring message;
    lib_prefix::AppendContext(lib_prefix::ResolveExpr(llt::GetExpr(), false), root, root_field, message);
    if (algo::EndsWithQ(message, ",")) {
        ch_RemoveLast(message);
    }
    tempstr text;
    text << "{" << algo::RestFrom(strptr(root_field), 1) << (root_field != "" ? "," : "") << "\"messages\":[" << message << "]}";
    lib_json::FParser parser;
    lib_json::JsonParse(parser, text);
    lib_json::JsonParse(parser, "");
    cstring out;
    lib_json::JsonSerialize(parser.root_node, out, 2);
    prlog(out);
}

// Print the symbolic name of the segment the expression names (HEAD when it
// is empty), as lib_prefix::GetName gives it, or its id under -n.  A copy
// that the expression makes has no name, so it prints as its id, and nil
// prints as nil.
void llt::Name() {
    tempstr id(lib_prefix::ResolveExpr(llt::GetExpr(), false));
    prlog((llt::_db.cmdline.n ? id : lib_prefix::GetName(id)));
}

// Return the report.llt_ref row of ref NAME: the segment it holds, SESSION,
// the name of the Claude Code session its name holds, the time llt stored
// that segment, the first line of the text a person typed last on its chain,
// and the first line of the segment's reply.  A ref that holds nil has no
// time and no text.
static report::llt_ref GetRefRow(strptr name, strptr session) {
    report::llt_ref ret;
    ret.ref = name;
    ret.segment = lib_prefix::ReadRef(name);
    ret.session = session;
    ret.time = lib_prefix::GetSegmentTime(ret.segment);
    lib_json::FParser parser;
    lib_prefix::ReadSegment(ret.segment, parser);
    ret.user = llt::GetPrompt(ret.segment);
    ret.reply = llt::GetReply(parser.root_node);
    return ret;
}

// Write the ref that -set names to the segment the expression names (HEAD
// when it is empty), storing each copy the expression makes, and print its
// report.llt_ref row.  So llt -set:goal/x @goal.md stores the file as a text
// segment and names it goal/x.  An invalid ref name ends the run before any
// segment is written.  -set:x nil makes x an unborn branch, the id of nil,
// which a turn on x replaces with the first segment of a new chain.
void llt::Set() {
    strptr name = llt::_db.cmdline.set;
    lib_prefix::CheckRefName(name);
    tempstr segment(lib_prefix::ResolveExpr(llt::GetExpr(), true));
    vrfy(lib_prefix::WriteRefMaybe(name, segment), tempstr() << "llt.ref: cannot write"
         << Keyval("ref", name) << Keyval("comment", algo::FromErrno(errno)));
    prlog(GetRefRow(name, llt::GetSessionName(lib_prefix::GetRefSession(name))));
}

// Carry out -attach on the one expression the command line holds.  When it
// names a ref, by its name or by a pattern with %, attach HEAD to that ref, so
// HEAD holds what the ref holds and a turn on HEAD moves the ref; else
// detach HEAD at the segment the expression names, storing each copy it
// makes.  Print the report.llt_ref row of the ref HEAD is attached to, or of
// HEAD when it is detached.  A worktree with no HEAD,
// such as a directory outside git, ends the run.  So llt -attach main makes
// a bare llt log main.
void llt::Attach() {
    vrfy(command::expr_N(llt::_db.cmdline) == 1, "llt.attach: -attach takes one expression, a ref or a segment");
    vrfy(lib_prefix::_db.head_path != "", "llt.attach: HEAD lives in the git dir of a worktree, and the cwd is outside git");
    strptr expr = command::expr_qFind(llt::_db.cmdline, 0);
    tempstr ref(lib_prefix::FindRefName(expr));
    vrfy(ref != "HEAD", "llt.attach: HEAD attaches to a ref other than HEAD");
    tempstr segment(ref == "" ? lib_prefix::ResolveExpr(expr, true) : tempstr());
    vrfy(lib_prefix::WriteHeadMaybe(ref, segment), tempstr() << "llt.attach: cannot write"
         << Keyval("path", lib_prefix::_db.head_path) << Keyval("comment", algo::FromErrno(errno)));
    strptr name = ref != "" ? strptr(ref) : strptr("HEAD");
    prlog(GetRefRow(name, llt::GetSessionName(lib_prefix::GetRefSession(name))));
}

// Carry out -list: print one report.llt_ref row per ref of the repo, the ref
// whose segment llt stored last first, and the lesser name first when two
// times tie.  Each row shows the short form of its ref's name and of its
// segment's id, which name them in an expression, and the time cut to a
// tenth of a second.  A ref is a branch, so the
// rows name every line of work the repo holds.  -ref, read as a SQL regx,
// keeps the refs whose name it matches; -session the refs whose
// session id or name it matches, and -after and -before the refs whose
// segment llt stored in that span.  -f chooses an aligned table or ssim
// tuples.  Each ref costs three file reads, a read of up to 256 segments for
// its prompt, a read of the tail of its session's transcript, O(log refs) in
// the heap and O(refs) for its short name.
void llt::List() {
    algo::StringAry name;
    lib_prefix::ListRef(name);
    algo::UnTime after = llt::_db.cmdline.after;
    algo::UnTime before = llt::_db.cmdline.before;
    algo_lib::Regx ref_regx;
    algo_lib::Regx_ReadSql(ref_regx, llt::_db.cmdline.ref != "" ? strptr(llt::_db.cmdline.ref) : strptr("%"), true);
    ind_beg(algo::StringAry_ary_curs, ref_name, name) {
        algo::UnTime time = lib_prefix::GetSegmentTime(lib_prefix::ReadRef(ref_name));
        tempstr session(lib_prefix::GetRefSession(ref_name));
        tempstr session_name(llt::GetSessionName(session));
        bool after_ok = after.value == 0 || time >= after;
        bool before_ok = before.value == 0 || time <= before;
        bool ref_ok = algo_lib::Regx_Match(ref_regx, ref_name);
        if (ref_ok && llt::SessionMatchQ(session, session_name) && after_ok && before_ok) {
            llt::FListref &listref = llt::listref_Alloc();
            listref.ref = ref_name;
            listref.session = session_name;
            listref.logkey.time = time;
            listref.logkey.name = ref_name;
            llt::listref_XrefMaybe(listref);
        }
    }ind_end;
    tempstr out;
    while (llt::bh_listref_N() > 0) {
        llt::FListref &listref = *llt::bh_listref_RemoveFirst();
        report::llt_ref row(GetRefRow(listref.ref, listref.session));
        row.ref = lib_prefix::GetShortRef(row.ref);
        row.segment = lib_prefix::GetShortId(row.segment);
        row.time.value -= row.time.value % 100000000;
        out << row << eol;
    }
    bool table_q = llt::_db.cmdline.f == command_llt_f_table;
    tempstr table;
    if (table_q) {
        algo_lib::SsimToTable(out, "-", table);
    }
    strptr text = table_q ? strptr(table) : strptr(out);
    prlog_(text);
}

// Print one report.llt_segment row per segment of the repo, then one
// report.llt_ref row per ref, each in the order the folders list them.  A
// segment's type is the text its file holds, so a segment written before
// segments had a type prints an empty one.
void llt::Dump() {
    algo::StringAry id;
    lib_prefix::ListSegment(id);
    ind_beg(algo::StringAry_ary_curs, segment_id, id) {
        lib_json::FParser parser;
        lib_prefix::ReadSegment(segment_id, parser);
        report::llt_segment segment;
        segment.segment = llt::ShowId(segment_id);
        segment.type = lib_json::strptr_Get(parser.root_node, "type");
        segment.parent = llt::ShowId(lib_prefix::GetParent(parser.root_node));
        segment.from = llt::ShowId(lib_json::strptr_Get(parser.root_node, "from"));
        segment.model = lib_json::strptr_Get(parser.root_node, "model");
        prlog(segment);
    }ind_end;
    algo::StringAry name;
    lib_prefix::ListRef(name);
    ind_beg(algo::StringAry_ary_curs, ref_name, name) {
        prlog(GetRefRow(ref_name, llt::GetSessionName(lib_prefix::GetRefSession(ref_name))));
    }ind_end;
}

// Write the repo's indexes again from its segments, as lib_prefix::Reindex
// does.  An index that disagrees with the segments is wrong, and this is its
// remedy.  A file that cannot be written ends the run.
void llt::Reindex() {
    vrfy(lib_prefix::Reindex(), tempstr() << "llt.index: cannot write" << Keyval("repo", lib_prefix::_db.repo_dir)
         << Keyval("comment", algo::FromErrno(errno)));
}
