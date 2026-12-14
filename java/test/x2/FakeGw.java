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
// Source: java/test/x2/FakeGw.java
//

package x2;

import gen.Encode;
import gen.lib_x2prot;
import gen.x2;

import java.io.BufferedInputStream;
import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.net.InetAddress;
import java.net.ServerSocket;
import java.net.Socket;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.HashMap;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;

// A scripted gateway on a loopback socket, for testing the loop and the x2cli
// library without a cluster.  It answers the connect and the login, opens streams (a writer open
// creates the stream), takes sequenced publishes against a line per write
// handle, answers syncs and closes, and serves fetches, holding a fetch open
// at the eof and serving it as records land.  A record holds one or more
// messages, and a fetch gets whole records, as a real gateway serves them.
// It keeps each key query for the test to read, and answers none.
// Two faults cut a connection: cutAfterTxn closes the connection that sends
// its Nth record, and cutAfterSeq closes the connection that receives its Nth
// publish, losing the last loseLast publishes it took, as a gateway crash
// loses what it had not applied.  Each fault fires once.
final class FakeGw implements AutoCloseable {
    // One stream: its records, each a list of message frames.
    static final class St {
        final int idx;
        final String name;
        final List<List<byte[]>> recs = new ArrayList<>();
        long eof;

        St(int idx, String name) {
            this.idx = idx;
            this.name = name;
        }
    }

    // A fetch held open on a connection.
    static final class Fetch {
        x2.RequestId req;
        St st;
        long next;
        long end;
    }

    // One client connection.
    final class C {
        final Socket s;
        final OutputStream out;
        final Map<Integer, Long> line = new LinkedHashMap<>();
        final List<Fetch> fetches = new ArrayList<>();
        final List<x2.UGFetchMsg> held = new ArrayList<>();
        boolean suspend;
        boolean dead;
        boolean pubcredit;
        boolean granted;
        int ntxn;
        int nseq;
        final List<Runnable> unapplied = new ArrayList<>();

        C(Socket s) throws IOException {
            this.s = s;
            this.out = s.getOutputStream();
        }
    }

    final ServerSocket ss;
    final Map<String, St> streams = new LinkedHashMap<>();
    final List<C> conns = new ArrayList<>();
    int nconn;
    // The System.nanoTime of each connection the gateway took, in order.
    final List<Long> acceptedAt = new ArrayList<>();
    int cutAfterTxn = -1;
    int cutAfterSeq = -1;
    int loseLast;
    // a pause before each record a fetch is served, so a test can act mid-read
    long txnDelayMs;
    // the pubcredit window granted to a connection that asks, 0 for no grant
    long window;
    int naborts;
    // refuse this many syncs with GUErrorMsg under the default id
    int refuseSyncs;
    // refuse this many records at the line as Unauthorized
    volatile int refuseSeqs;
    // while set, keep each sync unanswered until releaseSyncs; a sync held
    // on a connection that dies is dropped
    boolean holdSyncs;
    private final List<Object[]> heldSyncs = new ArrayList<>();
    // end a fetch with retcode 1 after delivering this many records, once, as
    // a gateway that ends a fetch with an error does; 0 ends none so
    volatile int failAfter;
    // stop reading every connection while set, so its socket fills
    volatile boolean stallReads;
    int nstalls;
    // while set, keep each open unanswered until releaseOpens, as a gateway
    // that has not got to it yet
    boolean holdOpens;
    private final List<Object[]> heldOpens = new ArrayList<>();
    // while set, answer each open and send no end of it, as a gateway whose
    // end of an open is late
    boolean holdOpenEnds;
    // the closes the gateway answered, on every connection
    int ncloses;
    // the streams whose writer opens the gateway refuses as Unauthorized, as
    // a gateway refuses a principal without the grant to write them
    final java.util.Set<String> refuseWrites = java.util.concurrent.ConcurrentHashMap.newKeySet();
    // close this many connections as they come, before they log in, as a
    // gateway that is not up yet; nconn counts them
    int dropConns;
    // answer this many logins unavailable, as a gateway of a cluster that is
    // booting below multiuser answers a valid credential
    int unavailLogins;
    // the stderr text that a command line fails with, status 1, as a cluster
    // command that its tool refuses
    final Map<String, String> cmdFail = new HashMap<>();
    // the stderr text that a command line succeeds with, status 0, as a notice
    final Map<String, String> cmdNotice = new HashMap<>();
    // while set, leave every command unanswered
    volatile boolean holdCmd;
    private final List<String> cmds = new ArrayList<>();

