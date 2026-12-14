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
// Source: java/test/x2/LoopbackTest.java
//

package x2;

import gen.x2;
import port.algo_lib;
import x2.x2cli.X2cli;

import java.nio.charset.StandardCharsets;
import java.time.Duration;
import java.util.ArrayList;
import java.util.List;

// The x2cli library run by the loop against the scripted gateway (FakeGw), at
// the level of its requests and events: opens, fetches and aborts, publishes,
// syncs and publishes with an ack, pubcredit, messages passed through, the
// refusals, a producer that publishes across reopens, a reader whose connection
// is cut, and the gateway's revokes and refusals.  Run it with java -cp
// <classes> x2.LoopbackTest; it exits 1 on a failure.
public final class LoopbackTest {
    private LoopbackTest() {
    }

    public static void main(String[] args) throws Exception {
        openFetchAbort();
        publishSyncAck();
        pubcredit();
        sendCutRefused();
        releaseUnanswered();
        refusals();
        publishAcrossReopen();
        readerCut();
        revokeKeepsRead();
        refusedSync();
        readFailedFetch();
        reopenAtSameEof();
        adminCommands();
        adminLost();
        adminInUse();
        adminNotice();
        adminSsimVal();
        resendCloseBehindSync(false);
        resendCloseBehindSync(true);
        System.out.println(Check.nfail == 0 ? "PASS" : "FAILED " + Check.nfail);
        System.exit(Check.nfail == 0 ? 0 : 1);
    }

    // The Options of a run against GW: no heartbeats, a 10 ms tick and a 20 ms
    // backoff.  -Dtrace prints the frames.
    static Options opts(FakeGw gw) {
        Options o = new Options(gw.addr());
        o.heartbeat = false;
        o.tick = Duration.ofMillis(10);
        o.connBackoff = Duration.ofMillis(20);
        o.trace = System.getProperty("trace") != null;
        return o;
    }

    // The frame of MSG.
    static byte[] frame(gen.Encode msg) {
        return FakeGw.frame(msg);
    }

    // What a fetch delivered: the data of each message, its position, and the
    // FetchEnd that ended the fetch, or null.
    static final class Read {
        final List<byte[]> data = new ArrayList<>();
        final List<Long> seqs = new ArrayList<>();
        Event.FetchEnd end;
    }

    // The messages that fetch RID on stream id SID delivers to H, until its
    // FetchEnd, until N messages came, or until no event came for 5 seconds.
    static Read collect(Harness h, long rid, long sid, int n) throws InterruptedException {
        Read ret = new Read();
        boolean more = true;
        while (more && ret.data.size() < n) {
            Event ev = h.poll(Duration.ofSeconds(5));
            if (ev instanceof Event.Records r && r.rid() == rid) {
                for (Message m : r.messages(sid)) {
                    ret.data.add(m.data());
                    ret.seqs.add(m.seq);
                }
            } else if (ev instanceof Event.FetchEnd f && f.rid() == rid) {
                ret.end = f;
            }
            more = ev != null && ret.end == null;
        }
        return ret;
    }

    // TRUE when SEQS runs from FROM one by one.
    static boolean oneByOne(List<Long> seqs, long from) {
        boolean ret = true;
        for (int i = 0; i < seqs.size(); i++) {
            ret = ret && seqs.get(i) == from + i;
        }
        return ret;
    }

    // Open a stream for reading, fetch part of a record of three messages, and
    // check the skip and the carriers; then abort a tail fetch:
    // 1. Append one record of three messages to /s/a, and open /s/a to read.
    // 2. Check that AuthOk names anon, and that Opened and OpenEnd answer
    //    request 1 with eof 3.
    // 3. Fetch [1, 3), and check that Records skips one message and yields
    //    messages 1 and 2 with the record's carriers, and that FetchEnd ends
    //    the fetch with retcode 0.
    // 4. Fetch the tail from 3 and abort it, and check that FetchEnd ends it
    //    with retcode 1 and that the gateway took one abort.
    // 5. Leave, and check that Ended says Success and the run returns.
    static void openFetchAbort() throws Exception {
        try (FakeGw gw = new FakeGw()) {
            gw.append("/s/a", Check.rec("a", 0), Check.rec("a", 1), Check.rec("a", 2));
            Harness h = new Harness(opts(gw));
            Event.AuthOk ok = h.next(Event.AuthOk.class);
            Check.ok(ok != null && ok.user().equals("anon"), "AuthOk names anon");
            Check.ok(h.call(c -> c.open(1, "/s/a", x2.Openmode.read, 'A')) == null, "the open is taken");
            Event.Opened o = h.next(Event.Opened.class);
            Check.ok(o != null && o.rid() == 1 && o.eof() == 3 && o.name().equals("/s/a"), "Opened answers request 1 with eof 3");
            Event.OpenEnd e = h.next(Event.OpenEnd.class);
            Check.ok(e != null && e.rid() == 1, "OpenEnd completes it");
            h.call(c -> c.fetch(2, o.sid(), 1, 3, 1));
            Event.Records r = h.next(Event.Records.class);
            List<Message> msgs = r.messages(o.sid());
            Check.ok(r.rid() == 2 && r.skip() == 1 && msgs.size() == 2 && msgs.get(0).seq == 1,
                "Records of a three-message record from position 1 yields messages 1 and 2");
            Check.ok(new String(msgs.get(1).data(), StandardCharsets.UTF_8).equals("a-2") && msgs.get(1).partSeq == 2
                && msgs.get(1).seqTime == 1_000_000L, "with each message's payload and the record's carriers");
            Event.FetchEnd fe = h.next(Event.FetchEnd.class);
            Check.ok(fe != null && fe.rid() == 2 && fe.retcode() == 0, "FetchEnd retcode 0 once the range is delivered");
            h.call(c -> c.fetch(3, o.sid(), 3, Client.TAIL, 1));
            h.call(c -> c.fetchAbort(3, "enough"));
            Event.FetchEnd fa = h.next(Event.FetchEnd.class);
            Check.ok(fa != null && fa.rid() == 3 && fa.retcode() == 1 && gw.naborts == 1, "an aborted tail fetch ends with retcode 1");
            h.call(c -> c.leave());
            Event.Ended end = h.next(Event.Ended.class);
            Check.ok(end != null && end.reason() == x2.Reason.Success && h.join() && h.end == null,
                "leave ends the x2cli library with Success, and the run returns");
        }
    }

