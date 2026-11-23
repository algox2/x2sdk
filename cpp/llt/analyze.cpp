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
// Source: cpp/llt/analyze.cpp
//
// Reading the journal and the transcripts, and the report drawn from them.
// The journal, written by -proxy, holds one file per api call with
// its exact usage and cache durations, and is read first.  The transcripts
// place each call and carry the calls the journal lacks.
// Claude Code writes one transcript file per session, under
// ~/.claude/projects/<directory>/, where <directory> is the working directory
// with every slash turned into a dash.  A subagent the session spawns keeps
// its own transcript in a subagents/ folder beside it.  Every line of a
// transcript is a json object, and the lines that came back from the api carry
// that request's token usage, the model that served it, and the directory the
// work happened in.  So a session that never ran through the proxy is still
// charged, from the files already on disk.
// One property of the format decides the shape of the code.  A single api
// request occupies several transcript lines, and every one of them repeats
// that request's usage in full, so adding the lines up counts most requests
// several times over; on a measured session that overstated output tokens by
// 2.7x.  The lines of one request share a request id.  So the first thing this
// file does with a request is insert its id into llt.FDb.ind_req, and only
// an id that was not already there is counted -- which makes a repeated line a
// no-op rather than a second charge.
// The report is ssim tuples rather than a drawn table.  One row is one
// worktree and one qualifier, main or subagent, and `llt -analyze |
// ssimfilt -t` is the table.  Rows partition the spend: no row contains
// another, so any subset of them can be added up.

#include "include/algo.h"
#include "include/llt.h"
#include "include/lib_json.h"

// Name DIR the way the report names it: relative to the directory llt runs
// in, or abbreviated with a tilde when that comes out shorter.
//
// The rows of a report over many sessions are worktrees of one repo, so the reader is
// looking for the difference between them, not for the prefix they share.
// Spelling a sibling worktree ../mybranch says where it is in one glance,
// where the absolute path buries it at the end of six components that every
// other row repeats.  A directory in another tree entirely has no short
// relative name -- ../../../../elsewhere is worse than ~/elsewhere -- so
// whichever of the two forms is shorter wins.
tempstr llt::DirName(algo::strptr dir) {
    tempstr ret;
    if (!StartsWithQ(dir, "/")) {
        ret = dir == "" ? strptr("?") : dir;
    } else {
        tempstr curdir = algo::GetCurDir();
        algo::strptr cwd(curdir);
        int ncommon = 0;
        int i = 0;
        while (i < ch_N(dir) && i < ch_N(cwd) && dir[i] == cwd[i]) {
            if (dir[i] == '/') {
                ncommon = i;
            }
            i++;
        }
        bool cwd_ends = i == ch_N(cwd) && (i == ch_N(dir) || dir[i] == '/');
        bool dir_ends = i == ch_N(dir) && (i == ch_N(cwd) || cwd[i] == '/');
        if (cwd_ends || dir_ends) {
            ncommon = i;
        }
        int nup = 0;
        int j = ncommon;
        while (j < ch_N(cwd)) {
            if (cwd[j] == '/') {
                nup++;
            }
            j++;
        }
        while (nup > 0) {
            if (ch_N(ret) > 0) {
                ret << "/";
            }
            ret << "..";
            nup--;
        }
        if (ncommon < ch_N(dir)) {
            if (ch_N(ret) > 0) {
                ret << "/";
            }
            ret << ch_RestFrom(dir, ncommon + 1);
        }
        if (ch_N(ret) == 0) {
            ret = ".";
        }
        const char *home = getenv(algo_lib::dev_envvar_HOME);
        if (home && home[0] && StartsWithQ(dir, home)) {
            tempstr tilde;
            tilde << "~" << ch_RestFrom(dir, ch_N(strptr(home)));
            if (ch_N(tilde) < ch_N(ret)) {
                ret = tilde;
            }
        }
    }
    return ret;
}

// Return the row for DIR, creating it and computing its display name once.
llt::FDir &llt::GetDir(algo::strptr dir) {
    llt::FDir *ret = llt::ind_dir_Find(dir);
    if (!ret) {
        ret = &llt::dir_Alloc();
        ret->dir = dir;
        ret->name = llt::DirName(dir);
        llt::ind_dir_InsertMaybe(*ret);
    }
    return *ret;
}

// Return the row that accumulates WORKTREE's spend under QUALIFIER, creating
// it on first use.  The comma-separated key is composed here and nowhere else,
// so the report's row identity has one definition.
llt::FStat &llt::GetStat(algo::strptr worktree, algo::strptr qualifier) {
    tempstr key;
    key << worktree << "," << qualifier;
    llt::FStat *ret = llt::ind_stat_Find(key);
    if (!ret) {
        ret = &llt::stat_Alloc();
        ret->stat = key;
        llt::ind_stat_InsertMaybe(*ret);
        llt::bh_stat_Insert(*ret);
    }
    return *ret;
}

