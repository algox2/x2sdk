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
// Source: cpp/llt/evallog.cpp
//

#include "include/algo.h"
#include "include/llt.h"

//
// The eval log and HEAD.  Each turn that -eval, -i or -proxy evaluates
// appends one report.llt_eval row to <repo>/evallog; -evallog prints the
// rows.  HEAD is a ref that each worktree keeps for itself, under its git dir,
// and that each -eval turn moves.

#include "include/algo.h"
#include "include/llt.h"

#include "include/lib_json.h"
#include "include/lib_prefix.h"
#include <sys/file.h>

// Find the git worktree that holds the cwd: make its top FDb.top, and its own
// file <git dir>/llt/HEAD the file of the ref HEAD.  Outside git FDb.top is
// the cwd, and the repo has no HEAD.
void llt::FindHead() {
    tempstr out(algo::SysEval("git rev-parse --path-format=absolute --git-dir --show-toplevel 2>/dev/null", FailokQ(true)));
    algo::StringAry line;
    ind_beg(algo::Line_curs, text, out) {
        algo::ary_Alloc(line) = algo::Trimmed(text);
    }ind_end;
    bool git = algo::ary_N(line) >= 2 && algo::ary_qFind(line, 1) != "";
    if (git) {
        lib_prefix::_db.head_path = algo::DirFileJoin(algo::DirFileJoin(algo::ary_qFind(line, 0), "llt"), "HEAD");
        llt::_db.top = algo::ary_qFind(line, 1);
    } else {
        llt::_db.top = algo::GetCurDir();
    }
}

// Fill ROW, the report row of a turn that wrote segment ID with parent
// PARENT, from the response BODY and the reply's stop reason STOP_REASON: the
// time, the parent, the model, the four token counts and the price.  The
// fields dir, ref and expr are the caller's.
void llt::FillEvalRow(strptr id, strptr parent, strptr stop_reason, strptr body, report::llt_eval &row) {
    tempstr model;
    tempstr usage_text = llt::GetUsageJson(body, model);
    lib_json::FParser usage;
    lib_json::JsonParse(usage, usage_text);
    lib_json::JsonParse(usage, "");
    llt::Charge charge = llt::GetCharge(usage.root_node, llt::GetModel(model));
    row.time = algo::CurrUnTime();
    row.segment = id;
    row.parent = parent;
    row.model = model;
    row.stop_reason = stop_reason;
    u64_ReadStrptrMaybe(row.input_tokens, lib_json::strptr_Get(usage.root_node, "input_tokens"));
    u64_ReadStrptrMaybe(row.cache_read, lib_json::strptr_Get(usage.root_node, "cache_read_input_tokens"));
    u64_ReadStrptrMaybe(row.cache_write, lib_json::strptr_Get(usage.root_node, "cache_creation_input_tokens"));
    u64_ReadStrptrMaybe(row.output_tokens, lib_json::strptr_Get(usage.root_node, "output_tokens"));
    row.usd = charge.usd_input + charge.usd_output + charge.usd_cache_read + charge.usd_cache_write + charge.usd_tool;
}

// Append ROW to the eval log, <repo>/evallog, as one line.  The append holds
// an flock on the file, so -proxy and -eval runs append whole lines.  When the
// file then exceeds the evallog_mb option, the appender keeps the newest half
// of its lines, rewriting the same file under the lock, so a writer waiting
// for the lock appends to the file that stays.  A failed append prints
// llt.evallog and goes on: the turn itself is done.
void llt::AppendEvallog(report::llt_eval &row) {
    tempstr path(algo::DirFileJoin(lib_prefix::_db.repo_dir, "evallog"));
    tempstr line;
    line << row << "\n";
    algo_lib::FFildes fildes;
    fildes.fd = algo::OpenFile(path, algo_FileFlags_write | algo_FileFlags_append);
    bool ok = algo::ValidQ(fildes.fd) && flock(fildes.fd.value, LOCK_EX) == 0;
    ok = ok && algo::WriteFile(fildes.fd, (u8*)line.ch_elems, ch_N(line));
    i64 limit = i64(llt::_db.opts.evallog_mb) << 20;
    if (ok && limit > 0 && algo::GetFileSize(fildes.fd) > limit) {
        tempstr text(algo::FileToString(path, algo::FileFlags()));
        strptr later = algo::RestFrom(strptr(text), ch_N(text) / 2);
        int newline = algo::FindChar(later, '\n');
        strptr keep = algo::RestFrom(later, newline + 1);
        ok = algo::TruncateFile(fildes.fd, 0);
        ok = ok && algo::WriteFile(fildes.fd, (u8*)keep.elems, keep.n_elems);
    }
    if (!ok) {
        prerr("llt.evallog: cannot append" << Keyval("path", path) << Keyval("comment", algo::FromErrno(errno)));
    }
}

// True when ROW lists the ref NAME among the refs it moved.  For HEAD, the row
// must also come from this worktree, since each worktree has its own HEAD.
static bool EvalRefQ(report::llt_eval &row, strptr name) {
    bool ret = false;
    ind_beg(algo::Sep_curs, ref, row.ref, ',') {
        ret = ret || ref == name;
    }ind_end;
    ret = ret && (name != "HEAD" || row.dir == llt::_db.top);
    return ret;
}

// Read the eval log once and add the dollars of each row to the segment the
// row wrote, in llt::_db.ind_evalcost, so -log prices a segment in O(1).  A
// segment that two calls wrote gets the dollars of both, since both were
// spent.  A line that is no report.llt_eval row is passed over.  A segment the
// eval log never names, or names only in lines that its evallog_mb cut
// removed, gets no row.
void llt::ReadEvalcost() {
    tempstr path(algo::DirFileJoin(lib_prefix::_db.repo_dir, "evallog"));
    ind_beg(algo::FileLine_curs, line, path) {
        report::llt_eval row;
        if (report::llt_eval_ReadStrptrMaybe(row, line) && row.segment != "") {
            llt::FEvalcost &evalcost = llt::ind_evalcost_GetOrCreate(row.segment);
            evalcost.usd += row.usd;
        }
    }ind_end;
}

// Print the rows of the eval log, oldest first: every row when the positional
// argument is empty, and otherwise the rows that moved the ref it names.  A
// line that is no report.llt_eval row is passed over.  A row that an older llt
// wrote names several parents joined by +, and prints them as they are.
void llt::Evallog() {
    tempstr path(algo::DirFileJoin(lib_prefix::_db.repo_dir, "evallog"));
    ind_beg(algo::FileLine_curs, line, path) {
        report::llt_eval row;
        bool keep = report::llt_eval_ReadStrptrMaybe(row, line);
        keep = keep && (command::expr_N(llt::_db.cmdline) == 0 || EvalRefQ(row, command::expr_qFind(llt::_db.cmdline, 0)));
        if (keep) {
            row.segment = llt::ShowId(row.segment);
            row.parent = llt::ShowId(row.parent);
            prlog(row);
        }
    }ind_end;
}
