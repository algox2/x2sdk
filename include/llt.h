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
// Header: include/llt.h
//

#include "include/gen/llt_gen.h"
#include "include/gen/llt_gen.inl.h"

namespace llt { // update-hdr
    // Dear human:
    //     Text from here to the closing curly brace was produced by scanning
    //     source files. Editing this text is futile.
    //     To refresh the contents of this section, run 'update-hdr'.
    //     To convert this section to a hand-written section, remove the word 'update-hdr' from namespace line.

    // -------------------------------------------------------------------
    // cpp/llt/analyze.cpp
    //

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
    tempstr DirName(algo::strptr dir);

    // Return the row for DIR, creating it and computing its display name once.
    llt::FDir &GetDir(algo::strptr dir);

    // Return the row that accumulates WORKTREE's spend under QUALIFIER, creating
    // it on first use.  The comma-separated key is composed here and nowhere else,
    // so the report's row identity has one definition.
    llt::FStat &GetStat(algo::strptr worktree, algo::strptr qualifier);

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
    void CountRequest(lib_json::FNode *root, bool subagent);

    // Read the transcript at PATH and record every api request it records.
    // SUBAGENT says whether the file is a subagent's transcript.
    //
    // Most lines of a transcript are not api replies -- prompts, attachments, mode
    // changes, file snapshots -- and building a json tree for each of them is the
    // bulk of the work in a scan of a large session.  A line that does not contain
    // the word usage cannot carry a usage object, so testing for the substring
    // first skips the parse for them.  It is a filter and not a decision: a line
    // that passes still has to satisfy CountRequest.
    void ScanTranscript(algo::strptr path, bool subagent);

    // Record the api call that the journal file JOURNAL holds, charged from the
    // file's own usage.  The call is keyed by the request id the api returned,
    // which a transcript line of the same call records as requestId, so a later
    // line finds the call and places it.  Until a line does, the call is charged
    // to its session's directory as the session's own work.  A file with no
    // request id or no usage recorded an error, which cost nothing.
    void ChargeJournal(llt::FJournal &journal);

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
    void PrintReport();

    // Carry out -analyze: charge every api request of the selected sessions once,
    // and print what they cost.
    //
    // A session's journal is read before its transcripts.  A call that both
    // recorded is then charged from the journal, whose cache durations are exact,
    // and placed by the transcript line.  A call only the transcript recorded,
    // such as one made before the proxy ran, is charged from the line.  A call
    // only the journal recorded, such as a short side request that Claude Code
    // writes no line for, keeps its session's directory.
    void Analyze();

    // -------------------------------------------------------------------
    // cpp/llt/config.cpp
    //

    // Read the repo's options into _db.opts, and give each model that an
    // lltdb.model tuple of the file names the url that tuple holds.  A missing
    // config file leaves every option at its default; a file that does not parse
    // ends the run.
    void LoadConfig();

    // Carry out -config: print the repo's options and lltdb.model tuples as config text.  With -e, first
    // write them to <repo>/config.edit, open that file in $EDITOR (vi when unset),
    // and read it back; options that parse replace the config file, which is
    // written again in its own form.  An editor that fails, or options that do not
    // parse, end the run and leave config.edit for another try.
    void Config();

    // -------------------------------------------------------------------
    // cpp/llt/eval.cpp
    //

    // Begin the turns this run evaluates: the first turn's parent is the segment
    // the expression names, stored with each copy the expression makes.  With no
    // expression it is the segment that the session's ref cc/<session> holds
    // under -fork, and a missing ref ends the run; else the segment ref -ref
    // holds when it exists, or else the segment HEAD holds when it exists, or
    // else none.  An expression or a ref
    // that names nil gives the first turn no parent, so it starts a new chain with
    // no system prompt or tools.  A turn reaches a Claude Code session's chain only
    // when the run names it, by -fork or the expression: a -ref that names a
    // session's ref, or a fall back to a HEAD attached to one, ends the run before
    // any request goes out.  Under -i start reading
    // stdin; then start the -eval turn, or arm the read step for the first line.
    void StartEval();

    // Set up the chain that every aieval of a -run continues, before its first
    // turn.  The run moves the ref -ref, else run/<seconds>-<pid>, in place of
    // HEAD.  The first turn's parent is the segment the expression names; with
    // none, the session's ref cc/<session> under -fork, where a missing ref ends
    // the step; else the segment -ref holds when it exists; else none, so the
    // chain starts empty.  Under -fork the run fetches the session's header
    // lines, so each turn signs as the session.
    void BeginRunChain();