    // Publish and sync, refuse a record, publish with an ack, and read back:
    // 1. Open /s/b for writing, publish two records at its eof, and sync.
    //    Check that SyncEnd answers with eof 2.
    // 2. Have the gateway refuse the next record, publish it, and check that
    //    Rejected names seqno 2 and the reason.
    // 3. Publish with an ack, and check that Acked gives positions [2, 3).
    // 4. Fetch [0, 3), and check that the stream holds b-0, b-1 and the ack's.
    static void publishSyncAck() throws Exception {
        try (FakeGw gw = new FakeGw(); Harness h = new Harness(opts(gw))) {
            h.next(Event.AuthOk.class);
            h.call(c -> c.open(1, "/s/b", x2.Openmode.lane, 'A'));
            Event.Opened o = h.next(Event.Opened.class);
            long sid = o.sid();
            h.call(c -> c.publish(sid, o.eof(), Client.raw(Check.rec("b", 0)), Client.raw(Check.rec("b", 1))));
            h.call(c -> c.sync(sid));
            Event.SyncEnd y = h.next(Event.SyncEnd.class);
            Check.ok(y != null && y.sid() == sid && y.why() == x2.UASyncEndMsg.why_answered && y.eof() == 2,
                "SyncEnd answers the sync with eof 2");
            gw.refuseSeqs = 1;
            h.call(c -> c.publish(sid, 2, Client.raw(Check.rec("b", 2))));
            Event.Rejected rj = h.next(Event.Rejected.class);
            Check.ok(rj != null && rj.rid() == Event.NO_REQUEST && rj.beg() == 2 && rj.reason() == x2.Reason.Unauthorized,
                "Rejected names the refused seqno and the reason");
            h.call(c -> c.publishAck(3, sid, Client.raw("acked".getBytes(StandardCharsets.UTF_8))));
            Event.Acked a = h.next(Event.Acked.class);
            Check.ok(a != null && a.rid() == 3 && a.beg() == 2 && a.end() == 3, "Acked gives the positions the gateway numbered");
            Check.ok(Check.same(gw.contents("/s/b"), List.of(Check.rec("b", 0), Check.rec("b", 1), "acked".getBytes(StandardCharsets.UTF_8))),
                "the stream holds both records and the ack's");
        }
    }

    // Publish ten records under a pubcredit window that holds four, and check
    // that each refusal for room names the first record not sent, PubRoom
    // follows, and every record lands once:
    // 1. Grant a window of 4 records, ask for pubcredit, and open /s/p for
    //    writing.
    // 2. Publish the records from the next one not sent; on why_no_room wait for
    //    PubRoom and publish again from the refusal's seq.
    // 3. Check that at least one publish was refused for room, that the
    //    gateway took a stall report, and that the stream holds all ten.
    static void pubcredit() throws Exception {
        try (FakeGw gw = new FakeGw()) {
            List<byte[]> src = Check.source("p", 10);
            byte[] one = Client.raw(src.get(0));
            gw.window = 4L * (one.length + 48);
            Options o = opts(gw);
            o.pubcredit = true;
            try (Harness h = new Harness(o)) {
                h.next(Event.AuthOk.class);
                h.call(c -> c.open(1, "/s/p", x2.Openmode.lane, 'A'));
                Event.Opened op = h.next(Event.Opened.class);
                long seq = op.eof();
                int nroom = 0;
                boolean sane = true;
                while (seq < src.size() && sane) {
                    long from = seq;
                    x2.Refusal r = h.call(c -> {
                        byte[][] recs = new byte[src.size() - (int)from][];
                        for (int i = 0; i < recs.length; i++) {
                            recs[i] = Client.raw(src.get((int)from + i));
                        }
                        return c.publish(op.sid(), from, recs);
                    });
                    seq = r == null ? src.size() : r.seq;
                    sane = r == null || r.why == x2.Refusal.why_no_room && r.seq > from;
                    if (r != null) {
                        nroom++;
                        sane = sane && h.next(Event.PubRoom.class) != null;
                    }
                }
                h.call(c -> c.sync(op.sid()));
                Event.SyncEnd y = h.next(Event.SyncEnd.class);
                Check.ok(sane && nroom > 0 && gw.nstalls > 0, "a publish past the window is refused for room part way, and PubRoom follows ("
                    + nroom + " refusals)");
                Check.ok(y != null && y.eof() == 10 && Check.same(gw.contents("/s/p"), src), "every record lands once");
            }
        }
    }

