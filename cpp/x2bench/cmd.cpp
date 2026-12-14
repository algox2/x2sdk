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
// Source: cpp/x2bench/cmd.cpp
//

#include "include/algo.h"
#include "include/x2bench.h"
#include "include/lib_impl.h"
#include "include/lib_ams.h"
#include "include/lib_exec.h"

// -----------------------------------------------------------------------------
// Sort the worker roster gw-number first, node-number second.  RotateFirst
// then walks gw0/node0, gw0/node1, ..., gw1/node0, ..., spreading consecutive
// workers across distinct nodes.
static void SortGwport(){
    ind_beg(x2bench::_db_c_gwport_curs,gwport,x2bench::_db) {
        gwport.sort="";
        i64_PrintPadLeft(gwno_Get(gwport), gwport.sort,6);
        i64_PrintPadLeft(nodeno_Get(gwport), gwport.sort,6);
    }ind_end;
    x2bench::c_gwport_QuickSort();

    x2bench::cd_gwport_RemoveAll();
    ind_beg(x2bench::_db_c_gwport_curs,gwport,x2bench::_db) {
        cd_gwport_Insert(gwport);
    }ind_end;
}
// -----------------------------------------------------------------------------
// Sort cd_stream (this test's streams) into a stable name order, so the
// round-robin assignment in AssignWork spreads streams the same way every run.
// c_stream is scratch for the sort.
void x2bench::SortStream(){
    x2bench::c_stream_RemoveAll();
    ind_beg(x2bench::_db_cd_stream_curs,stream,x2bench::_db){
        x2bench::c_stream_InsertMaybe(stream);
    }ind_end;
    x2bench::c_stream_QuickSort();
    x2bench::cd_stream_RemoveAll();
    ind_beg(x2bench::_db_c_stream_curs,stream,x2bench::_db){
        x2bench::cd_stream_Insert(stream);
    }ind_end;
}

// -----------------------------------------------------------------------------
// Return the workers the current flow's stages want at PLACE.
static u32 PlaceWant(algo::strptr place) {
    u32 ret = 0;
    ind_beg(x2bench::_db_stage_curs, stage, x2bench::_db) {
        if (stage.place == place) {
            ret += stage.nworker;
        }
    }ind_end;
    return ret;
}

// -----------------------------------------------------------------------------
// Return the joined workers the pool holds at PLACE.
static u32 PlaceJoined(algo::strptr place) {
    u32 ret = 0;
    ind_beg(x2bench::_db_zd_child_joined_curs, child, x2bench::_db) {
        if (child.place == place) {
            ret++;
        }
    }ind_end;
    return ret;
}

// -----------------------------------------------------------------------------
// Return the workers the pool holds at PLACE, joined or not.
static u32 PlaceHave(algo::strptr place) {
    u32 ret = 0;
    ind_beg(x2bench::_db_child_curs, child, x2bench::_db) {
        if (child.place == place) {
            ret++;
        }
    }ind_end;
    return ret;
}

// -----------------------------------------------------------------------------
// Rebuild the placement table (place, ind_place) from the current test's
// resolved proc groups (Main_Stream): one row per placement class they name,
// wanting the workers the groups of that class add up to.
void x2bench::PlaceBuild() {
    x2bench::place_RemoveAll();
    ind_beg(x2bench::_db_stage_curs, stage, x2bench::_db) {
        x2bench::FPlace &place = x2bench::ind_place_GetOrCreate(stage.place);
        place.attach    = stage.attach;
        place.impl      = stage.impl;
        place.node      = stage.node;
        place.gw        = stage.gw;
        place.pubcredit        = stage.pubcredit;
        place.ack       = stage.ack;
        place.want     += stage.nworker;
    }ind_end;
}

// -----------------------------------------------------------------------------
// TRUE if each producer of STAGE is placed by home and dealt streams that its
// own node appends: STAGE is a pure producer of a shm class whose gateway policy
// is home (GwSetGwselect), its group has a whole number of writers per stream,
// and the cluster named an appender for every stream (StreamHomeLoad).  A socket
// worker applies home itself; a uproc cannot leave its node, so the orchestrator
// applies it.
static bool StageHomedQ(x2bench::FStage &stage) {
    x2bench::FStreamgrp *grp = stage.p_out;
    bool ret = stage.attach == x2_Attach_shm && x2bench::GwSetGwselect(stage.gw) == x2_Gwselect_home && grp && !stage.p_in
        && grp->fanin >= 1 && grp->fanin == double(u32(grp->fanin)) && x2bench::c_stream_N(*grp) > 0;
    if (ret) {
        ind_beg(x2bench::streamgrp_c_stream_curs, stream, *grp) {
            ret = ret && stream.p_part && stream.p_part->appender != "";
        }ind_end;
    }
    return ret;
}

// TRUE if the placement class PLACE holds one stage and that stage is homed
// (StageHomedQ), so the class's workers are spawned on the nodes that append the
// stage's streams.  A class of several homed stages is spawned and dealt in turn,
// because workers spawned for the sum of their slots could be dealt to either
// stage and the deal cannot tell which the spawn meant.
static bool PlaceHomedQ(x2bench::FPlace &place) {
    u32 nstage = 0;
    bool homed = false;
    ind_beg(x2bench::_db_stage_curs, stage, x2bench::_db) {
        if (stage.place == place.place) {
            nstage++;
            homed = StageHomedQ(stage);
        }
    }ind_end;
    return nstage == 1 && homed;
}