    // Run TEXT as a turn of the run's chain and wait for its reply, up to -timeout
    // seconds.  The turn's parent is the segment the last turn wrote, or the
    // first parent BeginRunChain found.  FinishEval leaves the reply in the run's
    // state.  Return false when no reply arrived in time.
    bool RunTurnMaybe(strptr text);

    // Read the next line of stdin under -i, unless a turn is in flight, and start
    // a turn with it.  The end of input leaves the main loop.  A turn in flight
    // leaves the line unread, and its end arms this step again.
    //     (user-implemented function, prototype is in amc-generated header)
    // void read_step_Step(); // dmmeta.fstep:llt.FDb.read_step

    // Print the reply text that the response BODY of CALL carries past the part
    // already scanned, as it arrives: the text deltas of every complete event
    // line.  COMPLETE scans to the end of BODY, last line included.  Under -run the
    // reply is an answer the run passes on, so the scan prints nothing.
    void PrintReply(llt::FCall &call, strptr body, bool complete);

    // Read the reply of a response BODY: set CONTENT to its content blocks, as the
    // json text of an array's elements, and STOP_REASON to the reason the reply
    // stopped, and return true.  A streamed reply sends each block as a start
    // event, its deltas and a stop event, and message_delta gives the reason; an
    // unstreamed reply is one message object.  Return false when a block does not
    // parse or the reply states no stop reason, as a cut stream does.
    bool ReadReplyMaybe(strptr body, cstring &content, cstring &stop_reason);

    // Finish the turn of CALL, whose response ended with status CODE, transport
    // error ERR and body BODY: print the rest of the reply, write the new segment
    // and its prefix index entry, make it the parent of the next turn, move
    // -ref to it when -ref is given, else HEAD, and print the report row, which names the expression the
    // turn was typed with.  A turn under -fork or -run, or one whose HEAD is attached to a session's ref,
    // leaves HEAD, since only llt -proxy moves the ref of a Claude Code session.  Under -run the reply, its stop reason and its cost go to
    // the run's state in place of the reply and the row on stdout, since the
    // reply is an answer that -run passes on.  The segment holds the request's last
    // message, in the form NormalizeRequest gives it, and the reply.  A failed
    // response, or a reply that does not parse, writes nothing, prints the error, and sets exit code 1, and
    // the next turn keeps the parent.  Then -i arms the read step for the next
    // line, and a run without -i leaves the main loop.
    void FinishEval(llt::FCall &call, u16 code, strptr err, strptr body);

    // -------------------------------------------------------------------
    // cpp/llt/evallog.cpp
    //

    // Find the git worktree that holds the cwd: make its top FDb.top, and its own
    // file <git dir>/llt/HEAD the file of the ref HEAD.  Outside git FDb.top is
    // the cwd, and the repo has no HEAD.
    void FindHead();

    // Fill ROW, the report row of a turn that wrote segment ID with parent
    // PARENT, from the response BODY and the reply's stop reason STOP_REASON: the
    // time, the parent, the model, the four token counts and the price.  The
    // fields dir, ref and expr are the caller's.
    void FillEvalRow(strptr id, strptr parent, strptr stop_reason, strptr body, report::llt_eval &row);

    // Append ROW to the eval log, <repo>/evallog, as one line.  The append holds
    // an flock on the file, so -proxy and -eval runs append whole lines.  When the
    // file then exceeds the evallog_mb option, the appender keeps the newest half
    // of its lines, rewriting the same file under the lock, so a writer waiting
    // for the lock appends to the file that stays.  A failed append prints
    // llt.evallog and goes on: the turn itself is done.
    void AppendEvallog(report::llt_eval &row);

    // Read the eval log once and add the dollars of each row to the segment the
    // row wrote, in llt::_db.ind_evalcost, so -log prices a segment in O(1).  A
    // segment that two calls wrote gets the dollars of both, since both were
    // spent.  A line that is no report.llt_eval row is passed over.  A segment the
    // eval log never names, or names only in lines that its evallog_mb cut
    // removed, gets no row.
    void ReadEvalcost();

