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
// Target: x2cli (exe) -- X2 command-line client
// Exceptions: yes
// Source: cpp/x2cli/compl.cpp
//
// Position tells the three kinds apart: the first word is a verb, a dashed word is
// an option, and a path verb's positional is a cluster name.  Verbs and options come
// from tables here; a path comes from a listing fetched while the line was typed,
// because the line editor will not wait for a round trip.

#include "include/algo.h"
#include "include/x2cli.h"
#include "include/gen/x2cmd_gen.h"
#include "include/gen/x2cmd_gen.inl.h"

// The verb LINE names, empty when it has no first word yet.
static algo::strptr LineVerb(algo::strptr line) {
    int beg = 0;
    while (beg < ch_N(line) && line.elems[beg] == ' ') {
        beg++;
    }
    int end = beg;
    while (end < ch_N(line) && line.elems[end] != ' ') {
        end++;
    }
    return ch_FirstN(ch_RestFrom(line, beg), end - beg);
}

// Offer the verbs beginning with PREFIX, the set `help` lists, since completing a
// hidden verb would advertise it.
static void OfferVerb(algo::strptr prefix) {
    ind_beg(x2cli::_db_cmd_curs, cmd, x2cli::_db) {
        if (!cmd.hidden && StartsWithQ(cmd.cmd, prefix)) {
            lib_rl::AddCandidate(cmd.cmd);
        }
    }ind_end;
}

// Offer the options of VERB beginning with PREFIX, the dash included.  CmdNArgs
// answers -1 for an option the verb does not take, and comes from the schema.
static void OfferOpt(algo::strptr verb, algo::strptr prefix) {
    for (int i = 0; i < x2cmd_FieldIdEnum_N; i++) {
        x2cmd::FieldId field(i);
        algo::strptr dflt;
        bool anon = false;
        i32 nargs = x2cmd::CmdNArgs(verb, field, dflt, &anon);
        tempstr opt;
        opt << "-" << value_ToCstr(field);
        if (nargs >= 0 && !anon && field.value != x2cmd_FieldId_base && StartsWithQ(opt, prefix)) {
            lib_rl::AddCandidate(opt);
        }
    }
}

// True if FIELD is VERB's positional.
static bool PathAnonQ(algo::strptr verb, x2cmd::FieldId field) {
    algo::strptr dflt;
    bool anon = false;
    return x2cmd::CmdNArgs(verb, field, dflt, &anon) >= 0 && anon;
}

// True if VERB's positional is a cluster path.  `node` and `proc` take a regex
// there, and path names would answer a different question.
static bool PathVerbQ(algo::strptr verb) {
    return PathAnonQ(verb, x2cmd_FieldId_path) || PathAnonQ(verb, x2cmd_FieldId_stream);
}

// Ask what DIR holds.  The request id is settled as it is spent, so InflightQ
// counts no question the user did not ask; a failed send leaves nothing outstanding.
static void ComplBegin(algo::strptr dir) {
    x2cli::_db.compl_dir = dir;
    x2cli::compl_entry_RemoveAll();
    x2cli::_db.compl_valid = false;
    x2cli::_db.compl_request_id = x2cli::NextRequestId();
    // an empty dir stays relative; the gateway resolves it against the cwd
    tempstr pattern;
    pattern << dir << (ch_N(dir) > 0 && dir.elems[ch_N(dir) - 1] != '/' ? "/" : "") << "%";
    tempstr cmd;
    cmd << "ls " << algo::strptr_ToSsimWord(pattern);
    x2cli::UGCmdMsg_FmtByteAry(x2cli::_db.msgbuf, x2cli::_db.compl_request_id, ams::ProcId(), cmd);
    x2cli::_db.compl_pending = out_WriteAll(*lib_x2cli::_db.cur_conn
                                            , x2cli::_db.msgbuf.ary_elems, x2cli::_db.msgbuf.ary_n);
    lib_x2cli::ConnRoomSync(*lib_x2cli::_db.cur_conn);
    u64_UpdateMax(x2cli::_db.done_request_id.value, x2cli::_db.compl_request_id.value);
}