// Delete every home.  A stream marks its membership in a home's list and the mark
// survives the home's deletion, so empty each list first; otherwise the stream's
// next home refuses it.
void x2bench::HomeClear() {
    ind_beg(x2bench::_db_home_curs, home, x2bench::_db) {
        x2bench::c_stream_RemoveAll(home);
    }ind_end;
    x2bench::home_RemoveAll();
}

// Add the streams STAGE writes to the homes of the nodes that append them, each
// stream counting as one write slot per writer its group wants (fanin).
static void HomeAddStage(x2bench::FStage &stage) {
    u32 nwriter = u32(stage.p_out->fanin);
    ind_beg(x2bench::streamgrp_c_stream_curs, stream, *stage.p_out) {
        x2bench::FHome &home = x2bench::ind_home_GetOrCreate(stream.p_part->nodeidx);
        x2bench::c_stream_Insert(home, stream);
        home.nslot += nwriter;
    }ind_end;
}

// TRUE if the placement class PLACE may spawn a worker on node NODEIDX: some
// gateway twin of the node is in the class's node set and gateway set.
static bool PlaceNodeQ(x2bench::FPlace &place, u16 nodeidx) {
    bool ret = false;
    ind_beg(x2bench::_db_gwport_curs, gwport, x2bench::_db) {
        ret = ret || (x2bench::GwportShmQ(gwport) && nodeno_Get(gwport) == i32(nodeidx)
                      && x2bench::NodeInSetQ(place.node, nodeidx)
                      && x2bench::GwInSetQ(place.gw, nodeno_Get(gwport), gwno_Get(gwport)));
    }ind_end;
    return ret;
}

// Rebuild the homes from the homed stages of the placement class PLACE, and
// share the class's workers among the nodes it may run on (PlaceNodeQ) pro rata
// to their write slots (nwant).  Each worker goes to the node whose slots per
// worker would stay highest, so twenty workers over nodes holding 4, 5, 6 and 5
// slots are placed 4, 5, 6 and 5.  A class whose nodes append none of its streams
// wants no node, and its workers take the roster in turn (HomeGwport).
static void HomeWant(x2bench::FPlace &place) {
    x2bench::HomeClear();
    ind_beg(x2bench::_db_stage_curs, stage, x2bench::_db) {
        if (stage.place == place.place) {
            HomeAddStage(stage);
        }
    }ind_end;
    frep_(i, place.want) {
        x2bench::FHome *best = NULL;
        ind_beg(x2bench::_db_home_curs, home, x2bench::_db) {
            bool better = !best || u64(home.nslot) * (best->nwant + 1) > u64(best->nslot) * (home.nwant + 1);
            if (better && PlaceNodeQ(place, home.nodeidx)) {
                best = &home;
            }
        }ind_end;
        if (best) {
            best->nwant++;
        }
    }
}

// TRUE if the live pool holds, for every placement class the current test wants
// (PlaceBuild), at least as many workers as the test wants of it, and, for a
// homed class (PlaceHomedQ), at least as many on each node.  A pool spawned for
// streams appended elsewhere is respawned, since a uproc cannot move nodes.
bool x2bench::PoolCoversQ() {
    bool ret = true;
    ind_beg(x2bench::_db_place_curs, place, x2bench::_db) {
        if (PlaceHave(place.place) < place.want) {
            ret = false;
        } else if (PlaceHomedQ(place)) {
            HomeWant(place);
            ind_beg(x2bench::_db_child_curs, child, x2bench::_db) {
                x2bench::FHome *home = child.place == place.place && child.p_gwport ? x2bench::ind_home_Find(u16(nodeno_Get(*child.p_gwport))) : NULL;
                if (home) {
                    home->nworker++;
                }
            }ind_end;
            ind_beg(x2bench::_db_home_curs, home, x2bench::_db) {
                ret = ret && home.nworker >= home.nwant;
            }ind_end;
        }
    }ind_end;
    return ret;
}

// Return the roster endpoint the next worker of a homed class is spawned on: a
// gateway twin on the first node still short of the workers the class wants there
// (HomeWant), taking the node's gateways in turn.  A node with no twin on the
// roster, and a class whose every node is served, take the roster's next endpoint.
static x2bench::FGwport &HomeGwport() {
    x2bench::FHome *want = NULL;
    ind_beg(x2bench::_db_home_curs, home, x2bench::_db) {
        if (!want && home.nworker < home.nwant) {
            want = &home;
        }
    }ind_end;
    x2bench::FGwport *ret = NULL;
    if (want) {
        want->nworker++;
        u32 n = x2bench::cd_gwport_N();
        for (u32 i = 0; i < n && !ret; i++) {
            x2bench::FGwport &gwport = *x2bench::cd_gwport_RotateFirst();
            if (u32(nodeno_Get(gwport)) == want->nodeidx) {
                ret = &gwport;
            }
        }
    }
    if (!ret) {
        ret = x2bench::cd_gwport_RotateFirst();
    }
    return *ret;
}