    // Print the rows of the eval log, oldest first: every row when the positional
    // argument is empty, and otherwise the rows that moved the ref it names.  A
    // line that is no report.llt_eval row is passed over.  A row that an older llt
    // wrote names several parents joined by +, and prints them as they are.
    void Evallog();

    // -------------------------------------------------------------------
    // cpp/llt/import.cpp
    //

    // Write the call whose request has method METHOD, uri URI, headers HEADERS (a
    // json object) and parsed body REQ, and whose response has status STATUS and
    // body BODY, as segments, and move the ref GetCallRef names to the new
    // segment: cc/<session> for a main call, a side call's own ref otherwise, so a
    // side call leaves its session's chain where it was.
    // A POST to /v1/messages with status 200 and a reply that parses is written;
    // any other call is counted in _db.tally.nskip and left alone.  The call's
    // body, in the form NormalizeRequest gives it, makes a root of its system
    // and tools; the longest prefix of its messages that the prefix index holds under that root
    // names the parent; the new segment holds the messages past the prefix and the
    // reply.  A file that is not written counts in nfail and is reported once,
    // and costs this call's segments only.  REQ takes the form that
    // NormalizeRequest gives it.  ROW receives the report row of a written call,
    // with its ref, and stays empty otherwise.
    void RecordCall(strptr method, strptr uri, lib_json::FNode *headers, lib_json::FNode *req, u16 status, strptr body, report::llt_eval &row);

    // Carry out -import: read each journal file under the path it names, in path
    // order, which is the order the calls were sent, and write each call as
    // segments with RecordCall.  Print a report.llt_import row of the counts.  A
    // file that does not parse is counted as passed over.
    void Import();

    // -------------------------------------------------------------------
    // cpp/llt/llt.cpp
    //

    // Return the row of the model MODEL_ID names, either as its own id or as an
    // id lltdb.modelalias lists for it; NULL when neither table holds MODEL_ID.
    llt::FModel *FindModel(algo::strptr model_id);

    // Return the row of the model the api names MODEL_ID, creating an unpriced row
    // the first time an unknown id is seen.  An id that lltdb.modelalias lists is
    // another spelling of a model, so it lands on that model's row, and the two
    // spellings share one price and one line of the report.  A row created here
    // has no lltdb.price rows, so every request charged to it reads priced:N.
    llt::FModel &GetModel(algo::strptr model_id);

    // Return the speed to assume for a request whose usage does not state one:
    // the lltdb.speed row marked dflt.
    tempstr GetDefaultSpeed();

    // Return the rates MODEL charges at SPEED for a prompt of NPROMPT tokens, or
    // NULL when lltdb.price has no row for them.
    //
    // A model has one lltdb.price row per speed and per lowest prompt length it
    // covers.  The row that applies is the one with the largest minprompt that
    // NPROMPT reaches, and exactly one row satisfies that, so the lookup needs no
    // rule to break a tie and the order of the rows plays no part.
    llt::FPrice *FindPrice(llt::FModel &model, algo::strptr speed, u64 nprompt);

    // Read the token count NAME out of a request's usage object.
    //
    // Every count in the report passes through here, so a field Claude Code stops
    // writing degrades to a zero rather than to a parse failure, and a count that
    // arrives as a json string rather than a number is read the same either way.
    u64 GetToken(lib_json::FNode *usage, algo::strptr name);

    // Return what one api request consumed and what it cost, read from its USAGE
    // object; MODEL is the model that served it.  When a lookup the file comment
    // lists finds no row, the charge is priced:N and every dollar figure in it is
    // zero.  A part of the cost would read as the whole of it.
    //
    // The charge also prices this request's prompt on the call after it, which
    // sends the same prompt again: as a cache read while the entry lives, and as a
    // cache write with either TTL once it has expired.
    //
    // A cache write whose TTL the usage does not record is charged at the TTL the
    // -untimed_ttl option names.  A current Claude Code records the TTL of every
    // write, so only an old transcript reaches that rate.
    llt::Charge GetCharge(lib_json::FNode *usage, llt::FModel &model);

