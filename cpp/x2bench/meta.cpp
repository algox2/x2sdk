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
// Target: x2bench (exe) -- X2 pub/sub benchmark tool
// Exceptions: yes
// Source: cpp/x2bench/meta.cpp
//

#include "include/algo.h"
#include "include/x2bench.h"
#include "include/lib_x2cli.h"
#include "include/lib_impl.h"
#include "include/gen/x2rest_gen.h"
#include "include/gen/x2rest_gen.inl.h"

// Split the stream count off PATH: "/public/bench:16" is "/public/bench" and 16,
// and a path whose last component carries no ':' is a single stream and 0.
// COUNT receives the count.  Returns the path with the count taken off.
static tempstr SplitStreamCount(algo::strptr path, i32 *count) {
    int len = path.n_elems;
    algo::strptr countstr;
    bool done = false;
    for (int i = path.n_elems - 1; i >= 0 && !done; i--) {
        if (path.elems[i] == '/') {
            done = true;
        } else if (path.elems[i] == ':') {
            len = i;
            countstr = RestFrom(path, i + 1);
            done = true;
        }
    }
    if (count) {
        *count = 0;
        i32_ReadStrptrMaybe(*count, countstr);
    }
    return algo::tempstr(ch_FirstN(path, len));
}

// Create the stream record for NAME in the stream group GRP, add it to the
// per-test cd_stream list and the group's stream list, and return it.  The stream
// pool is empty when a test's flows are resolved, so every name allocates a fresh
// row.  NAME must look like an absolute path (leading '/', at least 3 characters),
// so a stray token does not degrade the run to a single-stream pump.
static x2bench::FStream &CreateStream(algo::strptr name, x2bench::FStreamgrp &grp) {
    vrfy(name.n_elems >= 3 && name.elems[0] == '/',
         tempstr()<<"x2bench: bad stream name "<<name<<"; expected absolute path of at least 3 chars");
    // A literal name expands locally into literal stream names (created with `path
    // -create`), and x2bench cannot see the cluster's streams, so reject a SQL regex
    // like /public/% (see MatchStreams).
    algo::i32_Range pct = ch_FindFirst(name, '%');
    vrfy(pct.beg == pct.end,
         tempstr()<<"x2bench: literal stream name must not be a regex ("
         <<name<<"); x2bench expands it locally and cannot match streams on the cluster");
    x2bench::FStream &stream=x2bench::ind_stream_GetOrCreate(name);
    // cd_stream is cleared before the flows resolve, so membership means an earlier
    // group claimed the stream.  A stream in two groups loops an echo forever.  The flow
    // that writes the path binds it with NAME=, and the flow that reads it names NAME.
    vrfy(!x2bench::cd_stream_InLlistQ(stream),
         tempstr()<<"x2bench: stream "<<name<<" is spelled out by two stream groups; "
         <<"bind the first with NAME= and refer to it by name from the other flow");
    cd_stream_Insert(stream);
    x2bench::c_stream_Insert(grp, stream);  // the group's own stream list (per-stage round-robin)
    return stream;
}

// Match existing cluster streams against PAT (a SQL regex) via `x2cli ls -ssim`
// and add each to cd_stream and to the stream group GRP.  `ls` walks the
// namespace, so it sees synthetic streams (/dev/gen-*, /dev/null-*) that have no
// committed stream record and are invisible to `stream -ssim`.  Plain ls returns
// names without per-stream attributes, which is all the expansion needs.  Take
// only streams (flags prefix s), so a pattern that hits a directory (d) or link
// (l) enqueues nothing for it.
static void MatchStreams(algo::strptr pat, x2bench::FStreamgrp &grp) {
    command::x2cli x2cli;
    x2cli.r = true;
    command::bash_proc bash;
    bash.cmd.c << "echo " << algo::strptr_ToBash(tempstr()<<"ls "<<strptr_ToSsimWord(pat)<<" -ssim")
               << " | " << x2bench::X2cliCmdline(x2cli);
    algo::cstring listed;
    (void)lib_x2cli::ChildRun(bash, &listed);
    ind_beg(algo::Line_curs, line, listed) {
        x2rest::Pathname row;
        if (x2rest::Pathname_ReadStrptrMaybe(row, line) && algo::StartsWithQ(row.flags, "s")) {
            CreateStream(row.path, grp);
            grp.nstream++;
        }
    }ind_end;
}

// TRUE if GRP's path is a SQL regex, so its streams are the ones the cluster
// already holds rather than names this run makes up from the flow list.
static bool StreamgrpRegexQ(x2bench::FStreamgrp &grp) {
    algo::i32_Range pct = ch_FindFirst(grp.path, '%');
    return pct.beg != pct.end;
}

// Materialize every literal stream group into FStream rows on cd_stream, naming
// them from the path and count its flow gives: nstream 0 is one stream named for
// the path, and nstream >= 1 expands to path-0 .. path-(N-1).  Naming reaches no
// cluster, so it belongs to resolution.  A flow list whose producer and consumer
// each spell the same path out, `-flow:'2,/public/a:2' -flow:'/public/a:2,4'`,
// makes two stream groups that claim the same streams, and every check that reads
// the group graph then sees a topology the run will not have.  CreateStream
// refuses a stream a second group claims, so expanding here makes -mode:list
// refuse such a list.
static void ExpandLiteralStreams() {
    ind_beg(x2bench::_db_streamgrp_curs, grp, x2bench::_db) {
        if (!StreamgrpRegexQ(grp)) {
            if (grp.nstream == 0) {
                CreateStream(grp.path, grp);
                grp.nstream = 1;
            } else {
                frep_(i, grp.nstream) {
                    CreateStream(tempstr() << grp.path << "-" << i, grp);
                }
            }
        }
    }ind_end;
}

// TRUE if TEXT spells a proc group out, which is a worker count.  A stream group
// is an absolute path and holds a '/', and a name a flow bound is not a number,
// which tells the three endpoint kinds apart.  The flow's own `attach` column says
// what the workers attach with, and `node` where they run.
static bool ProcGroupLiteralQ(algo::strptr text) {
    u32 nworker = 0;
    return u32_ReadStrptrMaybe(nworker, text) && nworker > 0;
}

// TRUE if TEXT spells a stream group out.  A stream name is an absolute path, so
// the '/' is the mark.
static bool StreamGroupLiteralQ(algo::strptr text) {
    algo::i32_Range slash = ch_FindFirst(text, '/');
    return slash.beg != slash.end;
}

// The group expression ENDPOINT carries, with the name it binds taken off: "E=2"
// binds "E" over the expression "2", and an endpoint with no '=' binds nothing.
// NAME receives the bound name, empty when the endpoint carries none.
static tempstr SplitBindName(algo::strptr endpoint, algo::cstring *name) {
    algo::i32_Range eq = ch_FindFirst(endpoint, '=');
    tempstr ret;
    *name = "";
    if (eq.beg == eq.end) {
        ret = endpoint;
    } else {
        *name = ch_FirstN(endpoint, eq.beg);
        ret   = RestFrom(endpoint, eq.beg + 1);
        vrfy(*name != "" && ret != "",
             tempstr()<<"x2bench: a flow endpoint is written NAME=GROUP or GROUP ("<<endpoint<<")");
    }
    return ret;
}

// The proc group a flow bound to NAME, or NULL when no flow bound one to it.
// One test's pipeline is a handful of groups, so the walk is the access path.
static x2bench::FStage *FindStage(algo::strptr name) {
    x2bench::FStage *ret = NULL;
    ind_beg(x2bench::_db_stage_curs, stage, x2bench::_db) {
        if (name != "" && stage.name == name) {
            ret = &stage;
        }
    }ind_end;
    return ret;
}

// The stream group a flow bound to NAME, or NULL when no flow bound one to it.
static x2bench::FStreamgrp *FindStreamgrp(algo::strptr name) {
    x2bench::FStreamgrp *ret = NULL;
    ind_beg(x2bench::_db_streamgrp_curs, grp, x2bench::_db) {
        if (name != "" && grp.name == name) {
            ret = &grp;
        }
    }ind_end;
    return ret;
}

// Refuse NAME if any group already answers to it.  A name means one group for the
// whole test, so the second bind is the error.
static void VrfyNameFree(algo::strptr name, algo::strptr endpoint) {
    vrfy(!FindStage(name) && !FindStreamgrp(name),
         tempstr()<<"x2bench: two flows bind the name "<<name<<" ("<<endpoint<<")");
}

