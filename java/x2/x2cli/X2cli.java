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
// Target: jlib_x2cli (custom) -- The Java client of X2: the x2cli library, its loop, its tools and its tests
// Source: java/x2/x2cli/X2cli.java
//

package x2.x2cli;

import gen.Encode;
import gen.ams;
import gen.x2;
import gen.x2db;
import port.algo_lib;
import port.lib_x2prot;

import java.nio.charset.StandardCharsets;
import java.util.ArrayDeque;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.HashMap;
import java.util.LinkedHashMap;
import java.util.LinkedHashSet;
import java.util.List;
import java.util.Map;

// X2cli is the x2cli library: the x2 client's protocol logic, a state machine
// with no socket, clock or thread of its own.  It takes calls: the app's
// requests (start, open, publish and the rest), each of which returns its
// refusal or null, the loop's reports (dialed, lost, badFrame, tick), and each
// frame the gateway sent (gateway).  Every call queues its outputs in order,
// and the loop takes them with poll after the call returns: a frame for the
// gateway, an order to dial or to hang up, or an event for the app, one of the
// gen.x2 UA messages.
//
// The behavior is lib_x2cli's.  The calls, the UA messages and the rules across
// them are the x2cli contract, txt/x2/x2cli.md, at the revision that CONTRACT
// states.  The x2cli library holds one connection at a time, and each login
// on it is a session at that gateway.  The app's opens are kept in the order the app
// made them, each under the app's request id, until the gateway ends them.
// Each stream an open answered is held, in the order it was first answered,
// until the app or the gateway closes it, and it is opened again after every
// lost connection.  A held stream carries the writer's state:
// its write handle on the connection, whether it is open there, an owed sync
// and an owed close.  The producer (the app) numbers its records and replays
// them from the eof a reopen reports, so the x2cli library keeps no copy of a record.
// Each fetch the app made is carried under the app's id with the reader's next
// position, which moves past each record the fetch takes.  Each call names the
// lib_x2cli call or hook it stands for in its comment, and each method that
// takes a gateway frame names the action it implements: dial, lose, cConnect,
// cAuth, cError, cPubcredit, cOpenResp, cEnd, cClose, cAck, cSync, cTxn, cGap.
public final class X2cli {
    // The revision of the x2cli contract, txt/x2/x2cli.md, that this x2cli library
    // keeps.
    public static final int CONTRACT = 10;

    // What the x2cli library is made with (lib_x2cli's Init and its Cmdline
    // fields): the proc id of its own request ids and of each Seqmsg's src; the
    // number of gateways the loop dials in turn; whether to ask for heartbeats,
    // and the idle drop to ask for in seconds; whether to ask for pubcredit and
    // count publishes against it; the passes over the gateways per outage; the
    // least time between two dials of one gateway and the time a dial has to
    // answer, in nanoseconds, 0 for no limit; the filesystem the cluster must
    // name, all zero to take the first one named; the bearer token, empty
    // for none; and env, the cluster a connect answer must name before the
    // login goes out, empty to check none.
    public static final class Config {
        public long procId;
        public int ngw;
        public boolean hb;
        public long hbtimeout;
        public boolean pubcredit;
        public long connMaxRetry;
        public long connBackoff;
        public long connTimeout;
        public byte[] fsid = new byte[16];
        public byte[] token = new byte[0];
        public String env = "";
    }

    // One output of a call, which the loop takes in order with poll: a frame
    // for the gateway (Frame), the order to dial the next gateway (Dial) or to
    // hang up the connection or the dial in flight (Hangup), or an event for
    // the app (Event), one of the gen.x2 UA messages.
    public sealed interface Output permits Frame, Dial, Hangup, Event {
    }

    public record Frame(byte[] bytes) implements Output {
    }

    public record Dial() implements Output {
    }

    public record Hangup() implements Output {
    }

    public record Event(Encode msg) implements Output {
    }

    private static final Dial DIAL = new Dial();
    private static final Hangup HANGUP = new Hangup();

    // The x2cli library's phases.  A started library waits for a gateway's
    // backoff, dials, connects, logs in and is then ready.  A lost connection
    // takes it back to waiting, and an end is final.
    static final int PH_IDLE = 0;
    static final int PH_WAIT = 1;
    static final int PH_DIAL = 2;
    static final int PH_CONNECT = 3;
    static final int PH_AUTH = 4;
    static final int PH_READY = 5;
    static final int PH_ENDED = 6;

    // The x2cli library's own request ids count up from 2^40, and the app keeps
    // its ids below it.
    public static final long CLI_ID_BASE = 1L << 40;

    // A metric's definition goes out under the request id METRIC_ID_BASE plus the
    // metric's index, in the range [2 * 2^40, 3 * 2^40) that the library's own ids
    // never reach.  The settle request goes out under METRIC_SETTLE_ID, far above
    // any metric's index.
    public static final long METRIC_ID_BASE = 2L << 40;
    public static final long METRIC_SETTLE_ID = METRIC_ID_BASE + (1L << 39);

    // TRUE when the request id VALUE names a metric definition, live or retired.  A
    // gateway that refuses a definition answers UAGwErrorMsg under such an id, which
    // ends neither the client nor its checkpoint, and which the app tells from its
    // own errors by this.
    public static boolean metricIdQ(long value) {
        return Long.compareUnsigned(value, METRIC_ID_BASE) >= 0 && Long.compareUnsigned(value, METRIC_ID_BASE + (1L << 40)) < 0;
    }

    // One metric of the app (lib_x2cli's FMetric), as metricDef returns it.  The
    // library owns its fields; the app passes it back to metricSet, metricSetN and
    // metricUndef, and reads requestId, the value of the request id its definition
    // goes out under and a refusal of it comes back under.
    public static final class Metric {
        final byte[] name;
        final int type;
        final int unit;
        final byte[] label;
        final long index;
        public final long requestId;
        long value;
        long n;
        boolean defSent;
        boolean queued;
        boolean gone;

        Metric(byte[] name, int type, int unit, byte[] label, long index) {
            this.name = name;
            this.type = type;
            this.unit = unit;
            this.label = label;
            this.index = index;
            this.requestId = METRIC_ID_BASE + index;
        }
    }

    // Heartbeat timing, as lib_x2cli sets it: a beat every second, a hangup
    // after the gateway has been silent for the deadline it granted in its
    // connect answer (GUConnectMsg.hbtimeout), SILENCE before that answer or
    // when it grants 0, and a tick more than 2 seconds after the one before it
    // restarts the silence count.
    static final long HB_EVERY = 1_000_000_000L;
    static final long SILENCE = 10_000_000_000L;
    static final long TICK_GAP = 2_000_000_000L;

    // The stream id with every axis absent, which is the schema's default.  An
    // axis is absent when its bits are all ones.
    private static final x2.StreamId ABSENT = new x2.StreamId();

    // The null stream id, which UAGwErrorMsg carries for "no stream".  0 is a
    // real id: partition 0, stream 0, lane 0.
    static final long SID_NONE = ABSENT.value;

    // The position a record carries on an axis it has none on, all ones.
    public static final long SEQ_NONE = -1L;

    // The x2 messages the x2cli library sends itself, which a Send may not carry.
    private static final int[] OWN_TYPES = {
        x2.UGConnectMsg.TYPE, x2.UGAuthMsg.TYPE, x2.HbMsg.TYPE, x2.UGOpenStreamMsg.TYPE, x2.UGCloseStreamMsg.TYPE,
        x2.UGPubMsg.TYPE, x2.Seqmsg.TYPE, x2.UGSyncMsg.TYPE, x2.UGPubcreditMsg.TYPE, x2.UGFetchMsg.TYPE,
        x2.UGEndRequestMsg.TYPE,
    };

    // A request id, as the wire carries it: a proc id and a value.  It keys the
    // app's opens and fetches and the x2cli library's reopens.
    record Rid(long proc, long value) {
        static Rid of(x2.RequestId r) {
            return new Rid(r.proc_id.value, r.value);
        }

        x2.RequestId wire() {
            x2.RequestId ret = new x2.RequestId();
            ret.proc_id.value = proc;
            ret.value = value;
            return ret;
        }

        // TRUE for the gateway's default id (proc 0, value 1), which carries
        // the answers that name no request.
        boolean defaultQ() {
            return proc == 0 && value == 1;
        }
    }

    // An open the app asked for (open).  A name with % opens every stream it
    // matches.  The open is the app's request until the gateway ends it, and a
    // connection lost before then sends it again at the next login.  An open
    // the app closed (closeOpen) before its end stays until the end arrives,
    // so the streams it answers meanwhile can be closed.
    static final class Open {
        Rid rid;
        int mode;
        int replica;
        byte[] name;
        // Sent on the current connection.
        boolean sent;
        // The gateway ended it.
        boolean ended;
        // The app closed it before its end.
        boolean closing;
        // The streams it answered on the current connection.
        final java.util.HashSet<Long> answered = new java.util.HashSet<>();

        boolean writeQ() {
            return mode != x2.Openmode.read;
        }
    }

    // A stream the x2cli library holds, keyed by the id UAOpenedMsg gives (openedSid): a
    // stream's id with the lane taken off, or a partition's or a lane's id as
    // answered.  The gateway holds a stream once per session, with a read role
    // and a write role, so the x2cli library keeps one row per stream and records every
    // open that holds it.  An open in a lane or append mode holds the write
    // role; a read open holds the read role; an owed close holds every role
    // that the x2cli library holds until the close is answered.  A row whose last holder
    // the app released stays, with no holder, until the x2cli library closes it on the
    // gateway or knows the gateway does not hold it open.
    static final class Held {
        long sid;
        // The opens that hold the stream, in the order they first answered it.
        final LinkedHashSet<Open> holders = new LinkedHashSet<>();
        byte[] name;
        // The write handle of the last write answer on the current connection,
        // or the stream's id while no write role answered there.
        long handle;
        // onConn: the stream answered on the current connection and no close
        // has ended it.  writeOn: a write role answered there.
        boolean onConn;
        boolean writeOn;
        // readOn: a read role answered on the current connection.
        boolean readOn;
        // The gateway holds the stream open on the current connection: an
        // answer for it arrived there, granted or not, and no close of it has
        // been answered.
        boolean gwOpen;
        // The x2cli library holds the read role, live or to be reopened, from the read
        // answer that granted it until a refusal, close or lapse takes it.
        boolean readRole;
        // The mode and replica of the last write open answered, for a write
        // reopen that only the owed close needs.
        int wmode = x2.Openmode.lane;
        int wreplica;
        // The x2cli library holds the write role, live or to be reopened, from the write
        // answer that granted it until a close takes it.  Releasing the last
        // write holder leaves the role while the connection lasts, since the
        // gateway still grants it.  A lost connection ends the role when no
        // holder asks for it.
        boolean writeRole;
        // The write role's next position: the eof of the answer that granted
        // the role, moved past every record sent since.  A publish whose first
        // record lies past it is refused (why 8).
        long next;
        // A sync the app asked for and the gateway has not answered.
        boolean syncOwed;
        // A close the app asked for and the gateway has not answered.
        boolean closeOwed;
        // A close is out on the current connection; releaseOut: it went out
        // because the last holder was released.
        boolean closeOut;
        boolean releaseOut;
        // The app's owed close is out on the current connection.
        boolean owedOut;
        // The order the stream was first answered in, which a settle walks
        // (X2cli.ord), and whether it is listed in X2cli.touched and
        // X2cli.waiting.
        long ord;
        boolean touchedQ;
        boolean waitingQ;

        // The x2cli library holds the write role (WRITE) or the read role.
        boolean roleQ(boolean write) {
            return write ? writeRole : readRole;
        }

        // TRUE when something holds the stream through the write role (WRITE)
        // or the read role: an open in that role, or the owed close while the
        // x2cli library holds the role.
        boolean holdsQ(boolean write) {
            return holder(write) != null || closeOwed && roleQ(write);
        }

        // TRUE when an open or the owed close holds the stream.
        boolean heldQ() {
            return holdsQ(true) || holdsQ(false);
        }

        // lib_x2cli's SyncWaitQ.  TRUE while the app's sync of the stream waits
        // to go out: the app owes it, the write role it needs is not open on
        // the connection, and the x2cli library still holds that role.  The
        // sync is out whenever the write role is open there, since sync sends
        // it at once then and the write answer sends it otherwise
        // (streamOpened).  The app made the sync before any close it owes,
        // since sync refuses while a close is owed, so that close goes out
        // behind it (settleClose).  Two events end the wait: the write answer
        // sends the sync, and the end of a refused write reopen drops it
        // (cEnd).  A lost connection ends it as well, and the next login
        // starts it again.
        boolean syncWaitQ() {
            return syncOwed && !writeOn && writeRole;
        }

        // The first holder in a write mode (WRITE) or in read mode, or null.
        Open holder(boolean write) {
            Open ret = null;
            for (Open o : holders) {
                ret = ret == null && o.writeQ() == write ? o : ret;
            }
            return ret;
        }
    }

    // A fetch the app asked for (fetch), carried until it ends.  rnext is
    // the position consumed: the next position the reader wants.
    static final class Fetch {
        Rid rid;
        long sid;
        long rnext;
        long end;
        int flags;
        // Sent on the current connection.
        boolean out;
        // An abort of it is out (fetchAbort), with the abort's text.
        boolean abortOut;
        byte[] abortText = new byte[0];

        boolean doneQ() {
            return Long.compareUnsigned(rnext, end) >= 0;
        }
    }

    // A literal reopen of a held stream, under one of the x2cli library's ids, out on
    // the current connection.
    static final class Reopen {
        long sid;
        // It restores the write role; else the read role.
        boolean write;
        boolean answered;
        // The gateway sent an error under its id, a refusal or a timeout.
        boolean heard;
        // The gateway refused it, and its end has not come, with the
        // refusal's reason and text, which the owed sync's end carries.
        boolean refused;
        x2.Reason reason = new x2.Reason();
        byte[] text = new byte[0];
    }

    // A pubcredit grant on one partition, for the current connection.
    static final class Credit {
        long limit;
        long window;
        long count;
        // The limit a UGPubcreditMsg was last sent under, or -1.
        long asked = -1;
        // The streams refused for room since the limit last rose, in order.
        final LinkedHashSet<Long> marks = new LinkedHashSet<>();
    }

    // Settings, from the Config.
    final long procId;
    final int ngw;
    final boolean hb;
    final long hbtimeout;
    final boolean pubcredit;
    final long connMaxRetry;
    final long connBackoff;
    final long connTimeout;
    final byte[] token;
    final String env;
    // The cluster a connect answer named when it was not env, which ended the
    // x2cli (mismatch); null until one did.
    String announced = null;
    // The fsid the cluster must name; a zero one is locked to the first
    // connect answer's.
    byte[] fsid;

    // The x2cli library's phase, clock, heartbeat and login answer.
    int phase = PH_IDLE;
    long now;
    long lastTick;
    // A tick came: the clock has started.
    boolean clockQ;
    long lastInput;
    long lastHb;
    boolean hbOn;
    boolean paused;
    x2.GUConnectMsg connectAnswer;
    // The silence deadline the gateway of this connection granted, in seconds;
    // 0 until its connect answer (silence).
    long connHbtimeout;
    long nextCliId = CLI_ID_BASE;