    // Carry out the actions the options name.  The actions fall in groups, and a
    // run takes its actions from one group: -status; -list; -analyze; -install
    // and -proxy, where -install -proxy installs the proxy and serves nothing;
    // -replay; -eval and -i, which continue one conversation; -run; -log; -show;
    // -context; -tasks; -name; -set; -attach; -dump; -evallog; -import; -config;
    // -reindex; -snapshot.
    // Actions of two groups end the run before any of them starts, and a run
    // with no action runs -log, as git log does.  -log takes several expressions,
    // as git log takes several revisions, and every other action one; -evallog
    // takes a ref name.  An invalid -ref ends the run before any action.  -graph
    // draws beside the rows of -log, and needs it; -dir needs -analyze;
    // -session, -after and -before need -analyze or -list; -f needs -list or
    // -log; -answer, -maxstep and -timeout need -run.  The regx of each
    // lltdb.sidecall and lltdb.inject row compile here.  A command that uses the repo
    // links the default one when missing, makes the repo's folders, and reads its
    // options; -install sets the repo up in every run, and -replay reads the
    // options only for a -port of -1.  An
    // empty -model takes the model the options name, a -port of -1 the port they
    // name, and a model that
    // neither lltdb.model nor lltdb.modelalias names ends the run.
    //     (user-implemented function, prototype is in amc-generated header)
    // void Main(); // dmmeta.main:llt

    // -------------------------------------------------------------------
    // cpp/llt/log.cpp
    //

    // True when LHS comes before RHS in a newest-first walk, of -log or of -list:
    // the newer time first, then the lesser name, so two rows stored in one tick
    // print in one order on every run.
    //     (user-implemented function, prototype is in amc-generated header)
    // bool Logkey_Lt(llt::Logkey &lhs, llt::Logkey &rhs);

    // Compare LHS and RHS in the order of a newest-first walk: negative when LHS
    // comes first, that is when it is newer, or when the times tie and its name is
    // the lesser; zero when both have one time and one name.
    // i32 Logkey_Cmp(llt::Logkey &lhs, llt::Logkey &rhs);

    // Return the text of the first text block of CONTENT, a message's content
    // list, or an empty string when CONTENT is NULL or holds no text block.
    strptr GetFirstText(lib_json::FNode *content);

    // Return the reply of the parsed segment SEGMENT, from its last assistant
    // message: the first line of its first text block, or, when it holds no
    // text, its tool calls as GetToolCall shows them, joined by ", ".  A segment
    // with no assistant message gives an empty string.
    tempstr GetReply(lib_json::FNode *segment);

    // Return the text a row of -log shows for the parsed segment SEGMENT: the
    // first line of the text a person typed in it, after "> ", then " -> " and
    // its reply as GetReply gives it, each part only when present, cut to 100
    // bytes at a character boundary.  Text that Claude Code added to a user
    // message, as a row of lltdb.inject matches it, does not count as typed.
    tempstr GetText(lib_json::FNode *segment);

    // Return the first line of the text a person typed last on the chain that
    // ends at segment ID, as GetLineSummary cuts it, or an empty string when the
    // last 256 segments of the chain hold none.  -list prints it, so the row of a
    // session ref shows the prompt the session works on, past the tool calls
    // that followed it.  The walk reads one segment at a time, newest first.
    tempstr GetPrompt(strptr id);

    // Print one report.llt_log row per segment the expressions reach, newest
    // first, as git log prints commits.  The segment each expression names starts
    // the walk, a copy the expression makes built in memory, and with no
    // expression the segment of -ref or HEAD, as GetExpr gives it.  The walk pops
    // the newest segment from a heap ordered by the time llt stored each one,
    // prints it, and reaches its parent, so one expression lists the chain that
    // -context uses, from the segment to the root.  Nil reaches no segment.  Each
    // row carries the dollars the eval log records for its segment, as
    // ReadEvalcost sums them before the walk.  When two expressions reach one
    // segment, a tie of times can print it above a child, and the child's line
    // in the drawing ends at the child's row.
    // Under -graph a column drawing of the descent precedes each row.  The rows
    // print once the walk ends, as PrintLog lays them out.
    void Log();

    // -------------------------------------------------------------------
    // cpp/llt/proxy.cpp
    //

    // Return the usage of a response with body BODY, as json text, and set MODEL
    // to the model that served it.  A streamed response states its usage in two
    // events: message_start carries the input side, and message_delta carries the
    // final count of every field it names.  So a field message_delta names takes
    // its value from there, and every other field keeps message_start's.  An
    // unstreamed response is one json object with the usage in it.
    tempstr GetUsageJson(strptr body, cstring &model);