// The proc group ENDPOINT names: a fresh one when the endpoint spells a worker
// count out, the one already bound when it names a name.  A literal endpoint
// written NAME= binds the group so later flows can name it, which is how a relay
// is written: the flow that reads a stream group binds its procs, and the flow
// that publishes names them.
static x2bench::FStage &ResolveStage(algo::strptr endpoint, x2bench::FBenchflow &flow) {
    algo::cstring name;
    tempstr expr = SplitBindName(endpoint, &name);
    x2bench::FStage *ret = NULL;
    if (ProcGroupLiteralQ(expr)) {
        VrfyNameFree(name, endpoint);
        ret = &x2bench::stage_Alloc();
        ret->name = name;
        u32 nworker = 0;
        (void)u32_ReadStrptrMaybe(nworker, expr);
        ret->nworker = nworker;
        ret->attach  = flow.attach;
        ret->impl    = flow.impl;
    } else {
        vrfy(name == "",
             tempstr()<<"x2bench: "<<endpoint<<" names a group another flow bound, so it binds no new name");
        ret = FindStage(expr);
        vrfy(ret, tempstr()<<"x2bench: no flow binds a proc group to the name "<<expr);
        // A group's attributes (attach, node, impl) are given where it is spelled out, so a
        // flow that only names it gives none.  A row carries defaults, so this sees an
        // attach other than the default and any node or impl.
        algo::strptr given = flow.attach != x2_Attach_sock ? algo::strptr("attach")
            : flow.node != "" ? algo::strptr("node")
            : flow.impl != lib_impl::atfdb_impl_cpp ? algo::strptr("impl") : algo::strptr("");
        vrfy(given == "",
             tempstr()<<"x2bench: "<<endpoint<<" names a proc group another flow bound, so "
             <<"that flow gives the group's attributes and this one gives none"
             <<Keyval("benchflow",flow.benchflow)<<Keyval("attr",given));
    }
    return *ret;
}

// The stream group ENDPOINT names: a fresh one when the endpoint spells a stream
// path out, the one already bound when it names a name.  The streams are
// materialized later (ExpandStreams), so this reaches no cluster.
static x2bench::FStreamgrp &ResolveStreamgrp(algo::strptr endpoint) {
    algo::cstring name;
    tempstr expr = SplitBindName(endpoint, &name);
    x2bench::FStreamgrp *ret = NULL;
    if (StreamGroupLiteralQ(expr)) {
        VrfyNameFree(name, endpoint);
        ret = &x2bench::streamgrp_Alloc();
        ret->name = name;
        algo::i32_Range pct = ch_FindFirst(expr, '%');
        if (pct.beg != pct.end) {
            ret->path = expr;   // a regex; its streams are counted at expand time
        } else {
            i32 count = 0;
            ret->path    = SplitStreamCount(expr, &count);
            ret->nstream = u32(count);  // 0 = single stream, N = path-0..N-1
        }
    } else {
        vrfy(name == "",
             tempstr()<<"x2bench: "<<endpoint<<" names a group another flow bound, so it binds no new name");
        ret = FindStreamgrp(expr);
        vrfy(ret, tempstr()<<"x2bench: no flow binds a stream group to the name "<<expr);
    }
    return *ret;
}

// TRUE if ENDPOINT is the proc side of its flow: it spells a worker count out,
// or it names a proc group an earlier flow bound.
static bool ProcSideQ(algo::strptr endpoint) {
    algo::cstring name;
    tempstr expr = SplitBindName(endpoint, &name);
    return ProcGroupLiteralQ(expr) || FindStage(expr) != NULL;
}

// Set the placement class of STAGE from the attributes its flows gave it so far:
// attach, impl, pubcredit, acked publishing, and the nodes and gateways it is
// pinned to.  Workers of one class are interchangeable, so this key builds and
// reuses the pool.  Flow control and the publish message are a worker's own
// switches set before it connects, so a group that differs in either needs workers
// of its own.  Each joining flow sets the class again, and the last leaves the
// class of every attribute.
static void SetStagePlace(x2bench::FStage &stage) {
    stage.place = tempstr() << stage.attach << "%" << stage.impl;
    if (!stage.pubcredit) {
        stage.place << "!pubcredit";
    }
    if (stage.ack) {
        stage.place << "+ack";
    }
    if (stage.node != "") {
        stage.place << "@" << stage.node;
    }
    if (stage.gw != "") {
        stage.place << "#" << stage.gw;
    }
}

// TRUE when FLOW paces the procs it joins: it names a rate, or a shape other
// than steady.
static bool FlowPaceQ(x2bench::FBenchflow &flow) {
    return flow.rate != "" || flow.shape != x2bench::atfdb_benchprofile_steady;
}

// Resolve FLOW into the proc group and the stream group it joins, and link the
// two: procs as the flow's source write the stream group (p_out), procs as its
// destination read it (p_in).  Each attribute lands on the group it describes,
// and one written on the wrong side is refused: fanin, flow control and acked
// publishing describe publishing; fanout and a batch offset describe reading.  A
// pace belongs to the proc group and may stand on one of its flows only, since a
// group moves at one pace.
static void ResolveFlow(x2bench::FBenchflow &flow) {
    bool src_proc = ProcSideQ(flow.source);
    bool dst_proc = ProcSideQ(flow.dest);
    vrfy(src_proc != dst_proc,
         tempstr()<<"x2bench: a flow joins one proc group to one stream group"
         <<Keyval("benchflow",flow.benchflow)
         <<Keyval("source",flow.source)<<Keyval("dest",flow.dest));
    // acr -check holds this for a catalog row; a command-line flow reaches the field
    // through the tuple reader, which checks the type and not the table.
    vrfy(x2bench::ind_benchprofile_Find(flow.shape) != NULL,
         tempstr()<<"x2bench: unknown traffic shape "<<flow.shape
         <<Keyval("benchflow",flow.benchflow)
         <<Keyval("comment","list them with acr atfdb.benchprofile:%"));
    algo::strptr procside = src_proc ? algo::strptr(flow.source) : algo::strptr(flow.dest);
    algo::strptr grpside  = src_proc ? algo::strptr(flow.dest)   : algo::strptr(flow.source);
    x2bench::FStage    &stage = ResolveStage(procside, flow);
    x2bench::FStreamgrp &grp  = ResolveStreamgrp(grpside);
    if (FlowPaceQ(flow)) {
        vrfy(stage.rate == "" && stage.shape == x2bench::atfdb_benchprofile_steady,
             tempstr()<<"x2bench: a proc group moves at one pace, written on one of its flows"
             <<Keyval("benchflow",flow.benchflow));
        stage.rate      = flow.rate;
        stage.shape     = flow.shape;
        stage.read_pace = !src_proc;
    }
    if (src_proc) {
        vrfy(!stage.p_out,
             tempstr()<<"x2bench: a proc group publishes to one stream group"
             <<Keyval("benchflow",flow.benchflow)<<Keyval("source",flow.source));
        vrfy(flow.fanout == 0 && flow.offset == 0,
             tempstr()<<"x2bench: fanout and offset describe reading, and this flow publishes"
             <<Keyval("benchflow",flow.benchflow));
        vrfy(flow.run >= 1,
             tempstr()<<"x2bench: a writer sends at least one message to a stream before it turns to the next"
             <<Keyval("benchflow",flow.benchflow)<<Keyval("run",flow.run));
        stage.p_out = &grp;
        stage.pubcredit    = flow.pubcredit;
        stage.ack          = flow.ack;
        stage.run          = flow.run;
        if (flow.fanin != 0) {
            grp.fanin = flow.fanin;
        }
    } else {
        vrfy(!stage.p_in,
             tempstr()<<"x2bench: a proc group reads one stream group"
             <<Keyval("benchflow",flow.benchflow)<<Keyval("dest",flow.dest));
        vrfy(flow.fanin == 0 && flow.pubcredit && !flow.ack && flow.run == atfdb::Benchflow().run,
             tempstr()<<"x2bench: fanin, pubcredit, ack and run describe publishing, and this flow reads"
             <<Keyval("benchflow",flow.benchflow));
        stage.p_in   = &grp;
        stage.offset = flow.offset;
        if (flow.fanout != 0) {
            grp.fanout = flow.fanout;
        }
    }
    if (flow.node != "") {
        vrfy(stage.attach != x2_Attach_sock,
             tempstr()<<"x2bench: a socket group runs on the worker hosts and names no node"
             <<Keyval("benchflow",flow.benchflow));
        // the list is parsed once into its canonical form (indexes sorted, each once), so
        // node:1|2 and node:2|1 are one placement class
        algo::cstring written(flow.node);
        vrfy(x2bench::NodeSetCanon(written, flow.node),
             tempstr()<<"x2bench: bad node list "<<written<<" (want NODE|NODE...)"
             <<Keyval("benchflow",flow.benchflow));
        stage.node = flow.node;
    }
    if (flow.gw != "") {
        // one spelling per set (GwSetCanon), so gw:3|1 and gw:1|3 are one placement class
        algo::cstring written(flow.gw);
        vrfy(x2bench::GwSetCanon(written, flow.gw),
             tempstr()<<"x2bench: bad gateway list "<<written<<" (want NODE, NODE-PROC or a policy first|random|home|lb, joined by | and ,)"
             <<Keyval("benchflow",flow.benchflow));
        // lb moves a socket worker's connection once, to the gateway judged least loaded.
        // A uproc on shm cannot move, and at spawn every gateway is idle, so lb is random.
        vrfy(stage.attach != x2_Attach_shm || x2bench::GwSetGwselect(flow.gw) != x2_Gwselect_lb,
             tempstr()<<"x2bench: gateway policy lb is refused on shm, since a uproc cannot move its connection"
             <<Keyval("benchflow",flow.benchflow));
        stage.gw = flow.gw;
    }
    SetStagePlace(stage);
}