    FakeGw() throws IOException {
        ss = new ServerSocket(0, 50, InetAddress.getLoopbackAddress());
        Thread t = new Thread(this::acceptLoop, "fakegw-accept");
        t.setDaemon(true);
        t.start();
    }

    String addr() {
        return "127.0.0.1:" + ss.getLocalPort();
    }

    // Another spelling of a stream: an open of the key names the stream of the
    // value, as a gateway resolves a path through a link.
    final Map<String, String> aliases = new HashMap<>();
    // milliseconds to wait before answering a close, so a test can act while
    // the close is out
    volatile long closeDelayMs;

    synchronized void alias(String from, String to) {
        aliases.put(from, to);
    }

    // The stream NAME, made when absent.
    synchronized St stream(String name) {
        St st = streams.get(name);
        if (st == null) {
            st = new St(streams.size() + 1, name);
            streams.put(name, st);
        }
        return st;
    }

    // Append one record of MSGS, each an x2.RawMsg of the given bytes, to NAME.
    synchronized void append(String name, byte[]... msgs) {
        List<byte[]> rec = new ArrayList<>();
        for (byte[] m : msgs) {
            x2.RawMsg raw = new x2.RawMsg();
            raw.data = m;
            rec.add(frame(raw));
        }
        apply(stream(name), rec);
    }

    // The data of every message of NAME, in order.
    synchronized List<byte[]> contents(String name) {
        List<byte[]> ret = new ArrayList<>();
        St st = streams.get(name);
        if (st != null) {
            for (List<byte[]> rec : st.recs) {
                for (byte[] m : rec) {
                    ret.add(dataOf(m));
                }
            }
        }
        return ret;
    }

    // The fetches the gateway received, in order.
    synchronized List<x2.UGFetchMsg> fetchesGot() {
        return new ArrayList<>(fetchesGot);
    }

    private final List<x2.UGFetchMsg> fetchesGot = new ArrayList<>();

    // The key queries the gateway received, in order.
    synchronized List<x2.UGQueryKeyMsg> queries() {
        return new ArrayList<>(queries);
    }

    private final List<x2.UGQueryKeyMsg> queries = new ArrayList<>();

    // The command lines the gateway received, in order.
    synchronized List<String> cmds() {
        return new ArrayList<>(cmds);
    }

    synchronized int nconn() {
        return nconn;
    }

    // The times of the connections the gateway took, in order.
    synchronized List<Long> acceptedAt() {
        return new ArrayList<>(acceptedAt);
    }

    // The opens of NAME the gateway answered, on every connection.
    synchronized int nopen(String name) {
        return nopens.getOrDefault(name, 0);
    }

    final Map<String, Integer> nopens = new LinkedHashMap<>();

    // Drop every record of NAME from position N on, as a gateway loses what it
    // had not applied.
    synchronized void truncate(String name, long n) {
        St st = stream(name);
        long at = 0;
        List<List<byte[]>> keep = new ArrayList<>();
        for (List<byte[]> rec : st.recs) {
            if (at + rec.size() <= n) {
                keep.add(rec);
                at += rec.size();
            }
        }
        st.recs.clear();
        st.recs.addAll(keep);
        st.eof = at;
    }

    // Cut every connection, as a network fault would.
    synchronized void cut() {
        for (C c : new ArrayList<>(conns)) {
            kill(c);
        }
    }