// Take a chunk of the listing we asked for into the cache, and say whether it was
// ours; the caller prints it otherwise.  `ls` gives a name below the root and a
// whole path at the root, so the last component serves for both.  A directory keeps
// its slash, so the next component is typed straight after it.
bool x2cli::ComplRecvQ(x2::RequestId request_id, algo::strptr text) {
    bool ret = _db.compl_pending && request_id == _db.compl_request_id;
    if (ret) {
        algo::Tuple tuple;
        ind_beg(algo::Line_curs, line, text) {
            if (algo::Tuple_ReadStrptrMaybe(tuple, line) && tuple.head.value == "x2rest.Pathname") {
                strptr name = lib_rl::WordName(algo::attr_GetString(tuple, "path"));
                strptr flags = algo::attr_GetString(tuple, "flags");
                if (ch_N(name) > 0) {
                    tempstr entry;
                    entry << name;
                    if (ch_N(flags) > 0 && flags.elems[0] == 'd') {
                        entry << "/";
                    }
                    compl_entry_Alloc() = entry;
                }
            }
        }ind_end;
    }
    return ret;
}

// Close the listing REQUEST_ID answered, and say whether it was ours; nobody waits
// on it, so the caller leaves the prompt and the queue alone.
bool x2cli::ComplEndQ(x2::RequestId request_id) {
    bool ret = _db.compl_pending && request_id == _db.compl_request_id;
    if (ret) {
        _db.compl_pending = false;
        _db.compl_valid = true;
    }
    return ret;
}

// Forget the cache.  An unqualified directory resolves against the cwd, and a new
// connection is a new namespace.
void x2cli::ComplClear() {
    _db.compl_dir = "";
    compl_entry_RemoveAll();
    _db.compl_pending = false;
    _db.compl_valid = false;
}

// Offer the entries of WORD's directory that begin with the name it ends in, an entry of the cwd
// that starts with a dash as ./<entry> (lib_rl::PathCand).  WORD and each candidate are plain
// names; lib_rl quotes the completed word (lib_rl::ComplText).
static void OfferPath(algo::strptr word) {
    algo::strptr dir = lib_rl::WordDir(word);
    algo::strptr name = lib_rl::WordName(word);
    algo::strptr prefix = ch_FirstN(word, ch_N(word) - ch_N(name));
    if (x2cli::_db.compl_valid && x2cli::_db.compl_dir == dir) {
        ind_beg(x2cli::_db_compl_entry_curs, entry, x2cli::_db) {
            if (StartsWithQ(entry, name)) {
                lib_rl::AddCandidate(lib_rl::PathCand(prefix, entry));
            }
        }ind_end;
    } else if (!x2cli::_db.compl_pending && x2cli::IdleQ()) {
        ComplBegin(dir);
    }
}

// Ask for what the line being typed will want completed.  A repeated Tab lists
// candidates, so the listing has to be in hand before the first Tab; one ask
// covers a whole directory.
void x2cli::ComplPrefetch(algo::strptr line) {
    algo::strptr verb = LineVerb(line);
    tempstr word(lib_rl::LastWord(line));
    if (lib_x2cli::_db.cur_conn && ch_N(line) > ch_N(verb) && PathVerbQ(verb)
        && !StartsWithQ(word, "-") && !_db.compl_pending && IdleQ()) {
        algo::strptr dir = lib_rl::WordDir(word);
        if (!(_db.compl_valid && _db.compl_dir == dir)) {
            ComplBegin(dir);
        }
    }
}

// h_compl hook: say what completes the word the user is on.
void x2cli::ComplCb(int &, lib_rl::Compl &compl_) {
    algo::strptr verb = LineVerb(compl_.line);
    if (lib_rl::FirstWordQ(compl_.line, compl_.wordbeg)) {
        OfferVerb(compl_.word);
    } else if (StartsWithQ(compl_.word, "-")) {
        OfferOpt(verb, compl_.word);
    } else if (PathVerbQ(verb) && lib_x2cli::_db.cur_conn) {
        OfferPath(compl_.word);
    }
}