    // The rotation and the retry budget: the gateway dialed last, the time of
    // each gateway's last dial, the gateways tried in the current pass, and the
    // passes left.
    int cur;
    final long[] lastDial;
    final boolean[] dialedQ;
    long dialAt;
    long ntried;
    // Before the first login: the failures so far, and whether UAUnreachableMsg
    // went out.  A login sets loggedInQ, after which neither counts.
    long nfailed;
    boolean unreachableQ;
    boolean loggedInQ;
    long retriesLeft;

    final LinkedHashMap<Rid, Open> opens = new LinkedHashMap<>();
    final LinkedHashMap<Long, Held> streams = new LinkedHashMap<>();
    final LinkedHashMap<Rid, Fetch> fetches = new LinkedHashMap<>();

    // Per connection: the reopens out, the closes and syncs out by stream id
    // with the lane taken off, the gateway ends to withhold, and the grants.
    final Map<Rid, Reopen> reopens = new LinkedHashMap<>();
    // Each close out, by stream, oldest first: whether its userreq answer is
    // told to the app (UAClosedMsg) or quiet.
    final Map<Long, java.util.ArrayDeque<Boolean>> closesOut = new HashMap<>();
    // By stream id: whether the last thing to let the stream go was the
    // gateway (a gateway close or a refused reopen) rather than the app, which
    // makes the x2cli library's own close of it quiet.  A stream that only a released
    // open's answer opened was never the app's, so its close is quiet too.
    // The mark outlives the stream's row, since a reopen out may answer the
    // stream after the x2cli library forgot it.
    final Map<Long, Boolean> quietOf = new HashMap<>();
    // By stream id with the lane taken off: the syncs out on the connection
    // whose write role ended before their answer, which then reaches nobody.
    // They outlive the stream's row, so a stray answer is never credited to a
    // sync of a later writer.
    final Map<Long, Integer> strays = new HashMap<>();
    final Map<Long, Integer> syncsOut = new HashMap<>();
    final Map<Rid, Integer> withheld = new HashMap<>();
    final Map<Long, Credit> credits = new HashMap<>();
    // Fetches the x2cli library aborted on the gateway itself, whose late records, gaps,
    // errors and ends reach nobody, each with whether the fetch's own end (an
    // error, or an end with retcode 0) has come; the abort's answer follows it.
    final Map<Rid, Boolean> dropped = new HashMap<>();
    // The streams of the syncs out on the connection, oldest first.  The
    // gateway answers syncs in order and refuses one under the default id, so
    // each answer or refusal is spent on the oldest.
    final java.util.ArrayDeque<Long> syncFifo = new java.util.ArrayDeque<>();

    // Counts kept with the opens and the reopens (count, putReopen), so a
    // settle reads what could answer a stream in O(1): the opens sent and not
    // ended per role, read [0] and write [1]; the opens not ended, sent or
    // not; those of them the app has not closed; and the reopens out per
    // stream id and role.  A scan of the opens and the reopens per stream
    // would make a settle cost the streams times the requests out.
    private final int[] nSent = new int[2];
    private int nLive;
    private int nKept;
    private final Map<Long, int[]> reopenAt = new HashMap<>();
    // The streams whose holds, roles or answers changed since the last
    // settle (touch), which the end of the app's next open settles; the
    // streams a settle left waiting only because an open could answer them
    // (wait), which it settles again once a count of the opens fell to 0
    // (drain); and whether every stream needs a settle, after the connection
    // changed (settleAll).  A settle of every stream at the end of every open
    // would cost the square of the streams held for opens made one at a time.
    private final List<Held> touched = new ArrayList<>();
    private final List<Held> waiting = new ArrayList<>();
    private boolean drain;
    private boolean settleAll;
    // Streams first answered so far, which orders them (Held.ord).
    private long nstream;

    // The outputs of the calls that the loop has not taken yet, in order.
    private final ArrayDeque<Output> out = new ArrayDeque<>();

    // The layouts the app registered, in the order it registered them.
    private final List<AppmsgReg> appmsgs = new ArrayList<>();

    // The app's metrics in the order it defined them, by name, the index the next one
    // takes, the ones owed to the session in the order they became owed, whether the
    // main connection's session holds the table (metricRestate), and the state of the
    // settle request.
    private final java.util.LinkedHashMap<String, Metric> metrics = new java.util.LinkedHashMap<>();
    private long metricTop;
    private final List<Metric> metricSend = new ArrayList<>();
    private boolean metricUp;
    private boolean metricSettleOwed;
    private boolean metricSettleOut;
    private boolean metricSettleDone;
    // the app asked again while the request was in flight, so another one follows its answer
    private boolean metricSettleAgain;

    // An x2cli library made with CFG.  It does nothing until start.
    public X2cli(Config cfg) {
        procId = cfg.procId;
        ngw = Math.max(1, Math.min(cfg.ngw, 1 << 16));
        hb = cfg.hb;
        hbtimeout = cfg.hbtimeout;
        pubcredit = cfg.pubcredit;
        connMaxRetry = cfg.connMaxRetry;
        connBackoff = cfg.connBackoff;
        connTimeout = cfg.connTimeout;
        token = cfg.token.clone();
        env = cfg.env;
        fsid = Arrays.copyOf(cfg.fsid, 16);
        lastDial = new long[ngw];
        dialedQ = new boolean[ngw];
    }

    // The oldest output that the loop has not taken, or null when every
    // output is taken.  The loop takes them all after each call, in order.
    public Output poll() {
        metricFlush();
        return out.poll();
    }

    // TRUE while a connection is up: dialed, and not yet lost.
    private boolean connUpQ() {
        return phase == PH_CONNECT || phase == PH_AUTH || phase == PH_READY;
    }

    // TRUE while the x2cli library takes requests: started, and not ended.
    private boolean runningQ() {
        return phase != PH_IDLE && phase != PH_ENDED;
    }

    // ---------------------------------------------------------------------
    // The loop's reports.

    // Dialed (Connect): the dial the x2cli library ordered finished, and OK says
    // whether the connection came up.  A report while no dial is out is
    // dropped.
    public void dialed(boolean ok) {
        if (phase == PH_DIAL) {
            dialOutcome(ok);
        }
    }

    // The config's env and the cluster a connect answer named when it was not
    // that env, which ended the x2cli, or null when no answer did.
    public String[] mismatch() {
        return announced == null ? null : new String[] {env, announced};
    }

    // Lost (the socket's end of file): the connection that was up ended.
    public void lost() {
        if (connUpQ()) {
            lose();
            retry(x2.UAUnreachableMsg.why_lost);
        }
    }

    // BadFrame (in_ScanMsg refuses a length): the loop could not frame the
    // connection's bytes, which ends the connection as a loss does.
    public void badFrame() {
        lost();
    }

    // Tick (the clock): the loop's clock reads NOW, in nanoseconds.  The
    // x2cli library takes time from nothing else.
    public void tick(long now) {
        if (phase != PH_ENDED) {
            clockTo(now);
        }
    }

    // A whole FRAME the gateway sent (cd_conn_read_Step), which the loop framed.
    // The loop takes a frame typed as one of the x2cli library's own (3200 to
    // 3299) for a bad frame, so none reaches this call.  A frame that breaks the
    // protocol ends the x2cli library with UAEndedMsg.  The x2cli library takes
    // no frame while no connection is up.
    public void gateway(byte[] frame) {
        int type = frame.length >= 8 ? (int)ams.MsgHeader.decode(frame, 0, 8).type : -1;
        if (connUpQ()) {
            try {
                gwIn(type, frame);
            } catch (IllegalArgumentException | IndexOutOfBoundsException e) {
                protocolError();
            }
        }
    }

    // ---------------------------------------------------------------------
    // The app's requests.  Each returns its refusal, or null when the x2cli library
    // takes the request.

    // Start (BeginConnect): dial gateway 0 of the rotation.  An x2cli library that runs
    // already ignores it, and an ended x2cli library refuses it.
    public x2.Refusal start() {
        x2.Refusal ret = null;
        if (phase == PH_IDLE) {
            cur = ngw - 1;
            ntried = 0;
            retriesLeft = connMaxRetry;
            phase = PH_WAIT;
            tryDial();
        } else if (phase == PH_ENDED) {
            ret = refuse(x2.Refusal.why_not_running, 0);
        }
        return ret;
    }

    // Leave (Leave): end the x2cli library for good, hanging up the connection or the
    // dial in flight.  The x2cli library refuses a leave before start and after
    // UAEndedMsg.
    public x2.Refusal leave() {
        x2.Refusal ret = null;
        if (!runningQ()) {
            ret = refuse(x2.Refusal.why_not_running, 0);
        } else {
            end(x2.Reason.Success);
        }
        return ret;
    }

    // Open (OpenStream): open every stream NAME selects, in MODE (an
    // x2.Openmode) with REPLICA, under the app's id RID.  The open goes out now
    // on a logged-in connection, and at the next login otherwise.
    public x2.Refusal open(x2.RequestId requestId, int mode, int replica, byte[] name) {
        Rid rid = Rid.of(requestId);
        int why = !runningQ() ? x2.Refusal.why_not_running
            : reservedQ(rid) ? x2.Refusal.why_reserved
            : idInUseQ(rid) ? x2.Refusal.why_in_use : 0;
        x2.Refusal ret = null;
        if (why != 0) {
            ret = refuse(why, 0);
        } else {
            Open open = new Open();
            open.rid = rid;
            open.mode = mode;
            open.replica = replica;
            open.name = name.clone();
            opens.put(rid, open);
            count(open, 1);
            if (phase == PH_READY) {
                sendOpen(open);
            }
        }
        return ret;
    }

    // Fetch (Fetch): read [BEG, END) of the held stream, partition or lane SID
    // under the app's id REQUESTID, with FLAGS, an x2.FetchFlags value.  An END
    // of 2^64-1 reads the live tail.  The fetch goes out now when the stream is
    // open on the connection, and when it opens again otherwise.
    public x2.Refusal fetch(x2.RequestId requestId, long sid, long beg, long end, int flags) {
        Rid rid = Rid.of(requestId);
        Held h = appHeld(sid);
        int why = !runningQ() ? x2.Refusal.why_not_running
            : reservedQ(rid) ? x2.Refusal.why_reserved
            : idInUseQ(rid) || fetchOn(sid) != null ? x2.Refusal.why_in_use
            : h == null ? x2.Refusal.why_unknown : 0;
        x2.Refusal ret = null;
        if (why != 0) {
            ret = refuse(why, 0);
        } else {
            Fetch fetch = new Fetch();
            fetch.rid = rid;
            fetch.sid = sid;
            fetch.rnext = beg;
            fetch.end = end;
            fetch.flags = flags;
            fetches.put(rid, fetch);
            if (phase == PH_READY && h.gwOpen) {
                sendFetch(fetch);
            }
        }
        return ret;
    }

    // FetchAbort (FetchAbort): end the fetch under the app's id REQUESTID, with
    // TEXT as the reason.  A fetch out on the connection ends with the
    // gateway's answer to UGEndRequestMsg, and one that is not out ends at once
    // with retcode 1.  An id that carries no fetch goes to the gateway as it
    // is, which ends a watch or a subscription the app sent with send.  An id
    // that names an open is refused in use, since ending it would end the open
    // early, and so is a second abort, whether the app's or the x2cli library's: a fetch
    // the x2cli library aborted is being aborted already, and its abort's answer reaches
    // nobody.
    public x2.Refusal fetchAbort(x2.RequestId requestId, byte[] text) {
        Rid rid = Rid.of(requestId);
        Fetch fetch = fetches.get(rid);
        int why = !runningQ() ? x2.Refusal.why_not_running
            : reservedQ(rid) ? x2.Refusal.why_reserved
            : fetch != null && fetch.abortOut || opens.containsKey(rid) || dropped.containsKey(rid) ? x2.Refusal.why_in_use
            : fetch == null && phase != PH_READY ? x2.Refusal.why_not_open : 0;
        x2.Refusal ret = null;
        if (why != 0) {
            ret = refuse(why, 0);
        } else if (fetch != null && !fetch.out) {
            endFetch(fetch, 1, text.clone());
        } else {
            if (fetch != null) {
                fetch.abortOut = true;
                fetch.abortText = text.clone();
            }
            x2.UGEndRequestMsg msg = new x2.UGEndRequestMsg();
            msg.request_id = rid.wire();
            msg.text = text.clone();
            send(msg);
        }
        return ret;
    }

    // Publish (PublishSeqmsg per record): publish the records of PAYLOAD, whole
    // amc frames back to back, on the held writer SID, record k at seqno SEQ+k,
    // each as one Seqmsg under the current write handle.  The x2cli library refuses the
    // whole publish when the stream is not a writer open on a logged-in
    // connection, or its close is owed, and when its first record lies past the
    // write role's next position, which would leave a gap behind a reopen the
    // producer has not replayed from (why 8).  Pubcredit can stop it part way:
    // the records ahead of the first that does not fit go out, and the refusal
    // names that record.  Each record sent moves the next position past it.
    public x2.Refusal publish(long sid, long seq, byte[] payload) {
        Held h = appHeld(sid);
        List<byte[]> recs = splitFrames(payload);
        // a payload that does not split, or whose last record's seqno would
        // pass 2^64, is unknown (3), which the order checks ahead of read only
        boolean overflow = recs != null && recs.size() > 1
            && Long.compareUnsigned(seq + (recs.size() - 1), seq) < 0;
        int why = !runningQ() || h == null ? writeRefusal(h)
            : recs == null || overflow ? x2.Refusal.why_unknown : writeRefusal(h);
        if (why == 0 && Long.compareUnsigned(seq, h.next) > 0) {
            why = x2.Refusal.why_past_next;
        }
        if (why == 0 && !appmsgOutQ(recs)) {
            why = x2.Refusal.why_unsettled;
        }
        x2.Refusal ret = null;
        if (why != 0) {
            ret = refuse(why, seq);
        } else {
            // the app's messages leave with the cluster's type numbers
            recs.replaceAll(this::appmsgOut);
            long at = seq;
            for (int i = 0; i < recs.size() && ret == null; i++) {
                x2.Seqmsg msg = new x2.Seqmsg();
                msg.stream_id.value = h.handle;
                msg.seq.value = at;
                msg.src.value = procId;
                msg.timestamp.value = now;
                msg.payload = recs.get(i);
                if (pubWrite(h, msg.size())) {
                    send(msg);
                    at++;
                    if (Long.compareUnsigned(at, h.next) > 0) {
                        h.next = at;
                    }
                } else {
                    ret = refuse(x2.Refusal.why_no_room, at);
                }
            }
        }
        return ret;
    }

    // PublishAck (PubWrite of a UGPubMsg): publish the messages of PAYLOAD,
    // whole amc frames back to back, with an ack, under the app's id REQUESTID
    // and the current write handle of SID.  Pubcredit counts the publish as a
    // whole.  The answer arrives as UAAckedMsg or UARejectedMsg.
    public x2.Refusal publishAck(x2.RequestId requestId, long sid, byte[] payload) {
        Rid rid = Rid.of(requestId);
        Held h = appHeld(sid);
        int why = reservedQ(rid) && runningQ() ? x2.Refusal.why_reserved : writeRefusal(h);
        // the frames that parse are checked and translated, as lib_x2cli walks
        // them, and the bytes after them go out as written
        List<byte[]> recs = headFrames(payload);
        int headLen = 0;
        for (byte[] rec : recs) {
            headLen += rec.length;
        }
        if (why == 0 && !appmsgOutQ(recs)) {
            why = x2.Refusal.why_unsettled;
        }
        x2.Refusal ret = null;
        if (why != 0) {
            ret = refuse(why, 0);
        } else {
            x2.UGPubMsg msg = new x2.UGPubMsg();
            msg.from.value = procId;
            msg.request_id = rid.wire();
            msg.stream_id.value = h.handle;
            msg.timestamp.value = now;
            // the app's messages leave with the cluster's type numbers
            byte[] head = concat(recs, this::appmsgOut);
            msg.record = Arrays.copyOf(head, payload.length);
            System.arraycopy(payload, headLen, msg.record, headLen, payload.length - headLen);
            if (pubWrite(h, msg.size())) {
                send(msg);
            } else {
                ret = refuse(x2.Refusal.why_no_room, 0);
            }
        }
        return ret;
    }