    // Set FDb.secret to the repo's secret, the text a client shows -proxy to fetch
    // a session's key, and return whether the repo holds one.  CREATE first
    // writes a secret when the repo holds none: 32 random bytes in hex, in a file
    // only the user can read.  An empty secret file, as a failed write leaves,
    // counts as none, and CREATE replaces it.  A secret file that another user
    // owns, or that a group or other users may read or write, ends the run, since
    // whoever reads the secret can fetch a session's key.
    bool LoadSecretMaybe(bool create);

    // Start CALL, a request a client sent or an -eval turn: read the model its
    // body names; under -replay, answer it at once with the response the replay
    // file holds; otherwise send it to the server of that model, with no limit on
    // how long the response may take, and return.  The response then arrives
    // through zd_call_data_Step and ends in OnCallDone.
    // The server is the url of the model's lltdb.model row, or of an alias's
    // model.  A call that names no model, or one with no row or no url, goes to
    // the server of -model.  The first call that names a model with no row prints one llt.model
    // line and adds an unpriced row for it, so a later call goes there silently.
    void StartCall(llt::FCall &call);

    // Read what CONN's socket holds, start the request that completes, and write
    // what the answer has ready.  The socket is edge-triggered, so the read goes
    // on until the kernel has nothing more; a read of zero bytes is the client
    // closing its end.
    //     (user-implemented function, prototype is in amc-generated header)
    // void cd_conn_io_Step(); // dmmeta.fstep:llt.FDb.cd_conn_io

    // Send on the bytes that have arrived for each call on zd_call_data, and print
    // the reply text an -eval turn has received.
    // void zd_call_data_Step(); // dmmeta.fstep:llt.FDb.zd_call_data

    // Carry out -proxy or -replay: listen on -port, load the recorded response for
    // -replay, and serve until killed.  The journal directory is created private to
    // the user, since every file in it holds a whole conversation, and its day
    // folders older than the repo's journal_days option are removed.
    void Serve();

    // Carry out -install: the run has linked .llt and made the repo's folders, so
    // a second -install repairs a link that names no directory.  With -proxy, also
    // point Claude Code at the proxy and add the -snapshot prompt hook
    // (InstallProxy); the run then ends, and the proxy starts with llt -proxy.
    // Print the repo and the next step.
    void Install();

    // -------------------------------------------------------------------
    // cpp/llt/run.cpp
    //

    // Carry out the llp procedure the command -run names (file comment).  The
    // first run reads an empty stdin, as a session's command does.  Each request
    // prints an llt.run_step row once answered; -verbose prints the request
    // before and the answer after.  The run ends with a report.llt_run row, and
    // exits with the code of the last run of a command, or 1 when a step failed
    // or a scripted answer went unused.
    void RunLlp();

    // -------------------------------------------------------------------
    // cpp/llt/segment.cpp
    //

    // Return how a row shows segment id ID: the id itself under -n or when
    // empty, and otherwise its short form, as lib_prefix::GetShortId gives it,
    // which names the segment in an expression.
    tempstr ShowId(strptr id);

    // Return whether NAME is the ref of a Claude Code session, cc/<session>, which
    // llt -proxy moves at each call of the session and -snapshot attaches HEAD to.
    bool SessionRefQ(strptr name);

    // Return the expression -show, -context, -name and -set act on: the
    // positional argument; when it is empty, the ref that -ref names when that ref
    // exists, or else HEAD, as -eval continues.
    tempstr GetExpr();

    // Print the JSON of the segment that the expression names, one key per line,
    // so a person reads it and jq parses the stream.  A copy the expression makes
    // is built in memory and printed as its file would hold it.  An expression
    // that is one range, A..B or ..B, prints each segment of the range, oldest
    // first.  Nil names no segment, so it prints nothing.
    void Show();

    // Print the context of the segment that the expression names, as one JSON
    // object, one key per line: the root's system and tools, then the messages of
    // the segment's chain from the root on.  It is the request body a turn on the
    // expression sends, less the model, the limits and the new turn.  The context
    // of nil is {"messages":[]}.
    void Context();

    // Print the symbolic name of the segment the expression names (HEAD when it
    // is empty), as lib_prefix::GetName gives it, or its id under -n.  A copy
    // that the expression makes has no name, so it prints as its id, and nil
    // prints as nil.
    void Name();