    // Send a message as it is, cut a reader's connection, and open a stream the
    // gateway lacks:
    // 1. Append five records to /s/c, open it to read, and fetch its tail.
    //    Collect records 0 to 4.
    // 2. Send UGSetWatchRateMsg, which the gateway answers with an end of a
    //    request the x2cli library never made, and check that it arrives as
    //    GwMsg.
    // 3. Cut the connection at the gateway, wait for the reopen, append a
    //    record, and check that the fetch goes on at position 5, delivering
    //    each record once.
    // 4. Open /s/none, and check that GwError refuses it and OpenEnd follows.
    static void sendCutRefused() throws Exception {
        try (FakeGw gw = new FakeGw(); Harness h = new Harness(opts(gw))) {
            for (int i = 0; i < 5; i++) {
                gw.append("/s/c", Check.rec("c", i));
            }
            h.next(Event.AuthOk.class);
            h.call(c -> c.open(1, "/s/c", x2.Openmode.read, 'A'));
            Event.Opened o = h.next(Event.Opened.class);
            h.call(c -> c.fetch(2, o.sid(), 0, Client.TAIL, 1));
            Read got = collect(h, 2, o.sid(), 5);
            Check.ok(Check.same(got.data, Check.source("c", 5)) && oneByOne(got.seqs, 0), "the tail fetch takes records 0 to 4");
            x2.Refusal sent = h.call(c -> c.send(frame(new x2.UGSetWatchRateMsg())));
            Event.GwMsg gm = h.next(Event.GwMsg.class);
            Check.ok(sent == null && gm != null && FakeGw.leU32(gm.msg(), 0) == x2.GUEndRequestMsg.TYPE, "a message sent as it is is answered by GwMsg");
            gw.cut();
            Check.ok(h.next(Event.Disconnected.class) != null, "a cut connection is Disconnected");
            Event.Opened again = h.next(Event.Opened.class);
            Check.ok(again != null && again.reopen() && again.rid() == 1, "and the stream opens again under the open's id, as a reopen");
            gw.append("/s/c", Check.rec("c", 5));
            got = collect(h, 2, o.sid(), 1);
            Check.ok(got.data.size() == 1 && got.seqs.get(0) == 5, "the fetch goes on at position 5, delivering each record once");
            h.call(c -> c.open(3, "/s/none", x2.Openmode.read, 'A'));
            Event.GwError ge = h.next(Event.GwError.class);
            Event.OpenEnd oe = h.next(Event.OpenEnd.class, e -> e.rid() == 3);
            Check.ok(ge != null && ge.rid() == 3 && ge.reason() == x2.Reason.Bad_stream_name && oe != null,
                "an open the gateway refuses gets GwError under its id, then OpenEnd");
        }
    }

    // Release an open that the gateway has not answered, and check that the
    // close the x2cli library sends of the stream that the late answer opens
    // is quiet, since the app never held that stream:
    // 1. Hold the gateway's opens, open a stream for append, and release the
    //    open.
    // 2. Let the gateway answer the open, and wait until it answered the
    //    library's close of the stream.
    // 3. Send a message whose answer follows the close's answer, and check
    //    that no Closed, Opened or OpenEnd came ahead of that answer.
    static void releaseUnanswered() throws Exception {
        try (FakeGw gw = new FakeGw(); Harness h = new Harness(opts(gw))) {
            h.next(Event.AuthOk.class);
            synchronized (gw) {
                gw.holdOpens = true;
            }
            h.call(c -> c.open(1, "/s/r", x2.Openmode.append, 'A'));
            long deadline = System.nanoTime() + 5_000_000_000L;
            while (gw.nheldOpens() == 0 && System.nanoTime() < deadline) {
                Thread.sleep(5);
            }
            h.call(c -> c.closeOpen(1));
            gw.releaseOpens();
            while (gw.ncloses() == 0 && System.nanoTime() < deadline) {
                Thread.sleep(5);
            }
            h.call(c -> c.send(frame(new x2.UGSetWatchRateMsg())));
            boolean quiet = true;
            boolean answered = false;
            while (!answered && System.nanoTime() < deadline) {
                Event ev = h.poll(Duration.ofMillis(100));
                quiet = quiet && !(ev instanceof Event.Closed || ev instanceof Event.Opened || ev instanceof Event.OpenEnd);
                answered = ev instanceof Event.GwMsg;
            }
            Check.ok(gw.ncloses() == 1 && answered && quiet, "a released open's late answer is closed quietly");
        }
    }