    // The refusal of a publish on H, or 0 when H is a writer open on a
    // logged-in connection with no close owed and no close of it out.
    private int writeRefusal(Held h) {
        return !runningQ() ? x2.Refusal.why_not_running
            : h == null ? x2.Refusal.why_unknown
            : !h.writeRole ? x2.Refusal.why_read_only
            : phase != PH_READY || !h.writeOn || h.closeOwed || closeOutQ(h) ? x2.Refusal.why_not_open : 0;
    }

    // TRUE when a close of H is out on the connection, the app's or the
    // x2cli library's own.
    private boolean closeOutQ(Held h) {
        return closesOut.containsKey(stripLane(h.sid));
    }

    // Sync (Sync): ask where the held writer SID ends once every publish sent
    // before the sync is sequenced.  The sync goes out now when the stream is
    // open on the connection, and when it opens again otherwise.  The sync
    // ends once, with UASyncEndMsg: answered, refused, or ended with the write
    // role or the x2cli library.
    public x2.Refusal sync(long sid) {
        Held h = appHeld(sid);
        int why = !runningQ() ? x2.Refusal.why_not_running
            : h == null ? x2.Refusal.why_unknown
            : h.syncOwed ? x2.Refusal.why_in_use
            : !h.writeRole ? x2.Refusal.why_read_only
            : h.closeOwed || closeOutQ(h) ? x2.Refusal.why_not_open : 0;
        x2.Refusal ret = null;
        if (why != 0) {
            ret = refuse(why, 0);
        } else {
            h.syncOwed = true;
            if (phase == PH_READY && h.writeOn) {
                sendSync(h);
            }
        }
        return ret;
    }

    // CloseStream (CloseStream): close the held stream SID outright, for every
    // open that holds it.  The close goes out now when the stream is open on
    // the connection and no reopen of it is out, and once it opens again
    // otherwise.  It waits behind the app's owed sync of the stream while that
    // sync waits for the write role (syncWaitQ), so the gateway reads the two
    // in the order the app made them.  It is owed until the gateway answers
    // userreq, which the app hears as one UAClosedMsg.
    public x2.Refusal closeStream(long sid) {
        Held h = appHeld(sid);
        int why = !runningQ() ? x2.Refusal.why_not_running : h == null ? x2.Refusal.why_unknown : h.closeOwed ? x2.Refusal.why_in_use : 0;
        x2.Refusal ret = null;
        if (why != 0) {
            ret = refuse(why, 0);
        } else {
            h.closeOwed = true;
            h.owedOut = false;
            quietOf.put(h.sid, false);
            touch(h);
            tryClose(h);
        }
        return ret;
    }

    // CloseOpen (CloseOpen): release the app's open REQUESTID.  The open's hold
    // on each of its streams goes; a stream another open holds stays held.  A
    // stream left with no holder gets a close once no open that could select
    // it is unanswered on the connection (tryClose), and the app hears its
    // answer as UAClosedMsg; one open nowhere is dropped without a close.  An
    // open the gateway has not ended stays until its end, so each stream it
    // answers meanwhile is closed in place of an UAOpenedMsg, quietly when
    // that answer alone opened the stream.
    public x2.Refusal closeOpen(x2.RequestId requestId) {
        Rid rid = Rid.of(requestId);
        Open open = opens.get(rid);
        int why = !runningQ() ? x2.Refusal.why_not_running
            : reservedQ(rid) ? x2.Refusal.why_reserved
            : open == null || open.closing ? x2.Refusal.why_unknown : 0;
        x2.Refusal ret = null;
        if (why != 0) {
            ret = refuse(why, 0);
        } else {
            count(open, -1);
            if (open.ended || !open.sent) {
                opens.remove(rid);
            } else {
                open.closing = true;
                count(open, 1);
            }
            // the app is the last to let go, so the x2cli library's next close of a
            // stream is told
            quietOf.replaceAll((k, v) -> false);
            for (Held h : new ArrayList<>(streams.values())) {
                boolean held = h.holders.remove(open);
                if (held) {
                    touch(h);
                }
                if (held && !h.heldQ()) {
                    release(h);
                }
            }
        }
        return ret;
    }

    // Send (out_WriteReserve of a raw message): send the x2 message MSG, one
    // whole amc frame, to the gateway as it is.  The x2cli library refuses it while no
    // connection is logged in, and refuses a message the x2cli library sends itself.
    public x2.Refusal send(byte[] msg) {
        int type = msg.length >= 8 ? (int)ams.MsgHeader.decode(msg, 0, 8).type : -1;
        boolean own = false;
        for (int t : OWN_TYPES) {
            own = own || t == type;
        }
        int why = !runningQ() ? x2.Refusal.why_not_running
            : own ? x2.Refusal.why_reserved
            : type < 0 || Integer.toUnsignedLong(msg.length) != ams.MsgHeader.decode(msg, 0, 8).length ? x2.Refusal.why_unknown
            : phase != PH_READY ? x2.Refusal.why_not_open : 0;
        x2.Refusal ret = null;
        if (why != 0) {
            ret = refuse(why, 0);
        } else {
            out.add(new Frame(msg.clone()));
        }
        return ret;
    }

    // AppmsgRegister: register TEXT, the canonical text of an openacr layout of
    // one of the app's messages, and return at once.  The x2cli library asks
    // the office for the layout's number once the connection is logged in,
    // and the app hears UAAppmsgMsg when the layout gets its number or a
    // refusal.  The layout must already be on /sys/schema.  Registering a
    // layout again asks nothing more, unless the office refused it: a refusal
    // can be transient, such as a timeout, or end once an operator stores the
    // layout or grants the capability, so the app asks again by registering
    // the layout again, and hears a second UAAppmsgMsg.  A layout of a type
    // number outside the app's numbers, and a second layout of a type number
    // the app registered already, are refused at once and for good, through
    // UAAppmsgMsg.  The call is refused why 1 before start and after the end,
    // and why 3 when TEXT starts with no gendb.msg row.  A publish of a registered layout's
    // message is refused why 9 until the layout has its number.
    public x2.Refusal appmsgRegister(String text) {
        lib_x2prot.Msg msg = lib_x2prot.readMsg(lib_x2prot.getOpenacrFirstRow(text));
        x2.Refusal ret = null;
        if (!runningQ()) {
            ret = refuse(x2.Refusal.why_not_running, 0);
        } else if (msg == null) {
            ret = refuse(x2.Refusal.why_unknown, 0);
        } else {
            byte[] id = lib_x2prot.getSchemaId(x2.Schemakind.openacr, msg.ctype, text);
            AppmsgReg known = null;
            for (AppmsgReg a : appmsgs) {
                known = known == null && Arrays.equals(a.id, id) ? a : known;
            }
            // a refusal of the office's is of the layout that translates its
            // number, which the library's own refusals never are
            if (known != null && known.type == 0 && !known.error.isEmpty() && appmsgLocal(known.local) == known) {
                known.error = "";
                known.refusal = "";
            }
            if (known == null) {
                AppmsgReg a = new AppmsgReg(id, msg.type, msg.ctype);
                AppmsgReg same = appmsgLocal(a.local);
                appmsgs.add(a);
                if (a.local == 0 || a.local >= x2db.Appmsg.type_first) {
                    // a number of the cluster's range reads back as the
                    // cluster's own, and 0 marks no type, so the app's numbers
                    // lie below the range
                    a.error = a.ctype + " has type " + a.local + ", outside the app's numbers 1 to " + (x2db.Appmsg.type_first - 1);
                } else if (same != null) {
                    // the library maps each of the app's numbers to one cluster
                    // number, so a second layout of the number is refused, and
                    // the first one keeps translating
                    a.error = same.ctype + " registered type " + a.local + " already, under layout "
                        + lib_x2prot.schemaIdText(same.id);
                }
                if (!a.error.isEmpty()) {
                    appmsgTell(a);
                }
            }
            appmsgAskDrain();
        }
        return ret;
    }

    // AppmsgClusterType: the cluster's type number of the outermost app
    // message in MSG: its own type when that is a number of the cluster's
    // range, the number the office gave it when the app registered its
    // layout, or 0 when it is neither.
    public long appmsgClusterType(byte[] msg) {
        int at = outermostAt(msg);
        long typ = headLen(msg, at) > 0 ? lib_x2prot.u32(msg, at) : 0;
        AppmsgReg a = appmsgLocal(typ);
        return typ >= x2db.Appmsg.type_first ? typ : a != null ? a.type : 0;
    }

    // ReadPause (ReadPause): the app holds the gateway's input while PAUSED is
    // set.  The loop stops reading, and the x2cli library stops counting silence.
    public x2.Refusal readPause(boolean paused) {
        x2.Refusal ret = null;
        if (phase == PH_ENDED) {
            ret = refuse(x2.Refusal.why_not_running, 0);
        } else {
            this.paused = paused;
        }
        return ret;
    }

    // The clock moved to T.  On a connection with heartbeats, a connection
    // silent for its deadline (silence) is hung up, and a beat goes out once a second.  A
    // dial that has not answered after conn_timeout is hung up and counts as a
    // failed dial.  An x2cli library waiting for a gateway's backoff dials once it
    // allows.
    private void clockTo(long t) {
        if (!clockQ) {
            startClock(t);
        }
        long gap = t - lastTick;
        now = t;
        lastTick = t;
        if (connUpQ() && hbOn) {
            if (gap > TICK_GAP || paused) {
                lastInput = now;
            }
            if (now - lastInput >= silence()) {
                out.add(HANGUP);
                lose();
                retry(x2.UAUnreachableMsg.why_lost);
            } else if (now - lastHb >= HB_EVERY) {
                lastHb = now;
                send(new x2.HbMsg());
            }
        }
        if (phase == PH_DIAL && connTimeout > 0 && now - dialAt >= connTimeout) {
            out.add(HANGUP);
            retry(x2.UAUnreachableMsg.why_timeout);
        }
        if (phase == PH_WAIT) {
            tryDial();
        }
    }

    // The first tick, at T, starts the x2cli library's clock.  Every time the x2cli library
    // stamped before it (a dial, a gateway's last dial, the last input and
    // beat) moves to T, so a dial deadline or a backoff runs from the first
    // tick after the dial, whether start came before the first tick or
    // after it.
    private void startClock(long t) {
        clockQ = true;
        now = t;
        lastTick = t;
        dialAt = t;
        lastInput = t;
        lastHb = t;
        for (int i = 0; i < ngw; i++) {
            lastDial[i] = t;
        }
    }

    // ---------------------------------------------------------------------
    // The connection.

    // Model action Dial: order the loop to dial the gateway after the one
    // dialed last, once that gateway's backoff from its own last dial allows.
    // Until then the x2cli library waits, and tick() tries again.
    private void tryDial() {
        int next = (cur + 1) % ngw;
        if (!dialedQ[next] || now - lastDial[next] >= connBackoff) {
            cur = next;
            dialedQ[cur] = true;
            lastDial[cur] = now;
            dialAt = now;
            phase = PH_DIAL;
            out.add(DIAL);
        }
    }

    // A dial or a connection failed for reason FAIL, an x2.UAUnreachableMsg.why
    // value (dial, timeout or lost): spend from the retry budget
    // (ReconnectOrExit), and dial the next gateway or end the x2cli library.  A
    // pass ends after ngw gateways, and each pass that ends spends one of
    // conn_max_retry.  Before the first
    // login, the failure that makes every gateway of the rotation fail once
    // sends UAUnreachableMsg, once; the x2cli library keeps dialing.
    private void retry(int fail) {
        phase = PH_WAIT;
        if (!loggedInQ && !unreachableQ && ++nfailed >= ngw) {
            unreachableQ = true;
            x2.UAUnreachableMsg msg = new x2.UAUnreachableMsg();
            msg.why = fail;
            emit(msg);
        }
        ntried++;
        boolean spent = false;
        if (ntried >= ngw) {
            ntried = 0;
            spent = retriesLeft == 0;
            retriesLeft = spent ? 0 : retriesLeft - 1;
        }
        if (spent) {
            end(x2.Reason.Gateway_unreachable);
        } else {
            tryDial();
        }
    }

    // Dialed: a dial finished.  On a connection that came up, the x2cli library sends
    // UGConnectMsg, asking for heartbeats and pubcredit as configured.  A dial
    // that failed spends from the budget.
    private void dialOutcome(boolean ok) {
        if (ok) {
            phase = PH_CONNECT;
            lastInput = now;
            hbOn = false;
            connHbtimeout = 0;
            x2.UGConnectMsg msg = new x2.UGConnectMsg();
            msg.heartbeat = hb ? 1 : 0;
            msg.hbtimeout = hbtimeout;
            msg.signature.signature = gen.lib_x2prot.Client_Signature.clone();
            msg.protover.major = x2.Nsversion_major;
            msg.protover.minor = x2.Nsversion_minor;
            msg.fsid.value = fsid.clone();
            msg.pubcredit = pubcredit ? 1 : 0;
            send(msg);
        } else {
            retry(x2.UAUnreachableMsg.why_dial);
        }
    }

    // Model action Lose: the connection was lost.  The app hears UADisconnectedMsg.
    // Every answer the gateway owed on the connection is gone with it: the
    // reopens, closes and syncs out, the ends to withhold, and the pubcredit
    // grants and their marks.  A reopen the gateway refused, whose end never
    // came, is settled as its end would have.  A stream nothing holds is
    // forgotten.  An open the gateway had not ended goes out again at the next
    // login, and one the app released meanwhile is dropped.  A fetch whose
    // stream the x2cli library forgot, or whose abort was out, ends with retcode 1; one
    // whose range is delivered ends with retcode 0, since its end is lost; any
    // other goes out again when its stream opens again.
    private void lose() {
        emit(new x2.UADisconnectedMsg());
        metricUp = false;
        phase = PH_WAIT;
        hbOn = false;
        for (Fetch fetch : fetches.values()) {
            fetch.out = false;
        }
        // a refusal whose end never came is settled here, the write role
        // first, each in the order the reopens went out
        for (boolean write : new boolean[] {true, false}) {
            for (Reopen re : new ArrayList<>(reopens.values())) {
                Held h = streams.get(re.sid);
                if (re.refused && re.write == write && h != null) {
                    dropRole(h, re.write, re.reason, re.text);
                }
            }
        }
        for (Held h : new ArrayList<>(streams.values())) {
            h.onConn = false;
            h.gwOpen = false;
            h.writeOn = false;
            h.readOn = false;
            h.closeOut = false;
            h.releaseOut = false;
            h.owedOut = false;
        }
        forgetIdle();
        for (Open open : new ArrayList<>(opens.values())) {
            open.answered.clear();
            count(open, -1);
            if (open.closing) {
                opens.remove(open.rid);
            } else {
                open.sent = open.sent && open.ended;
                count(open, 1);
            }
        }
        reopens.clear();
        reopenAt.clear();
        settleAll = true;
        closesOut.clear();
        syncsOut.clear();
        syncFifo.clear();
        strays.clear();
        withheld.clear();
        credits.clear();
        dropped.clear();
        for (Fetch fetch : new ArrayList<>(fetches.values())) {
            if (fetch.abortOut) {
                endFetch(fetch, 1, fetch.abortText);
            } else if (!streams.containsKey(fetch.sid)) {
                endFetch(fetch, 1, new byte[0]);
            } else if (fetch.doneQ()) {
                endFetch(fetch, 0, new byte[0]);
            }
        }
    }