// Return the flow of TEST at position IDX, or NULL when the test has none there.
x2bench::FBenchflow *x2bench::FindFlow(x2bench::FBenchtest &test, u32 idx) {
    x2bench::FBenchflow *ret = NULL;
    ind_beg(x2bench::benchtest_c_benchflow_curs, flow, test) {
        if (x2bench::idx_Get(flow) == idx) {
            ret = &flow;
        }
    }ind_end;
    return ret;
}

// Split TEXT, the attribute tail of one -flow argument, on the commas that
// separate its attributes, appending each one verbatim to ATTRS behind a space, as
// an ssimfile separates them.  Returns false when the tail is malformed.  A value
// may hold a comma if it is quoted: `comment:'first,second'` is one attribute, so
// the scan breaks only on a comma outside quotes.  An unclosed quote and two
// adjacent commas are refused, since each would change what the later attributes
// mean.
static bool SplitFlowAttr(algo::strptr text, algo::cstring &attrs) {
    char quote = 0;
    int beg = 0;
    int n = text.n_elems;
    bool ok = true;
    for (int i = 0; i < n; i++) {
        char ch = text.elems[i];
        if (quote != 0 && ch == '\\') {
            i++;
        } else if (quote != 0 && ch == quote) {
            quote = 0;
        } else if (quote == 0 && (ch == '\'' || ch == '"')) {
            quote = ch;
        } else if (quote == 0 && ch == ',') {
            ok = ok && i > beg;
            attrs << " " << qGetRegion(text, beg, i - beg);
            beg = i + 1;
        }
    }
    ok = ok && quote == 0 && n > beg;
    attrs << " " << qGetRegion(text, beg, n - beg);
    return ok;
}

// Build the flow at position IDX of TEST from TEXT, the compact form one -flow
// argument carries: the source, the destination, then key:value attributes, all
// comma-separated.  The generated ssim reader for atfdb.Benchflow reads the
// attributes, so an attribute the table gains is settable from the command line
// and a misspelled one is refused.  An attribute naming source, dest or benchflow
// is refused, since the positions and the test give those, and a word with no
// colon is refused by name.  The row lands on TEST's flow list.
void x2bench::ParseFlowArg(x2bench::FBenchtest &test, u32 idx, algo::strptr text) {
    algo::strptr rest   = text;
    algo::strptr source = Pathcomp(rest, ",LL");
    rest                = Pathcomp(rest, ",LR");
    algo::strptr dest   = Pathcomp(rest, ",LL");
    rest                = Pathcomp(rest, ",LR");
    vrfy(source != "" && dest != "",
         tempstr()<<"x2bench: a -flow is written SOURCE,DEST[,KEY:VALUE...] ("<<text<<")");
    atfdb::Benchflow row;
    row.benchflow = atfdb::Benchflow_Concat_benchtest_idx(test.benchtest, idx);
    row.source    = source;
    row.dest      = dest;
    // The reader wants space-separated attributes as in an ssimfile; the command line
    // uses commas so that one -flow is one shell word.
    tempstr attrs;
    if (rest != "") {
        vrfy(SplitFlowAttr(rest, attrs),
             tempstr()<<"x2bench: the tail of a -flow is KEY:VALUE attributes separated by "
             <<"commas, and a value holding a comma is quoted"
             <<Keyval("flow",text)<<Keyval("attrs",rest));
    }
    // The endpoints are the first two values, and the key comes from the test and the
    // position, so an attribute naming any of the three would let spellings disagree.
    ind_beg(algo::Attr_curs, attr, attrs) {
        vrfy(attr.name != "",
             tempstr()<<"x2bench: a -flow attribute is written KEY:VALUE"
             <<Keyval("flow",text)<<Keyval("attr",attr.value));
        vrfy(attr.name != "source" && attr.name != "dest" && attr.name != "benchflow",
             tempstr()<<"x2bench: a flow takes its endpoints from the first two values of "
             <<"the -flow, so its attributes do not name them"
             <<Keyval("flow",text)<<Keyval("attr",attr.name));
    }ind_end;
    // The attributes are typed, so a misspelled one is refused, as x2topo does for its
    // -opts.
    algo_lib::_db.strict_attr = true;
    bool ok = atfdb::Benchflow_ReadStrptrMaybe(row, tempstr()<<"atfdb.benchflow "<<attrs);
    algo_lib::_db.strict_attr = false;
    vrfy(ok, tempstr()<<"x2bench: bad flow attribute"
         <<Keyval("flow",text)<<Keyval("attrs",attrs)
         <<algo_lib::DetachBadTags());
    x2bench::FBenchflow &flow = x2bench::benchflow_Alloc();
    x2bench::benchflow_CopyIn(flow, row);
    x2bench::c_benchflow_Insert(test, flow);
}

// Return FLOW as the text one -flow argument carries, which ParseFlowArg reads
// back into the same flow: the source and the destination, then KEY:VALUE for
// every attribute whose value differs from a new row's, comma-separated.  The
// generated printer of atfdb.Benchflow supplies the attributes.  The row's key is
// left out because the -flow position decides it, and so is the comment.  A value
// holding a comma is quoted.
tempstr x2bench::FlowArg(x2bench::FBenchflow &flow) {
    atfdb::Benchflow row;
    x2bench::benchflow_CopyOut(flow, row);
    atfdb::Benchflow dflt;
    algo::Tuple tuple;
    algo::Tuple dflt_tuple;
    algo::Tuple_ReadStrptr(tuple, tempstr() << row, false);
    algo::Tuple_ReadStrptr(dflt_tuple, tempstr() << dflt, false);
    tempstr ret;
    ret << row.source << "," << row.dest;
    ind_beg(algo::Tuple_attrs_curs, attr, tuple) {
        algo::Attr *dflt_attr = attr_Find(dflt_tuple, attr.name);
        bool positional = attr.name == "benchflow" || attr.name == "source" || attr.name == "dest";
        bool comment = attr.name == "comment";
        bool same = dflt_attr && dflt_attr->value == attr.value;
        char quote = algo::FindChar(attr.value, ',') != -1 ? '"' : algo::PickSsimQuoteChar(attr.value);
        if (!positional && !comment && !same) {
            ret << "," << attr.name << ":";
            if (quote) {
                algo::strptr_PrintCppQuoted(attr.value, ret, quote);
            } else {
                ret << attr.value;
            }
        }
    }ind_end;
    return ret;
}

// TRUE when a group the peel has not taken writes the stream group STAGE reads.
// A group nothing writes is a source of what remains: it publishes without
// reading, or reads a generator stream or a regex over streams the cluster holds.
static bool StageFedByRemainingQ(x2bench::FStage &stage) {
    bool ret = false;
    ind_beg(x2bench::_db_stage_curs, other, x2bench::_db) {
        if (!other.onpath && stage.p_in && other.p_out == stage.p_in) {
            ret = true;
        }
    }ind_end;
    return ret;
}

// TRUE when a group the peel has not taken reads the stream group STAGE writes.
// A group nothing reads is a sink of what remains, which is where a batch ends.
static bool StageReadByRemainingQ(x2bench::FStage &stage) {
    bool ret = false;
    ind_beg(x2bench::_db_stage_curs, other, x2bench::_db) {
        if (!other.onpath && stage.p_out && other.p_in == stage.p_out) {
            ret = true;
        }
    }ind_end;
    return ret;
}

// Refuse TEST's pipeline when its proc groups hold a cycle.  A message enters at
// a group that publishes without reading, leaves at a group nothing reads from,
// and every group between carries it once.  A cycle republishes each message for
// as long as the run lasts, so the batch total is never the one the test asked
// for and the cycle's groups report a rate that measures their own echo.  The
// peel finds it: take a source or a sink of what remains until a pass takes
// nothing.  What is left has a writer and a reader for every group, which no
// acyclic pipeline holds: the cycles, and a relay that reads one ring and writes
// another.  The refusal names every group left, and a stream group no proc group
// of the pipeline writes is a source.
static void VrfyFlowAcyclic(x2bench::FBenchtest &test) {
    bool more = true;
    while (more) {
        more = false;
        ind_beg(x2bench::_db_stage_curs, stage, x2bench::_db) {
            bool ends = !StageFedByRemainingQ(stage) || !StageReadByRemainingQ(stage);
            if (!stage.onpath && ends) {
                stage.onpath = true;
                more = true;
            }
        }ind_end;
    }
    tempstr cycle;
    ind_beg(x2bench::_db_stage_curs, stage, x2bench::_db) {
        if (!stage.onpath) {
            if (cycle != "") {
                cycle << " ";
            }
            cycle << stage.p_in->path << "->" << stage.p_out->path;
        }
    }ind_end;
    vrfy(cycle == "",
         tempstr()<<"x2bench: these proc groups pass messages round a cycle, so each would "
         <<"republish what it reads for the length of the run and no batch of it would end"
         <<Keyval("benchtest",test.benchtest)
         <<Keyval("cycle",cycle));
}