    // Make each refusal of the x2cli library, and check its why:
    // 1. Open /t/q for writing, and open its id again (in_use) and an id at 2^40
    //    (reserved).
    // 2. Publish on an id no open answered (unknown), past the next position
    //    (past_next, with the publish's seq), and a payload that does not split
    //    into frames (unknown).
    // 3. Sync twice (in_use), fetch the stream twice (in_use), and send a
    //    message the library sends itself (reserved) and one that does not
    //    decode (unknown).
    // 4. Open /t/ro to read, and publish on it (read_only).
    // 5. Cut the connection at the gateway, wait for Disconnected, and publish
    //    while the backoff holds the next dial (not_open).
    // 6. Leave, and open from the Ended handler (not_running).
    static void refusals() throws Exception {
        try (FakeGw gw = new FakeGw()) {
            gw.append("/t/ro", Check.rec("ro", 0));
            Options o = opts(gw);
            o.connBackoff = Duration.ofSeconds(30);
            x2.Refusal[] afterEnd = new x2.Refusal[1];
            Handler app = (c, ev) -> {
                if (ev instanceof Event.Ended) {
                    afterEnd[0] = c.open(9, "/t/q", x2.Openmode.read, 'A');
                }
            };
            try (Harness h = new Harness(o, app)) {
                h.next(Event.AuthOk.class);
                h.call(c -> c.open(1, "/t/q", x2.Openmode.lane, 'A'));
                Event.Opened q = h.next(Event.Opened.class);
                long sid = q.sid();
                byte[] rec = Client.raw(Check.rec("q", 0));
                Check.ok(why(h.call(c -> c.open(1, "/t/q", x2.Openmode.lane, 'A'))) == x2.Refusal.why_in_use,
                    "an open under an id in use is refused why_in_use");
                Check.ok(why(h.call(c -> c.open(X2cli.CLI_ID_BASE, "/t/q", x2.Openmode.lane, 'A'))) == x2.Refusal.why_reserved,
                    "an id at 2^40 is refused why_reserved");
                Check.ok(why(h.call(c -> c.publish(12345, 0, rec))) == x2.Refusal.why_unknown,
                    "a publish on a stream no open answered is refused why_unknown");
                x2.Refusal past = h.call(c -> c.publish(sid, q.eof() + 1, rec));
                Check.ok(why(past) == x2.Refusal.why_past_next && past.seq == q.eof() + 1,
                    "a publish past the next position is refused why_past_next, whole");
                Check.ok(why(h.call(c -> c.publish(sid, q.eof(), new byte[] {1, 2, 3}))) == x2.Refusal.why_unknown,
                    "a payload that does not split is refused why_unknown");
                // both syncs go in one input, so the gateway's answer comes after them
                x2.Refusal[] syncs = h.call(c -> new x2.Refusal[] {c.sync(sid), c.sync(sid)});
                Check.ok(syncs[0] == null && why(syncs[1]) == x2.Refusal.why_in_use,
                    "a second sync while one is owed is refused why_in_use");
                Check.ok(h.next(Event.SyncEnd.class) != null, "and the first one ends");
                Check.ok(h.call(c -> c.fetch(2, sid, 0, Client.TAIL, 1)) == null && why(h.call(c -> c.fetch(3, sid, 0, Client.TAIL, 1))) == x2.Refusal.why_in_use,
                    "a second fetch of a stream is refused why_in_use");
                Check.ok(why(h.call(c -> c.send(frame(new x2.UGOpenStreamMsg())))) == x2.Refusal.why_reserved,
                    "a message the library sends itself is refused why_reserved");
                Check.ok(why(h.call(c -> c.send(new byte[] {1, 2, 3}))) == x2.Refusal.why_unknown,
                    "a send that does not decode is refused why_unknown");
                h.call(c -> c.open(4, "/t/ro", x2.Openmode.read, 'A'));
                Event.Opened ro = h.next(Event.Opened.class, e -> e.rid() == 4);
                Check.ok(why(h.call(c -> c.publish(ro.sid(), 1, rec))) == x2.Refusal.why_read_only,
                    "a publish where the library holds no write role is refused why_read_only");
                gw.cut();
                h.next(Event.Disconnected.class);
                x2.Refusal cut = h.call(c -> c.publish(sid, q.eof(), rec));
                Check.ok(why(cut) == x2.Refusal.why_not_open, "a publish with no connection is refused why_not_open");
                h.call(c -> c.leave());
                Check.ok(h.join() && why(afterEnd[0]) == x2.Refusal.why_not_running, "a request after Ended is refused why_not_running");
            }
        }
    }

    // The why of refusal R, or 0 for none.
    static int why(x2.Refusal r) {
        return r == null ? 0 : r.why;
    }

    // A producer that numbers its records from 0 and publishes each one as its
    // input says it is ready.  It keeps its next seqno in a plain field, sets
    // it to the eof of every Opened, and publishes from there what is ready.
    // It writes down the first seqno it publishes after each reopen.
    static final class Producer implements Handler {
        final List<byte[]> src;
        long sid;
        boolean openSent;
        boolean opened;
        long next;
        int ready;
        int nreopen;
        final List<long[]> afterReopen = new ArrayList<>();
        boolean reopenPending;
        int nrejected;

        Producer(List<byte[]> src) {
            this.src = src;
        }

        // Open /t/p for writing on the first login, publish what is ready from
        // the eof of each Opened, and count the gateway's refusals.
        @Override
        public void event(Client c, Event ev) {
            if (ev instanceof Event.AuthOk && !openSent) {
                openSent = true;
                c.open(1, "/t/p", x2.Openmode.lane, 'A');
            } else if (ev instanceof Event.Opened o) {
                sid = o.sid();
                if (opened) {
                    nreopen++;
                    reopenPending = true;
                }
                opened = true;
                next = o.eof();
                publish(c, o.eof());
            } else if (ev instanceof Event.Rejected) {
                nrejected++;
            }
        }

        // Record K of the source is ready.
        void ready(Client c, int k) {
            ready = Math.max(ready, k + 1);
            publish(c, -1);
        }