    // End the x2cli library for REASON, an x2.Reason value: Success when the app
    // left, else the fault.  A connection that is up is hung up and the app
    // hears UADisconnectedMsg; a dial in flight is hung up.  Each sync still
    // owed ends, UASyncEndMsg why x2cli_ended, in the order the streams were first
    // answered.  The app hears UAEndedMsg with REASON, and the x2cli library takes no
    // more input.
    private void end(int reason) {
        if (connUpQ()) {
            out.add(HANGUP);
            emit(new x2.UADisconnectedMsg());
        } else if (phase == PH_DIAL) {
            out.add(HANGUP);
        }
        phase = PH_ENDED;
        for (Held h : streams.values()) {
            endSync(h, x2.UASyncEndMsg.why_x2cli_ended, new x2.Reason(), new byte[0], 0);
        }
        x2.UAEndedMsg msg = new x2.UAEndedMsg();
        msg.reason.value = reason;
        emit(msg);
    }

    // The gateway sent a message that names nothing outstanding, or one the
    // x2cli library consumes that does not decode.
    private void protocolError() {
        end(x2.Reason.Protocol_error);
    }

    // The connection logged in (h_auth_ok).  The retry budget is restored and
    // the app hears UAAuthOkMsg.  Then the x2cli library restates what the lost connection
    // took: every open the gateway had not ended goes out under the app's id,
    // in the order the app made them (OpenSendDrain).  Then each held stream
    // is opened again by its resolved name, in the order the streams were
    // first answered (SendReopen): one reopen per role something holds it
    // through, an open or the owed close, the write role first, unless an
    // open the login resent may answer it in that role.  A role nothing holds
    // lapses here.
    private void login(byte[] user) {
        phase = PH_READY;
        ntried = 0;
        retriesLeft = connMaxRetry;
        loggedInQ = true;
        x2.UAAuthOkMsg ok = new x2.UAAuthOkMsg();
        ok.acklevel = connectAnswer.acklevel;
        ok.hbtimeout = connectAnswer.hbtimeout;
        ok.user = user;
        ok.clustername = connectAnswer.clustername;
        emit(ok);
        for (Open open : new ArrayList<>(opens.values())) {
            if (!open.ended && !open.sent) {
                sendOpen(open);
            }
        }
        // a resent open of a role may answer a stream again in that role
        boolean[] covered = new boolean[2];
        for (Open o : opens.values()) {
            covered[o.writeQ() ? 1 : 0] = covered[o.writeQ() ? 1 : 0] || !o.ended;
        }
        for (Held h : new ArrayList<>(streams.values())) {
            for (boolean write : new boolean[] {true, false}) {
                // a role nothing holds the stream through lapses here
                if (h.roleQ(write) && !h.holdsQ(write)) {
                    lapse(h, write);
                }
                if (h.holdsQ(write) && !covered[write ? 1 : 0]) {
                    sendReopen(h, write);
                }
            }
        }
        forgetIdle();
        settleAll = true;
        // the layouts the app registered are asked for now, again when an ask
        // went with a lost connection
        appmsgLogin();
        metricRestate();
    }

    // Forget each stream that the x2cli library no longer has any part in: a stream
    // with no holder, no role that the x2cli library holds, and no open, reopen or
    // close out that could open it again.  A fetch on it that is not out ends
    // with retcode 1.
    private void forgetIdle() {
        boolean pending = nKept > 0;
        for (Held h : new ArrayList<>(streams.values())) {
            boolean idle = !h.heldQ() && !h.writeRole && !h.readRole && !h.closeOut && !reopenOutQ(h.sid);
            if (idle && !pending) {
                forget(h);
            }
        }
    }

    // Send OPEN's request as the app made it, under the app's id.
    private void sendOpen(Open open) {
        count(open, -1);
        open.sent = true;
        count(open, 1);
        sendOpenStream(open.rid, open.mode, open.replica, open.name);
    }

    // Send a literal open of H's resolved name that restores one role, under a
    // new id of the x2cli library's: the write role (WRITE) in the mode and replica of
    // the first write holder, or of the last write open answered when only the
    // owed close holds it, or the read role in read mode.  Its answer reaches
    // the app under the first open that holds the role then, and its end is
    // withheld.
    private void sendReopen(Held h, boolean write) {
        Open first = h.holder(write);
        Reopen r = new Reopen();
        r.sid = h.sid;
        r.write = write;
        Rid rid = cliRid();
        reopens.put(rid, r);
        reopenAt.computeIfAbsent(r.sid, k -> new int[2])[write ? 1 : 0]++;
        int mode = !write ? x2.Openmode.read : first != null ? first.mode : h.wmode;
        int replica = first != null ? first.replica : write ? h.wreplica : 0;
        sendOpenStream(rid, mode, replica, h.name);
    }

    // Send UGOpenStreamMsg: open NAME in MODE with REPLICA under RID.  A
    // replica of 0 goes out as 'A', the tag x2gw gives an open that names
    // none, so an append open without one meets an 'A' writer as the same
    // replica and preempts it.
    private void sendOpenStream(Rid rid, int mode, int replica, byte[] name) {
        x2.UGOpenStreamMsg msg = new x2.UGOpenStreamMsg();
        msg.request_id = rid.wire();
        msg.mode.value = mode;
        msg.replica = replica == 0 ? 'A' : replica;
        msg.name = name;
        send(msg);
    }

    // Send FETCH from its position consumed to the end of its range.
    private void sendFetch(Fetch fetch) {
        fetch.out = true;
        x2.UGFetchMsg msg = new x2.UGFetchMsg();
        msg.request_id = fetch.rid.wire();
        msg.stream_id.value = fetch.sid;
        msg.beg_seq = fetch.rnext;
        msg.end_seq = fetch.end;
        msg.flags.value = fetch.flags;
        send(msg);
    }

    // Send the owed sync of H under its write handle.
    private void sendSync(Held h) {
        inc(syncsOut, stripLane(h.sid));
        syncFifo.add(stripLane(h.sid));
        x2.UGSyncMsg msg = new x2.UGSyncMsg();
        msg.stream_id.value = h.handle;
        send(msg);
    }

    // Send a close of the stream whose write handle is HANDLE, under a new id
    // of the x2cli library's.  The gateway answers it with GUCloseStreamMsg userreq,
    // which the app hears when TOLD and which is only counted otherwise.
    private void sendClose(long handle, boolean told) {
        closesOut.computeIfAbsent(stripLane(handle), k -> new java.util.ArrayDeque<>()).add(told);
        x2.UGCloseStreamMsg msg = new x2.UGCloseStreamMsg();
        msg.request_id = cliRid().wire();
        msg.stream_id.value = handle;
        send(msg);
    }

    // The next request id of the x2cli library's own.
    private Rid cliRid() {
        return new Rid(procId, nextCliId++);
    }

    // ---------------------------------------------------------------------
    // Gateway frames.

    // Take the gateway frame F of type TYPE.  Any frame counts as input for the
    // silence count.  A message the x2cli library does not consume reaches the app as
    // UAGwMsg, as the gateway sent it.
    private void gwIn(int type, byte[] f) {
        lastInput = now;
        switch (type) {
        case x2.GUConnectMsg.TYPE:
            if (phase == PH_CONNECT) {
                cConnect(x2.GUConnectMsg.decode(f, 0, f.length));
            } else {
                // a connect answer outside the handshake answers nothing
                protocolError();
            }
            break;
        case x2.GUAuthMsg.TYPE:
            if (phase == PH_AUTH) {
                cAuth(x2.GUAuthMsg.decode(f, 0, f.length));
            } else {
                protocolError();
            }
            break;
        case x2.HbMsg.TYPE:
            break;
        case x2.GUErrorMsg.TYPE:
            cError(x2.GUErrorMsg.decode(f, 0, f.length));
            break;
        case x2.GUOpenStreamResponseMsg.TYPE:
            cOpenResp(x2.GUOpenStreamResponseMsg.decode(f, 0, f.length));
            break;
        case x2.GUEndRequestMsg.TYPE:
            cEnd(x2.GUEndRequestMsg.decode(f, 0, f.length), f);
            break;
        case x2.GUCloseStreamMsg.TYPE:
            cClose(x2.GUCloseStreamMsg.decode(f, 0, f.length));
            break;
        case x2.GUAckMsg.TYPE:
            cAck(x2.GUAckMsg.decode(f, 0, f.length));
            break;
        case x2.GUSyncMsg.TYPE:
            cSync(x2.GUSyncMsg.decode(f, 0, f.length));
            break;
        case x2.GUPubcreditMsg.TYPE:
            cPubcredit(x2.GUPubcreditMsg.decode(f, 0, f.length));
            break;
        case x2.Txnmsg.TYPE: {
            // a record reaches the app with the app's own type numbers
            byte[] own = appmsgInTxn(f);
            cTxn(x2.Txnmsg.decode(own, 0, own.length), own);
            break;
        }
        case x2.GUCmdOutputMsg.TYPE:
            // the output of an appmsg ask is the library's; any other command's
            // is the app's
            if (!appmsgOutputFrame(f)) {
                emitGwMsg(f);
            }
            break;
        case x2.GUQueryRecMsg.TYPE:
            // an answer to a query reaches the app with the app's numbers
            emitGwMsg(appmsgInQuery(f));
            break;
        case x2.GapMsg.TYPE:
            cGap(x2.GapMsg.decode(f, 0, f.length));
            break;
        default:
            emitGwMsg(f);
            break;
        }
    }

    // UAGwMsg: the gateway frame F, which the x2cli library does not consume.
    private void emitGwMsg(byte[] f) {
        x2.UAGwMsg msg = new x2.UAGwMsg();
        msg.msg = f;
        emit(msg);
    }

    // Model action CConnect: the gateway answered the connect.  A zero fsid is
    // locked to the first answer's (LockFsid), and another fsid ends the
    // x2cli.  The gateway judged this client's protocol version before it answered, so
    // the answer is the acceptance.  An answer that names a cluster other than env,
    // the cluster the operator meant, ends the x2cli (Unauthorized) before any login
    // goes out, so the token stays here (cluster_mismatch in lib_x2cli's
    // In_GUConnectMsg), and mismatch returns the name it gave.  Otherwise the login
    // goes out: a bearer token when one is configured, else empty credentials.
    private void cConnect(x2.GUConnectMsg c) {
        if (Arrays.equals(fsid, new byte[16])) {
            fsid = c.fsid.value.clone();
        }
        String clustername = new String(c.clustername, StandardCharsets.UTF_8);
        if (!Arrays.equals(c.fsid.value, fsid)) {
            end(x2.Reason.Bad_filesystem);
        } else if (!env.isEmpty() && !env.equals(clustername)) {
            announced = clustername;
            end(x2.Reason.Unauthorized);
        } else {
            connectAnswer = c;
            connHbtimeout = c.hbtimeout;
            hbOn = hb && c.heartbeat != 0;
            lastHb = now;
            phase = PH_AUTH;
            boolean bearer = token.length > 0;
            x2.UGAuthMsg msg = new x2.UGAuthMsg();
            msg.status.value = x2.AuthStatus.success;
            msg.mechanism = bearer ? "OAUTHBEARER".getBytes(StandardCharsets.US_ASCII) : new byte[0];
            msg.data = bearer
                ? ("n,,\u0001auth=Bearer " + new String(token, StandardCharsets.UTF_8) + "\u0001\u0001").getBytes(StandardCharsets.UTF_8)
                : new byte[0];
            send(msg);
        }
    }

    // The silence after which the x2cli library hangs up the connection, in
    // ns: the deadline the gateway granted at connect, and SILENCE before the
    // connect answer or when it grants 0.
    long silence() {
        return connHbtimeout != 0 ? connHbtimeout * 1_000_000_000L : SILENCE;
    }

    // Model action CAuth: the gateway answered the login.  Success logs the
    // connection in.  Unavailable, a valid credential the cluster admits no
    // login for now, is a lost connection, which dials again within the retry
    // budget.  Any other refusal ends the x2cli library.
    private void cAuth(x2.GUAuthMsg a) {
        if (a.status.value == x2.AuthStatus.success) {
            login(a.username);
        } else if (a.status.value == x2.AuthStatus.unavailable) {
            out.add(HANGUP);
            lose();
            retry(x2.UAUnreachableMsg.why_lost);
        } else {
            end(x2.Reason.Unauthorized);
        }
    }

    // Model action CError: the gateway reported an error, which the app hears
    // as UAGwErrorMsg, every one.  A refused connect ends the x2cli library after it.
    // An error under a reopen's id reaches the app under the open's id, naming
    // the stream; the stream is dropped at the reopen's end.  One that says the
    // reopen timed out reaches nobody, and the reopen's end reopens the role.
    // An error under a fetch's id ends the fetch, alone, and when its abort is out the abort's
    // answer that follows is withheld.  Any other error, under the default id or an id the
    // x2cli library holds nothing under, is reported as it came.
    private void cError(x2.GUErrorMsg e) {
        Rid rid = Rid.of(e.request_id);
        int reason = e.reason.value;
        Reopen re = reopens.get(rid);
        Fetch fetch = rid.defaultQ() ? null : fetches.get(rid);
        if (re != null && reason == x2.Reason.Request_timeout) {
            // the reopen timed out, as one does while a restarted cluster's
            // partitions are still opening: the role stays, the app hears
            // nothing, and the reopen's end reopens the role again
            re.heard = true;
        } else if (re != null) {
            reopenRefused(re, e);
        } else if (fetch == null && dropped.containsKey(rid)) {
            // an error of a fetch the x2cli library aborted is its own end, and reaches
            // nobody
            dropped.put(rid, true);
        } else if (rid.defaultQ() && phase == PH_READY && !syncFifo.isEmpty()) {
            syncRefused(e);
        } else if (rid.proc() == procId && metricIdQ(rid.value())) {
            // a refusal of a metric definition, live or retired: the app hears it under
            // the definition's id, and it ends neither the client nor a checkpoint
            emitGwError(rid, SID_NONE, e);
        } else if (cliIdQ(rid)) {
            emitGwError(new Rid(0, 1), SID_NONE, e);
        } else if (opens.containsKey(rid) && opens.get(rid).closing) {
            // a refusal of an open the app released reaches nobody
        } else {
            emitGwError(rid, SID_NONE, e);
        }
        if (phase == PH_CONNECT && reason == x2.Reason.Bad_signature) {
            end(x2.Reason.Bad_signature);
        } else if (phase == PH_CONNECT && reason == x2.Reason.Bad_filesystem) {
            end(x2.Reason.Bad_filesystem);
        } else if (fetch != null) {
            // the error ends the fetch, and the answer of an abort that is
            // out follows it, which reaches nobody
            fetches.remove(rid);
            if (fetch.abortOut) {
                inc(withheld, rid);
            }
        }
    }