// Resolve TEST's flows into the proc groups and stream groups its pipeline is made
// of, each proc group linked to the stream group it reads and the one it writes,
// and name the streams of every literal stream group.  Re-runnable: the previous
// test's groups and streams are destroyed first.  Flows are walked by position,
// because a flow may name a group only after another flow has bound it.  No
// cluster query happens here, so every refusal a flow list earns comes at queue
// time and under -mode:list: the per-flow shape checks, then a stream two groups
// claim, then a cycle.
void x2bench::ResolveFlows(x2bench::FBenchtest &test) {
    x2bench::stage_RemoveAll();
    x2bench::streamgrp_RemoveAll();
    // Streams are resolution artifacts: destroy and rebuild them from these flows.  A
    // carried-over row keeps its Ptrary membership flags and the lists refuse to
    // re-admit it.  Empty the sort scratch, homes and partitions before the rows die.
    x2bench::c_stream_RemoveAll();
    x2bench::HomeClear();
    x2bench::part_RemoveAll();
    x2bench::stream_RemoveAll();
    u32 nflow = x2bench::c_benchflow_N(test);
    vrfy(nflow > 0,
         tempstr()<<"x2bench: benchtest "<<test.benchtest<<" names no flow");
    for (u32 i = 1; i <= nflow; i++) {
        x2bench::FBenchflow *flow = FindFlow(test, i);
        vrfy(flow,
             tempstr()<<"x2bench: benchtest "<<test.benchtest<<" has "<<nflow
             <<" flows and none at position "<<i
             <<"; a test's flows are numbered 1.."<<nflow<<" with no gaps");
        ResolveFlow(*flow);
    }
    ExpandLiteralStreams();
    VrfyFlowAcyclic(test);
}

// Match every regex stream group against the streams the cluster already holds,
// adding each to cd_stream and to the group.  A literal group is materialized
// during resolution, and only a regex asks the cluster, so this waits until a test
// starts while resolution and DeriveTopo run at queue time.
void x2bench::ExpandStreams() {
    ind_beg(x2bench::_db_streamgrp_curs, grp, x2bench::_db) {
        if (StreamgrpRegexQ(grp)) {
            MatchStreams(grp.path, grp);
            // A group with no streams starves every adjacent stage and the batch reports zero
            // at once; the cause is a regex matching no stream.
            vrfy(c_stream_N(grp) > 0,
                 tempstr()<<"x2bench: stream group "<<grp.path<<" expanded to zero streams");
        }
    }ind_end;
}

// Derive from TEST's flows the totals the pool and the results table need before
// the test runs: nworker (the whole pool, summed over every proc group) sizes the
// pool; npub/fanin and nsub/fanout describe the endpoint producer and consumer
// groups.  An intermediate echo group counts toward nworker only, and AssignWork
// places it from the group list.
void x2bench::DeriveTopo(x2bench::FBenchtest &test) {
    x2bench::ResolveFlows(test);
    test.npub    = 0;
    test.fanin   = 0;  // stays 0 when there is no producer group (sub-only)
    test.nsub    = 0;
    test.fanout  = 0;  // stays 0 when there is no consumer group (pub-only)
    test.nworker = 0;
    ind_beg(x2bench::_db_stage_curs, stage, x2bench::_db) {
        test.nworker += stage.nworker;
        // A pace paces what the group does first: a producer's writes or a reader's reads.
        // A relay's writes follow its reads, so pace the flow it reads.  This is known only
        // after every flow resolves.
        bool pure_producer = stage.p_out && !stage.p_in;
        bool paced = stage.rate != "" || stage.shape != x2bench::atfdb_benchprofile_steady;
        vrfy(!paced || pure_producer || stage.read_pace,
             tempstr()<<"x2bench: a group that reads is paced on the flow it reads"
             <<Keyval("benchtest",test.benchtest)<<Keyval("rate",stage.rate)<<Keyval("shape",stage.shape));
        // A facade client paces only by its own means.  otlptraf's -rate holds a steady
        // rate (OtlpSpawnTraf); a nats client and every other shape have none, so
        // a pace would be dropped and the run would report an unpaced figure under a
        // paced name.
        bool facade_pace = x2bench::OtlpNetprotoQ() && pure_producer
            && stage.shape == x2bench::atfdb_benchprofile_steady;
        vrfy(!paced || !x2bench::FacadeNetprotoQ() || facade_pace,
             tempstr()<<"x2bench: a facade client holds only a steady rate on an otlp producer"
             <<Keyval("benchtest",test.benchtest)<<Keyval("rate",stage.rate)<<Keyval("shape",stage.shape));
        // Over shm the txn delivers whole records of up to a hundred messages, overshooting
        // a paced fetch, so a reader is paced only on a socket.
        vrfy(!paced || pure_producer || stage.attach == x2_Attach_sock,
             tempstr()<<"x2bench: a reader attached over shm cannot hold a pace"
             <<Keyval("benchtest",test.benchtest)<<Keyval("attach",stage.attach)<<Keyval("rate",stage.rate));
        // Flow control is a native producer's choice to write only what its gateway's
        // pubcredit covers; pubcredit:N applies only to a native producer.
        vrfy(stage.pubcredit || (pure_producer && !x2bench::FacadeNetprotoQ()),
             tempstr()<<"x2bench: pubcredit:N applies to a native producer on a gateway"
             <<Keyval("benchtest",test.benchtest)<<Keyval("attach",stage.attach));
        // An acked publish is a UGPubMsg answered with a GUAckMsg (over nats, pub sync), so
        // it applies where a producer writes.
        vrfy(!stage.ack || pure_producer,
             tempstr()<<"x2bench: ack:Y applies to a producer"
             <<Keyval("benchtest",test.benchtest)<<Keyval("attach",stage.attach));
        // A group's impl names its workers' program: x2bench for cpp, else the atfdb.impltarget
        // row <impl>/x2bench (lib_impl::GetTargetCommand).  Only the C++ worker moves facade traffic.
        lib_impl::FImpl *impl = lib_impl::ind_impl_Find(stage.impl);
        vrfy(impl && ch_N(lib_impl::GetTargetCommand(*impl, "x2bench", "bin")) > 0,
             tempstr()<<"x2bench: no x2bench worker in this impl"
             <<Keyval("benchtest",test.benchtest)<<Keyval("impl",stage.impl)
             <<Keyval("comment","cpp is x2bench itself; acr atfdb.impltarget:%/x2bench lists the others"));
        vrfy(stage.impl == lib_impl::atfdb_impl_cpp || !x2bench::FacadeNetprotoQ(),
             tempstr()<<"x2bench: only the x2bench worker speaks a facade protocol"
             <<Keyval("benchtest",test.benchtest)<<Keyval("impl",stage.impl));
        // An otlp run measures its producers: its spans land in a stream as export batches,
        // which no reader of this worker counts yet.
        vrfy(pure_producer || !x2bench::OtlpNetprotoQ(),
             tempstr()<<"x2bench: an otlp run has producers alone"
             <<Keyval("benchtest",test.benchtest)
             <<Keyval("comment","give the otlp flow a stream group as its destination and no flow that reads it"));
        if (stage.p_out && !stage.p_in) {         // pure producer (endpoint)
            test.npub  += stage.nworker;
            test.fanin  = double_Max(test.fanin, stage.p_out->fanin);
        } else if (stage.p_in && !stage.p_out) {  // pure consumer (endpoint)
            test.nsub  += stage.nworker;
            test.fanout = double_Max(test.fanout, stage.p_in->fanout);
        }
        // an intermediate echo group (p_in && p_out) counts toward nworker only;
        // AssignWork places it directly from the group list.
    }ind_end;
    // A batch-offset reader's ranges come from a pure producer's per-stream quotas.  An
    // echo's writes are read-driven and an offset-less consumer parks in the drain
    // batches, so such a pipeline holds only pure producers and offset consumers.
    bool has_offset = false;
    ind_beg(x2bench::_db_stage_curs, stage, x2bench::_db) {
        has_offset = has_offset || stage.offset > 0;
    }ind_end;
    if (has_offset) {
        ind_beg(x2bench::_db_stage_curs, stage, x2bench::_db) {
            if (stage.offset > 0) {
                vrfy(stage.p_in && !stage.p_out,
                     tempstr()<<"x2bench: a batch-offset group must be a pure consumer"
                     <<Keyval("benchtest",test.benchtest)<<Keyval("offset",stage.offset));
                bool produced = false;
                ind_beg(x2bench::_db_stage_curs, wstage, x2bench::_db) {
                    produced = produced || wstage.p_out == stage.p_in;
                }ind_end;
                vrfy(produced,
                     tempstr()<<"x2bench: a batch-offset group must read a stream group some producer "
                     <<"group writes (a source group has no per-batch ranges)"
                     <<Keyval("benchtest",test.benchtest));
            } else {
                vrfy(stage.p_out && !stage.p_in,
                     tempstr()<<"x2bench: in a pipeline with a batch-offset reader, every other group "
                     <<"must be a pure producer (no echo, no follow consumer)"
                     <<Keyval("benchtest",test.benchtest));
            }
        }ind_end;
    }
}