        // Publish what is ready from NEXT.  EOF is the eof of the Opened that
        // calls it, or -1.
        void publish(Client c, long eof) {
            while (opened && next < ready) {
                x2.Refusal r = c.publish(sid, next, Client.raw(src.get((int)next)));
                if (r != null) {
                    return;
                }
                if (reopenPending) {
                    reopenPending = false;
                    afterReopen.add(new long[] {eof, next});
                }
                next++;
            }
        }
    }

    // Publish across lost connections, and check that a publish after a reopen
    // goes at the reopen's eof and that no record is dropped or doubled:
    // 1. Have the gateway cut the producer's connection at its 30th publish and
    //    lose the last 5 it took, as a crash does.
    // 2. Make records 0 to 99 ready from another thread, one at a time, and wait
    //    until the producer published them all after the reopen.
    // 3. Make records 100 to 199 ready the same way, and cut the connection at
    //    the gateway right after record 100 is published.
    // 4. Wait until the producer published them all after the second reopen.
    //    A sync made before the client learns of the cut would go out again
    //    ahead of the replay, and answer with the eof before it.
    // 5. Sync, and check that the sync answers with eof 200, that the stream
    //    holds each record once in order, that the gateway refused no record,
    //    and that each first publish after a reopen went at that reopen's eof.
    static void publishAcrossReopen() throws Exception {
        try (FakeGw gw = new FakeGw()) {
            gw.cutAfterSeq = 30;
            gw.loseLast = 5;
            List<byte[]> src = Check.source("p", 200);
            Producer p = new Producer(src);
            Input.Queue<Integer> ready = Input.queue((c, k) -> {
                p.ready(c, k);
                if (k == 100) {
                    gw.cut();
                }
            });
            try (Harness h = new Harness(opts(gw), p, ready)) {
                long deadline = System.nanoTime() + 10_000_000_000L;
                for (int k = 0; k < 100; k++) {
                    ready.put(k);
                }
                while (!h.call(c -> p.nreopen >= 1 && p.next == 100) && System.nanoTime() < deadline) {
                    Thread.sleep(10);
                }
                for (int k = 100; k < src.size(); k++) {
                    ready.put(k);
                }
                while (!h.call(c -> p.nreopen >= 2 && p.next == src.size()) && System.nanoTime() < deadline) {
                    Thread.sleep(10);
                }
                boolean synced = false;
                long eof = -1;
                while (!synced && System.nanoTime() < deadline) {
                    boolean took = h.call(c -> p.next == src.size() && c.sync(p.sid) == null);
                    if (took) {
                        Event.SyncEnd y = h.next(Event.SyncEnd.class);
                        synced = y != null && y.why() == x2.UASyncEndMsg.why_answered;
                        eof = synced ? y.eof() : -1;
                    } else {
                        Thread.sleep(10);
                    }
                }
                boolean atEof = !p.afterReopen.isEmpty();
                for (long[] a : p.afterReopen) {
                    atEof = atEof && a[0] == a[1];
                }
                Check.ok(synced && eof == 200, "the producer's records sync at eof 200 (" + eof + ")");
                Check.ok(p.nreopen >= 2 && atEof, "each first publish after a reopen goes at the reopen's eof (" + p.nreopen + " reopens)");
                Check.ok(p.nrejected == 0 && Check.same(gw.contents("/t/p"), src), "the stream holds each record once, in order, and none was refused");
            }
        }
    }

    // A stream of 50 records of three messages; the gateway cuts the reader's
    // connection after its 7th record, mid-read, and the read goes on.  Check
    // that the read takes positions 0 to 149 once each, in order.
    static void readerCut() throws Exception {
        try (FakeGw gw = new FakeGw()) {
            List<byte[]> want = new ArrayList<>();
            for (int i = 0; i < 50; i++) {
                gw.append("/t/r", Check.rec("r", 3 * i), Check.rec("r", 3 * i + 1), Check.rec("r", 3 * i + 2));
                want.addAll(List.of(Check.rec("r", 3 * i), Check.rec("r", 3 * i + 1), Check.rec("r", 3 * i + 2)));
            }
            gw.cutAfterTxn = 7;
            try (Harness h = new Harness(opts(gw))) {
                h.next(Event.AuthOk.class);
                h.call(c -> c.open(1, "/t/r", x2.Openmode.read, 'A'));
                Event.Opened o = h.next(Event.Opened.class);
                h.call(c -> c.fetch(2, o.sid(), 0, 150, 1));
                Read got = collect(h, 2, o.sid(), 150);
                Check.ok(gw.nconn() == 2 && Check.same(got.data, want) && oneByOne(got.seqs, 0), "a read cut by the gateway takes every position once, in order");
            }
        }
    }

