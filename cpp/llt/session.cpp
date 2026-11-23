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
// Source: cpp/llt/session.cpp
//
// Finding sessions, and selecting the ones a command reports on.
// A session is one Claude Code conversation, keyed by the uuid Claude Code
// gives it.  Two records of a session are on disk.  Claude Code writes its
// transcripts under ~/.claude/projects/<directory>/<session>.jsonl, with one
// more file per subagent in <session>/subagents/.  llt -proxy
// writes one journal file per api call under the journal directory, in a
// folder per UTC day, and the call's X-Claude-Code-Session-Id header names
// the session.  A session may have either record or both: one that began
// before the proxy ran has calls only in its transcript, and the journal holds
// calls that no transcript records.
// -session is a regx of session ids, and it decides which sessions are read
// at all.  -dir, -after and -before then keep the sessions whose directory and
// time span match, and bh_session holds the ones kept, which -analyze
// charges.
// Finding a session reads little: the first lines of each transcript, the
// modification time of each file, and the first bytes of each journal file,
// which hold the request's headers.

#include "include/algo.h"
#include "include/llt.h"
#include "include/lib_json.h"

#include <fcntl.h>
#include <unistd.h>

// Return the row of the session whose id is SESSION, creating it on first use.
llt::FSession &llt::GetSession(algo::strptr session) {
    llt::FSession *ret = llt::ind_session_Find(session);
    if (!ret) {
        ret = &llt::session_Alloc();
        ret->session = session;
        llt::ind_session_InsertMaybe(*ret);
    }
    return *ret;
}

// Widen SESSION's time span so that it covers TIME.
static void WidenSpan(llt::FSession &session, algo::UnTime time) {
    if (time.value != 0) {
        if (session.start.value == 0 || time < session.start) {
            session.start = time;
        }
        if (time > session.end) {
            session.end = time;
        }
    }
}

// Read the directory and the start time of SESSION from the transcript at
// PATH.  The first line with a top-level cwd carries both, as cwd and
// timestamp, so the read stops there and a large transcript costs no more than
// a small one.  A line that holds "cwd" only in a nested object is passed by.
static void ReadTranscriptHead(llt::FSession &session, algo::strptr path) {
    algo::UnTime start;
    ind_beg(algo::FileLine_curs, line, path) {
        if (algo::FindStr(line, "\"cwd\"") >= 0) {
            lib_json::FParser parser;
            lib_json::JsonParse(parser, line);
            lib_json::JsonParse(parser, "");
            if (parser.root_node) {
                session.dir = lib_json::strptr_Get(parser.root_node, "cwd");
                algo::UnTime_ReadStrptrMaybe(start, lib_json::strptr_Get(parser.root_node, "timestamp"));
            }
        }
        if (session.dir != "") {
            break;// the search loop ends at its hit
        }
    }ind_end;
    WidenSpan(session, start);
}

// Record the transcript at PATH, last modified at MTIME, as a file of SESSION.
// SUBAGENT says whether it is a subagent's file.
static void AddTranscript(llt::FSession &session, algo::strptr path, algo::UnTime mtime, bool subagent) {
    llt::FTranscript &transcript = llt::transcript_Alloc();
    transcript.transcript = path;
    transcript.subagent = subagent;
    transcript.p_session = &session;
    llt::transcript_XrefMaybe(transcript);
    WidenSpan(session, mtime);
}

// Find the transcripts of every session: each session's own file under
// ~/.claude/projects/<directory>/, and the files of its subagents beside it.
static void FindTranscripts() {
    tempstr projects;
    projects << getenv(algo_lib::dev_envvar_HOME) << "/.claude/projects/*";
    ind_beg(algo::Dir_curs, project, projects) if (project.is_dir) {
        tempstr pattern;
        pattern << project.pathname << "/*.jsonl";
        ind_beg(algo::Dir_curs, entry, pattern) {
            tempstr id(algo::StripExt(algo::StripDirName(entry.pathname)));
            llt::FSession &session = llt::GetSession(id);
            AddTranscript(session, entry.pathname, entry.mtime, false);
            ReadTranscriptHead(session, entry.pathname);
            tempstr subagents;
            subagents << algo::StripExt(entry.pathname) << "/subagents/*.jsonl";
            ind_beg(algo::Dir_curs, sub, subagents) {
                AddTranscript(session, sub.pathname, sub.mtime, true);
            }ind_end;
        }ind_end;
    }ind_end;
}

// Return the transcript of Claude Code session SESSION, the file
// ~/.claude/projects/<directory>/<session>.jsonl, or an empty string when no
// project folder holds one.  The search tests one path per project folder.
static tempstr FindTranscript(strptr session) {
    tempstr ret;
    tempstr projects;
    projects << getenv(algo_lib::dev_envvar_HOME) << "/.claude/projects/*";
    ind_beg(algo::Dir_curs, project, projects) if (project.is_dir) {
        tempstr path;
        path << project.pathname << "/" << session << ".jsonl";
        if (ret == "" && algo::FileQ(path)) {
            ret = path;
        }
    }ind_end;
    return ret;
}

// Return the value of the top-level field NAME of the last line of TEXT that
// holds "NAME":" and parses as json, or an empty string.
static tempstr GetLastField(strptr text, strptr name) {
    tempstr key;
    key << "\"" << name << "\":\"";
    tempstr ret;
    ind_beg(algo::Line_curs, line, text) {
        if (algo::FindStr(line, key) >= 0) {
            lib_json::FParser parser;
            lib_json::JsonParse(parser, line);
            lib_json::JsonParse(parser, "");
            strptr value = parser.root_node ? lib_json::strptr_Get(parser.root_node, name) : strptr();
            if (value != "") {
                ret = value;
            }
        }
    }ind_end;
    return ret;
}