// TRUE when this run moves its measured traffic over a facade protocol (nats, otlp):
// any -netproto other than x2.  A facade worker's client moves its data, so it opens
// no native stream and holds no pace.
bool x2bench::FacadeNetprotoQ() {
    return x2bench::_db.cmdline.netproto != dev_Netproto_netproto_x2;
}

// Return NETPROTO's carrier: the netproto whose gateway ports carry it, by its
// dev.netprotocarrier row (otlp rides http), else NETPROTO itself.
tempstr x2bench::CarrierNetproto(algo::strptr netproto) {
    x2bench::FNetprotocarrier *row = x2bench::ind_netprotocarrier_Find(netproto);
    return tempstr() << (row ? algo::strptr(row->carrier) : netproto);
}

// Return the SQL regex of the gwports a worker of ATTACH speaking NETPROTO uses: a socket
// worker the ports of NETPROTO's carrier (CarrierNetproto), an shm worker the node's shm
// twin of its sibling TCP gateway, which gives the same roster either way.
tempstr x2bench::GwportRegxForNetproto(algo::strptr netproto, x2::Attach attach) {
    tempstr ret;
    if (attach != x2_Attach_sock) {
        ret = "%shm%";
    } else {
        ret << "%/" << x2bench::CarrierNetproto(netproto) << "-%";
    }
    return ret;
}

// Create the test streams via `x2cli path -create`.  The RPC is synchronous, so
// the stream is committed when the call returns.  Synthetic /dev/ streams (null
// sinks, generators) always exist and are skipped.  A flow of 100K streams names
// paths that exceed the kernel's argument limit on one command line, so the names
// go in a command file, 100 to a `path -create` line, read by one x2cli session on
// stdin.  A failed create (denied, or timed out at the gateway's command deadline)
// aborts the run, because workers would otherwise open streams that do not exist,
// die on the first open reject, and leave the run hanging at the ready barrier.
static void X2CreateStreams() {
    cstring text;
    int nname = 0;
    ind_beg(x2bench::_db_cd_stream_curs, stream, x2bench::_db) {
        if (!algo::StartsWithQ(stream.name, "/dev/")) {
            if (nname % 100 == 0) {
                text << (nname > 0 ? "\n" : "") << "path -create";
            }
            text << " " << stream.name;
            nname++;
        }
    }ind_end;
    if (nname > 0) {
        tempstr path = tempstr() << "temp/x2bench/path_create." << getpid() << ".cmd";
        algo::CreateDirRecurse("temp/x2bench");
        algo::StringToFile(tempstr() << text << "\n", path);
        command::x2cli x2cli;
        x2cli.r = true;
        command::bash_proc bash;
        bash.cmd.c << x2bench::X2cliCmdline(x2cli) << " < " << algo::strptr_ToBash(path) << " >/dev/null";
        int status = lib_x2cli::ChildRun(bash);
        vrfy(status == 0, tempstr() << "x2bench: path -create failed"
             << Keyval("nname", nname) << Keyval("cmdfile", path) << Keyval("status", algo::DescribeWaitStatus(status)));
        algo::DeleteFile(path);
    }
}

// Create the streams this test's pipeline names, as the run's protocol means a
// stream.  A nats test's are JetStream streams created from the subject masks they
// capture; x2 paths would leave those subjects captured by nothing and every
// publish dropped with a +OK.
static void CreateStreams() {
    if (x2bench::NatsNetprotoQ()) {
        x2bench::NatsCreateStreams();
    } else {
        X2CreateStreams();
    }
    // an otlp stream takes the exports of its own bench principal (OtlpProvision); under
    // -client_endpoint the exports go past X2, so no principal signs them
    if (x2bench::OtlpNetprotoQ() && x2bench::_db.cmdline.client_endpoint == "") {
        x2bench::OtlpProvision();
    }
}

// Run TEXT, x2cli commands one to a line, against the bench's cluster as root, and return
// the exit status.  OUT, when given, takes what they printed, and their stderr too with
// ERR; without OUT, stderr goes to the bench's own.
int x2bench::X2cliRun(algo::strptr text, algo::cstring *out, bool err) {
    command::x2cli x2cli;
    x2cli.r = true;
    command::bash_proc bash;
    bash.cmd.c << "echo " << algo::strptr_ToBash(text) << " | " << x2bench::X2cliCmdline(x2cli)
               << (out ? (err ? " 2>&1" : " 2>/dev/null") : " >/dev/null");
    return lib_x2cli::ChildRun(bash, out);
}

// Run the x2cli command TEXT against the bench's cluster and return what it
// printed.
static tempstr X2cliEval(algo::strptr text) {
    algo::cstring printed;
    (void)x2bench::X2cliRun(text, &printed, false);
    tempstr ret;
    ind_beg(algo::Line_curs, line, printed) {
        ret << line << eol;
    }ind_end;
    return ret;
}

// Print, at a batch's first stall, the row of every gateway connection that holds a read or
// whose session holds a produce (x2gw conn -stats: hold, hold age, rewake count, the gating
// grant's counts, the session's oldest produce), while the stalled workers' connections still
// stand, so the job log shows the state a stuck batch is in.  A connection that reads freely
// and owes nothing is left out, which keeps the table to the conns the stall can involve.
void x2bench::StallConnDump() {
    tempstr out = X2cliEval("conn -stats -ssim");
    int nrow = 0;
    int nheld = 0;
    ind_beg(algo::Line_curs, line, out) {
        x2rest::Connstat row;
        if (x2rest::Connstat_ReadStrptrMaybe(row, line)) {
            nrow++;
            if (ch_N(row.hold) > 0 || row.nproduce > 0) {
                nheld++;
                prlog("x2bench.stall_conn  " << line);
            }
        }
    }ind_end;
    prlog("x2bench.stall_conns" << Keyval("batch", _db.batch_no) << Keyval("nconn", nrow) << Keyval("nheld", nheld));
}

// Return the entry holding TEST's cut of the partition PART: directly under
// /cut/x2bench, named for the test and the partition's path with slashes turned to
// dots, so a test cutting /sys/txn/part-1 names /cut/x2bench/<test>.sys.txn.part-1.
// The entries are flat because `path -del` refuses a directory that still holds
// entries, and the startup cleanup lists the one directory.
static tempstr GetBenchCutPath(x2bench::FBenchtest &test, algo::strptr part) {
    tempstr dots(part);
    algo::Translate(dots, "/", ".");
    tempstr ret;
    ret << "/cut/x2bench/" << test.benchtest << dots;
    return ret;
}

// Delete every bench cut entry whose path starts with PREFIX, in one x2cli
// command, and abort the run when the cluster refuses it.  Send nothing when no
// entry matches.
static void DeleteCutPrefix(algo::strptr prefix) {
    tempstr listed = X2cliEval("ls /cut/x2bench -ssim");
    tempstr del;
    ind_beg(algo::Line_curs, line, listed) {
        x2rest::Pathname row;
        if (x2rest::Pathname_ReadStrptrMaybe(row, line) && algo::StartsWithQ(row.path, prefix)) {
            del << (ch_N(del) == 0 ? "path -del" : "") << " " << algo::strptr_ToSsimWord(row.path);
        }
    }ind_end;
    if (ch_N(del) > 0) {
        int status = x2bench::X2cliRun(del, NULL, false);
        vrfy(status == 0, tempstr() << "x2bench: deleting bench cuts failed"
             << Keyval("cmd", del) << Keyval("status", algo::DescribeWaitStatus(status)));
    }
}