    // Write and read one stream, revoke the write role, and check that the
    // read goes on:
    // 1. Open /t/v for writing and publish a record; open it again to read and
    //    fetch its tail.
    // 2. Revoke /t/v at the gateway, and check that WriteEnd tells the write
    //    open with reason revoked, and that a publish is then refused why_read_only.
    // 3. Append a record at the gateway, and check that the fetch delivers it.
    static void revokeKeepsRead() throws Exception {
        try (FakeGw gw = new FakeGw(); Harness h = new Harness(opts(gw))) {
            h.next(Event.AuthOk.class);
            h.call(c -> c.open(1, "/t/v", x2.Openmode.lane, 'A'));
            Event.Opened w = h.next(Event.Opened.class);
            h.call(c -> c.publish(w.sid(), w.eof(), Client.raw(Check.rec("v", 0))));
            h.call(c -> c.open(2, "/t/v", x2.Openmode.read, 'A'));
            h.next(Event.Opened.class, e -> e.rid() == 2);
            h.call(c -> c.fetch(3, w.sid(), 0, Client.TAIL, 1));
            collect(h, 3, w.sid(), 1);
            gw.closeStream("/t/v", x2.Closereason.revoked);
            Event.WriteEnd we = h.next(Event.WriteEnd.class);
            Check.ok(we != null && we.rid() == 1 && we.why() == x2.UAWriteEndMsg.why_closed && we.closereason() == x2.Closereason.revoked,
                "a revoke tells the write open WriteEnd, reason revoked");
            Check.ok(why(h.call(c -> c.publish(w.sid(), 1, Client.raw(Check.rec("v", 1))))) == x2.Refusal.why_read_only,
                "and a publish is then refused why_read_only");
            gw.append("/t/v", Check.rec("v", 9));
            Read got = collect(h, 3, w.sid(), 1);
            Check.ok(got.data.size() == 1 && got.seqs.get(0) == 1, "the read goes on after the revoke");
        }
    }

    // Have the gateway refuse a sync, and check that SyncEnd says so and the
    // stream syncs again.
    static void refusedSync() throws Exception {
        try (FakeGw gw = new FakeGw(); Harness h = new Harness(opts(gw))) {
            h.next(Event.AuthOk.class);
            h.call(c -> c.open(1, "/t/y", x2.Openmode.lane, 'A'));
            Event.Opened o = h.next(Event.Opened.class);
            h.call(c -> c.publish(o.sid(), 0, Client.raw(Check.rec("y", 0))));
            gw.refuseSyncs = 1;
            h.call(c -> c.sync(o.sid()));
            Event.SyncEnd y = h.next(Event.SyncEnd.class);
            Check.ok(y != null && y.why() == x2.UASyncEndMsg.why_refused && y.reason() == x2.Reason.Unauthorized && y.text().equals("sync refused"),
                "a refused sync ends with SyncEnd why_refused, the gateway's reason and text");
            h.call(c -> c.sync(o.sid()));
            Event.SyncEnd y2 = h.next(Event.SyncEnd.class);
            Check.ok(y2 != null && y2.why() == x2.UASyncEndMsg.why_answered && y2.eof() == 1, "and the stream syncs again");
        }
    }

    // Have the gateway end a fetch with an error after two records, and check
    // that FetchEnd says retcode 1 after the records that came.
    static void readFailedFetch() throws Exception {
        try (FakeGw gw = new FakeGw()) {
            for (int i = 0; i < 5; i++) {
                gw.append("/t/f", Check.rec("f", i));
            }
            gw.failAfter = 2;
            try (Harness h = new Harness(opts(gw))) {
                h.next(Event.AuthOk.class);
                h.call(c -> c.open(1, "/t/f", x2.Openmode.read, 'A'));
                Event.Opened o = h.next(Event.Opened.class);
                h.call(c -> c.fetch(2, o.sid(), 0, 5, 1));
                Read got = collect(h, 2, o.sid(), 5);
                Check.ok(got.data.size() == 2 && oneByOne(got.seqs, 0), "the fetch delivers the records that came before the error");
                Check.ok(got.end != null && got.end.retcode() == 1 && got.end.text().equals("failed"), "and FetchEnd ends it with retcode 1 and the gateway's text");
            }
        }
    }

    // Resend a sync and a close after a cut, with the read reopen answered
    // before the write reopen, and check that the close waits behind the sync
    // for the write reopen to end, and that the app hears the sync's end and
    // then the close's.  REFUSED says whether the gateway refuses the write
    // reopen, which drops the sync, or answers it, which sends the sync:
    // 1. Open /t/o for writing, and publish a record.
    // 2. Hold the gateway's syncs, sync, close the stream, and wait until the
    //    gateway took the close, which it answers late.
    // 3. Hold the gateway's opens, stop holding syncs, answer closes at once
    //    again, and cut the connection.
    // 4. Wait until the gateway holds the reopen of the write role and the one
    //    of the read role, answer the read reopen, and check that the gateway
    //    took no second close.
    // 5. Answer the write reopen, or refuse it when REFUSED.
    // 6. Check that the app heard SyncEnd, answered with eof 1 or role_ended,
    //    and then Closed userreq.
    static void resendCloseBehindSync(boolean refused) throws Exception {
        try (FakeGw gw = new FakeGw(); Harness h = new Harness(opts(gw))) {
            h.next(Event.AuthOk.class);
            h.call(c -> c.open(1, "/t/o", x2.Openmode.lane, 'A'));
            Event.Opened o = h.next(Event.Opened.class);
            h.call(c -> c.publish(o.sid(), o.eof(), Client.raw(Check.rec("o", 0))));
            long deadline = System.nanoTime() + 5_000_000_000L;
            synchronized (gw) {
                gw.holdSyncs = true;
                gw.closeDelayMs = 1000;
            }
            h.call(c -> c.sync(o.sid()));
            h.call(c -> c.closeStream(o.sid()));
            while (gw.ncloses() == 0 && System.nanoTime() < deadline) {
                Thread.sleep(5);
            }
            synchronized (gw) {
                gw.holdOpens = true;
                gw.holdSyncs = false;
                gw.closeDelayMs = 0;
            }
            gw.cut();
            while (gw.nheldOpens() < 2 && System.nanoTime() < deadline) {
                Thread.sleep(5);
            }
            Check.ok(gw.nheldOpens() == 2, "the login reopens the write role and the read role");
            gw.releaseOpen(1);
            Thread.sleep(200);
            Check.ok(gw.ncloses() == 1, "the read answer sends no close ahead of the sync");
            if (refused) {
                gw.refuseOpen(0);
            } else {
                gw.releaseOpen(0);
            }
            List<String> heard = new ArrayList<>();
            boolean more = true;
            while (more) {
                Event ev = h.poll(Duration.ofSeconds(5));
                if (ev instanceof Event.SyncEnd y) {
                    heard.add("sync " + y.why() + " " + y.eof());
                } else if (ev instanceof Event.Closed c) {
                    heard.add("closed " + c.reason());
                }
                more = ev != null && !(ev instanceof Event.Closed);
            }
            String sync = refused ? "sync " + x2.UASyncEndMsg.why_role_ended + " 0" : "sync " + x2.UASyncEndMsg.why_answered + " 1";
            Check.ok(heard.equals(List.of(sync, "closed " + x2.Closereason.userreq)),
                (refused ? "a refused write reopen ends the sync, and the close follows: " : "the write answer sends the sync and then the close: ") + heard);
        }
    }