// Return the name of the session whose transcript is at PATH: the last
// customTitle in the last 256 KiB of the transcript, which --name and /rename
// set, else the last component of the last cwd there, or an empty string when
// PATH is empty.  Claude Code writes the title again on each turn, so the tail
// holds it, and a transcript of any size costs one read.
static tempstr GetTranscriptName(strptr path) {
    tempstr tail;
    if (path != "") {
        algo_lib::FFildes fildes;
        fildes.fd = algo::OpenRead(path, algo::FileFlags());
        i64 size = algo::GetFileSize(fildes.fd);
        i64 start = i64_Max(size - 256 * 1024, 0);
        ch_Reserve(tail, int(size - start));
        ssize_t nread = fildes.fd.value >= 0 ? pread(fildes.fd.value, tail.ch_elems, size - start, start) : 0;
        tail.ch_n = nread > 0 ? int(nread) : 0;
    }
    tempstr ret(GetLastField(tail, "customTitle"));
    if (ret == "") {
        ret = algo::StripDirName(GetLastField(tail, "cwd"));
    }
    return ret;
}

// Return the name of Claude Code session SESSION, as GetTranscriptName reads
// it from the session's transcript, or an empty string when SESSION is empty
// or has no transcript.
tempstr llt::GetSessionName(strptr session) {
    return GetTranscriptName(session != "" ? FindTranscript(session) : tempstr());
}

// True when -session matches session id SESSION or session name NAME.  The
// default -session matches every session and a ref that names none.
bool llt::SessionMatchQ(strptr session, strptr name) {
    return algo_lib::Regx_Match(_db.cmdline.session, session) || algo_lib::Regx_Match(_db.cmdline.session, name);
}

// Return the session id that the journal file at PATH names, or an empty
// string.  The id is a request header, and the file writes the request's
// headers before its body and the response, so the first 64 KiB hold it.
// The header name is matched without regard to case, as http names are.
static tempstr GetJournalSession(algo::strptr path) {
    tempstr ret;
    algo_lib::FFildes fildes;
    fildes.fd.value = open(Zeroterm(tempstr(path)), O_RDONLY);
    char buf[65536];
    ssize_t nread = fildes.fd.value >= 0 ? read(fildes.fd.value, buf, sizeof(buf)) : 0;
    algo::strptr head(buf, nread > 0 ? int(nread) : 0);
    strptr name("\"X-Claude-Code-Session-Id\":\"");
    int at = algo::FindStr(head, name, false);
    if (at >= 0) {
        algo::strptr rest = algo::RestFrom(head, at + elems_N(name));
        int end = algo::FindChar(rest, '"');
        ret = algo::FirstN(rest, end < 0 ? 0 : end);
    }
    return ret;
}

// Find the journal file of every call that names a session.  A file
// is named <HHMMSS.microseconds>-<model>.json inside the folder of its UTC
// day, so the folder and the name together give the moment the call was sent.
static void FindJournals() {
    tempstr days;
    days << llt::_db.journal_dir << "/*";
    ind_beg(algo::Dir_curs, day, days) if (day.is_dir) {
        tempstr pattern;
        pattern << day.pathname << "/*.json";
        ind_beg(algo::Dir_curs, entry, pattern) {
            tempstr id = GetJournalSession(entry.pathname);
            if (id != "") {
                llt::FSession &session = llt::GetSession(id);
                llt::FJournal &journal = llt::journal_Alloc();
                strptr name = entry.filename;
                tempstr when;
                when << day.filename << "T" << algo::FirstN(name, 2) << ":" << algo::qGetRegion(name, 2, 2)
                     << ":" << algo::qGetRegion(name, 4, 2) << "Z";
                journal.journal = entry.pathname;
                journal.day = day.filename;
                algo::UnTime_ReadStrptrMaybe(journal.send_time, when);
                journal.p_session = &session;
                llt::journal_XrefMaybe(journal);
                WidenSpan(session, journal.send_time);
            }
        }ind_end;
    }ind_end;
}

// Find every session, and select those whose id or name matches -session,
// whose directory matches -dir and whose time span reaches past -after and starts
// before -before.  -dir matches either the absolute directory or the name the
// report prints for it, so -dir:. is exactly the directory llt runs in, and
// a dir copied from a report selects its sessions.  The selected sessions go
// on bh_session, earliest first, which is the set -analyze charges.  Each
// session costs a read of the tail of its transcript for its name.
void llt::SelectSession() {
    FindTranscripts();
    FindJournals();
    ind_beg(llt::_db_session_curs, session, llt::_db) {
        llt::FTranscript *own = llt::zd_transcript_First(session);
        tempstr name(GetTranscriptName(own && !own->subagent ? strptr(own->transcript) : strptr()));
        bool after_ok = _db.cmdline.after.value == 0 || session.end >= _db.cmdline.after;
        bool before_ok = _db.cmdline.before.value == 0 || session.start <= _db.cmdline.before;
        bool dir_ok = algo_lib::Regx_Match(_db.cmdline.dir, session.dir)
            || algo_lib::Regx_Match(_db.cmdline.dir, llt::DirName(session.dir));
        if (llt::SessionMatchQ(session.session, name) && dir_ok && after_ok && before_ok) {
            llt::bh_session_Insert(session);
        }
    }ind_end;
}