    // Close NAME on every connection that writes it, with REASON, as the
    // gateway does on a revoke or a delete: the write handle goes.
    // Stop holding syncs, and answer each one held on a live connection.
    synchronized void releaseSyncs() {
        holdSyncs = false;
        for (Object[] h : heldSyncs) {
            C c = (C)h[0];
            St st = (St)h[1];
            if (!c.dead) {
                x2.GUSyncMsg r = new x2.GUSyncMsg();
                r.stream_id = sid(st, false);
                r.eof = st.eof;
                send(c, r);
            }
        }
        heldSyncs.clear();
    }

    // The opens the gateway holds unanswered (holdOpens).
    synchronized int nheldOpens() {
        return heldOpens.size();
    }

    // Stop holding opens, and answer each one held on a live connection.
    synchronized void releaseOpens() {
        holdOpens = false;
        for (Object[] h : heldOpens) {
            C c = (C)h[0];
            if (!c.dead) {
                open(c, (x2.UGOpenStreamMsg)h[1]);
            }
        }
        heldOpens.clear();
    }

    // Answer the held open that came Kth, counting from 0, on a live
    // connection, and let the others stay held, so a test can pick the order
    // that the gateway answers opens in.
    synchronized void releaseOpen(int k) {
        Object[] h = heldOpens.remove(k);
        C c = (C)h[0];
        if (!c.dead) {
            open(c, (x2.UGOpenStreamMsg)h[1]);
        }
    }

    // Refuse the held open that came Kth, counting from 0, with an error and
    // the end of its request, as a gateway that does not grant its role.
    synchronized void refuseOpen(int k) {
        Object[] h = heldOpens.remove(k);
        C c = (C)h[0];
        x2.UGOpenStreamMsg m = (x2.UGOpenStreamMsg)h[1];
        x2.GUErrorMsg e = new x2.GUErrorMsg();
        e.request_id = m.request_id;
        e.reason.value = x2.Reason.Unauthorized;
        e.text = "open refused".getBytes(StandardCharsets.UTF_8);
        send(c, e);
        endRequest(c, m.request_id);
    }

    synchronized int ncloses() {
        return ncloses;
    }

    synchronized void closeStream(String name, int reason) {
        St st = streams.get(name);
        for (C c : new ArrayList<>(conns)) {
            if (st != null && c.line.remove(st.idx) != null) {
                x2.GUCloseStreamMsg m = new x2.GUCloseStreamMsg();
                m.stream_id = sid(st, false);
                m.reason.value = reason;
                send(c, m);
            }
        }
    }

    private void acceptLoop() {
        while (true) {
            Socket s;
            try {
                s = ss.accept();
            } catch (IOException e) {
                return;
            }
            try {
                C c = new C(s);
                boolean drop;
                synchronized (this) {
                    nconn++;
                    acceptedAt.add(System.nanoTime());
                    drop = dropConns > 0;
                    dropConns -= drop ? 1 : 0;
                    if (!drop) {
                        conns.add(c);
                    }
                }
                if (drop) {
                    s.close();
                    continue;
                }
                Thread t = new Thread(() -> serve(c), "fakegw-conn");
                t.setDaemon(true);
                t.start();
            } catch (IOException e) {
                // the client went away
            }
        }
    }

    private void serve(C c) {
        try {
            InputStream in = new BufferedInputStream(c.s.getInputStream());
            for (byte[] f = readFrame(in); f != null; f = readFrame(in)) {
                while (stallReads && !c.dead) {
                    pause(10);
                }
                synchronized (this) {
                    if (!c.dead) {
                        handle(c, f);
                    }
                }
            }
        } catch (IOException e) {
            // the connection ended
        }
        synchronized (this) {
            kill(c);
        }
    }

    // Close C and forget it, losing its unapplied publishes.
    private void kill(C c) {
        c.dead = true;
        conns.remove(c);
        try {
            c.s.close();
        } catch (IOException e) {
            // closing is all we wanted
        }
    }

    private void send(C c, Encode msg) {
        if (!c.dead) {
            try {
                byte[] f = frame(msg);
                c.out.write(f);
                c.out.flush();
            } catch (IOException e) {
                kill(c);
            }
        }
    }