    // Cut the connection of a writer whose records all landed, and check that
    // the reopen at the unchanged eof takes the next record:
    // 1. Open /t/s for writing, publish records 0 to 2, and sync.
    // 2. Cut the connection at the gateway, and wait for the reopen at eof 3.
    // 3. Publish record 3 at the reopen's eof and sync, and check that the
    //    stream holds records 0 to 3 once each.
    static void reopenAtSameEof() throws Exception {
        try (FakeGw gw = new FakeGw(); Harness h = new Harness(opts(gw))) {
            List<byte[]> src = Check.source("s", 4);
            h.next(Event.AuthOk.class);
            h.call(c -> c.open(1, "/t/s", x2.Openmode.lane, 'A'));
            Event.Opened o = h.next(Event.Opened.class);
            h.call(c -> c.publish(o.sid(), 0, Client.raw(src.get(0)), Client.raw(src.get(1)), Client.raw(src.get(2))));
            h.call(c -> c.sync(o.sid()));
            h.next(Event.SyncEnd.class);
            gw.cut();
            Event.Opened again = h.next(Event.Opened.class);
            Check.ok(again != null && again.reopen() && again.eof() == 3, "the reopen reports eof 3");
            h.call(c -> c.publish(o.sid(), again.eof(), Client.raw(src.get(3))));
            h.call(c -> c.sync(o.sid()));
            Event.SyncEnd y = h.next(Event.SyncEnd.class);
            Check.ok(y != null && y.eof() == 4 && Check.same(gw.contents("/t/s"), src), "a publish at the reopen's eof lands, and each record once");
        }
    }

    // Run the loop with an Admin in the handler, and collect the commands it
    // ended into ENDS.
    static Harness adminRun(FakeGw gw, Admin admin, List<AdminEnd> ends) {
        return new Harness(opts(gw), (c, ev) -> {
            synchronized (ends) {
                ends.addAll(admin.handle(ev));
            }
        });
    }

    // The ends in ENDS once N have come, or whatever came within 5 seconds.
    static List<AdminEnd> adminEnds(List<AdminEnd> ends, int n) throws InterruptedException {
        long deadline = System.nanoTime() + 5_000_000_000L;
        while (System.nanoTime() < deadline) {
            synchronized (ends) {
                if (ends.size() >= n) {
                    break;
                }
            }
            Thread.sleep(10);
        }
        synchronized (ends) {
            return new ArrayList<>(ends);
        }
    }

    // Send each Admin call, and check that each one sends its command line, that
    // a command the cluster refuses ends with an AdminError carrying its stderr
    // text, and that the others end with no error:
    // 1. Make the gateway refuse the create of /public/missing/x.
    // 2. Call every Admin call, the refused create among them.
    // 3. Check that the gateway received the six command lines in order.
    // 4. Check that every command but the refused one ended with no error.
    // 5. Check that the refused one ended with status 1 and the stderr text.
    static void adminCommands() throws Exception {
        try (FakeGw gw = new FakeGw()) {
            gw.cmdFail.put("path /public/missing/x -create", "path: parent path does not exist: /public/missing");
            Admin admin = new Admin();
            List<AdminEnd> ends = new ArrayList<>();
            try (Harness h = adminRun(gw, admin, ends)) {
                h.next(Event.AuthOk.class);
                h.call(c -> {
                    admin.createStream(c, 1, "/public/orders");
                    admin.createDir(c, 2, "/public/eu");
                    admin.createPart(c, 3, "/public/lb", 8);
                    admin.aclAdd(c, 4, "/public/orders", "bob", "+rw");
                    admin.aclDel(c, 5, "/public/orders", "bob");
                    admin.createStream(c, 6, "/public/missing/x");
                    return null;
                });
                List<AdminEnd> got = adminEnds(ends, 6);
                Check.ok(gw.cmds().equals(List.of(
                    "path /public/orders -create",
                    "path /public/eu -create -t:dir",
                    "path /public/lb -create -npart:8",
                    "acl /public/orders -addperm:bob:+rw",
                    "acl /public/orders -delperm:bob",
                    "path /public/missing/x -create")), "the gateway received the six command lines in order " + gw.cmds());
                boolean clean = got.size() == 6;
                for (AdminEnd e : got) {
                    clean = clean && (e.requestId() == 6 || e.error() == null);
                }
                Check.ok(clean, "every command but the refused one ended with no error");
                AdminEnd bad = got.stream().filter(e -> e.requestId() == 6).findFirst().orElse(null);
                Check.ok(bad != null && bad.error() instanceof AdminError ae && ae.status() == 1
                    && ae.text().contains("parent path does not exist"), "the refused create ended with status 1 and the stderr text");
            }
        }
    }