// -----------------------------------------------------------------------------
// Return the TCP gateway address (intf:port) of the native-x2 endpoint on
// TWIN's gateway proc, which a facade-protocol worker keeps its bus on.  Empty
// when no sibling x2 port is known (the worker then falls back to GuessGw).
static tempstr RealGwForTwin(x2bench::FGwport &twin) {
    tempstr ret;
    x2bench::FProc *twinproc = x2bench::ind_proc_Find(proc_Get(twin));
    ind_beg(x2bench::_db_gwport_curs, row, x2bench::_db) {
        // Use the native-x2 data endpoint on the twin's gateway proc; its other ports do
        // not speak the x2 wire protocol that lib_x2cli handshakes.
        if (ret == "" && twinproc && row.port != 0
            && x2db::GwprotoPkey(gwproto_Get(row)) == "x2"
            && x2bench::ind_proc_Find(proc_Get(row)) == twinproc) {
            ret << row.intf << ":" << row.port;
        }
    }ind_end;
    return ret;
}

// -----------------------------------------------------------------------------
// The address a worker dials for GWPORT.
static tempstr RosterAddr(x2bench::FGwport &gwport) {
    tempstr ret;
    ret << gwport.intf << ":" << gwport.port;
    return ret;
}

// -----------------------------------------------------------------------------
// The whole roster as a worker's -gw takes it: every endpoint of the placement
// class, comma-separated, with POLICY last, so the worker's own gateway
// selection runs over exactly the gateways the flow was given.
static tempstr RosterList(algo::strptr policy) {
    tempstr ret;
    algo::ListSep ls(",");
    ind_beg(x2bench::_db_cd_gwport_curs, row, x2bench::_db) {
        if (!x2bench::GwportShmQ(row)) {
            ret << ls << RosterAddr(row);
        }
    }ind_end;
    ret << ls << policy;
    return ret;
}

// -----------------------------------------------------------------------------
// Build the worker pool the current test wants (PlaceBuild): for each placement
// class, that many stem-cell processes.  A socket class that names no gateways
// hands every worker the whole roster under home, so each stream is published
// through a gateway on the node that appends it.  A class that names gateways
// without a policy deals them round-robin, one per worker, or over the pinned
// node's alone.  A worker has no role or streams until an open directive reaches
// it (AssignWork, per test), and it lives until the pool is torn down.  A later
// test reuses the pool while it holds enough workers of every class
// (PoolCoversQ; the spares idle) and respawns it otherwise (RebuildPool).
void x2bench::Main_Cmd() {
    u32 n = 0;
    ind_beg(x2bench::_db_place_curs, place, x2bench::_db) {
        algo::strptr policy = place.gw == "" && place.attach == x2_Attach_sock
            ? algo::strptr("home") : x2bench::GwSetPolicy(place.gw);
        tempstr regx = x2bench::GwportRegxForNetproto(x2bench::_db.cmdline.netproto, place.attach);
        BuildRoster(regx, place.node, place.gw);
        SortGwport();
        vrfy(place.want == 0 || !x2bench::cd_gwport_EmptyQ(),
             tempstr() << "no gwports found"<<Keyval("place",place.place)<<Keyval("gwport",regx)
             <<Keyval("comment","check the node, the attachment and env connectivity"));

        // Warn when the live data-gateway roster holds one gateway: a degraded cluster
        // answers with a subset and every worker piles onto it.  A pinned class narrowed it.
        if (place.want > 1 && cd_gwport_N() <= 1 && place.node == "" && place.gw == "") {
            prlog("x2bench.warn"
                  <<Keyval("place", place.place)
                  <<Keyval("n_data_gwport", cd_gwport_N())
                  <<Keyval("comment","all workers of this class will share one gateway; the gwport query may have caught the cluster degraded"));
        }

        // A uproc stays on the gateway it is spawned on, so apply the class's policy here:
        // under home each worker runs on a node that appends its streams (HomeWant); under
        // first every worker takes the first gateway; otherwise the roster in turn.
        bool homed = PlaceHomedQ(place);
        bool first = place.attach == x2_Attach_shm && x2bench::GwSetGwselect(place.gw) == x2_Gwselect_first;
        if (homed) {
            HomeWant(place);
        }
        frep_(i, place.want) {
            x2bench::FGwport &gwport = homed ? HomeGwport() : first ? *x2bench::cd_gwport_First() : *x2bench::cd_gwport_RotateFirst();
            x2bench::FChild &child = x2bench::child_Alloc();
            // Worker identity (wname): the orchestrator's run number plus worker index 1..N;
            // index 0 is the orchestrator.
            n++;
            child.child << "x2bench-" << nodeidx_Get(lib_ams::_db.proc_id) << "-" << n;
            child.wname = child.child;
            child.p_gwport = &gwport;
            child.place = place.place;
            vrfy(child_XrefMaybe(child), algo_lib::_db.errtext);
            command::x2bench worker;
            worker.wname      = child.wname;
            worker.cmd_stream = x2bench::_db.cmdline.cmd_stream;
            worker.netproto   = x2bench::_db.cmdline.netproto;
            worker.client_endpoint   = x2bench::_db.cmdline.client_endpoint;
            worker.client_opts = x2bench::_db.cmdline.client_opts;
            worker.attach     = place.attach;
            worker.pubcredit         = place.pubcredit;
            worker.ack        = place.ack;
            worker.acklevel    = x2bench::_db.cmdline.acklevel;
            worker.hbtimeout  = x2bench::_db.cmdline.hbtimeout;
            // A local worker shares this host's token files, so it logs in as the orchestrator's principal.
            if (x2bench::_db.cmdline.local) {
                worker.user = x2bench::_db.cmdline.user;
                worker.r = x2bench::_db.cmdline.r;
            }
            // A socket worker connects to its assigned gateway by address; an shm twin uses the
            // bridge that x2sup injects as -proc, so no -gw.  A facade worker carries both.
            bool facade = x2bench::_db.cmdline.netproto != dev_Netproto_netproto_x2;
            if (facade) {
                worker.datagw << gwport.intf << ":" << gwport.port;
                worker.gw = RealGwForTwin(gwport);
            } else if (!x2bench::GwportShmQ(gwport)) {
                // A class with a policy hands every worker the whole roster and the policy; a class
                // with named gateways but no policy deals each worker one by round-robin, where
                // the worker starts.
                worker.gw = policy == "" ? RosterAddr(gwport) : RosterList(policy);
                worker.datagw = RosterAddr(gwport);
            }
            // The class's impl names the program its workers run: bin/x2bench for cpp, else its
            // atfdb.impltarget path (lib_impl::GetTargetCommand), valid locally, on a host and as a uproc.
            child.spawn_cmd << lib_impl::GetTargetCommand(lib_impl::ind_impl_FindX(place.impl), "x2bench", "bin");
            command::x2bench_PrintArgv(worker, child.spawn_cmd);
            if (algo_lib::_db.cmdline.verbose) {
                child.spawn_cmd << " -v";  // propagate verbosity to the worker
            }
        }
    }ind_end;
}