// Learn where the cluster appends each stream the current test publishes to: the
// partition (FStream.p_part, one FPart per partition) and the node of its appender
// (FPart.nodeidx), by one stream query per output group and one partition query.
// X2CutStreams reads the partitions, and the placement of shm producers (Main_Cmd,
// AssignWork) groups the streams by node.  A group under /dev/ lives on no
// partition and is skipped, and a partition with no named appender leaves
// FPart.appender empty.
static void StreamHomeLoad() {
    ind_beg(x2bench::_db_stage_curs, stage, x2bench::_db) {
        x2bench::FStreamgrp *grp = stage.p_out;
        x2bench::FStream *first = grp && c_stream_N(*grp) > 0 ? c_stream_Find(*grp, 0) : NULL;
        if (first && !algo::StartsWithQ(first->name, "/dev/")) {
            tempstr pattern;
            if (c_stream_N(*grp) == 1) {
                pattern << first->name;
            } else {
                pattern << grp->path << "-%";
            }
            tempstr out = X2cliEval(tempstr() << "stream " << strptr_ToSsimWord(pattern) << " -ssim -limit:0");
            ind_beg(algo::Line_curs, line, out) {
                x2rest::Stream row;
                x2bench::FStream *stream = x2rest::Stream_ReadStrptrMaybe(row, line) ? x2bench::ind_stream_Find(row.path) : NULL;
                if (stream) {
                    stream->p_part = &x2bench::ind_part_GetOrCreate(algo::Pathcomp(row.id, ".LL"));
                }
            }ind_end;
        }
    }ind_end;
    if (x2bench::part_N() > 0) {
        tempstr out = X2cliEval("part -ssim");
        ind_beg(algo::Line_curs, line, out) {
            x2rest::Part row;
            x2bench::FPart *part = x2rest::Part_ReadStrptrMaybe(row, line) ? x2bench::ind_part_Find(row.id) : NULL;
            if (part) {
                x2db::Proc appender;
                appender.proc = x2db::Proc_Concat_topo_bareproc(x2bench::_db.topo, row.appender);
                part->path = row.part;
                part->appender = row.appender;
                part->nodeidx = x2db::nodeidx_Get(appender);
            }
        }ind_end;
    }
}

// Cut every partition that hosts a stream TEST publishes to, at its current end,
// so retention keeps everything the test writes until the next x2bench run deletes
// the cut.  A run that publishes 13 GB to a partition whose retention keeps 12
// would otherwise have freed the first record on every committer by the time a
// reader asks, and the cut has to exist before the publish.  The cut names
// partitions because one cut is one record on /sys/cmd holding a few thousand
// streams while a group may have 100K, and retention is a partition's anyway.  The
// partitions are the ones StreamHomeLoad found.  Take the cut after the streams
// exist and before any worker opens one, which puts it at or below the eof every
// reader's range starts from.  Every -nrep pass runs this
// again, and the new cuts replace the test's earlier ones.
static void X2CutStreams(x2bench::FBenchtest &test) {
    tempstr create;
    ind_beg(x2bench::_db_part_curs, part, x2bench::_db) {
        if (part.path != "") {
            create << "path -create -p " << strptr_ToSsimWord(GetBenchCutPath(test, part.path)) << " -linkto:" << strptr_ToSsim(tempstr() << part.path << "@eof") << eol;
        }
    }ind_end;
    if (create != "") {
        DeleteCutPrefix(tempstr() << GetBenchCutPath(test, "") << ".");
        int status = x2bench::X2cliRun(create, NULL, false);
        vrfy(status == 0, tempstr() << "x2bench: the cut of the test's partitions failed"
             << Keyval("create", create) << Keyval("status", algo::DescribeWaitStatus(status)));
    }
}

// Delete every cut an earlier x2bench run left under /cut/x2bench, so a run's cuts
// hold retention only until the next run starts.  Called once at orchestrator
// startup.
void x2bench::DeleteBenchCut() {
    DeleteCutPrefix("/cut/x2bench/");
}

// Ensure the command stream exists.  Orchestrator and workers open it from its
// live eof (the open-response end_seq), so a perfcmd shared across runs is
// harmless.  Called once at orchestrator startup, since the bus persists across
// tests.
void x2bench::CreateCmdStream() {
    algo::strptr cmd_name = x2bench::_db.cmdline.cmd_stream;
    if (cmd_name != "") {
        command::x2cli x2cli;
        x2cli.r = true;
        command::bash_proc bash;
        bash.cmd.c<<"echo "<<algo::strptr_ToBash(tempstr()<<"path -create "<<cmd_name)
                  <<" | "<<X2cliCmdline(x2cli) << " >/dev/null";
        int status = lib_x2cli::ChildRun(bash);
        vrfy(status == 0, tempstr() << "x2bench: path -create failed"
             << Keyval("names", cmd_name) << Keyval("status", algo::DescribeWaitStatus(status)));
    }
}

// Refuse TEST when the cluster's store volumes lack the room it writes.  The test writes
// its own nmsg records (the row's count, or -nmsg over it) of its own msgsize bytes plus a
// 64-byte record header, once per commit copy (the largest ncmt of the part view).  Each
// volume keeps its reserve (reserve_mb of the storage view) free, below which x2cmt holds it
// and the test stalls, so a volume's room is its avail_gb less its reserve.  Volumes that
// share a filesystem share one room: a volume whose store directory stands on this host (the
// relative paths of an x2sup -temp cluster) is keyed by the device of that directory, and
// the volumes of one device hold the room of the tightest of them.  Every other volume is
// keyed by its storage name (node and path), which each committer of the node lists once;
// so on a cluster whose nodes run on their own hosts each store directory counts once.  The test's bytes are compared with the room summed over the
// filesystems.  A spread uneven enough to fill one volume first meets the reserve hold.  A
// cluster with no store volume (every row RAM) holds nothing on disk and passes.
void x2bench::DiskRoomCheck(x2bench::FBenchtest &test) {
    u64 nmsg = algo::ParseSize(test.nmsg);
    u64 msg_size = algo::ParseSize(test.msgsize);
    i32 ncmt = 1;
    tempstr parts = X2cliEval("part -ssim");
    ind_beg(algo::Line_curs, line, parts) {
        x2rest::Part row;
        if (x2rest::Part_ReadStrptrMaybe(row, line)) {
            ncmt = i32_Max(ncmt, row.ncmt);
        }
    }ind_end;
    u64 need_mb = nmsg * (msg_size + 64) * u64(ncmt) / 1000000;
    // the room of each filesystem: its device (0 for a volume of another host) and the
    // smallest room past the reserve among its volumes
    struct Fsroom {
        u64 dev;
        algo::cstring storage;
        i64 room_mb;
    };
    Fsroom fs[1024];
    int nfs = 0;
    int nvol = 0;
    tempstr vol;
    i64 vol_room_mb = 0;
    tempstr storage = X2cliEval("storage -ssim");
    ind_beg(algo::Line_curs, line, storage) {
        x2rest::Storage row;
        if (x2rest::Storage_ReadStrptrMaybe(row, line) && row.total_gb > 0) {
            i64 room_mb = i64(row.avail_gb * 1000) - i64(row.reserve_mb);
            // the store directory follows the node name and its colon; a node name holds no colon
            strptr path = Pathcomp(row.storage, ":LR");
            StatStruct st;
            u64 dev = DirectoryQ(path) && stat(Zeroterm(tempstr() << path), &st) == 0 ? u64(st.st_dev) + 1 : 0;
            int i = 0;
            while (i < nfs && !(dev != 0 ? fs[i].dev == dev : fs[i].dev == 0 && fs[i].storage == row.storage)) {
                i++;
            }
            if (i == nfs) {
                vrfy(nfs < int(sizeof(fs) / sizeof(fs[0])), tempstr() << "x2bench.disk_room_toomany"
                     << Keyval("nvol", nvol) << Keyval("comment", "the storage view lists more filesystems than the check holds"));
                fs[nfs].dev = dev;
                fs[nfs].storage = row.storage;
                fs[nfs].room_mb = room_mb;
                nfs++;
            } else {
                fs[i].room_mb = i64_Min(fs[i].room_mb, room_mb);
            }
            if (nvol == 0 || room_mb < vol_room_mb) {
                vol_room_mb = room_mb;
                vol = row.storage;
            }
            nvol++;
        }
    }ind_end;
    i64 room_mb = 0;
    for (int i = 0; i < nfs; i++) {
        room_mb += i64_Max(fs[i].room_mb, 0);
    }
    prlog("x2bench.disk_room" << Keyval("benchtest", test.benchtest) << Keyval("nvol", nvol) << Keyval("nfs", nfs)
          << Keyval("need_mb", need_mb) << Keyval("room_mb", room_mb) << Keyval("ncmt", ncmt)
          << Keyval("tightest", vol));
    vrfy(nvol == 0 || i64(need_mb) <= room_mb, tempstr() << "x2bench.disk_short"
         << Keyval("benchtest", test.benchtest) << Keyval("need_mb", need_mb) << Keyval("room_mb", room_mb)
         << Keyval("short_mb", i64(need_mb) - room_mb) << Keyval("nfs", nfs) << Keyval("tightest", vol)
         << Keyval("comment", "the store filesystems lack room past their reserve for the test's records; lower -nmsg or free the disk"));
}