    private static x2.StreamId sid(St st, boolean lane) {
        x2.StreamId ret = new x2.StreamId();
        ret.set_part(0);
        ret.set_stream(st.idx);
        if (lane) {
            ret.set_lane(0);
        }
        return ret;
    }

    private St byId(long value) {
        x2.StreamId id = new x2.StreamId();
        id.value = value;
        for (St st : streams.values()) {
            if (st.idx == id.stream()) {
                return st;
            }
        }
        return null;
    }

    private void endRequest(C c, x2.RequestId req) {
        x2.GUEndRequestMsg e = new x2.GUEndRequestMsg();
        e.request_id = req;
        send(c, e);
    }

    private void handle(C c, byte[] f) {
        int type = (int)leU32(f, 0);
        switch (type) {
        case x2.UGConnectMsg.TYPE: {
            x2.UGConnectMsg m = x2.UGConnectMsg.decode(f, 0, f.length);
            x2.GUConnectMsg r = new x2.GUConnectMsg();
            r.heartbeat = m.heartbeat;
            c.pubcredit = m.pubcredit != 0;
            r.signature.signature = lib_x2prot.Client_Signature;
            send(c, r);
            break;
        }
        case x2.UGAuthMsg.TYPE: {
            x2.GUAuthMsg r = new x2.GUAuthMsg();
            boolean unavail = unavailLogins > 0;
            unavailLogins -= unavail ? 1 : 0;
            r.status.value = unavail ? x2.AuthStatus.unavailable : x2.AuthStatus.success;
            r.username = (unavail ? "" : "anon").getBytes(StandardCharsets.UTF_8);
            send(c, r);
            break;
        }
        case x2.UGOpenStreamMsg.TYPE: {
            x2.UGOpenStreamMsg m = x2.UGOpenStreamMsg.decode(f, 0, f.length);
            if (holdOpens) {
                heldOpens.add(new Object[] {c, m});
            } else {
                open(c, m);
            }
            break;
        }
        case x2.Seqmsg.TYPE: {
            x2.Seqmsg m = x2.Seqmsg.decode(f, 0, f.length);
            St st = byId(m.stream_id.value);
            Long line = st == null ? null : c.line.get(st.idx);
            if (line == null) {
                break;
            }
            if (m.seq.value > line || (m.seq.value == line && refuseSeqs > 0)) {
                x2.GUAckMsg a = new x2.GUAckMsg();
                a.stream_id = m.stream_id;
                a.beg_seq = m.seq.value;
                a.end_seq = m.seq.value;
                a.reason.value = m.seq.value > line ? x2.Reason.Future_seqno : x2.Reason.Unauthorized;
                refuseSeqs -= m.seq.value > line ? 0 : 1;
                send(c, a);
            } else if (m.seq.value == line) {
                c.line.put(st.idx, line + 1);
                c.nseq++;
                List<byte[]> rec = new ArrayList<>();
                rec.add(m.payload);
                // a record below the stream's eof is a resend, which the
                // gateway drops, as one that another connection of the writer
                // landed first
                long seq = m.seq.value;
                Runnable land = () -> {
                    if (seq == st.eof) {
                        apply(st, rec);
                    }
                };
                if (c.nseq == cutAfterSeq) {
                    cutAfterSeq = -1;
                    // the last loseLast publishes were never applied
                    kill(c);
                } else if (cutAfterSeq > 0 && c.nseq > cutAfterSeq - loseLast) {
                    c.unapplied.add(land);
                } else {
                    land.run();
                }
            }
            break;
        }
        case x2.UGSyncMsg.TYPE: {
            x2.UGSyncMsg m = x2.UGSyncMsg.decode(f, 0, f.length);
            St st = byId(m.stream_id.value);
            if (holdSyncs) {
                heldSyncs.add(new Object[] {c, st});
            } else if (refuseSyncs > 0) {
                refuseSyncs--;
                x2.GUErrorMsg e = new x2.GUErrorMsg();
                e.request_id.value = 1;
                e.reason.value = x2.Reason.Unauthorized;
                e.text = "sync refused".getBytes(java.nio.charset.StandardCharsets.UTF_8);
                send(c, e);
            } else {
                x2.GUSyncMsg r = new x2.GUSyncMsg();
                r.stream_id = sid(st, false);
                r.eof = st.eof;
                send(c, r);
            }
            break;
        }
        case x2.UGCloseStreamMsg.TYPE: {
            x2.UGCloseStreamMsg m = x2.UGCloseStreamMsg.decode(f, 0, f.length);
            St st = byId(m.stream_id.value);
            if (m.stream_id.lane() != new x2.StreamId().lane()) {
                c.line.remove(st.idx);
            } else {
                c.fetches.removeIf(x -> x.st == st);
            }
            ncloses++;
            x2.GUCloseStreamMsg r = new x2.GUCloseStreamMsg();
            r.stream_id = sid(st, false);
            r.reason.value = x2.Closereason.userreq;
            if (closeDelayMs > 0) {
                long ms = closeDelayMs;
                new Thread(() -> {
                    pause(ms);
                    synchronized (FakeGw.this) {
                        send(c, r);
                    }
                }).start();
            } else {
                send(c, r);
            }
            break;
        }
        case x2.UGFetchSuspendMsg.TYPE: {
            c.suspend = x2.UGFetchSuspendMsg.decode(f, 0, f.length).suspend;
            if (!c.suspend) {
                List<x2.UGFetchMsg> held = new ArrayList<>(c.held);
                c.held.clear();
                for (x2.UGFetchMsg m : held) {
                    openFetch(c, m);
                }
            }
            break;
        }
        case x2.UGFetchMsg.TYPE: {
            x2.UGFetchMsg m = x2.UGFetchMsg.decode(f, 0, f.length);
            fetchesGot.add(m);
            if (c.suspend) {
                c.held.add(m);
            } else {
                openFetch(c, m);
            }
            break;
        }
        case x2.UGEndRequestMsg.TYPE: {
            x2.UGEndRequestMsg m = x2.UGEndRequestMsg.decode(f, 0, f.length);
            naborts++;
            for (Fetch fe : new ArrayList<>(c.fetches)) {
                if (fe.req.value == m.request_id.value && fe.req.proc_id.value == m.request_id.proc_id.value) {
                    c.fetches.remove(fe);
                    x2.GUEndRequestMsg e = new x2.GUEndRequestMsg();
                    e.request_id = fe.req;
                    e.retcode = 1;
                    e.text = m.text;
                    send(c, e);
                }
            }
            break;
        }
        case x2.UGPubMsg.TYPE: {
            // a publish with an ack: the gateway numbers the messages
            x2.UGPubMsg m = x2.UGPubMsg.decode(f, 0, f.length);
            St st = byId(m.stream_id.value);
            List<byte[]> rec = new ArrayList<>();
            int off = 0;
            while (off + 8 <= m.record.length) {
                int len = (int)leU32(m.record, off + 4);
                rec.add(java.util.Arrays.copyOfRange(m.record, off, off + len));
                off += len;
            }
            long beg = st.eof;
            apply(st, rec);
            x2.GUAckMsg a = new x2.GUAckMsg();
            a.request_id = m.request_id;
            a.stream_id = sid(st, false);
            a.beg_seq = beg;
            a.end_seq = st.eof;
            a.reason.value = x2.Reason.Success;
            send(c, a);
            break;
        }
        case x2.UGCmdMsg.TYPE: {
            x2.UGCmdMsg m = x2.UGCmdMsg.decode(f, 0, f.length);
            answerCmd(c, m.request_id, new String(m.payload, StandardCharsets.UTF_8));
            break;
        }
        case x2.UGSetWatchRateMsg.TYPE: {
            // something the x2cli library passes through: the end of a request it
            // never made
            x2.GUEndRequestMsg e = new x2.GUEndRequestMsg();
            e.request_id.proc_id.value = 7;
            e.request_id.value = 999;
            send(c, e);
            break;
        }
        case x2.UGPubcreditMsg.TYPE: {
            // a stall report: let go of the count and grant room past it
            x2.UGPubcreditMsg m = x2.UGPubcreditMsg.decode(f, 0, f.length);
            nstalls++;
            grant(c, m.nbyte + window);
            break;
        }
        case x2.UGQueryKeyMsg.TYPE:
            // a key query, which the gateway keeps for the test and leaves
            // unanswered
            queries.add(x2.UGQueryKeyMsg.decode(f, 0, f.length));
            break;
        default:
            // heartbeats and settings
            break;
        }
    }