    // The reopen RE was refused by E.  Every holder of the reopen's role hears
    // it, naming the stream: each write open as UAWriteEndMsg why refused, each read
    // open as UAGwErrorMsg under its own id, and the owed close as UAGwErrorMsg
    // under the default id.  The role and those holds are dropped when the
    // reopen's end arrives, or at the loss when it never does, and a refused
    // write role then ends the owed sync with the refusal's reason and text.
    private void reopenRefused(Reopen re, x2.GUErrorMsg e) {
        Held h = streams.get(re.sid);
        re.heard = true;
        re.refused = true;
        re.reason = e.reason;
        re.text = e.text;
        if (h != null) {
            for (Open o : h.holders) {
                if (o.writeQ() == re.write && re.write) {
                    emitWriteEnd(o.rid, re.sid, x2.UAWriteEndMsg.why_refused, new x2.Closereason(), e.reason, e.text);
                } else if (o.writeQ() == re.write) {
                    emitGwError(o.rid, re.sid, e);
                }
            }
            if (h.closeOwed && h.roleQ(re.write)) {
                emitGwError(new Rid(0, 1), re.sid, e);
            }
        }
    }

    // A GUErrorMsg under the default id while syncs are out refuses one of
    // them.  It is spent on the oldest stray first, a sync whose write role
    // ended or whose stream the x2cli library forgot, and reaches nobody.  With no stray
    // out it refuses the oldest owed sync, which ends, UASyncEndMsg why refused with
    // the gateway's reason and text, so the app may sync again.
    private void syncRefused(x2.GUErrorMsg e) {
        Long stray = null;
        for (Long sid : syncFifo) {
            stray = stray == null && strays.getOrDefault(sid, 0) > 0 ? sid : stray;
        }
        long sid = stray != null ? stray : syncFifo.peek();
        syncFifo.removeFirstOccurrence(sid);
        dec(syncsOut, sid);
        Held h = streams.get(sid);
        if (stray != null) {
            dec(strays, sid);
        } else if (h != null) {
            endSync(h, x2.UASyncEndMsg.why_refused, e.reason, e.text, 0);
        }
    }

    // H lost its write role (WRITE) or its read role: the role goes, and so do
    // the holds through it, the opens' and the owed close's.  A lost write role
    // takes the write handle and the owed sync with it.  A lost read role with
    // no read holder left takes the fetch: it is aborted on the gateway and
    // ends to the app with retcode 1.  The stream stays held for the other
    // role.  When nothing holds it any more, an owed close that held nothing
    // else is complete, and the stream is closed on the gateway or forgotten
    // (tryClose).
    private void dropRole(Held h, boolean write) {
        dropRole(h, write, new x2.Reason(), new byte[0]);
    }

    // dropRole, for a lost write role whose owed sync ends with REASON and
    // TEXT: a refused reopen's.
    private void dropRole(Held h, boolean write, x2.Reason reason, byte[] text) {
        touch(h);
        for (Open o : new ArrayList<>(h.holders)) {
            if (o.writeQ() == write) {
                h.holders.remove(o);
            }
        }
        lapse(h, write, reason, text);
        if (!write) {
            for (Fetch fetch : new ArrayList<>(fetches.values())) {
                if (fetch.sid == h.sid && !h.holdsQ(false)) {
                    dropFetch(fetch);
                }
            }
        }
        // the gateway let go last, so the x2cli library's next close of it is quiet
        quietOf.put(h.sid, true);
        if (!h.heldQ()) {
            h.closeOwed = false;
            h.owedOut = false;
            tryClose(h);
        }
    }

    // Take the role WRITE, or the read role, off H with what only it carries.
    private void lapse(Held h, boolean write) {
        lapse(h, write, new x2.Reason(), new byte[0]);
    }

    // lapse, with the REASON and TEXT the owed sync's end carries when the
    // write role goes.
    private void lapse(Held h, boolean write, x2.Reason reason, byte[] text) {
        touch(h);
        if (write) {
            dropWrite(h, reason, text);
        } else {
            h.readRole = false;
            h.readOn = false;
        }
    }

    // Take the write role off H, with what only the write role carries: the
    // write handle, the owed sync and the pubcredit mark.  The sync ends,
    // UASyncEndMsg why role_ended, with REASON and TEXT.
    private void dropWrite(Held h, x2.Reason reason, byte[] text) {
        h.writeRole = false;
        h.writeOn = false;
        dropSync(h, reason, text);
        h.handle = h.sid;
        for (Credit c : credits.values()) {
            c.marks.remove(h.sid);
        }
    }

    // End H's owed sync with its write role: the app hears UASyncEndMsg why role_ended
    // with REASON and TEXT.  One that is out has an answer or a refusal coming
    // that reaches nobody, so it stays counted as a stray.
    private void dropSync(Held h, x2.Reason reason, byte[] text) {
        long key = stripLane(h.sid);
        boolean out = syncsOut.getOrDefault(key, 0) > strays.getOrDefault(key, 0);
        if (h.syncOwed && out) {
            inc(strays, key);
        }
        endSync(h, x2.UASyncEndMsg.why_role_ended, reason, text, 0);
    }

    // End H's owed sync, when it has one: the app hears UASyncEndMsg for WHY,
    // with the stream's EOF when answered and the gateway's REASON and TEXT.
    private void endSync(Held h, int why, x2.Reason reason, byte[] text, long eof) {
        if (h.syncOwed) {
            h.syncOwed = false;
            x2.UASyncEndMsg msg = new x2.UASyncEndMsg();
            msg.stream_id.value = h.sid;
            msg.eof = eof;
            msg.why = why;
            msg.reason = reason;
            msg.text = text;
            emit(msg);
        }
    }

    // Model action COpenResp: an open answered one stream.  An answer under an
    // id the x2cli library holds no open or reopen for breaks the protocol.
    private void cOpenResp(x2.GUOpenStreamResponseMsg o) {
        Rid rid = Rid.of(o.request_id);
        Open open = opens.get(rid);
        Reopen re = reopens.get(rid);
        if (open != null && open.sent && !open.ended) {
            openAnswered(open, o);
        } else if (re != null) {
            reopenAnswered(re, o);
        } else {
            protocolError();
        }
        Held h = streams.get(open != null ? openedSid(o.stream_id.value) : re != null ? re.sid : SID_NONE);
        if (h != null) {
            touch(h);
        }
    }

    // The app's OPEN answered the stream in O.  OPEN takes a hold on the
    // stream, which becomes held if nothing held it, and the app hears
    // UAOpenedMsg under OPEN's id.  An open the app released takes no hold and
    // sends no UAOpenedMsg.  A stream it answers that nothing holds is closed;
    // one still held gets the role opened on the connection when the role has
    // not lapsed, and grants nothing when it has.  The close of a stream that
    // only the released open's answer opened is quiet, since the app never
    // held it.
    private void openAnswered(Open open, x2.GUOpenStreamResponseMsg o) {
        long sid = openedSid(o.stream_id.value);
        Held h = streams.get(sid);
        if (h == null) {
            h = new Held();
            h.sid = sid;
            h.handle = sid;
            h.ord = ++nstream;
            streams.put(sid, h);
            if (open.closing) {
                quietOf.put(sid, true);
            }
        }
        open.answered.add(sid);
        if (!open.closing) {
            // an open that held the stream before is answered again after a
            // lost connection: the app hears a reopen
            boolean reopen = !h.holders.add(open);
            if (open.writeQ()) {
                h.wmode = open.mode;
                h.wreplica = open.replica;
            }
            streamOpened(h, o, open.writeQ(), open.rid, reopen);
        } else if (h.roleQ(open.writeQ())) {
            streamOpened(h, o, open.writeQ(), null, false);
        } else {
            unheldAnswer(h, o);
        }
    }

    // The reopen RE answered its stream in its role.  The app hears UAOpenedMsg
    // under the first open that still holds the stream through that role.
    // When only the owed close holds the role, the answer opens it and tells
    // the app nothing.  When nothing holds it, the answer grants nothing, and
    // the role lapses at the reopen's end (reconcile).  A stream the x2cli library
    // forgot while the reopen was out is closed, and so is one nothing holds
    // any more (tryClose).
    private void reopenAnswered(Reopen re, x2.GUOpenStreamResponseMsg o) {
        re.answered = true;
        Held h = streams.get(re.sid);
        Open first = h != null ? h.holder(re.write) : null;
        if (h == null) {
            h = new Held();
            h.sid = re.sid;
            h.handle = re.sid;
            h.ord = ++nstream;
            streams.put(h.sid, h);
        }
        if (first != null) {
            streamOpened(h, o, re.write, first.rid, true);
        } else if (h.holdsQ(re.write)) {
            streamOpened(h, o, re.write, null, true);
        } else {
            unheldAnswer(h, o);
        }
    }

    // An answer O that grants nothing: the gateway holds H open on the
    // connection, and the x2cli library closes it at an open's or a reopen's end when
    // nothing holds it then (tryClose); the answer itself closes nothing.
    private void unheldAnswer(Held h, x2.GUOpenStreamResponseMsg o) {
        if (!h.writeOn) {
            h.handle = o.stream_id.value;
        }
        gwOpened(h);
        if (h.closeOwed) {
            tryClose(h);
        }
    }

    // An answer for H arrived on the connection.  The first one marks the
    // gateway as holding H open there, and sends the fetch (reread), whichever
    // role the answer is for.
    private void gwOpened(Held h) {
        if (!h.gwOpen) {
            h.gwOpen = true;
            reread(h);
        }
    }

    // Send the fetch of H from the position consumed when its range is not
    // done (StreamReread), once the gateway holds H open on the connection and
    // no reopen of its read role is out: that reopen's end sends it, or ends it
    // with retcode 1 when refused.
    private void reread(Held h) {
        int[] r = reopenAt.get(h.sid);
        if (h.gwOpen && (r == null || r[0] == 0)) {
            for (Fetch fetch : fetches.values()) {
                if (fetch.sid == h.sid && !fetch.out && !fetch.doneQ()) {
                    sendFetch(fetch);
                }
            }
        }
    }

    // The stream H answered on this connection with O, in the write role
    // (WRITE) or the read role, under the app's open RID (null for none), a
    // REOPEN when the open held H before.  A write answer sets the write
    // handle, and the write role's next position, the answer's eof, when it
    // grants the role: an answer for a write role already open on the
    // connection may come from an eof query that misses records sent since,
    // so it leaves the next position alone.  A read answer leaves both.  The first
    // answer that opens the stream on the connection, in either role, sends
    // its fetch from the position consumed when the range is not done
    // (StreamReread), and the write role's first answer sends
    // the owed sync (lib_x2cli's resend of Sync).  Then an owed close, or the
    // close of a stream nobody holds, goes out when nothing blocks it
    // (tryClose).  A read answer that comes first leaves the owed sync waiting
    // for the write answer, and the owed close waits with it (syncWaitQ), so
    // the write answer sends the sync and then the close.  All of these go
    // ahead of the UAOpenedMsg, which carries WRITE so the app learns the
    // answer's role from it.
    private void streamOpened(Held h, x2.GUOpenStreamResponseMsg o, boolean write, Rid rid, boolean reopen) {
        gwOpened(h);
        boolean writeAgain = write && !h.writeOn;
        if (writeAgain) {
            h.next = o.end_seq;
        }
        if (write || !h.writeOn) {
            h.handle = o.stream_id.value;
        }
        h.writeOn = h.writeOn || write;
        // x2gw grants the read role with every open, so a write answer
        // opens the read role too
        h.writeRole = h.writeRole || write;
        h.readRole = true;
        h.readOn = true;
        h.name = o.name;
        h.onConn = true;
        if (writeAgain && h.syncOwed) {
            sendSync(h);
        }
        if (h.closeOwed) {
            tryClose(h);
        }
        if (rid != null) {
            x2.UAOpenedMsg msg = new x2.UAOpenedMsg();
            msg.request_id = rid.wire();
            msg.stream_id.value = h.sid;
            msg.eof = o.end_seq;
            msg.beg_seq = o.beg_seq;
            msg.part_beg_seq = o.part_beg_seq;
            msg.single = o.single;
            msg.reopen = reopen;
            msg.write = write;
            msg.name = o.name;
            emit(msg);
        }
    }

    // The app released the last hold on H: the stream is closed on the
    // gateway or forgotten once nothing out could answer it (tryClose).
    private void release(Held h) {
        tryClose(h);
    }

    // Act on H's close.  An owed close goes out when the gateway holds the
    // stream open on the connection, and otherwise with the stream's first
    // answer after login; while the app's owed sync waits for the write role
    // (syncWaitQ) it goes out behind the sync, whichever role answers first.
    // A stream nothing holds, once no open or reopen out
    // could answer it, the released ones counted, is closed when the gateway
    // holds it open on the connection, whatever roles the x2cli library holds, and is
    // forgotten without a close otherwise.  One close is out at a time.  The
    // ends and answers of the opens out try again.
    private void tryClose(Held h) {
        touch(h);
        settleClose(h);
    }

    // tryClose, inside a settle, which lists H when an open or a reopen out
    // blocks its release (wait).
    private void settleClose(Held h) {
        boolean release = !h.heldQ();
        boolean blocked = reopenOutQ(h.sid) || release && nLive > 0;
        if (release && blocked && !h.closeOwed) {
            wait(h);
        }
        if (h.closeOwed && !h.owedOut && phase == PH_READY && h.gwOpen && !h.syncWaitQ()) {
            // the app's close goes out whatever close of the x2cli library's is out.
            // It answers every act of the app's on the stream before it, so
            // a close the x2cli library sends of the stream later, which a late
            // answer opened again, is quiet until the app acts again
            h.owedOut = true;
            h.closeOut = true;
            sendClose(h.handle, true);
            quietOf.put(h.sid, true);
        } else if (release && !blocked && !h.closeOwed && !h.closeOut && phase == PH_READY && h.gwOpen) {
            // the app hears the x2cli library's close when it removed the last hold
            // itself; after a gateway close or a refused reopen removed it the
            // close is quiet
            h.closeOut = true;
            h.releaseOut = true;
            sendClose(h.handle, !quietOf.getOrDefault(h.sid, false));
        }
        if (release && !blocked && !h.closeOwed) {
            // the stream is let go: its roles go with it, and one the gateway
            // does not hold open is forgotten
            lapse(h, true);
            lapse(h, false);
            if (!h.closeOut && !h.gwOpen) {
                forget(h);
            }
        }
    }

    // TRUE when a reopen of stream SID is out on the connection, answered or
    // not: its end settles the stream's roles, so a close of the stream waits
    // for it.
    private boolean reopenOutQ(long sid) {
        int[] r = reopenAt.get(sid);
        return r != null && r[0] + r[1] > 0;
    }

    // TRUE when an open sent and not ended, or a reopen of stream SID, could
    // answer it in the write role (WRITE) or the read role.
    private boolean pendingQ(long sid, boolean write) {
        int[] r = reopenAt.get(sid);
        return nSent[write ? 1 : 0] > 0 || r != null && r[write ? 1 : 0] > 0;
    }