// -----------------------------------------------------------------------------
// Hand one worker its open set for the current test with a single `open`
// directive: istream keys name the streams it reads, ostream keys the streams it
// writes.  The role follows: only ostream is a publisher, only istream a
// subscriber, both an echo.  A spare gets an empty set, closing everything it
// held.  The message size and pace ride in wcmd and the counts on each begin
// (EmitBegin).  Clearing ready arms the per-test barrier: PublishBatch(0) waits
// until every worker has reconciled to this set and reported ready.
static void EmitOpen(x2bench::FChild &child) {
    child.ready = false;
    // The generation says which open directive a ready answers; without it a ready for
    // the previous test's streams satisfies this barrier.  A worker's stream set can
    // exceed one bus message (maxpayload), so send names in bounded lines (BusLineAdd),
    // all but the last marked more:Y.
    child.open_gen++;
    tempstr head;
    head << "open" << Keyval("wname", child.wname) << Keyval("gen", child.open_gen);
    algo::cstring line;
    line << head;
    if (child.wcmd != "") {
        line << "  " << child.wcmd;  // wcmd is a ready Keyval fragment
    }
    ind_beg(x2bench::child_c_istream_curs, stream, child) {
        x2bench::BusLineAdd(line, head, tempstr() << Keyval("istream", stream.name));
    }ind_end;
    ind_beg(x2bench::child_c_stream_curs, stream, child) {
        // an otlp writer's token rides with its ostream, so a line break never parts them
        tempstr ostream(tempstr() << Keyval("ostream", stream.name));
        if (x2bench::FOtlptoken *token = x2bench::ind_otlptoken_Find(stream.otlp_user)) {
            ostream << Keyval("otoken", token->token);
        }
        x2bench::BusLineAdd(line, head, ostream);
    }ind_end;
    x2bench::BusPublishLine(line);
}

// -----------------------------------------------------------------------------
// Give CHILD the stream STREAM: into its write set (c_stream) when WRITE, else
// into its read set (c_istream).  QUOTA is the per-batch message count of the
// write slot (0 for reads and an echo's read-driven writes); it accumulates onto
// the stream's batch_write, the per-batch total that a batch-offset reader's range
// function steps by.
static void AssignStream(x2bench::FChild &child, x2bench::FStream &stream, bool write, u64 quota) {
    if (write) {
        x2bench::c_stream_Insert(child, stream);
        stream.batch_write += quota;
        // The writer's open is the one authority on the stream's base, so exact ranges need
        // a single writer per stream; batch-offset with fanin > 1 is caught here.
        vrfy(x2bench::_db.max_offset == 0 || stream.writer == "" || stream.writer == child.wname,
             tempstr()<<"x2bench: batch-offset spec assigns two writers to stream "<<stream.name
             <<"; exact ranges need a single writer per stream");
        if (stream.writer == "") {
            stream.writer = child.wname;
        }
    } else {
        x2bench::c_istream_Insert(child, stream);
    }
    if (child.stream_list != "") {
        child.stream_list << ",";
    }
    child.stream_list << (write ? "W:" : "R:") << stream.name;
    child.n_streams++;
}

// Assign N streams from GRP to CHILD (AssignStream), round-robin over the
// group's streams (grp.rr is the shared cursor, so consecutive workers spread
// across distinct streams), or over the streams of GRP that HOME's node appends
// when HOME is given (home.rr is then the cursor).  WRITE and QUOTA are
// AssignStream's.
static void AssignGrpStreams(x2bench::FChild &child, x2bench::FStreamgrp &grp, x2bench::FHome *home, u32 n, bool write, u64 quota) {
    u32 nstream = u32(home ? x2bench::c_stream_N(*home) : x2bench::c_stream_N(grp));
    vrfy(n == 0 || nstream > 0,
         tempstr()<<"x2bench: stream group "<<grp.path<<" has no streams to assign");
    u32 &rr = home ? home->rr : grp.rr;
    frep_(j, n) {
        x2bench::FStream &stream = home ? x2bench::c_stream_qFind(*home, rr % nstream) : x2bench::c_stream_qFind(grp, rr % nstream);
        rr++;
        AssignStream(child, stream, write, quota);
    }
}