    // Answer the command LINE under REQ as x2gw does: stderr text for a failed
    // command or a notice, the x2rest.Cmdstat footer with its status on stdout, and the end
    // of the request with retcode 0, whose text echoes the line.
    private void answerCmd(C c, x2.RequestId req, String line) {
        cmds.add(line);
        if (!holdCmd) {
            String fail = cmdFail.get(line);
            String stderr = fail != null ? fail : cmdNotice.get(line);
            if (stderr != null) {
                output(c, req, "stderr", stderr + "\n");
            }
            output(c, req, "stdout", "x2rest.Cmdstat  lines:0  status:" + (fail == null ? "0" : "1") + "  benign:N\n");
            x2.GUEndRequestMsg e = new x2.GUEndRequestMsg();
            e.request_id = req;
            e.text = line.getBytes(StandardCharsets.UTF_8);
            send(c, e);
        }
    }

    // Send one GUCmdOutputMsg of log category LOGCAT and text TEXT to C.
    private void output(C c, x2.RequestId req, String logcat, String text) {
        x2.GUCmdOutputMsg o = new x2.GUCmdOutputMsg();
        o.request_id = req;
        o.logcat = logcat.getBytes(StandardCharsets.UTF_8);
        o.text = text.getBytes(StandardCharsets.UTF_8);
        send(c, o);
    }