    // Add (D 1) or take away (D -1) OPEN's part in the counts of the opens:
    // around every change of its sent, ended or closing mark, and as it joins
    // or leaves the opens.  A count that falls to 0 lets the streams waiting
    // on it settle (drain).
    private void count(Open open, int d) {
        if (open.sent && !open.ended) {
            nSent[open.writeQ() ? 1 : 0] += d;
            drain = drain || nSent[open.writeQ() ? 1 : 0] == 0;
        }
        if (!open.ended) {
            nLive += d;
            drain = drain || nLive == 0;
        }
        if (!open.ended && !open.closing) {
            nKept += d;
        }
    }

    // List H for the next settle: its holds, its roles or its answers changed.
    private void touch(Held h) {
        if (!h.touchedQ) {
            h.touchedQ = true;
            touched.add(h);
        }
    }

    // List H as waiting for an open or a reopen out to end before a settle
    // acts on it.
    private void wait(Held h) {
        if (!h.waitingQ) {
            h.waitingQ = true;
            waiting.add(h);
        }
    }

    // Settle the streams that may be due it at the end of the app's open:
    // every stream after the connection changed (settleAll); otherwise those
    // touched since the last settle, and those waiting when a count of the
    // opens fell to 0, in the order the streams were first answered, as a
    // settle of every stream would.  No other stream's holds, roles or
    // answerers changed, so a settle of it would do nothing.
    private void settleTouched() {
        if (settleAll) {
            settleEvery();
            return;
        }
        List<Held> todo = new ArrayList<>(touched);
        if (drain) {
            todo.addAll(waiting);
            for (Held h : waiting) {
                h.waitingQ = false;
            }
            waiting.clear();
            drain = false;
        }
        for (Held h : touched) {
            h.touchedQ = false;
        }
        touched.clear();
        todo.removeIf(h -> streams.get(h.sid) != h);
        todo.sort((a, b) -> Long.compare(a.ord, b.ord));
        List<Held> uniq = new ArrayList<>();
        for (Held h : todo) {
            if (uniq.isEmpty() || uniq.get(uniq.size() - 1) != h) {
                uniq.add(h);
            }
        }
        for (Held h : uniq) {
            for (boolean write : new boolean[] {true, false}) {
                settleRole(h, write, pendingQ(h.sid, write));
            }
        }
        for (Held h : uniq) {
            if (streams.get(h.sid) == h) {
                settleClose(h);
            }
        }
    }

    // Settle every stream (reconcile, tryCloseAll), which lists anew the
    // streams left waiting.
    private void settleEvery() {
        for (Held h : touched) {
            h.touchedQ = false;
        }
        touched.clear();
        for (Held h : waiting) {
            h.waitingQ = false;
        }
        waiting.clear();
        drain = false;
        settleAll = false;
        reconcile();
        tryCloseAll();
    }

    // GwReconcile and ReopenHold, at the end of every open or reopen: for each
    // role of a stream that is not open on the connection, once no open or
    // reopen out could answer it (the released opens counted), the role is
    // reopened when something holds the stream through it, an open or the
    // owed close, and lapses when nothing does.  At login the x2cli library sends no
    // reopen for a role that a resent open holds, since the open is expected
    // to answer the stream again; the gateway may end the open without
    // answering it, and the stream would then stay held with the role shut on
    // the connection.
    private void reconcile() {
        for (Held h : new ArrayList<>(streams.values())) {
            for (boolean write : new boolean[] {true, false}) {
                settleRole(h, write, pendingQ(h.sid, write));
            }
        }
    }

    // Reopen or lapse the write role (WRITE) or the read role of H, given
    // whether an open sent and not ended, or a reopen, could answer it
    // (PENDING): a role open on the connection or one something could answer
    // waits; a role something holds is reopened; a role nothing holds lapses.
    private void settleRole(Held h, boolean write, boolean pending) {
        boolean on = write ? h.writeOn : h.readOn;
        if (!on && pending && (h.holdsQ(write) || h.roleQ(write))) {
            wait(h);
        }
        if (phase == PH_READY && h.holdsQ(write) && !on && !pending) {
            sendReopen(h, write);
        } else if (h.roleQ(write) && !h.holdsQ(write) && !on && !pending) {
            lapse(h, write);
        }
    }

    // Settle H alone, the stream a reopen's end changed: the end removes that
    // reopen and the role it refused, and touches no other stream's opens,
    // reopens or holders, so the other streams are as the last settle left
    // them.  After a reconnect every held stream has a reopen out, and settling
    // them all at each end would cost the square of the streams held, of which
    // this is the one term that changed.
    private void settleStream(Held h) {
        for (boolean write : new boolean[] {true, false}) {
            settleRole(h, write, pendingQ(h.sid, write));
        }
        if (streams.get(h.sid) == h) {
            settleClose(h);
        }
    }

    // Try the close of every stream, after an open or a reopen ended.
    private void tryCloseAll() {
        for (Held h : new ArrayList<>(streams.values())) {
            settleClose(h);
        }
    }

    // Model action CEnd: a request ended.  An end the x2cli library owes nobody (an
    // abort's answer that crossed its fetch's own end) is withheld.  A reopen's
    // end is withheld too, and a reopen that answered no stream drops its
    // stream (FOpenstream.refused).  The end of the app's open completes it
    // with UAOpenEndMsg, unless the app closed it.  The end of a fetch ends it
    // with UAFetchEndMsg.  Any other end, of a query, a command or a watch the
    // app sent, reaches the app as UAGwMsg; F is the frame as it came.
    private void cEnd(x2.GUEndRequestMsg e, byte[] f) {
        Rid rid = Rid.of(e.request_id);
        Reopen re = reopens.get(rid);
        Open open = opens.get(rid);
        Fetch fetch = rid.defaultQ() ? null : fetches.get(rid);
        if (appmsgEnd(rid)) {
            // the end of an appmsg ask is the library's
        } else if (metricEnd(rid)) {
            // the answer to the metric settle request reaches the app as every end does
            emitGwMsg(f);
        } else if (withheld.getOrDefault(rid, 0) > 0) {
            dec(withheld, rid);
        } else if (fetch == null && dropped.containsKey(rid)) {
            // the ends of a fetch the x2cli library aborted reach nobody: its own end
            // (retcode 0) comes ahead of the abort's answer, and retcode 1 is
            // the abort ending it, after which nothing follows
            if (e.retcode == 1 || dropped.get(rid)) {
                dropped.remove(rid);
            } else {
                dropped.put(rid, true);
            }
        } else if (re != null) {
            reopens.remove(rid);
            reopenAt.get(re.sid)[re.write ? 1 : 0]--;
            Held h = streams.get(re.sid);
            if (!re.answered && !re.heard && h != null) {
                // an end with no answer and no error is a refusal: reopening
                // again would loop while the gateway answers with nothing
                x2.GUErrorMsg why = new x2.GUErrorMsg();
                why.request_id = e.request_id;
                why.reason.value = x2.Reason.Bad_stream_name;
                why.text = e.text;
                reopenRefused(re, why);
            }
            // a refused reopen drops its role at its end, answered or not: its
            // holders heard the role end with the refusal.  A refused write
            // reopen drops the owed sync, and the owed close that waited behind
            // that sync (syncWaitQ) goes out in the settle below
            if (re.refused && h != null) {
                dropRole(h, re.write, re.reason, re.text);
            }
            // the fetch waits for the read reopen's end
            if (h != null && streams.get(h.sid) == h) {
                reread(h);
            }
            // the last reopen's end settles every stream, which picks up what
            // anything else left to settle; an earlier one settles its own
            if (reopens.isEmpty()) {
                settleEvery();
            } else if (h != null && streams.get(h.sid) == h) {
                settleStream(h);
            }
        } else if (open != null && open.sent && !open.ended) {
            count(open, -1);
            open.ended = true;
            count(open, 1);
            if (open.closing) {
                count(open, -1);
                opens.remove(rid);
            } else {
                x2.UAOpenEndMsg msg = new x2.UAOpenEndMsg();
                msg.request_id = rid.wire();
                msg.retcode = e.retcode;
                msg.text = e.text;
                emit(msg);
            }
            for (long sid : open.answered) {
                Held h = streams.get(sid);
                if (h != null) {
                    touch(h);
                }
            }
            settleTouched();
        } else if (fetch != null) {
            if (fetch.abortOut && e.retcode == 0) {
                // the fetch's own end crossed the abort, whose end follows
                inc(withheld, rid);
            }
            endFetch(fetch, e.retcode, e.text);
        } else {
            x2.UAGwMsg msg = new x2.UAGwMsg();
            msg.msg = f;
            emit(msg);
        }
    }

    // Model action CClose: the gateway closed a stream.  Reason userreq answers
    // a close the x2cli library sent, and one with no close out breaks the protocol.
    // Any other reason is the gateway's own: preempted ends both roles, and
    // revoked, deleted and partclose end the write role only, so the write
    // holders lose their hold and the read holders keep the stream.  A close
    // that ends the write role tells each write holder UAWriteEndMsg why closed with
    // the close's reason, and ends the owed sync, UASyncEndMsg why role_ended.  A close
    // that ends no hold is dropped.  UAClosedMsg names the stream alone, and
    // carries userreq or preempted: a userreq close went out for an outright
    // close, which ends every hold, or after the last hold was released, and
    // it comes after the end of a sync the close took; a preempt also ends
    // the read holds, which have no event of their own.  A release close whose
    // stream an open took again before the answer came leaves the stream
    // held, since that open's role was granted after the close, and the answer
    // is withheld.
    private void cClose(x2.GUCloseStreamMsg c) {
        long sid = stripLane(c.stream_id.value);
        Held h = held(c.stream_id.value);
        int reason = c.reason.value;
        boolean userreq = reason == x2.Closereason.userreq;
        if (h != null) {
            touch(h);
        }
        java.util.ArrayDeque<Boolean> out = closesOut.get(sid);
        Boolean told = userreq && out != null ? out.poll() : null;
        if (out != null && out.isEmpty()) {
            closesOut.remove(sid);
        }
        if (userreq && told == null) {
            protocolError();
        } else if (userreq && h != null && h.releaseOut && h.heldQ()) {
            h.closeOut = false;
            h.releaseOut = false;
        } else if (userreq) {
            long closed = h != null ? h.sid : sid;
            if (h != null) {
                forget(h);
            }
            if (told) {
                emitClosed(closed, reason);
            }
        } else if (h != null && reason == x2.Closereason.preempted && (h.writeRole || h.readRole)) {
            // a preempt ends every hold and both roles, the owed close's
            // included, and the gateway holds the stream open no more; a
            // fetch that is out goes on
            if (h.writeRole) {
                tellWriteEnd(h, c.reason);
            }
            h.gwOpen = false;
            h.holders.clear();
            lapse(h, true);
            lapse(h, false);
            h.closeOwed = false;
            h.owedOut = false;
            quietOf.put(h.sid, true);
            emitClosed(h.sid, reason);
            tryClose(h);
        } else if (h != null && reason == x2.Closereason.preempted) {
            // the x2cli library keeps quiet about a preempt of a stream that it holds
            // no role on.  The gateway holds the stream open no more.
            h.gwOpen = false;
            tryClose(h);
        } else if (h != null && reason != x2.Closereason.preempted && h.writeRole) {
            tellWriteEnd(h, c.reason);
            dropRole(h, true);
        }
    }

    // Tell each open that holds H through the write role that the gateway's
    // close for CLOSEREASON ended the role: UAWriteEndMsg why closed, in the order
    // the opens first answered.
    private void tellWriteEnd(Held h, x2.Closereason closereason) {
        for (Open o : h.holders) {
            if (o.writeQ()) {
                emitWriteEnd(o.rid, h.sid, x2.UAWriteEndMsg.why_closed, closereason, new x2.Reason(), new byte[0]);
            }
        }
    }

    // Model action CAck: the gateway answered a publish.  Success answers a
    // publishAck, which the app hears as UAAckedMsg.  Any other reason is a
    // refusal, which the app hears as UARejectedMsg: under the default id it
    // refused a Seqmsg at beg_seq, and under the app's id a publishAck.
    private void cAck(x2.GUAckMsg a) {
        Rid rid = Rid.of(a.request_id);
        if (a.reason.value == x2.Reason.Success) {
            // the gateway numbers an ack publish apart from the sequenced
            // publishes, whose counter it leaves alone, so the write role's
            // next position stays where it was
            x2.UAAckedMsg msg = new x2.UAAckedMsg();
            msg.request_id = rid.wire();
            msg.stream_id.value = stripLane(a.stream_id.value);
            msg.beg = a.beg_seq;
            msg.end = a.end_seq;
            emit(msg);
        } else {
            Held h = rid.defaultQ() ? held(a.stream_id.value) : null;
            if (h != null && Long.compareUnsigned(a.beg_seq, h.next) < 0) {
                // the gateway's eof stays below the refused record, so the
                // write role's next position falls back to it
                h.next = a.beg_seq;
            }
            x2.UARejectedMsg msg = new x2.UARejectedMsg();
            msg.request_id = rid.wire();
            msg.stream_id.value = stripLane(a.stream_id.value);
            msg.beg = rid.defaultQ() ? a.beg_seq : 0;
            msg.reason = a.reason;
            emit(msg);
        }
    }

    // Model action CSync: a sync answered, naming the real stream.  It answers
    // the stream's owed sync, which the app hears as UASyncEndMsg why answered with
    // the eof; for a stream the x2cli library forgot meanwhile it is dropped.  An
    // answer with no sync out on the stream breaks the protocol.
    private void cSync(x2.GUSyncMsg s) {
        Held h = held(s.stream_id.value);
        if (!dec(syncsOut, stripLane(s.stream_id.value))) {
            protocolError();
        } else if (!syncFifo.removeFirstOccurrence(stripLane(s.stream_id.value))) {
            protocolError();
        } else if (strays.getOrDefault(stripLane(s.stream_id.value), 0) > 0) {
            dec(strays, stripLane(s.stream_id.value));
        } else if (h != null) {
            endSync(h, x2.UASyncEndMsg.why_answered, new x2.Reason(), new byte[0], s.eof);
        }
    }

    // Model action CPubcredit (In_GUPubcreditMsg): a grant on a partition.  The
    // first one makes the grant, with the count at zero and its limit as the
    // window.  A later one raises the limit, which never falls, and each stream
    // refused for room on the partition hears UAPubRoomMsg, in the order the
    // streams were refused.
    private void cPubcredit(x2.GUPubcreditMsg g) {
        long part = partOf(g.stream_id.value);
        Credit c = credits.get(part);
        if (c == null) {
            c = new Credit();
            c.limit = g.maxbyte;
            c.window = g.maxbyte;
            credits.put(part, c);
        } else if (Long.compareUnsigned(g.maxbyte, c.limit) > 0) {
            c.limit = g.maxbyte;
            for (long sid : c.marks) {
                if (appHeld(sid) != null) {
                    x2.UAPubRoomMsg msg = new x2.UAPubRoomMsg();
                    msg.stream_id.value = sid;
                    emit(msg);
                }
            }
            c.marks.clear();
        }
    }

    // Count a publish of N wire bytes on the held writer H against the grant
    // on its partition (PubRoomQ, PubWrite, PubStall), and return TRUE when it
    // fits.  It fits when the connection holds no grant there, when the count
    // plus N stays within the limit, or when N is larger than the window.  A
    // publish that fits adds N to the count, and reports the count ahead of the
    // publish when another one like it would pass the limit.  One that does not
    // fit reports the count and marks H for UAPubRoomMsg.  A count goes out once
    // per limit.
    private boolean pubWrite(Held h, long n) {
        Credit c = pubcredit ? credits.get(partOf(h.handle)) : null;
        boolean fits = c == null || c.count + n <= c.limit || n > c.window;
        if (c != null && fits) {
            c.count += n;
            if (c.count + n > c.limit) {
                askCredit(c, h);
            }
        } else if (c != null) {
            askCredit(c, h);
            c.marks.add(h.sid);
        }
        return fits;
    }