// Return the worker of STAGE that writes the fewest streams and does not write
// STREAM, the first in roster order (c_roster) among equals, or NULL when every
// worker of STAGE writes STREAM.
static x2bench::FChild *StageChildLeast(x2bench::FStage &stage, x2bench::FStream &stream) {
    x2bench::FChild *ret = NULL;
    ind_beg(x2bench::_db_c_roster_curs, child, x2bench::_db) {
        bool fewer = !ret || x2bench::c_stream_N(child) < x2bench::c_stream_N(*ret);
        bool writes = false;
        ind_beg(x2bench::child_c_stream_curs, held, child) {
            writes = writes || &held == &stream;
        }ind_end;
        if (child.p_stage == &stage && fewer && !writes) {
            ret = &child;
        }
    }ind_end;
    return ret;
}

// -----------------------------------------------------------------------------
// The per-batch write quota every stream of GRP carries (batch_write), when it is
// the same for all of them; 0 when the streams differ or none carries one.  A
// reader stage divides it to size its share, so only a uniform group yields a
// usable value; otherwise the caller uses nmsg-derived arithmetic.
static u64 GrpBatchWrite(x2bench::FStreamgrp &grp) {
    u64 ret = 0;
    bool uniform = true;
    ind_beg(x2bench::streamgrp_c_stream_curs, stream, grp) {
        if (ret == 0) {
            ret = stream.batch_write;
        } else if (stream.batch_write != ret) {
            uniform = false;
        }
    }ind_end;
    if (!uniform) {
        ret = 0;
    }
    return ret;
}

// -----------------------------------------------------------------------------
// Print the current test's stream-assignment map: one row per participating
// worker (name, gateway, then one column per stream: W if the worker writes
// that stream, R if it reads it, '.' otherwise).  Streams are columns in
// cd_stream order, with a legend mapping each index to its name below.
// Node a worker runs on, for the roster and the missing-worker report.  A TCP
// worker runs on the worker host the orchestrator ssh'd it to (p_benchhost), or
// the local box when that is unset.  A worker on an shm twin runs as a uproc on
// its gateway's node, so name <topo>.x2-<nodeidx> of the assigned gwport.
tempstr x2bench::WorkerNodeName(x2bench::FChild &child) {
    tempstr ret;
    x2bench::FProc *gwproc = child.p_gwport ? x2bench::ind_proc_Find(proc_Get(*child.p_gwport)) : NULL;
    if (child.p_benchhost) {
        ret = child.p_benchhost->benchhost;
    } else if (child.p_gwport && x2bench::GwportShmQ(*child.p_gwport) && gwproc) {
        ret << topo_Get(*child.p_gwport) << ".x2-" << nodeidx_Get(*gwproc);
    } else {
        ret = "local";
    }
    return ret;
}

// Gateway attachment of a worker, for the roster's GW column: the TCP endpoint
// it dials (intf:port), or for a worker on an shm twin its place key after a
// colon, as ":shm%cpp" or ":shm@0%rs" (the bridge is node-local, so there is no
// address to show).
static tempstr WorkerGwName(x2bench::FChild &child) {
    tempstr ret;
    if (!child.p_gwport) {
        ret = "?";
    } else if (x2bench::GwportShmQ(*child.p_gwport)) {
        // a uproc attachment goes through the shm twin; the label keeps the
        // placement, impl included, since one test may mix impls
        ret = tempstr() << ":" << child.place;
    } else {
        ret << child.p_gwport->intf << ":" << child.p_gwport->port;
    }
    return ret;
}