    // Answer open M of C: a writer open creates its stream unless refuseWrites
    // names it, and a read open of a stream that does not exist is refused.  The end of the open follows
    // while holdOpenEnds is clear.
    private void open(C c, x2.UGOpenStreamMsg m) {
        String name = new String(m.name, StandardCharsets.UTF_8);
        name = aliases.getOrDefault(name, name);
        boolean write = m.mode.value != x2.Openmode.read;
        boolean denied = write && refuseWrites.contains(name);
        St st = denied ? null : write ? stream(name) : streams.get(name);
        if (st == null) {
            x2.GUErrorMsg e = new x2.GUErrorMsg();
            e.request_id = m.request_id;
            e.reason.value = denied ? x2.Reason.Unauthorized : x2.Reason.Bad_stream_name;
            e.text = m.name;
            send(c, e);
        } else {
            if (write) {
                c.line.put(st.idx, st.eof);
            }
            if (write && c.pubcredit && window > 0 && !c.granted) {
                c.granted = true;
                grant(c, window);
            }
            nopens.merge(name, 1, Integer::sum);
            x2.GUOpenStreamResponseMsg r = new x2.GUOpenStreamResponseMsg();
            r.request_id = m.request_id;
            r.stream_id = sid(st, m.mode.value == x2.Openmode.lane);
            r.end_seq = st.eof;
            r.name = m.name;
            send(c, r);
        }
        if (!holdOpenEnds) {
            endRequest(c, m.request_id);
        }
    }

    // Grant C a pubcredit limit of MAXBYTE on partition 0.
    private void grant(C c, long maxbyte) {
        x2.GUPubcreditMsg g = new x2.GUPubcreditMsg();
        g.stream_id = new x2.StreamId();
        g.stream_id.set_part(0);
        g.maxbyte = maxbyte;
        send(c, g);
    }

    private void openFetch(C c, x2.UGFetchMsg m) {
        Fetch fe = new Fetch();
        fe.req = m.request_id;
        fe.st = byId(m.stream_id.value);
        fe.next = m.beg_seq;
        fe.end = m.end_seq;
        c.fetches.add(fe);
        serveFetch(c, fe);
    }