// Record the api request that one transcript line describes.  SUBAGENT says
// whether the line is from a subagent's transcript.
//
// A request id that is already in ind_req belongs to a line the caller has
// seen before -- the same request written out again -- or to a call the
// journal recorded.  A repeated line changes nothing, which is what keeps the
// totals right.  A journaled call keeps the journal's charge, whose cache
// durations are exact, and takes from the line the two facts the journal
// lacks: the directory the work happened in, and whether a subagent made the
// call.  A line with no usage, or one Claude Code marks synthetic, was never
// an api request and costs nothing.
void llt::CountRequest(lib_json::FNode *root, bool subagent) {
    lib_json::FNode *usage = lib_json::node_Find(root, "message.usage");
    algo::strptr model_id = lib_json::strptr_Get(root, "message.model");
    algo::strptr reqid = lib_json::strptr_Get(root, "requestId");
    if (reqid == "") {
        reqid = lib_json::strptr_Get(root, "uuid");
    }
    bool billable = usage && reqid != "" && model_id != "" && model_id != "<synthetic>";
    llt::FReq *req = billable ? llt::ind_req_Find(reqid) : NULL;
    if (billable && !req) {
        req = &llt::req_Alloc();
        req->reqid = reqid;
        req->model = model_id;
        req->charge = llt::GetCharge(usage, llt::GetModel(model_id));
        llt::ind_req_InsertMaybe(*req);
    }
    if (req && !req->placed) {
        req->dir = lib_json::strptr_Get(root, "cwd");
        req->subagent = subagent;
        req->placed = true;
    }
}

// Read the transcript at PATH and record every api request it records.
// SUBAGENT says whether the file is a subagent's transcript.
//
// Most lines of a transcript are not api replies -- prompts, attachments, mode
// changes, file snapshots -- and building a json tree for each of them is the
// bulk of the work in a scan of a large session.  A line that does not contain
// the word usage cannot carry a usage object, so testing for the substring
// first skips the parse for them.  It is a filter and not a decision: a line
// that passes still has to satisfy CountRequest.
void llt::ScanTranscript(algo::strptr path, bool subagent) {
    ind_beg(algo::FileLine_curs, line, path) {
        if (algo::FindStr(line, "usage") >= 0) {
            lib_json::FParser parser;
            lib_json::JsonParse(parser, line);
            lib_json::JsonParse(parser, "");
            if (parser.root_node) {
                llt::CountRequest(parser.root_node, subagent);
            }
        }
    }ind_end;
}

// Record the api call that the journal file JOURNAL holds, charged from the
// file's own usage.  The call is keyed by the request id the api returned,
// which a transcript line of the same call records as requestId, so a later
// line finds the call and places it.  Until a line does, the call is charged
// to its session's directory as the session's own work.  A file with no
// request id or no usage recorded an error, which cost nothing.
void llt::ChargeJournal(llt::FJournal &journal) {
    lib_json::FParser parser;
    lib_json::JsonParse(parser, algo::FileToString(journal.journal, algo::FileFlags()));
    lib_json::JsonParse(parser, "");
    lib_json::FNode *root = parser.root_node;
    lib_json::FNode *usage = root ? lib_json::node_Find(root, "usage") : NULL;
    algo::strptr reqid = root ? lib_json::strptr_Get(root, "response.headers.request-id") : algo::strptr();
    algo::strptr model_id = root ? lib_json::strptr_Get(root, "model") : algo::strptr();
    bool billable = usage && lib_json::c_child_N(*usage) > 0 && reqid != "" && model_id != "";
    if (billable && !llt::ind_req_Find(reqid)) {
        llt::FReq &req = llt::req_Alloc();
        req.reqid = reqid;
        req.model = model_id;
        req.charge = llt::GetCharge(usage, llt::GetModel(model_id));
        req.dir = journal.p_session->dir;
        req.journaled = true;
        llt::ind_req_InsertMaybe(req);
    }
}