// column shows at a glance how many workers fan in to / out of a stream.
// Past 100 streams a grid is wider than any terminal and its scan cost stalls the
// orchestrator past its gateway heartbeat at 100K streams, so each worker's row
// counts its streams instead.
static void PrintStreamMap() {
    u32 nstream = u32(x2bench::cd_stream_N());
    bool grid = nstream <= 100;
    if (nstream > 0) {
        u32 namew = u32(ch_N(strptr("WORKER")));
        u32 nodew = u32(ch_N(strptr("NODE")));
        u32 gww   = u32(ch_N(strptr("GW")));
        // Roster: every joined worker assigned to a stage this test.  Sort by node when any
        // worker is shm-attached; an all-TCP roster keeps join order.
        x2bench::c_roster_RemoveAll();
        bool any_shm = false;
        ind_beg(x2bench::_db_zd_child_joined_curs, child, x2bench::_db) {
            if (child.p_stage) {
                child.node = x2bench::WorkerNodeName(child);
                x2bench::c_roster_Insert(child);
                any_shm = any_shm || (child.p_gwport && x2bench::GwportShmQ(*child.p_gwport));
            }
        }ind_end;
        if (any_shm) {
            x2bench::c_roster_QuickSort();
        }
        ind_beg(x2bench::_db_c_roster_curs, child, x2bench::_db) {
            namew = u32_Max(namew, u32(ch_N(child.wname)));
            nodew = u32_Max(nodew, u32(ch_N(child.node)));
            gww   = u32_Max(gww, u32(ch_N(WorkerGwName(child))));
        }ind_end;
        u32 prefixw = namew + 1 + nodew + 1 + gww + 1;  // name + space + node + space + gw + space

        // index header: a tens row (only with >=10 streams) over the ones row.
        if (grid && nstream >= 10) {
            tempstr tens;
            strptr_PrintPadRight("", tens, int(prefixw));
            frep_(i, nstream) {
                tens << (i >= 10 ? char('0' + (i / 10) % 10) : ' ');
            }
            prlog(tens);
        }
        tempstr head;
        strptr_PrintPadRight("WORKER", head, int(namew));
        head << " ";
        strptr_PrintPadRight("NODE", head, int(nodew));
        head << " ";
        strptr_PrintPadRight("GW", head, int(gww));
        head << " ";
        if (grid) {
            frep_(i, nstream) {
                head << char('0' + i % 10);
            }
        } else {
            head << "STREAMS";
        }
        prlog(head);

        ind_beg(x2bench::_db_c_roster_curs, child, x2bench::_db) {
            tempstr gw(WorkerGwName(child));
            tempstr row;
            strptr_PrintPadRight(child.wname, row, int(namew));
            row << " ";
            strptr_PrintPadRight(child.node, row, int(nodew));
            row << " ";
            strptr_PrintPadRight(gw, row, int(gww));
            row << " ";
            if (grid) {
                ind_beg(x2bench::_db_c_stream_curs, st, x2bench::_db) {
                    char ch = '.';
                    ind_beg(x2bench::child_c_istream_curs, s, child) {
                        if (s.name == st.name) { ch = 'R'; }
                    }ind_end;
                    ind_beg(x2bench::child_c_stream_curs, s, child) {
                        if (s.name == st.name) { ch = 'W'; }
                    }ind_end;
                    row << ch;
                }ind_end;
            } else {
                row << Keyval("W", x2bench::c_stream_N(child)) << Keyval("R", x2bench::c_istream_N(child));
            }
            prlog(row);
        }ind_end;
        if (grid) {
            u32 col = 0;
            tempstr legend;
            algo::ListSep ls("  ");
            ind_beg(x2bench::_db_c_stream_curs, st, x2bench::_db) {
                legend << ls << col << "=" << st.name;
                col++;
            }ind_end;
            prlog(legend);
        }
    }
}

// -----------------------------------------------------------------------------
// Return the messages each of the NWRITE write slots of STAGE writes per batch,
// and 0 for a stage with no write slot.  The paced producers of a test share one
// span: the fastest writes the budget and each other writes it in proportion to
// its rate, so a probe at 1K msg/s does not time a quiet cluster after a load
// group at 1M finishes.  An unpaced stage writes the whole budget.  The share
// divides over the write slots, and every slot writes at least one message,
// because a slot with none leaves its readers waiting for messages nobody writes
// and the batch never ends.  The floor keeps a slot's quota equal to what its
// stream's readers expect (batch_write).
static u64 GetWslotBatchWrite(x2bench::FStage &stage, u32 nwrite) {
    double rate = algo::ParseSizeD(stage.rate);
    double fastest = 0;
    ind_beg(x2bench::_db_stage_curs, other, x2bench::_db) {
        if (other.p_out && !other.p_in) {
            fastest = double_Max(algo::ParseSizeD(other.rate), fastest);
        }
    }ind_end;
    u64 budget = x2bench::_db.batch_msgs;
    bool share = rate > 0 && fastest > rate;
    u64 stage_write = share ? u64(double(budget) * rate / fastest + 0.5) : budget;
    return nwrite > 0 ? u64_Max(stage_write / nwrite, 1) : 0;
}

// -----------------------------------------------------------------------------
// Append to OUT the attrs of an `open` that pace each driving traf at RATE
// messages a second in the shape of PROFILE, and nothing for an unpaced traf.
// The onoff and opra shapes get the on-phase or burst peak that makes their
// long-run mean equal RATE, so a profile switch at a fixed rate keeps the volume.
// steady and poisson have the peak RATE.  The worker reads the solved numbers
// off the line.
static void AddPaceArg(algo::cstring &out, x2bench::FBenchprofile &profile, double rate) {
    bool shaped = profile.shape == atfdb_Benchprofile_shape_onoff || profile.shape == atfdb_Benchprofile_shape_opra;
    double avg_decay = profile.shape == atfdb_Benchprofile_shape_opra ? (1.0 + profile.decay) / 2.0 : 1.0;
    double on_frac   = profile.duty > 0 ? profile.duty : 1.0;
    double peak = shaped ? rate * (1.0 - (1.0 - profile.duty) * profile.quiet) / (on_frac * avg_decay) : rate;
    atfdb::Benchprofile shape;
    shape.shape = profile.shape;
    if (rate > 0) {
        out << Keyval("rate", rate) << Keyval("shape", atfdb::shape_ToCstr(shape))
            << Keyval("period", profile.period) << Keyval("duty", profile.duty)
            << Keyval("quiet", profile.quiet) << Keyval("decay", profile.decay) << Keyval("peak", peak);
    }
}