    // Write the ref that -set names to the segment the expression names (HEAD
    // when it is empty), storing each copy the expression makes, and print its
    // report.llt_ref row.  So llt -set:goal/x @goal.md stores the file as a text
    // segment and names it goal/x.  An invalid ref name ends the run before any
    // segment is written.  -set:x nil makes x an unborn branch, the id of nil,
    // which a turn on x replaces with the first segment of a new chain.
    void Set();

    // Carry out -attach on the one expression the command line holds.  When it
    // names a ref, by its name or by a pattern with %, attach HEAD to that ref, so
    // HEAD holds what the ref holds and a turn on HEAD moves the ref; else
    // detach HEAD at the segment the expression names, storing each copy it
    // makes.  Print the report.llt_ref row of the ref HEAD is attached to, or of
    // HEAD when it is detached.  A worktree with no HEAD,
    // such as a directory outside git, ends the run.  So llt -attach main makes
    // a bare llt log main.
    void Attach();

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
    void List();

    // Print one report.llt_segment row per segment of the repo, then one
    // report.llt_ref row per ref, each in the order the folders list them.  A
    // segment's type is the text its file holds, so a segment written before
    // segments had a type prints an empty one.
    void Dump();

    // Write the repo's indexes again from its segments, as lib_prefix::Reindex
    // does.  An index that disagrees with the segments is wrong, and this is its
    // remedy.  A file that cannot be written ends the run.
    void Reindex();

    // -------------------------------------------------------------------
    // cpp/llt/session.cpp
    //

    // Return the row of the session whose id is SESSION, creating it on first use.
    llt::FSession &GetSession(algo::strptr session);

    // Return the name of Claude Code session SESSION, as GetTranscriptName reads
    // it from the session's transcript, or an empty string when SESSION is empty
    // or has no transcript.
    tempstr GetSessionName(strptr session);

    // True when -session matches session id SESSION or session name NAME.  The
    // default -session matches every session and a ref that names none.
    bool SessionMatchQ(strptr session, strptr name);

    // Find every session, and select those whose id or name matches -session,
    // whose directory matches -dir and whose time span reaches past -after and starts
    // before -before.  -dir matches either the absolute directory or the name the
    // report prints for it, so -dir:. is exactly the directory llt runs in, and
    // a dir copied from a report selects its sessions.  The selected sessions go
    // on bh_session, earliest first, which is the set -analyze charges.  Each
    // session costs a read of the tail of its transcript for its name.
    void SelectSession();

    // -------------------------------------------------------------------
    // cpp/llt/snapshot.cpp
    //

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
    void Snapshot();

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
    void BindSnapshot(strptr session, report::llt_eval &row);

    // -------------------------------------------------------------------
    // cpp/llt/status.cpp
    //

    // Print USD as dollars and cents.
    tempstr PrintUsd(double usd);

    // Return the count Claude Code reports at PATH, which it writes either as a
    // plain number or as an object counting the same thing under one of several
    // names -- count, n, or the name the caller passes as FALLBACK.
    u64 GetCount(lib_json::FNode *root, algo::strptr path, algo::strptr fallback);

    // Return DIR with the user's home directory written as a tilde, which is how
    // a status line spends its width on the part of the path that varies.
    tempstr Tildify(algo::strptr dir);

    // Return the number of tracked files modified in DIR's working tree.
    int CountModified(algo::strptr dir);

    // Write the working directory and its modified-file count, which open the line.
    // ROOT is the status object Claude Code supplied; OUT is the line so far.
    //
    // A directory that no longer exists contributes nothing: a status line is
    // redrawn every couple of seconds, and shelling out to git in a directory that
    // has been deleted or unmounted costs a subprocess every refresh to report a
    // number that could not mean anything.
    void PrintCwd(lib_json::FNode *root, algo::cstring &out);

    // Carry out -status: read the status object Claude Code writes to stdin and
    // print the one line it displays.
    void Status();

    // -------------------------------------------------------------------
    // cpp/llt/task.cpp
    //

    // Carry out -tasks: print the task list as the chain of the expression (HEAD
    // when it is empty) leaves it, one report.llt_task row per task, in the order
    // the chain first named them.  A deleted task prints no row.  The list is a
    // replay of the chain's TaskCreate and TaskUpdate calls.  A call counts when
    // the next message holds its tool_result and the result is no error, because
    // the model learns what the harness did from the result alone; a call that the
    // user interrupted or refused changed nothing.  The run reads two files per
    // segment of the chain, O(turns), and keeps the context in memory.
    void Tasks();
}