    // Send UGPubcreditMsg with C's count on H's partition, unless one went out
    // under the current limit.
    private void askCredit(Credit c, Held h) {
        if (c.asked != c.limit) {
            c.asked = c.limit;
            x2.UGPubcreditMsg msg = new x2.UGPubcreditMsg();
            msg.stream_id.value = partOf(h.handle);
            msg.nbyte = c.count;
            send(msg);
        }
    }

    // Model actions CTxn and CRecv (In_Txnmsg): a record.  Each Txnmsg names its
    // record on three axes: the partition, the stream and the lane.  Every
    // fetch out whose stream id is one of the three, and whose position
    // consumed the record covers on that axis, takes it: the app hears one
    // UARecordsMsg per such fetch, with the fetch's id, the whole Txnmsg F and
    // skip, the leading messages of the record the fetch already delivered (a
    // refetch after a lost connection can start inside a record),
    // and each fetch's position moves past the record.  A fetch at its end
    // takes no more.  A record no fetch takes is dropped, so a second copy of
    // a record already delivered reaches no one.
    private void cTxn(x2.Txnmsg txn, byte[] f) {
        long nmsg = Integer.toUnsignedLong(txn.nmsg);
        for (Fetch fetch : fetches.values()) {
            long first = axisSeq(txn, fetch.sid);
            boolean covers = first != SEQ_NONE && Long.compareUnsigned(first, fetch.rnext) <= 0
                && Long.compareUnsigned(fetch.rnext, first + nmsg) < 0;
            if (fetch.out && !fetch.doneQ() && covers) {
                long skip = fetch.rnext - first;
                fetch.rnext = first + nmsg;
                x2.UARecordsMsg msg = new x2.UARecordsMsg();
                msg.request_id = fetch.rid.wire();
                msg.skip = skip;
                msg.txnmsg = f;
                emit(msg);
            }
        }
    }

    // Model action CGap (In_GapMsg): [beg, end) under a fetch's id holds no
    // record for its reader, since retention freed it or the reader may not
    // read its keys.  The app hears UAGapMsg, and a position consumed inside the gap
    // moves to its end.  A gap under an id the x2cli library carries no fetch for breaks
    // the protocol.
    private void cGap(x2.GapMsg g) {
        Rid rid = Rid.of(g.request_id);
        Fetch fetch = rid.defaultQ() ? null : fetches.get(rid);
        if (fetch == null && dropped.containsKey(rid)) {
            // a gap of a fetch the x2cli library aborted reaches nobody
        } else if (fetch == null) {
            protocolError();
        } else {
            x2.UAGapMsg msg = new x2.UAGapMsg();
            msg.request_id = rid.wire();
            msg.stream_id = g.stream_id;
            msg.beg = g.beg.value;
            msg.end = g.end.value;
            emit(msg);
            boolean inside = Long.compareUnsigned(g.beg.value, fetch.rnext) <= 0
                && Long.compareUnsigned(fetch.rnext, g.end.value) < 0;
            if (inside) {
                fetch.rnext = g.end.value;
            }
        }
    }

    // ---------------------------------------------------------------------
    // Held streams, opens and fetches.

    // The held stream the gateway's id SID names: the id as it is, or with the
    // lane taken off.  Null when the x2cli library holds neither.
    private Held held(long sid) {
        Held ret = streams.get(sid);
        return ret != null ? ret : streams.get(stripLane(sid));
    }

    // The stream SID if an open holds it, for an app request; else null.
    private Held appHeld(long sid) {
        return streams.get(sid);
    }

    // Forget the held stream H: the x2cli library no longer opens it again, and drops
    // its owed sync and close and its pubcredit mark.  A fetch on it that is
    // not out can never run, so it ends with retcode 1; one that is out goes on
    // while the connection lasts.  An ended open left with no stream is
    // dropped.
    private void forget(Held h) {
        dropSync(h, new x2.Reason(), new byte[0]);
        streams.remove(h.sid);
        for (Credit c : credits.values()) {
            c.marks.remove(h.sid);
        }
        for (Fetch fetch : new ArrayList<>(fetches.values())) {
            if (fetch.sid == h.sid && !fetch.out) {
                endFetch(fetch, 1, new byte[0]);
            }
        }
    }

    // End FETCH: the x2cli library forgets it and the app hears UAFetchEndMsg with RETCODE
    // and TEXT.
    private void endFetch(Fetch fetch, int retcode, byte[] text) {
        fetches.remove(fetch.rid);
        x2.UAFetchEndMsg msg = new x2.UAFetchEndMsg();
        msg.request_id = fetch.rid.wire();
        msg.retcode = retcode;
        msg.text = text;
        emit(msg);
    }

    // Abort FETCH on the gateway, when it is out, and end it to the app with
    // retcode 1.  What the gateway still sends under its id is dropped.
    private void dropFetch(Fetch fetch) {
        if (fetch.out) {
            dropped.put(fetch.rid, false);
        }
        if (fetch.out && !fetch.abortOut) {
            x2.UGEndRequestMsg msg = new x2.UGEndRequestMsg();
            msg.request_id = fetch.rid.wire();
            send(msg);
        }
        endFetch(fetch, 1, new byte[0]);
    }

    // The fetch carried on stream id SID, or null.
    private Fetch fetchOn(long sid) {
        Fetch ret = null;
        for (Fetch fetch : fetches.values()) {
            ret = ret == null && fetch.sid == sid ? fetch : ret;
        }
        return ret;
    }

    // TRUE when the x2cli library holds an open or a fetch under RID, or a fetch it
    // aborted whose abort the gateway has not answered.  Take a fetch the x2cli library
    // aborts when its read role is lost: the app hears its end at once, but the
    // gateway still answers the abort under the same id, and a new fetch under
    // that id would take that answer for its own end.
    private boolean idInUseQ(Rid rid) {
        return opens.containsKey(rid) || fetches.containsKey(rid) || dropped.containsKey(rid);
    }

    // TRUE when RID is no app id: an app id has a nonzero proc id and a value
    // below 2^40, where the x2cli library's own ids start.  Proc 0 is the gateway's
    // default id's, under which a refused Seqmsg comes back.
    private static boolean reservedQ(Rid rid) {
        return rid.proc() == 0 || Long.compareUnsigned(rid.value(), CLI_ID_BASE) >= 0;
    }

    // TRUE when RID is one of the x2cli library's own ids.
    private boolean cliIdQ(Rid rid) {
        return rid.proc() == procId && Long.compareUnsigned(rid.value(), CLI_ID_BASE) >= 0;
    }

    // The records of PAYLOAD, each an amc frame, back to back, or null when a
    // frame length does not fit.
    private static List<byte[]> splitFrames(byte[] payload) {
        List<byte[]> ret = new ArrayList<>();
        int off = 0;
        while (ret != null && off < payload.length) {
            long len = off + 8 <= payload.length ? ams.MsgHeader.decode(payload, off, 8).length : 0;
            if (len < 8 || off + len > payload.length) {
                ret = null;
            } else {
                ret.add(Arrays.copyOfRange(payload, off, off + (int)len));
                off += (int)len;
            }
        }
        return ret;
    }

    // The frames at the head of PAYLOAD that a length frames, as
    // ams::MsgHeader_curs walks them; the walk stops at the first that does
    // not fit.
    private static List<byte[]> headFrames(byte[] payload) {
        List<byte[]> ret = new ArrayList<>();
        int off = 0;
        boolean stop = false;
        while (!stop && off + 8 <= payload.length) {
            long len = ams.MsgHeader.decode(payload, off, 8).length;
            if (len < 8 || off + len > payload.length) {
                stop = true;
            } else {
                ret.add(Arrays.copyOfRange(payload, off, off + (int)len));
                off += (int)len;
            }
        }
        return ret;
    }

    // Add one to the count under KEY in M.
    private static <K> void inc(Map<K, Integer> m, K key) {
        m.merge(key, 1, Integer::sum);
    }

    // Take one from the count under KEY in M, and return FALSE when it was
    // zero.
    private static <K> boolean dec(Map<K, Integer> m, K key) {
        int n = m.getOrDefault(key, 0);
        if (n > 1) {
            m.put(key, n - 1);
        } else {
            m.remove(key);
        }
        return n > 0;
    }

    // ---------------------------------------------------------------------
    // App type numbers (lib_x2cli's appmsg.cpp).

    // A layout the app registered (lib_x2cli's FAppmsg): its id, the app's own
    // type number of its message, and the cluster's number once the office
    // gives one, or the refusal that says why it has none.  A layout with
    // neither is asked for under ASK, a request id of the library's, while the
    // ask is out.
    static final class AppmsgReg {
        final byte[] id;
        final long local;
        final String ctype;
        long type;
        String error = "";
        String refusal = ""; // the first stderr line of the ask; the refusal when no row answers
        Rid ask;

        AppmsgReg(byte[] id, long local, String ctype) {
            this.id = id;
            this.local = local;
            this.ctype = ctype;
        }

        // TRUE when the layout has a number or a refusal.
        boolean settledQ() {
            return type != 0 || !error.isEmpty();
        }
    }

    // The length of a Txnmsg ahead of its payload.
    private static final int TXN_LEN = new x2.Txnmsg().size();

    // The length of the frame at byte AT of BUF, or 0 when no frame starts
    // there.
    private static int headLen(byte[] buf, int at) {
        long n = at + 8 <= buf.length ? lib_x2prot.u32(buf, at + 4) : 0;
        return n >= 8 && at + n <= buf.length ? (int)n : 0;
    }

    // The length of the payload of the X2 wrapper at byte AT of BUF, the
    // message it carries as its last member, or -1 when the frame there is no
    // wrapper or carries no whole frame.  It reads the payload's start from the
    // wrapper's fixed part in place, as the generated decode does (x2.KeyedMsg:
    // 24 bytes and the key end at 20; x2.HeadersMsg: 12 and the hdr end at 8;
    // x2.EventTimeMsg: 16), so a walk of nested wrappers copies no byte.
    private static int wrappedLen(byte[] buf, int at) {
        int n = headLen(buf, at);
        long typ = n > 0 ? lib_x2prot.u32(buf, at) : 0;
        long beg = -1;
        if (typ == x2.KeyedMsg.TYPE && n >= 24) {
            beg = 24 + lib_x2prot.u32(buf, at + 20);
        } else if (typ == x2.EventTimeMsg.TYPE && n >= 16) {
            beg = 16;
        } else if (typ == x2.HeadersMsg.TYPE && n >= 12) {
            beg = 12 + lib_x2prot.u32(buf, at + 8);
        }
        int inner = beg >= 0 && beg <= n - 8 ? headLen(buf, at + (int)beg) : 0;
        boolean ok = inner > 0 && inner <= n - beg;
        return ok ? (int)(n - beg) : -1;
    }

    // The offset in MSG of the outermost app message it carries: the message
    // inside its X2 wrappers (lib_x2cli's UnwrapMsg), or 0 when it wraps
    // nothing.  The payload is each wrapper's last member, so it ends where
    // the wrapper does.
    static int outermostAt(byte[] msg) {
        int at = 0;
        int inner = wrappedLen(msg, at);
        while (inner >= 0) {
            at += headLen(msg, at) - inner;
            inner = wrappedLen(msg, at);
        }
        return at;
    }

    // The layout that translates the app's number TYP: the first registered of
    // it, since a second layout of the number comes after it.  A number
    // outside the app's numbers has none.
    private AppmsgReg appmsgLocal(long typ) {
        AppmsgReg ret = null;
        for (AppmsgReg a : appmsgs) {
            if (ret == null && a.local == typ && typ != 0 && typ < x2db.Appmsg.type_first) {
                ret = a;
            }
        }
        return ret;
    }

    // Tell the app that layout A settled (h_appmsg), once each.
    private void appmsgTell(AppmsgReg a) {
        x2.UAAppmsgMsg msg = new x2.UAAppmsgMsg();
        msg.schema_id.value.value = a.id.clone();
        msg.local_type = a.local;
        msg.cluster_type = a.type;
        msg.error = a.error.getBytes(StandardCharsets.UTF_8);
        emit(msg);
    }

    // AppmsgAskDrain: ask the office, on the connection once it has logged
    // in, for the number of each registered layout that has neither a number
    // nor a refusal and is not asked for yet, with the command appmsg <id>
    // -create under a request id of the library's.
    private void appmsgAskDrain() {
        for (AppmsgReg a : appmsgs) {
            if (phase == PH_READY && !a.settledQ() && a.ask == null) {
                a.ask = cliRid();
                x2.UGCmdMsg msg = new x2.UGCmdMsg();
                msg.request_id = a.ask.wire();
                msg.payload = ("appmsg " + lib_x2prot.schemaIdText(a.id) + " -create").getBytes(StandardCharsets.UTF_8);
                send(msg);
            }
        }
    }

    // AppmsgLogin: ask again, on the connection that just logged in, for every
    // layout with neither a number nor a refusal.  An answer to an ask out on
    // the lost connection names a request id the library no longer holds, and
    // reaches the app as UAGwMsg.
    private void appmsgLogin() {
        for (AppmsgReg a : appmsgs) {
            a.ask = null;
            a.refusal = "";
        }
        appmsgAskDrain();
    }

    // The layout whose ask is out under RID.
    private AppmsgReg appmsgAsked(Rid rid) {
        AppmsgReg ret = null;
        for (AppmsgReg a : appmsgs) {
            if (ret == null && rid.equals(a.ask)) {
                ret = a;
            }
        }
        return ret;
    }

    // In_GUCmdOutputMsg: take MSG, one output message of a command, and return
    // TRUE when it answers an appmsg ask of the library's.  The command runs on
    // the office of every node, and only the writer's office answers with the
    // x2db.appmsg row of the layout's id, so the row gives the layout its
    // number as it arrives, and the app hears UAAppmsgMsg.  A stderr line may
    // come from any office, or from the gateway, ahead of the writer's row, so
    // it settles nothing: the first one is kept, and the end of the command
    // makes it the refusal when no row came (appmsgEnd).
    private boolean appmsgOutput(x2.GUCmdOutputMsg msg) {
        AppmsgReg a = appmsgAsked(Rid.of(msg.request_id));
        if (a != null) {
            boolean stderr = new String(msg.logcat, StandardCharsets.UTF_8).equals("stderr");
            for (String raw : new String(msg.text, StandardCharsets.UTF_8).split("\n", -1)) {
                String line = raw.endsWith("\r") ? raw.substring(0, raw.length() - 1) : raw;
                algo_lib.Tuple tup = algo_lib.readTuple(line);
                if (stderr && !line.isEmpty() && a.refusal.isEmpty()) {
                    a.refusal = line;
                } else if (!stderr && tup.head.equals("x2db.appmsg") && a.type == 0
                    && tup.get("appmsg").equals(lib_x2prot.schemaIdText(a.id))) {
                    a.type = lib_x2prot.readAppmsgType(tup.get("type"));
                    if (a.type != 0) {
                        appmsgTell(a);
                    }
                }
            }
        }
        return a != null;
    }