    // Lose the connection while a command waits for its answer, and check that
    // the command ends with AdminLost:
    // 1. Make the gateway leave every command unanswered.
    // 2. Create a stream, and cut the connection once the gateway received it.
    // 3. Check that the create ended with AdminLost.
    static void adminLost() throws Exception {
        try (FakeGw gw = new FakeGw()) {
            gw.holdCmd = true;
            Admin admin = new Admin();
            List<AdminEnd> ends = new ArrayList<>();
            try (Harness h = adminRun(gw, admin, ends)) {
                h.next(Event.AuthOk.class);
                h.call(c -> admin.createStream(c, 1, "/public/orders"));
                for (int i = 0; i < 500 && gw.cmds().isEmpty(); i++) {
                    Thread.sleep(10);
                }
                gw.cut();
                List<AdminEnd> got = adminEnds(ends, 1);
                Check.ok(got.size() == 1 && got.get(0).requestId() == 1
                    && got.get(0).error() instanceof AdminLost, "the create ended with AdminLost");
            }
        }
    }

    // Reuse the id of a command in flight, and check that the Admin refuses the
    // second call before it sends anything:
    // 1. Make the gateway leave every command unanswered.
    // 2. Create a stream under id 1, then a directory under the same id 1.
    // 3. Check that the first call went out and the second was refused why_in_use.
    // 4. Check that the gateway received only the first command line.
    static void adminInUse() throws Exception {
        try (FakeGw gw = new FakeGw()) {
            gw.holdCmd = true;
            Admin admin = new Admin();
            List<AdminEnd> ends = new ArrayList<>();
            try (Harness h = adminRun(gw, admin, ends)) {
                h.next(Event.AuthOk.class);
                x2.Refusal first = h.call(c -> admin.createStream(c, 1, "/public/orders"));
                x2.Refusal second = h.call(c -> admin.createDir(c, 1, "/public/eu"));
                Check.ok(first == null && why(second) == x2.Refusal.why_in_use, "a call under the id of a held command is refused why_in_use");
                for (int i = 0; i < 50 && gw.cmds().isEmpty(); i++) {
                    Thread.sleep(10);
                }
                Thread.sleep(50);
                Check.ok(gw.cmds().equals(List.of("path /public/orders -create")), "the gateway received only the first command line " + gw.cmds());
            }
        }
    }

    // Answer a command with stderr text and status 0, as x2gw answers with a
    // notice, and check that the command ends with no error:
    // 1. Make the gateway answer the create of /public/orders with a notice.
    // 2. Create /public/orders.
    // 3. Check that the create ended with no error.
    static void adminNotice() throws Exception {
        try (FakeGw gw = new FakeGw()) {
            gw.cmdNotice.put("path /public/orders -create", "path: /public/orders already exists");
            Admin admin = new Admin();
            List<AdminEnd> ends = new ArrayList<>();
            try (Harness h = adminRun(gw, admin, ends)) {
                h.next(Event.AuthOk.class);
                h.call(c -> admin.createStream(c, 1, "/public/orders"));
                List<AdminEnd> got = adminEnds(ends, 1);
                Check.ok(got.size() == 1 && got.get(0).requestId() == 1 && got.get(0).error() == null,
                    "a command with stderr text and status 0 ended with no error");
            }
        }
    }

    // Print each value as an ssim value, and check that each prints as the C++
    // printer algo::strptr_PrintSsim prints it.
    static void adminSsimVal() {
        String[][] table = {
            {"partclose", "partclose"},
            {"", "\"\""},
            {"/public/w-%", "/public/w-%"},
            {"user:+rw", "user:+rw"},
            {"-dash", "-dash"},
            {"a\nb", "\"a\\nb\""},
            {"tab\there", "\"tab\\there\""},
            {"cr\r", "\"cr\\r\""},
            {"bell\u0007", "\"bell\\007\""},
            {"\u0001", "\"\\001\""},
            {"del\u007f", "\"del\\177\""},
            {"\u001b[0m", "\"\\033[0m\""},
            {"q\"uote", "'q\"uote'"},
            {"it's", "\"it's\""},
            {"both'\"", "\"both'\\\"\""},
            {"a\"b'c'd", "\"a\\\"b'c'd\""},
            {"x\"y\"z'", "'x\"y\"z\\''"},
            {"back\\slash", "\"back\\\\slash\""},
            {"sp ace", "\"sp ace\""},
            {"caf\u00e9", "\"caf\u00e9\""},
            {"a\u00a0b", "\"a\u00a0b\""},
            {"\ud800", "\"\\355\\240\\200\""},
            {"\ufffd", "\"\ufffd\""},
        };
        for (String[] row : table) {
            String got = algo_lib.ssimVal(row[0]);
            Check.ok(got.equals(row[1]), "ssimVal prints " + row[1] + ", got " + got);
        }
    }
}