// Add REQ's tokens and dollars to the row of its directory and qualifier, and
// to the row of its model.
static void AddRequest(llt::FReq &req) {
    llt::Charge &charge = req.charge;
    u64 cache_write = charge.write_5m + charge.write_1h + charge.untimed;
    llt::FModel &model = llt::GetModel(req.model);
    model.unpriced = model.unpriced || !charge.priced;
    model.n_request++;
    model.input += charge.input;
    model.output += charge.output;
    model.cache_read += charge.cache_read;
    model.cache_write += cache_write;
    model.usd += charge.usd_input + charge.usd_output + charge.usd_cache_read + charge.usd_cache_write + charge.usd_tool;
    llt::FDir &dir = llt::GetDir(req.dir);
    llt::FStat &stat = llt::GetStat(dir.name, req.subagent ? strptr("subagent") : strptr("main"));
    stat.n_request++;
    stat.input += charge.input;
    stat.output += charge.output;
    stat.cache_read += charge.cache_read;
    stat.cache_write += cache_write;
    stat.cache_write_untimed += charge.untimed;
    stat.usd_input += charge.usd_input;
    stat.usd_output += charge.usd_output;
    stat.usd_cache_read += charge.usd_cache_read;
    stat.usd_cache_write += charge.usd_cache_write;
    stat.usd_tool += charge.usd_tool;
}

// Print the report: one report.llt row per worktree and qualifier, then
// one report.llt_model row per model.
//
// The model rows are what keeps the worktree rows honest.  A request that
// lltdb has no price for is counted and not priced, so its worktree row states
// fewer dollars than were actually spent; its model row carries priced:N and
// the tokens that went unpriced, which is the only place a reader can see that
// the dollars are low and by how much.  A model that served no request in this
// report has nothing to say about it, and lltdb names every model the project
// might ever run, so only the models actually used get a row.
//
// Dollars are accumulated in double and emitted as a fixed-point decimal.  The
// accumulation is over hundreds of thousands of per-request figures, most of
// them a small fraction of a cent, and rounding each one as it arrives would
// walk the total away from the truth.
//
// A cache write whose duration the transcript did not record was priced at the
// duration -untimed_ttl names, which makes that row's cache-write
// dollars an estimate.  A current Claude Code times every cache write, so the
// count is zero for every report drawn from a current transcript; it goes to
// stderr rather than into a column of its own, which would otherwise be a
// permanently empty column in every table the tool ever prints.
void llt::PrintReport() {
    u64 untimed = 0;
    ind_beg(llt::_db_bh_stat_curs, stat, llt::_db) {
        report::llt out;
        out.stat = stat.stat;
        out.n_request = stat.n_request;
        out.input = stat.input;
        out.output = stat.output;
        out.cache_read = stat.cache_read;
        out.cache_write = stat.cache_write;
        untimed += stat.cache_write_untimed;
        algo::value_qSetDouble(out.usd_input, stat.usd_input);
        algo::value_qSetDouble(out.usd_output, stat.usd_output);
        algo::value_qSetDouble(out.usd_cache_read, stat.usd_cache_read);
        algo::value_qSetDouble(out.usd_cache_write, stat.usd_cache_write);
        algo::value_qSetDouble(out.usd_tool, stat.usd_tool);
        algo::value_qSetDouble(out.usd, stat.usd_input + stat.usd_output + stat.usd_cache_read + stat.usd_cache_write + stat.usd_tool);
        prlog(out);
    }ind_end;
    ind_beg(llt::_db_bh_model_curs, model, llt::_db) if (model.n_request > 0) {
        report::llt_model out;
        out.model = model.model;
        out.n_request = model.n_request;
        out.input = model.input;
        out.output = model.output;
        out.cache_read = model.cache_read;
        out.cache_write = model.cache_write;
        algo::value_qSetDouble(out.usd, model.usd);
        out.priced = !model.unpriced;
        prlog(out);
    }ind_end;
    if (untimed > 0) {
        prerr("llt.untimed_cache_write"
              << Keyval("ntoken", untimed)
              << Keyval("priced_as", _db.cmdline.untimed_ttl)
              << Keyval("comment", "duration unrecorded; cache-write dollars are an estimate"));
    }
}

// Carry out -analyze: charge every api request of the selected sessions once,
// and print what they cost.
//
// A session's journal is read before its transcripts.  A call that both
// recorded is then charged from the journal, whose cache durations are exact,
// and placed by the transcript line.  A call only the transcript recorded,
// such as one made before the proxy ran, is charged from the line.  A call
// only the journal recorded, such as a short side request that Claude Code
// writes no line for, keeps its session's directory.
void llt::Analyze() {
    ind_beg(llt::_db_bh_session_curs, session, llt::_db) {
        ind_beg(llt::session_zd_journal_curs, journal, session) {
            llt::ChargeJournal(journal);
        }ind_end;
        ind_beg(llt::session_zd_transcript_curs, transcript, session) {
            llt::ScanTranscript(transcript.transcript, transcript.subagent);
        }ind_end;
    }ind_end;
    ind_beg(llt::_db_req_curs, req, llt::_db) {
        AddRequest(req);
    }ind_end;
    llt::PrintReport();
}