// -----------------------------------------------------------------------------
// Resolve TEST's flows into proc group and stream group records, match the regex
// stream groups against the cluster, and create the real streams on it.
// Re-runnable: resolution destroys the previous test's groups and streams first.
void x2bench::Main_Stream(x2bench::FBenchtest &test) {
    x2bench::ResolveFlows(test);
    ExpandStreams();
    DiskRoomCheck(test);
    CreateStreams();
    if (!x2bench::FacadeNetprotoQ()) {
        StreamHomeLoad();
    }
    if (x2bench::_db.cmdline.cut && !x2bench::FacadeNetprotoQ()) {
        X2CutStreams(test);
    }

    tempstr stream_first;
    tempstr stream_last;
    ind_beg(x2bench::_db_cd_stream_curs,stream,x2bench::_db) {
        if (stream_first == "") {
            stream_first = stream.name;
        }
        stream_last = stream.name;
    }ind_end;
    verblog("report.x2bench_stream"
            <<Keyval("needed", x2bench::cd_stream_N())
            <<Keyval("first",  stream_first)
            <<Keyval("last",   stream_last));
}

// -----------------------------------------------------------------------------

// Cmdline for an x2cli invocation targeting the bench's cluster: set the
// orchestrator's -gw on X2CLI so every helper query lands on the cluster the bench
// runs against and not whatever GuessGw picks from the local environment, and its
// -tlsconf, since the helper sends the bench's token over the same dial.  The helper
// asks for the run's -hbtimeout, as every connection of the run does: it is a
// single-threaded client too, and a disk that stalls its writes stops its loop as long.
tempstr x2bench::X2cliCmdline(command::x2cli &x2cli) {
    x2cli.gw = x2bench::_db.cmdline.gw;
    x2cli.tlsconf = x2bench::_db.cmdline.tlsconf;
    x2cli.env = x2bench::_db.cmdline.env;
    x2cli.hbtimeout = x2bench::_db.cmdline.hbtimeout;
    return command::x2cli_ToCmdline(x2cli);
}

// Ask the addressed cluster for its name and keep it in _db.clustername.  This is
// the first contact of the run, with a short connect budget (one 5 s dial per
// gateway, no retry pass), so an unreachable gateway stops the run within seconds
// and x2bench.connect_error names the address.  The address is the gateway's ctrl
// address (x2cfg -p); run x2bench from a node inside the env, for example an x2w node.
void x2bench::ProbeCluster() {
    command::x2cli x2cli;
    x2cli.cluster = true;
    x2cli.conn_timeout = 5.0;
    x2cli.conn_max_retry = 0;
    command::bash_proc bash;
    bash.cmd.c << X2cliCmdline(x2cli) << " < /dev/null 2>/dev/null";
    algo::cstring printed;
    int status = lib_x2cli::ChildRun(bash, &printed);
    bool found = false;
    ind_beg(algo::Line_curs, line, printed) {
        algo::Tuple tuple;
        if (algo::Tuple_ReadStrptrMaybe(tuple, line) && tuple.head.value == "x2cli.cluster") {
            x2bench::_db.clustername = attr_GetString(tuple, "name");
            found = true;
        }
    }ind_end;
    vrfy(found && status == 0, tempstr() << "x2bench.connect_error"
         << Keyval("gw", x2bench::_db.cmdline.gw)
         << Keyval("status", algo::DescribeWaitStatus(status))
         << Keyval("comment", "the gateway did not answer; the address is the ctrl address that x2cfg -p prints, so run x2bench from a node inside the env, for example an x2w node"));
}

// -----------------------------------------------------------------------------
// TRUE if GWPORT is a synthesized shm endpoint (gwproto x2shm): a worker assigned
// to it runs as a uproc on the gateway's node and reaches the gateway over the
// x2sup-wired shm bridge instead of a TCP socket.
bool x2bench::GwportShmQ(x2bench::FGwport &gwport) {
    return x2db::GwprotoPkey(gwproto_Get(gwport)) == "x2shm";
}

// -----------------------------------------------------------------------------
// Wire GWPORT into the working set: create its gwproto and proc records and
// xrefs, and track http endpoints (REST helpers).  Wiring is unconditional;
// roster membership is a per-pool view over the pool (BuildRoster).
static void AddGwport(x2bench::FGwport &gwport) {
    x2db::GwprotoPkey gwproto(gwproto_Get(gwport));
    vrfy(x2bench::gwproto_XrefMaybe(x2bench::ind_gwproto_GetOrCreate(gwproto)),algo_lib::_db.errtext);
    vrfy(x2bench::proc_XrefMaybe(x2bench::ind_proc_GetOrCreate(proc_Get(gwport))),algo_lib::_db.errtext);
    vrfy(x2bench::gwport_XrefMaybe(gwport),algo_lib::_db.errtext);
    if (gwproto == "http") {
        cd_gwport_http_Insert(gwport);
    }
}

// -----------------------------------------------------------------------------
// Parse the node list WRITTEN, node indexes joined by '|' such as "0" or "1|2",
// each a non-negative integer with no empty item, into its canonical form in
// NODESET: sorted, each once.  TRUE when WRITTEN parses; an empty list is valid
// and means every node.  The canonical form keys a placement class and is what
// NodeInSetQ walks, so two spellings of one set are one class.
bool x2bench::NodeSetCanon(algo::strptr written, algo::cstring &nodeset) {
    bool ret = written.n_elems == 0 || (written.elems[0] != '|' && written.elems[written.n_elems - 1] != '|');
    algo::cstring canon;
    if (written.n_elems > 0) {
        ind_beg(algo::Sep_curs, item, written, '|') {
            i32 idx = 0;
            ret = ret && item.n_elems > 0 && i32_ReadStrptrMaybe(idx, item) && idx >= 0;
            if (ret) {
                // IDX joins CANON in order, once: the items before it are copied, it is written
                // where the first larger one stands, and an equal one already there stands for it
                algo::cstring next;
                algo::ListSep sep("|");
                bool placed = false;
                if (ch_N(canon) > 0) {
                    ind_beg(algo::Sep_curs, have_str, canon, '|') {
                        i32 have = 0;
                        i32_ReadStrptrMaybe(have, have_str);
                        if (!placed && idx < have) {
                            next << sep << idx;
                            placed = true;
                        }
                        placed = placed || have == idx;
                        next << sep << have;
                    }ind_end;
                }
                if (!placed) {
                    next << sep << idx;
                }
                canon = next;
            }
        }ind_end;
    }
    nodeset = ret ? canon : algo::cstring();
    return ret;
}

// TRUE if node NODEIDX is in the canonical node set NODESET (NodeSetCanon), or
// NODESET is empty and so names every node.
bool x2bench::NodeInSetQ(algo::strptr nodeset, i32 nodeidx) {
    bool ret = nodeset.n_elems == 0;
    if (nodeset.n_elems > 0) {
        ind_beg(algo::Sep_curs, item, nodeset, '|') {
            i32 idx = -1;
            i32_ReadStrptrMaybe(idx, item);
            ret = ret || idx == nodeidx;
        }ind_end;
    }
    return ret;
}

// TRUE if WORD is one of the gateway policies -gw takes.  A policy says how a
// worker chooses among its gateways, and a selector says which ones those are.
// The generated setter reads the fconst rows of x2.Gwselect; the ctype's own
// reader falls back to the underlying number and would take the selector `1` for
// a policy.
static bool GwPolicyQ(algo::strptr word) {
    x2::Gwselect gwselect;
    return x2::value_SetStrptrMaybe(gwselect, word);
}

// Parse the gateway selector TERM, N (a whole node) or N-P (one gateway proc),
// into NODE and PROC, PROC -1 for a whole node.  FALSE when TERM is neither, so an
// address or a path is refused.
static bool GwTermRead(algo::strptr term, i32 &node, i32 &proc) {
    algo::i32_Range dash = ch_FindFirst(term, '-');
    bool split = dash.beg != dash.end;
    algo::strptr left  = split ? FirstN(term, dash.beg) : term;
    algo::strptr right = split ? RestFrom(term, dash.end) : algo::strptr();
    proc = -1;
    bool ret = left.n_elems > 0 && i32_ReadStrptrMaybe(node, left) && node >= 0;
    if (ret && split) {
        ret = right.n_elems > 0 && i32_ReadStrptrMaybe(proc, right) && proc >= 0;
    }
    return ret;
}

// The gateway selector (NODE, PROC) as written: N for a whole node, N-P for one
// gateway proc.
static tempstr GwTermStr(i32 node, i32 proc) {
    tempstr ret;
    ret << node;
    if (proc >= 0) {
        ret << "-" << proc;
    }
    return ret;
}