// -----------------------------------------------------------------------------
// Assign each proc group's workers their streams and open directives.  The work,
// the stream groups and the -nmsg budget, is fixed and whoever joined shares it.
// Walking the resolved groups in order, each claims a block of the joined roster
// (scaled down if fewer joined than asked) and its workers get the read streams
// of the group's input (c_istream) and the write streams of its output
// (c_stream); a group with both is an echo.  wcmd carries the message size and
// each traf's share of its group's pace; the pace divides over a reader's read
// slots, or over a pure producer's write slots.  The per-batch quotas (rquota,
// wquota) go on each begin.  Runs once per test.
void x2bench::AssignWork() {
    x2bench::FBenchtest *bt = x2bench::_db.cur_benchtest;
    vrfy(bt, "x2bench: AssignWork with no current benchtest");

    // Reset per-test assignment state on every child, stream and stream group.
    ind_beg(x2bench::_db_streamgrp_curs, grp, x2bench::_db) {
        grp.rr = 0;
    }ind_end;
    ind_beg(x2bench::_db_stream_curs, stream, x2bench::_db) {
        stream.batch_write = 0;
        stream.base_eof    = 0;
        stream.eof_known   = false;
        stream.writer      = "";
    }ind_end;
    ind_beg(x2bench::_db_child_curs, child, x2bench::_db) {
        x2bench::c_stream_RemoveAll(child);
        x2bench::c_istream_RemoveAll(child);
        child.p_stage     = NULL;
        child.stream_list = "";
        child.n_streams   = 0;
        child.wcmd        = "";
    }ind_end;

    // Deal the joined workers over their gateways: each group takes the next unassigned
    // workers of its placement class, a short class shared pro rata.  The roster runs
    // in rounds of one worker per gateway (gwrank), so each group gets every gateway.
    x2bench::c_roster_RemoveAll();
    u32 maxrank = 0;
    ind_beg(x2bench::_db_zd_child_joined_curs, child, x2bench::_db) {
        u32 rank = 0;
        bool before = true;
        ind_beg(x2bench::_db_zd_child_joined_curs, other, x2bench::_db) {
            if (&other == &child) {
                before = false;
            } else if (before && other.p_gwport == child.p_gwport) {
                rank++;
            }
        }ind_end;
        child.gwrank = rank;
        maxrank = u32_Max(maxrank, rank);
    }ind_end;
    for (u32 round = 0; round <= maxrank; round++) {
        ind_beg(x2bench::_db_zd_child_joined_curs, child, x2bench::_db) {
            if (child.gwrank == round) {
                x2bench::c_roster_Insert(child);
            }
        }ind_end;
    }

    ind_beg(x2bench::_db_stage_curs, stage, x2bench::_db) {
        u32 want  = PlaceWant(stage.place);
        u32 njoin = PlaceJoined(stage.place);
        u32 quota = stage.nworker;
        if (want > 0 && njoin < want) {
            quota = u32(::round(double(stage.nworker) * njoin / want));
        }
        // The stage covers round(nstream*coverage) stream-slots.  Clamp coverage at the
        // worker count, because a worker holds one traf per stream (ind_traf keys by name).
        double fanout = stage.p_in  ? double_Min(stage.p_in->fanout, double(quota)) : 0;
        double fanin  = stage.p_out ? double_Min(stage.p_out->fanin, double(quota)) : 0;
        u32 nread  = stage.p_in  ? u32(::round(stage.p_in->nstream  * fanout)) : 0;
        u32 nwrite = stage.p_out ? u32(::round(stage.p_out->nstream * fanin)) : 0;
        u32 per_read  = quota > 0 ? nread  / quota : 0;
        u32 rem_read  = quota > 0 ? nread  % quota : 0;
        u32 per_write = quota > 0 ? nwrite / quota : 0;
        u32 rem_write = quota > 0 ? nwrite % quota : 0;
        // Divide the batch budget and a producer's pace over the stage's write slots, not
        // its workers: `shm:16,/public/bench:1` is one slot, and dividing by sixteen would
        // report a tenth of the messages as Success.  See GetWslotBatchWrite.
        u64 per_wslot = GetWslotBatchWrite(stage, nwrite);

        // A group's rate divides across a reader's read slots or a pure producer's write
        // slots.  Widen to double first, or integer division floors a low pace to zero.
        u32 ndrive = stage.p_in ? nread : nwrite;
        double stage_pace = algo::ParseSizeD(stage.rate);
        double pace_per_traf = ndrive > 0 ? stage_pace / double(ndrive) : stage_pace;

        // A homed stage (PlaceHomedQ) deals each worker its own node's write slots, so its
        // publishes cross no lane.  The stage takes the workers HomeWant wants on each node,
        // then any other of the class.  A node with too few workers gives its slots to the
        // whole stage, dealt after the homed deal.
        u32 nwriter = stage.p_out ? u32(stage.p_out->fanin) : 0;
        x2bench::FPlace *place = x2bench::ind_place_Find(stage.place);
        bool homed = place && PlaceHomedQ(*place) && quota >= nwriter;
        u32 nstage = 0;
        if (homed) {
            HomeWant(*place);
            ind_beg(x2bench::_db_c_roster_curs, child, x2bench::_db) {
                bool mine = nstage < quota && !child.p_stage && child.place == stage.place;
                x2bench::FHome *home = mine && child.p_gwport ? x2bench::ind_home_Find(u16(nodeno_Get(*child.p_gwport))) : NULL;
                if (home && home->nworker < home->nwant) {
                    child.p_stage = &stage;
                    home->nworker++;
                    nstage++;
                }
            }ind_end;
        }
        ind_beg(x2bench::_db_c_roster_curs, child, x2bench::_db) {
            bool mine = nstage < quota && !child.p_stage && child.place == stage.place;
            x2bench::FHome *home = mine && homed && child.p_gwport ? x2bench::ind_home_Find(u16(nodeno_Get(*child.p_gwport))) : NULL;
            if (mine) {
                child.p_stage = &stage;
                nstage++;
            }
            if (home) {
                home->nworker++;
            }
        }ind_end;
        if (homed) {
            ind_beg(x2bench::_db_home_curs, home, x2bench::_db) {
                if (home.nworker < nwriter) {
                    home.nworker = 0;
                }
            }ind_end;
        }
        u32 k = 0;
        ind_beg(x2bench::_db_c_roster_curs, child, x2bench::_db) {
            if (child.p_stage == &stage) {
                child.rquota  = 0;
                child.wquota  = 0;
                u32 my_read  = per_read  + (k < rem_read  ? 1 : 0);
                u32 my_write = per_write + (k < rem_write ? 1 : 0);
                // a homed worker takes its share of what its node has left unassigned, rounded
                // up, so the node's last worker takes the rest
                x2bench::FHome *found = homed && child.p_gwport ? x2bench::ind_home_Find(u16(nodeno_Get(*child.p_gwport))) : NULL;
                x2bench::FHome *home = found && found->nworker > 0 ? found : NULL;
                if (homed) {
                    my_write = home ? (home->nslot + home->nworker - 1) / home->nworker : 0;
                }
                if (home) {
                    home->nslot -= my_write;
                    home->nworker--;
                }
                // Per-batch quota of each write slot.  Only a pure producer's writes are quota'd,
                // since an echo's are read-driven.
                u64 w_traf = 0;
                if (stage.p_out && !stage.p_in) {
                    w_traf = per_wslot;
                }
                if (stage.p_in) {
                    AssignGrpStreams(child, *stage.p_in, NULL, my_read, false, 0);
                }
                if (stage.p_out) {
                    AssignGrpStreams(child, *stage.p_out, home, my_write, true, w_traf);
                }
                // The open names the message size in bytes and the driving side's pace; counts go
                // on the begin (EmitBegin).  The size is a number, or another impl publishes empty
                // payloads for "1K".
                x2bench::FBenchprofile *profile = x2bench::ind_benchprofile_Find(stage.shape);
                vrfy(profile, tempstr()<<"x2bench: unknown traffic profile "<<stage.shape);
                algo::cstring wcmd;
                wcmd << Keyval("msg_size", algo::ParseSize(x2bench::_db.cmdline.msg_size));
                wcmd << Keyval("run", stage.run);
                AddPaceArg(wcmd, *profile, pace_per_traf);
                if (stage.p_in) {
                    // A consumer's batch completes when it has read every message its stream carries.
                    // Every reader gets every record (fanout), so the quota is the stream's whole batch
                    // write, not a share.  The producer stage accumulated its per-stream assignment
                    // (batch_write) earlier; the nmsg-derived value serves source groups, echo outputs
                    // and non-uniform groups.
                    u32 instream = stage.p_in->nstream;
                    u64 stream_write = GrpBatchWrite(*stage.p_in);
                    u64 per_stream = instream > 0 ? x2bench::_db.batch_msgs / instream : x2bench::_db.batch_msgs;
                    child.rquota = stream_write > 0 ? stream_write : per_stream;
                } else {
                    child.wquota = w_traf;
                }
                child.wcmd = wcmd;
                k++;
            }
        }ind_end;
        // A node the homed deal could not serve still holds its slots; each goes to the
        // stage's least loaded worker not already writing the stream.
        if (homed) {
            ind_beg(x2bench::_db_home_curs, home, x2bench::_db) {
                if (home.nslot > 0) {
                    ind_beg(x2bench::home_c_stream_curs, stream, home) {
                        frep_(w, nwriter) {
                            if (x2bench::FChild *child = StageChildLeast(stage, stream)) {
                                AssignStream(*child, stream, true, per_wslot);
                            }
                        }
                    }ind_end;
                }
            }ind_end;
        }
    }ind_end;

    // Pre-run summary: the stream-assignment map, then the aggregate volume.
    u64 nmsg = algo::ParseSize(x2bench::_db.cmdline.nmsg);
    PrintStreamMap();
    if (bt->npub > 0) {
        u64 msg_size = algo::ParseSize(x2bench::_db.cmdline.msg_size);
        prlog("Writing total of "<<nmsg<<" messages x "<<msg_size<<" bytes each = "<<algo::SizeToStr(nmsg*msg_size));
    }
    if (bt->nsub > 0) {
        prlog("Reading total of "<<nmsg<<" messages");
    }

    // Reconcile every joined worker to this test: participants open their sets, spares
    // open empty.  PublishBatch(0) waits for every ready.
    ind_beg(x2bench::_db_zd_child_joined_curs, child, x2bench::_db) {
        EmitOpen(child);
    }ind_end;
}