    // appmsgOutput of the frame F, a GUCmdOutputMsg; FALSE when F does not
    // decode, since the output is then the app's.
    private boolean appmsgOutputFrame(byte[] f) {
        boolean ret = false;
        try {
            ret = appmsgOutput(x2.GUCmdOutputMsg.decode(f, 0, f.length));
        } catch (IllegalArgumentException | IndexOutOfBoundsException e) {
            ret = false;
        }
        return ret;
    }

    // AppmsgEnd: take the end of request RID, and return TRUE when it ends an
    // appmsg ask; a layout that got no number by then is refused, with the
    // first stderr line of the command.
    private boolean appmsgEnd(Rid rid) {
        AppmsgReg a = appmsgAsked(rid);
        if (a != null) {
            a.ask = null;
            if (!a.settledQ()) {
                a.error = a.refusal.isEmpty() ? "the office gave the layout no type number" : a.refusal;
                appmsgTell(a);
            }
        }
        return a != null;
    }

    // The layout that translates the outermost app message of REC, or null.
    private AppmsgReg appmsgOf(byte[] rec) {
        int at = outermostAt(rec);
        return headLen(rec, at) > 0 ? appmsgLocal(lib_x2prot.u32(rec, at)) : null;
    }

    // AppmsgOut with apply false: TRUE when every app message among the frames
    // RECS has its number.  A message sent under the app's own number would
    // stay on the stream under a number another app may use.
    private boolean appmsgOutQ(List<byte[]> recs) {
        boolean ret = true;
        for (byte[] rec : recs) {
            AppmsgReg a = appmsgOf(rec);
            ret = ret && (a == null || a.type != 0);
        }
        return ret;
    }

    // AppmsgOut with apply true: REC, one frame of a publish, with the
    // cluster's number in its outermost app message.  The app's bytes keep its
    // own numbers.
    private byte[] appmsgOut(byte[] rec) {
        AppmsgReg a = appmsgOf(rec);
        byte[] ret = rec;
        if (a != null && a.type != 0) {
            ret = rec.clone();
            putU32(ret, outermostAt(rec), a.type);
        }
        return ret;
    }

    // Write the u32 V at byte OFF of BUF, little-endian.
    private static void putU32(byte[] buf, int off, long v) {
        for (int i = 0; i < 4; i++) {
            buf[off + i] = (byte)(v >>> (8 * i));
        }
    }

    // The frames RECS, each mapped through F, back to back.
    private static byte[] concat(List<byte[]> recs, java.util.function.UnaryOperator<byte[]> f) {
        java.io.ByteArrayOutputStream ret = new java.io.ByteArrayOutputStream();
        for (byte[] rec : recs) {
            ret.writeBytes(f.apply(rec));
        }
        return ret.toByteArray();
    }

    // AppmsgInOne over each message of BUF from AT to END, the messages of a
    // record back to back: each outermost app message whose type is the
    // number the office gave a registered layout takes the app's number back,
    // in place.
    private void appmsgInPayload(byte[] buf, int at, int end) {
        byte[] part = Arrays.copyOfRange(buf, at, end);
        int off = 0;
        int n = headLen(part, off);
        while (n > 0) {
            int leaf = off + outermostAt(Arrays.copyOfRange(part, off, off + n));
            long typ = lib_x2prot.u32(part, leaf);
            AppmsgReg a = null;
            for (AppmsgReg r : appmsgs) {
                if (a == null && typ >= x2db.Appmsg.type_first && r.type == typ) {
                    a = r;
                }
            }
            if (a != null) {
                putU32(buf, at + leaf, a.local);
            }
            off += n;
            n = headLen(part, off);
        }
    }

    // AppmsgIn: F, a Txnmsg, with the app's own numbers.
    private byte[] appmsgInTxn(byte[] f) {
        int n = headLen(f, 0);
        byte[] ret = f;
        if (!appmsgs.isEmpty() && n >= TXN_LEN) {
            ret = f.clone();
            appmsgInPayload(ret, TXN_LEN, n);
        }
        return ret;
    }

    // AppmsgIn: F, a GUQueryRecMsg, with the app's own numbers in each Txnmsg
    // among its records.
    private byte[] appmsgInQuery(byte[] f) {
        byte[] ret = f;
        if (!appmsgs.isEmpty()) {
            int at = -1;
            try {
                at = f.length - x2.GUQueryRecMsg.decode(f, 0, f.length).rec.length;
            } catch (IllegalArgumentException | IndexOutOfBoundsException e) {
                at = -1;
            }
            if (at >= 0) {
                ret = f.clone();
                int n = headLen(ret, at);
                while (n > 0) {
                    if (lib_x2prot.u32(ret, at) == x2.Txnmsg.TYPE && n >= TXN_LEN) {
                        appmsgInPayload(ret, at + TXN_LEN, at + n);
                    }
                    at += n;
                    n = headLen(ret, at);
                }
            }
        }
        return ret;
    }

    // ---------------------------------------------------------------------
    // The app's metrics, published through its session (lib_x2cli's metric.cpp).

    // Define the metric NAME, <client>.<name>, of TYPE (an x2.MetricType value) in UNIT
    // (an x2.Unit value), which the app publishes through its session at the
    // gateway, and return it; a NAME defined already returns the metric it names
    // (MetricDef).  The gateway keeps it as client.<principal>.<client>.<name>.
    // LABEL is the metric's label tuple, printed: its head is the Prometheus family
    // and each attribute a label, and empty leaves the metric off the /metrics page.
    // The call records the metric and returns; the definition is owed to the session
    // and goes out once the connection is logged in, and again on every login.  A
    // gateway that refuses it answers UAGwErrorMsg under the metric's requestId,
    // which ends neither the client nor its checkpoint.
    public Metric metricDef(String name, int type, int unit, String label) {
        Metric ret = metrics.get(name);
        if (ret == null) {
            ret = new Metric(name.getBytes(StandardCharsets.UTF_8), type, unit, label.getBytes(StandardCharsets.UTF_8), metricTop++);
            metrics.put(name, ret);
            metricQueue(ret);
        }
        return ret;
    }

    // Set M to VALUE with N updates in all, and owe the new value to the session,
    // when either differs from what M holds (MetricSetN).  A value set again before
    // the loop takes the outputs replaces the one owed.
    public void metricSetN(Metric m, long value, long n) {
        if (!m.gone && (value != m.value || n != m.n)) {
            m.value = value;
            m.n = n;
            metricQueue(m);
        }
    }

    // Set M to VALUE, counting one update, when VALUE differs from the value M holds,
    // since a reader learns only from a change (MetricSet).
    public void metricSet(Metric m, long value) {
        if (!m.gone && value != m.value) {
            metricSetN(m, value, m.n + 1);
        }
    }

    // Retire M and forget it (MetricUndef).  When the session holds its definition,
    // the retirement goes out now; otherwise no session holds the metric, and the row
    // alone goes.  A refusal of the definition that is still in flight comes back
    // under M's requestId, which metricIdQ still tells from an error of the app's own.
    public void metricUndef(Metric m) {
        if (!m.gone) {
            if (metricUp && phase == PH_READY && m.defSent) {
                x2.UGUndefMetricMsg msg = new x2.UGUndefMetricMsg();
                msg.metric_index = m.index;
                send(msg);
            }
            m.gone = true;
            metrics.values().remove(m);
            metricSend.remove(m);
            m.queued = false;
        }
    }

    // Ask to hear that the gateway has handled every definition, value and retirement
    // the app sent so far.  The request goes out behind them once the session holds
    // the table, and metricSettledQ turns true when the gateway answers it; the app
    // also hears the answer as UAGwMsg.  A refusal of a definition comes back before the
    // answer, since the gateway handles a connection's messages in order.  An app that
    // ends right after its last set waits for this.  Each ask covers what the app sent
    // before it: an ask after an answer starts a new settle, and an ask while the request
    // is in flight has another request follow its answer (metricEnd).
    public void metricSettleAsk() {
        boolean inflight = metricSettleOut && !metricSettleDone;
        metricSettleOwed = true;
        metricSettleOut = inflight;
        metricSettleDone = false;
        metricSettleAgain = inflight;
    }

    // TRUE when the app asked to settle, nothing is owed to the session, and the
    // gateway answered the request.
    public boolean metricSettledQ() {
        return metricSettleOwed && metricSettleDone && metricSend.isEmpty();
    }

    // Put M on the send list, at the end, once.
    private void metricQueue(Metric m) {
        if (!m.queued) {
            m.queued = true;
            metricSend.add(m);
        }
    }

    // MetricRestate: owe the whole table to the session that just logged in and holds
    // none of it.  Every definition and value goes out again, in the order the app
    // defined them, so the gateway's metrics resume where the last session left them,
    // and a gateway that refuses the metrics past its bound refuses the same ones on
    // each login.  A settle answer that came on the session that is gone is forgotten,
    // and the request goes out again.
    private void metricRestate() {
        metricSend.clear();
        for (Metric m : metrics.values()) {
            m.defSent = false;
            m.queued = true;
            metricSend.add(m);
        }
        metricUp = true;
        metricSettleOut = false;
        metricSettleDone = false;
        metricSettleAgain = false;
    }

    // Send the session what the app owes it: each metric's definition, when its
    // session does not hold it yet, then the metric's value when it has one, then the
    // settle request the app asked for.  The loop takes the outputs after each call, so
    // the values set in one call go out once.
    private void metricFlush() {
        if (metricUp && phase == PH_READY) {
            for (Metric m : metricSend) {
                m.queued = false;
                if (!m.defSent) {
                    x2.UGDefMetricMsg def = new x2.UGDefMetricMsg();
                    def.request_id.proc_id.value = procId;
                    def.request_id.value = m.requestId;
                    def.metric_index = m.index;
                    def.metric_type.value = m.type;
                    def.metric_unit.value = m.unit;
                    def.metric_name = m.name;
                    def.label = m.label;
                    send(def);
                    m.defSent = true;
                }
                if (m.n > 0) {
                    x2.UGPubMetricMsg pub = new x2.UGPubMetricMsg();
                    pub.metric_index = m.index;
                    pub.vlast = m.value;
                    pub.n = m.n;
                    send(pub);
                }
            }
            metricSend.clear();
            if (metricSettleOwed && !metricSettleOut) {
                x2.UGEndRequestMsg end = new x2.UGEndRequestMsg();
                end.request_id.proc_id.value = procId;
                end.request_id.value = METRIC_SETTLE_ID;
                send(end);
                metricSettleOut = true;
            }
        }
    }

    // The end of request RID: the answer to the settle request completes the settle,
    // unless the app asked again while it was in flight: then another request goes out on
    // the next flush, behind what the app sent since.  Return TRUE when RID is the settle
    // request's.
    private boolean metricEnd(Rid rid) {
        boolean ret = rid.proc() == procId && rid.value() == METRIC_SETTLE_ID && metricSettleOut;
        if (ret) {
            boolean again = metricSettleAgain;
            metricSettleDone = !again;
            metricSettleOut = !again;
            metricSettleAgain = false;
        }
        return ret;
    }

    // ---------------------------------------------------------------------
    // Output.

    // Queue MSG, an x2 message, as a frame for the gateway.
    private void send(Encode msg) {
        byte[] f = new byte[msg.size()];
        msg.encode(f, 0);
        out.add(new Frame(f));
    }

    // Queue MSG, a UA message, as an event for the app.
    private void emit(Encode msg) {
        out.add(new Event(msg));
    }

    // The refusal of a request for reason WHY, an x2.Refusal.why value, with SEQ
    // the first record of a publish that did not go out (0 for any other
    // request).
    private static x2.Refusal refuse(int why, long seq) {
        x2.Refusal ret = new x2.Refusal();
        ret.why = why;
        ret.seq = seq;
        return ret;
    }

    // UAGwErrorMsg: the gateway error E, under the app's id RID, naming the
    // stream SID a refused reopen drops (SID_NONE for none).
    private void emitGwError(Rid rid, long sid, x2.GUErrorMsg e) {
        x2.UAGwErrorMsg msg = new x2.UAGwErrorMsg();
        msg.request_id = rid.wire();
        msg.stream_id.value = sid;
        msg.reason = e.reason;
        msg.text = e.text;
        emit(msg);
    }

    // UAWriteEndMsg: the write role of the stream SID ended for the app's open
    // RID, for WHY, with the gateway's CLOSEREASON (why closed) or its REASON and
    // TEXT (why refused).
    private void emitWriteEnd(Rid rid, long sid, int why, x2.Closereason closereason, x2.Reason reason, byte[] text) {
        x2.UAWriteEndMsg msg = new x2.UAWriteEndMsg();
        msg.request_id = rid.wire();
        msg.stream_id.value = sid;
        msg.why = why;
        msg.closereason = closereason;
        msg.reason = reason;
        msg.text = text;
        emit(msg);
    }

    // UAClosedMsg: the stream SID closed for REASON.
    private void emitClosed(long sid, int reason) {
        x2.UAClosedMsg msg = new x2.UAClosedMsg();
        msg.stream_id.value = sid;
        msg.reason.value = reason;
        emit(msg);
    }

    // ---------------------------------------------------------------------
    // Stream ids.

    // The x2.StreamId whose value is SID.
    private static x2.StreamId streamId(long sid) {
        x2.StreamId ret = new x2.StreamId();
        ret.value = sid;
        return ret;
    }

    // The position of TXN's first message on the axis that the stream id SID
    // names: the record's partition, its stream or its lane.  SEQ_NONE when
    // SID names none of the three.  A fetch takes a record on this axis
    // (cTxn), and the loop numbers the record's messages on it.
    public static long axisSeq(x2.Txnmsg txn, long sid) {
        long tsid = txn.stream_id.value;
        long ret = SEQ_NONE;
        if (sid == partOf(tsid)) {
            ret = txn.part_seq.value;
        } else if (streamPresentQ(tsid) && sid == stripLane(tsid)) {
            ret = txn.stream_seq.value;
        } else if (lanePresentQ(tsid) && sid == laneOf(tsid)) {
            ret = txn.lane_seq.value;
        }
        return ret;
    }

    // The id UAOpenedMsg gives for the gateway's answer SID: a write handle has
    // its lane taken off, which leaves the stream's id, and a partition or lane
    // id, which has no stream axis or names a lane by its own path, stays as
    // the gateway answered it.  An id with a stream axis always loses its lane.
    static long openedSid(long sid) {
        return streamPresentQ(sid) ? stripLane(sid) : sid;
    }

    // SID with its lane axis absent: the stream a write handle names.
    static long stripLane(long sid) {
        x2.StreamId ret = streamId(sid);
        ret.set_lane(ABSENT.lane());
        return ret.value;
    }

    // SID with only its partition axis present: the partition's id.
    static long partOf(long sid) {
        x2.StreamId ret = new x2.StreamId();
        ret.set_part(streamId(sid).part());
        return ret.value;
    }

    // SID with only its partition and lane axes present: the lane's id, which
    // has no stream axis.
    static long laneOf(long sid) {
        x2.StreamId ret = new x2.StreamId();
        ret.set_part(streamId(sid).part());
        ret.set_lane(streamId(sid).lane());
        return ret.value;
    }

    // TRUE when SID has a stream axis.
    private static boolean streamPresentQ(long sid) {
        return streamId(sid).stream() != ABSENT.stream();
    }

    // TRUE when SID has a lane axis.
    private static boolean lanePresentQ(long sid) {
        return streamId(sid).lane() != ABSENT.lane();
    }
}