// Return the sorted selector list SEL with (NODE, PROC) added: the terms before it
// copied, it written where the first larger one stands, and an equal one already
// there standing for it.  A whole node sorts before that node's gateways, so
// 1|1-2 reads in that order however it was written.
static tempstr GwTermInsert(algo::strptr sel, i32 node, i32 proc) {
    tempstr ret;
    algo::ListSep sep("|");
    bool placed = false;
    u32 key = u32(node) * 1024 + u32(proc + 1);
    // an empty list is one empty item to Sep_curs, and an empty item is no term
    if (ch_N(sel) > 0) {
        ind_beg(algo::Sep_curs, have_str, sel, '|') {
            i32 have_node = 0;
            i32 have_proc = -1;
            GwTermRead(have_str, have_node, have_proc);
            u32 have = u32(have_node) * 1024 + u32(have_proc + 1);
            if (!placed && key < have) {
                ret << sep << GwTermStr(node, proc);
                placed = true;
            }
            placed = placed || have == key;
            ret << sep << have_str;
        }ind_end;
    }
    if (!placed) {
        ret << sep << GwTermStr(node, proc);
    }
    return ret;
}

// Parse the gateway list WRITTEN, a flow's gw attribute in the grammar -gw takes
// (selectors joined by '|', policy words, the two separated by commas), into its
// canonical form in GWSET: sorted selectors, each once, then the policy word behind
// a comma.  TRUE when WRITTEN parses; an empty list is valid and names every
// gateway of the attachment with no policy.  Two spellings of one list are one
// placement class.  An address and a socket path are refused, because a bench flow
// chooses among the cluster's gateways, and the roster names those.
bool x2bench::GwSetCanon(algo::strptr written, algo::cstring &gwset) {
    algo::cstring sel;
    algo::cstring policy;
    bool ret = true;
    ind_beg(algo::Sep_curs, elem, written, ',') {
        if (GwPolicyQ(elem)) {
            ret = ret && policy == "";
            policy = elem;
        } else {
            ind_beg(algo::Sep_curs, term, elem, '|') {
                i32 node = 0;
                i32 proc = -1;
                ret = ret && GwTermRead(term, node, proc);
                if (ret) {
                    sel = GwTermInsert(sel, node, proc);
                }
            }ind_end;
        }
    }ind_end;
    algo::cstring canon;
    if (ret) {
        canon << sel;
        if (policy != "") {
            canon << (ch_N(sel) > 0 ? "," : "") << policy;
        }
    }
    gwset = canon;
    return ret;
}

// The policy word of GWSET (GwSetCanon), empty when it names none.
algo::strptr x2bench::GwSetPolicy(algo::strptr gwset) {
    algo::strptr ret;
    ind_beg(algo::Sep_curs, elem, gwset, ',') {
        if (GwPolicyQ(elem)) {
            ret = elem;
        }
    }ind_end;
    return ret;
}

// Return the policy that places the workers of a class whose gateway set is GWSET
// (GwSetCanon): the set's own policy word, and home when GWSET is empty, so a flow
// that names no gateway puts each stream where it is appended on either
// attachment.  A set that names gateways without a policy returns random, since
// its gateways are dealt one per worker.
x2::Gwselect x2bench::GwSetGwselect(algo::strptr gwset) {
    x2::Gwselect ret = x2_Gwselect_random;
    if (gwset == "") {
        ret = x2_Gwselect_home;
    } else {
        x2::value_SetStrptrMaybe(ret, GwSetPolicy(gwset));
    }
    return ret;
}

// TRUE if the gateway at proc GWNO on node NODENO is one of GWSET's selectors,
// or GWSET selects none and so names every gateway.
bool x2bench::GwInSetQ(algo::strptr gwset, i32 nodeno, i32 gwno) {
    algo::strptr sel = Pathcomp(gwset, ",LL");
    bool ret = sel.n_elems == 0 || GwPolicyQ(sel);
    ind_beg(algo::Sep_curs, term, sel, '|') {
        i32 node = 0;
        i32 proc = -1;
        if (GwTermRead(term, node, proc)) {
            ret = ret || (node == nodeno && (proc == -1 || proc == gwno));
        }
    }ind_end;
    return ret;
}

// TRUE when GWPORT binds on the control plane.  The gwport suffix names the
// network on a split-net topology (e.g. x2-ctrl-0, x2-ext-0) and its prefix is the
// x2db.nettype.  The control plane is a low-bandwidth link that carries no client
// data, so bench traffic stays off it.  An old-style suffix ("0") and an shm twin
// name no plane.
bool x2bench::CtrlGwportQ(x2bench::FGwport &gwport) {
    return Pathcomp(gwport.gwport, "/RR-LR-LL") == x2db_Nettype_nettype_ctrl;
}

// Select the worker roster for a placement class: c_gwport receives every known
// data endpoint (gwproto x2, the synthesized x2shm twin, or the carrier of the run's
// facade netproto: nats, or http for otlp) matching GWPORT
// that is not on the control plane (CtrlGwportQ), and on the nodes NODES lists
// alone when the list is not empty.  The gwport pool persists across pools and the
// roster is rebuilt from it per class.  GWSET narrows it to the gateways its
// selectors name (GwSetCanon), which gives a flow a gateway of its own.
void x2bench::BuildRoster(algo::strptr gwport_regx, algo::strptr nodes DFLTVAL(algo::strptr()), algo::strptr gwset DFLTVAL(algo::strptr())) {
    algo_lib::Regx regx;
    Regx_ReadSql(regx, gwport_regx, true);
    x2bench::c_gwport_RemoveAll();
    ind_beg(x2bench::_db_gwport_curs, row, x2bench::_db) {
        x2db::GwprotoPkey gwproto(gwproto_Get(row));
        // A facade port carries data as the native one does, and the run's netproto regex
        // selects between them; a facade rides its carrier's ports (CarrierNetproto).  The
        // shm twin's gwproto "x2shm" is x2bench's own name.
        bool dataproto = gwproto == dev_Netproto_netproto_x2 || gwproto == "x2shm"
            || gwproto == x2bench::CarrierNetproto(x2bench::_db.cmdline.netproto);
        bool onnode = x2bench::NodeInSetQ(nodes, nodeno_Get(row))
            && x2bench::GwInSetQ(gwset, nodeno_Get(row), gwno_Get(row));
        if (dataproto && !x2bench::CtrlGwportQ(row) && onnode && Regx_Match(regx, row.gwport)) {
            c_gwport_InsertMaybe(row);
        }
    }ind_end;
}

// -----------------------------------------------------------------------------
// Synthesize the shm twin of a native-x2 GWPORT: a gateway proc reachable over TCP
// is equally reachable over the shm bridge its node-local x2sup wires into a
// uproc, so model that as gwport <gwproc>/x2shm-0 for the -gwport regex to select.
// One twin per gateway proc, since the bridge is per proc and not per network;
// ind_gwport is the identity check.  The twin carries no intf/port.
static void AddShmTwin(x2bench::FGwport &gwport) {
    if (x2db::GwprotoPkey(gwproto_Get(gwport)) == "x2") {
        tempstr twin;
        twin << proc_Get(gwport) << "/x2shm-0";
        if (!x2bench::ind_gwport_Find(twin)) {
            x2bench::FGwport &shmport = x2bench::gwport_Alloc();
            shmport.gwport = twin;
            ind_gwport_InsertMaybe(shmport);
            AddGwport(shmport);
        }
    }
}

// -----------------------------------------------------------------------------
void x2bench::Main_Gwport(){
    command::x2cli x2cli;
    command::bash_proc bash;
    // the parse below reads gwport, intf and port by name, so the rows need no filter; an x2
    // release ships no tables for ssimfilt
    bash.cmd.c<<"echo gwport -ssim | "<<X2cliCmdline(x2cli);
    algo::Tuple tuple;
    algo::cstring printed;
    (void)lib_x2cli::ChildRun(bash, &printed);
    ind_beg(algo::Line_curs,line_in,printed) if (algo::Tuple_ReadStrptrMaybe(tuple,line_in)){
        if (tuple.head.value=="x2rest.Gwport"){
            x2bench::FGwport &gwport=x2bench::gwport_Alloc();
            ind_beg(algo::Tuple_attrs_curs,attr,tuple) {
                if (attr.name=="gwport"){
                    gwport.gwport=attr.value;
                } else if (attr.name=="intf") {
                    gwport.intf = attr.value == "" ? algo::strptr("127.0.0.1") : algo::strptr(attr.value);
                } else if (attr.name=="port") {
                    i32_ReadStrptrMaybe(gwport.port,attr.value);
                }
            }ind_end;
            ind_gwport_InsertMaybe(gwport);
            AddGwport(gwport);
            AddShmTwin(gwport);
        }
    }ind_end;
    vrfy(x2bench::gwport_N() > 0, tempstr() << "x2bench.connect_error"
         << Keyval("gw", x2bench::_db.cmdline.gw)
         << Keyval("comment", "the gateway reported no gwport; the address is the ctrl address that x2cfg -p prints"));
    x2bench::_db.topo = topo_Get(x2bench::gwport_qFind(0));
}