    // Send FE every whole record from its next position to its end or the
    // eof, and end it once it reaches its end.
    private void serveFetch(C c, Fetch fe) {
        long pos = 0;
        for (List<byte[]> rec : fe.st.recs) {
            long recEnd = pos + rec.size();
            boolean want = Long.compareUnsigned(fe.next, recEnd) < 0 && Long.compareUnsigned(fe.next, fe.end) < 0;
            if (want && !c.dead) {
                pause(txnDelayMs);
                ByteArrayOutputStream payload = new ByteArrayOutputStream();
                for (byte[] m : rec) {
                    payload.write(m, 0, m.length);
                }
                x2.Txnmsg t = new x2.Txnmsg();
                t.stream_id = sid(fe.st, false);
                t.part_seq.value = pos;
                t.stream_seq.value = pos;
                t.lane_seq.value = -1L;
                t.seq_time.value = 1_000_000L + pos;
                t.event_time.value = 2_000_000L + pos;
                t.nmsg = rec.size();
                t.payload = payload.toByteArray();
                send(c, t);
                fe.next = recEnd;
                c.ntxn++;
                if (failAfter > 0) {
                    failAfter -= rec.size();
                    if (failAfter <= 0) {
                        failAfter = 0;
                        c.fetches.remove(fe);
                        x2.GUEndRequestMsg e = new x2.GUEndRequestMsg();
                        e.request_id = fe.req;
                        e.retcode = 1;
                        e.text = "failed".getBytes();
                        send(c, e);
                        return;
                    }
                }
                if (c.ntxn == cutAfterTxn) {
                    cutAfterTxn = -1;
                    kill(c);
                }
            }
            pos = recEnd;
        }
        if (!c.dead && Long.compareUnsigned(fe.next, fe.end) >= 0) {
            c.fetches.remove(fe);
            endRequest(c, fe.req);
        }
    }

    private static void pause(long ms) {
        if (ms > 0) {
            try {
                Thread.sleep(ms);
            } catch (InterruptedException e) {
                Thread.currentThread().interrupt();
            }
        }
    }

    // Land record REC on ST and serve it to every fetch open on ST.
    private void apply(St st, List<byte[]> rec) {
        st.recs.add(rec);
        st.eof += rec.size();
        for (C c : new ArrayList<>(conns)) {
            for (Fetch fe : new ArrayList<>(c.fetches)) {
                if (fe.st == st) {
                    serveFetch(c, fe);
                }
            }
        }
    }

    @Override
    public synchronized void close() throws IOException {
        ss.close();
        for (C c : new ArrayList<>(conns)) {
            kill(c);
        }
    }

    // The wire form of MSG.
    static byte[] frame(Encode msg) {
        byte[] ret = new byte[msg.size()];
        msg.encode(ret, 0);
        return ret;
    }

    // The little-endian u32 at buf[off].
    static long leU32(byte[] b, int off) {
        return (b[off] & 0xffL) | (b[off + 1] & 0xffL) << 8 | (b[off + 2] & 0xffL) << 16 | (b[off + 3] & 0xffL) << 24;
    }

    // Read one whole frame from IN, or return null at the end of input.
    static byte[] readFrame(InputStream in) throws IOException {
        byte[] hdr = in.readNBytes(8);
        byte[] ret = null;
        if (hdr.length == 8) {
            int len = (int)leU32(hdr, 4);
            ret = new byte[len];
            System.arraycopy(hdr, 0, ret, 0, 8);
            if (in.readNBytes(ret, 8, len - 8) != len - 8) {
                throw new IOException("frame cut short");
            }
        } else if (hdr.length != 0) {
            throw new IOException("header cut short");
        }
        return ret;
    }

    // The data of message M: the data of an x2.RawMsg, or M whole.
    static byte[] dataOf(byte[] m) {
        return m.length >= 8 && leU32(m, 0) == x2.RawMsg.TYPE ? x2.RawMsg.decode(m, 0, m.length).data : m;
    }
}
