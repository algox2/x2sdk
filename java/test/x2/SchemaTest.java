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
// Source: java/test/x2/SchemaTest.java
//

package x2;

import gen.ams;
import gen.lib_x2cli;
import gen.x2;
import port.lib_x2prot;

import java.io.ByteArrayOutputStream;
import java.nio.charset.StandardCharsets;
import java.time.Duration;
import java.util.ArrayList;
import java.util.List;
import java.util.concurrent.atomic.AtomicLong;

// The schema loader of the Java client (Schema), driven by events the test
// hands it on the loop's thread of a run against the scripted gateway
// (FakeGw), which keeps the loader's key queries and answers none.  The test
// answers them itself, as /sys/schema would, and the expected field values
// are the ones the C++ x2read prints in atf_x2cli.AppmsgField.  Run it as
// java -cp <classes> x2.SchemaTest; it exits 1 on a failure.
public final class SchemaTest {
    private SchemaTest() {
    }

    static final String ORDER = ams.SampMengNewOrderReqMsg.OPENACR;
    static final String ORDER_NAME = "ams.SampMengNewOrderReqMsg";
    static final String ORDER_ID = "88a362a7-18a1-d740-702f-3a23d1de1f8c";
    static final String OTHER = "gendb.msg  ctype:ams.OtherAppMsg  payloadhdr:ams.MsgHeader  type:2004  len:12  comment:\"\"\n";
    // the field values the C++ x2read prints for the first order of
    // atf_x2cli.AppmsgField, ioc:Y qty:-5 price:1234567890123 symbol:AB user:9
    static final String QTY = "lib_x2cli.Fieldval  kind:int  absent:none  i:-5  d:0  str:\"\"";
    static final String PRICE = "lib_x2cli.Fieldval  kind:int  absent:none  i:1234567890123  d:0  str:\"\"";
    static final String SYMBOL = "lib_x2cli.Fieldval  kind:string  absent:none  i:0  d:0  str:AB";
    static final String IOC = "lib_x2cli.Fieldval  kind:bool  absent:none  i:1  d:0  str:\"\"";
    static final String USER = "lib_x2cli.Fieldval  kind:int  absent:none  i:9  d:0  str:\"\"";
    static final String MISSING = "lib_x2cli.Fieldval  kind:any  absent:missing  i:0  d:0  str:\"\"";
    static final String UNPARSED = "lib_x2cli.Fieldval  kind:any  absent:unparsed  i:0  d:0  str:\"\"";
    static final String MISMATCH = "lib_x2cli.Fieldval  kind:any  absent:mismatch  i:0  d:0  str:\"\"";

    public static void main(String[] args) throws Exception {
        try (FakeGw gw = new FakeGw()) {
            gw.stream("/sys/schema");
            Options opts = new Options(gw.addr());
            opts.heartbeat = false;
            opts.tick = Duration.ofMillis(10);
            opts.connBackoff = Duration.ofMillis(20);
            opts.trace = System.getProperty("trace") != null;
            try (Harness h = new Harness(opts)) {
                Check.ok(h.next(Event.AuthOk.class) != null, "the client logs in to the scripted gateway");
                parkFetch(h, gw);
                parkQuery(h, gw);
                lostAsksAgain(h, gw);
                refusedOpen(h, gw);
                badLayoutId(h, gw);
                badAppmsg(h, gw);
                fields(h, gw);
                reask(h, gw);
                learnUnasked(h, gw);
                layoutRules(h, gw);
                storeCommit(h, gw);
                storeFetchFails(h, gw);
                storeSyncZero(h, gw);
                storeRefused(h, gw);
                cap(h, gw);
                zeroCap(h, gw);
                walkResume(h, gw);
                walkSince(h, gw);
                layoutAnswered(h, gw);
                nested(h, gw);
            }
        }
        messageEventTime();
        System.out.println(Check.nfail == 0 ? "PASS" : "FAILED " + Check.nfail);
        System.exit(Check.nfail == 0 ? 0 : 1);
    }

    // One schema loader in the run of harness H against gateway GW, and the
    // key queries the gateway had received before the loader was made.
    static final class Run {
        final Harness h;
        final FakeGw gw;
        final Schema schema = new Schema();
        final int base;
        long openId = -1;

        Run(Harness h, FakeGw gw) {
            this.h = h;
            this.gw = gw;
            this.base = gw.queries().size();
        }

        // Hand the loader event EV on the loop's thread, and return the events
        // it hands on.
        List<Event> hand(Event ev) throws Exception {
            return h.call(c -> schema.handle(c, ev));
        }

        // Hand the loader the login, and the gateway's answer and end of its
        // open of /sys/schema, and check that the app sees the login alone.
        void login() throws Exception {
            List<Event> auth = hand(new Event.AuthOk("u", "c", 1, 0, gw.addr()));
            Event.Opened opened = h.next(Event.Opened.class, e -> e.name().equals("/sys/schema"));
            Event.OpenEnd end = opened == null ? null : h.next(Event.OpenEnd.class, e -> e.rid() == opened.rid());
            openId = opened == null ? -1 : opened.rid();
            Check.ok(auth.size() == 1 && auth.get(0) instanceof Event.AuthOk && opened != null && end != null,
                "the login reaches the app and opens /sys/schema");
            Check.ok(hand(opened).isEmpty() && hand(end).isEmpty(), "the open of /sys/schema and its end reach nobody");
        }

        // The key queries with key KEY that the loader sent, waiting up to 5
        // seconds for N of them.
        List<x2.UGQueryKeyMsg> asks(String key, int n) throws InterruptedException {
            long deadline = System.nanoTime() + 5_000_000_000L;
            List<x2.UGQueryKeyMsg> ret = keyed(key);
            while (ret.size() < n && System.nanoTime() < deadline) {
                Thread.sleep(10);
                ret = keyed(key);
            }
            return ret;
        }

        // The key queries with key KEY that the gateway received from this
        // loader so far.
        List<x2.UGQueryKeyMsg> keyed(String key) {
            List<x2.UGQueryKeyMsg> all = gw.queries();
            List<x2.UGQueryKeyMsg> ret = new ArrayList<>();
            for (x2.UGQueryKeyMsg q : all.subList(base, all.size())) {
                if (keyText(q).equals(key)) {
                    ret.add(q);
                }
            }
            return ret;
        }

        // The key queries this loader sent, after a pause that lets any query
        // in flight reach the gateway.
        int nasks() throws InterruptedException {
            Thread.sleep(200);
            return gw.queries().size() - base;
        }

        // The field at PATH of MSG, as fieldvalText prints it.
        String field(byte[] msg, String path, int want) throws Exception {
            return h.call(c -> Schema.fieldvalText(schema.field(c, msg, path, want)));
        }

        String field(byte[] msg, String path) throws Exception {
            return field(msg, path, lib_x2cli.Fieldkind.any);
        }
    }

    // The key that query Q asks for.
    static String keyText(x2.UGQueryKeyMsg q) {
        return new String(x2.Key.decode(q.key, 0, q.key.length).key, StandardCharsets.UTF_8);
    }

    // The /sys/schema key of the record of cluster type number TYP.
    static String appmsgKey(long typ) {
        return "appmsg/" + typ;
    }

    // The first order of atf_x2cli.AppmsgField under type number TYP.
    static byte[] order(long typ) {
        ams.SampMengNewOrderReqMsg m = new ams.SampMengNewOrderReqMsg();
        m.ioc = true;
        m.qty = -5;
        m.price.value = 1234567890123L;
        m.symbol.symbol.ch = "AB";
        m.user = 9;
        byte[] ret = FakeGw.frame(m);
        for (int i = 0; i < 4; i++) {
            ret[i] = (byte)(typ >>> (8 * i));
        }
        return ret;
    }

    // A record of the messages MSGS.
    static byte[] txn(byte[]... msgs) {
        ByteArrayOutputStream all = new ByteArrayOutputStream();
        for (byte[] m : msgs) {
            all.writeBytes(m);
        }
        x2.Txnmsg t = new x2.Txnmsg();
        t.stream_id.set_part(0);
        t.stream_id.set_stream(1);
        t.nmsg = msgs.length;
        t.payload = all.toByteArray();
        return FakeGw.frame(t);
    }

    // A keyed message of PAYLOAD under KEY.
    static byte[] keyed(String key, byte[] payload) {
        x2.KeyedMsg k = new x2.KeyedMsg();
        k.key = key.getBytes(StandardCharsets.UTF_8);
        k.payload = payload;
        return FakeGw.frame(k);
    }

    // The /sys/schema message of the x2db.appmsg row ROW.
    static byte[] appmsgRow(String row) {
        x2.SsimMsg s = new x2.SsimMsg();
        s.data = row.getBytes(StandardCharsets.UTF_8);
        return FakeGw.frame(s);
    }

    // The /sys/schema message of the openacr layout TEXT of ctype NAME.
    static byte[] layout(String name, String text) {
        x2.SchemaMsg s = new x2.SchemaMsg();
        s.kind.value = x2.Schemakind.openacr;
        s.name = name.getBytes(StandardCharsets.UTF_8);
        s.text = text.getBytes(StandardCharsets.UTF_8);
        return FakeGw.frame(s);
    }

    // The gateway's answer REC to query Q.
    static Event.GwMsg answer(x2.UGQueryKeyMsg q, byte[] rec) {
        x2.GUQueryRecMsg a = new x2.GUQueryRecMsg();
        a.request_id = q.request_id;
        a.rec = rec;
        return new Event.GwMsg(FakeGw.frame(a));
    }

    // The gateway's answer REC to the app's query RID.
    static Event.GwMsg answer(long rid, byte[] rec) {
        x2.GUQueryRecMsg a = new x2.GUQueryRecMsg();
        a.request_id.value = rid;
        a.rec = rec;
        return new Event.GwMsg(FakeGw.frame(a));
    }

    // The gateway's end of request RID.
    static Event.GwMsg end(x2.RequestId rid) {
        x2.GUEndRequestMsg e = new x2.GUEndRequestMsg();
        e.request_id = rid;
        return new Event.GwMsg(FakeGw.frame(e));
    }

    // Answer the loader's ask of the record of TYP with the x2db.appmsg row
    // that gives TYP the order layout, and return the events it hands on.
    static List<Event> answerAppmsg(Run r, long typ) throws Exception {
        List<x2.UGQueryKeyMsg> q = r.asks(appmsgKey(typ), 1);
        String row = "x2db.appmsg  appmsg:" + ORDER_ID + "  type:" + typ + "  ctype:" + ORDER_NAME;
        return q.isEmpty() ? List.of() : r.hand(answer(q.get(0), txn(keyed(appmsgKey(typ), appmsgRow(row)))));
    }

    // Answer the loader's ask of the order layout with TEXT under ctype NAME,
    // and return the events it hands on.
    static List<Event> answerLayout(Run r, String name, String text) throws Exception {
        List<x2.UGQueryKeyMsg> q = r.asks(ORDER_ID, 1);
        return q.isEmpty() ? List.of() : r.hand(answer(q.get(0), txn(keyed(ORDER_ID, layout(name, text)))));
    }

    // Hold back the records of a fetch while the layout of their messages is
    // asked, and check that they reach the app in order once it settles:
    // 1. Log in, and hand the loader a record of fetch 10 with an order of
    //    type 0x80000005.  Check that it is held and that the loader asks for
    //    appmsg/2147483653.
    // 2. Hand it a second record, a gap and the end of fetch 10, and check that
    //    each is held.  Hand it a record of fetch 11 with no app message, and
    //    check that it reaches the app at once.
    // 3. Answer the ask with the x2db.appmsg row that names the order layout.
    //    Check that nothing is released, and that the loader asks for the
    //    layout by its id.
    // 4. Answer with the layout, and check that the two records, the gap and
    //    the end reach the app in the order they came.
    static void parkFetch(Harness h, FakeGw gw) throws Exception {
        Run r = new Run(h, gw);
        r.login();
        long typ = 0x80000005L;
        Event rec1 = new Event.Records(10, 0, txn(order(typ)));
        Event rec2 = new Event.Records(10, 0, txn(order(typ), order(typ)));
        Event gap = new Event.Gap(10, 1, 5, 7);
        Event fend = new Event.FetchEnd(10, 0, "");
        Check.ok(r.hand(rec1).isEmpty(), "a record whose layout is missing is held");
        Check.ok(r.asks(appmsgKey(typ), 1).size() == 1, "the loader asks for appmsg/2147483653");
        Check.ok(r.hand(rec2).isEmpty() && r.hand(gap).isEmpty() && r.hand(fend).isEmpty(),
            "a later record, a gap and the end of the fetch are held behind it");
        Event other = new Event.Records(11, 0, txn(Client.raw("x".getBytes(StandardCharsets.UTF_8))));
        List<Event> now = r.hand(other);
        Check.ok(now.size() == 1 && now.get(0) == other, "a record of another fetch that needs no layout reaches the app at once");
        Check.ok(answerAppmsg(r, typ).isEmpty(), "the appmsg record alone releases nothing");
        List<x2.UGQueryKeyMsg> ask = r.asks(ORDER_ID, 1);
        Check.ok(ask.size() == 1, "the loader asks for the layout the record names");
        List<Event> got = answerLayout(r, ORDER_NAME, ORDER);
        Check.ok(got.equals(List.of(rec1, rec2, gap, fend)), "the layout releases the records, the gap and the end in order: " + got);
    }

    // Hold back the answer to the app's query and its end while the layout is
    // asked, and check that the app sees the answer and then the end:
    // 1. Log in, and hand the loader the answer to query 20, a record with an
    //    order of type 0x80000006, and the end of query 20.  Check that both
    //    are held.
    // 2. Answer the asks of the appmsg record and of the layout, and check that
    //    the answer and then the end reach the app.
    // 3. Hand it the answer and the end of query 21 with the same type, and
    //    check that each reaches the app at once with no ask.
    static void parkQuery(Harness h, FakeGw gw) throws Exception {
        Run r = new Run(h, gw);
        r.login();
        long typ = 0x80000006L;
        Event ans = answer(20, txn(order(typ)));
        x2.RequestId rid = new x2.RequestId();
        rid.value = 20;
        Event qend = end(rid);
        Check.ok(r.hand(ans).isEmpty() && r.hand(qend).isEmpty(), "a query answer whose layout is missing is held, and its end behind it");
        Check.ok(answerAppmsg(r, typ).isEmpty(), "the appmsg record alone releases nothing");
        List<Event> got = answerLayout(r, ORDER_NAME, ORDER);
        Check.ok(got.equals(List.of(ans, qend)), "the layout releases the answer and then the end: " + got);
        int before = r.nasks();
        Event ans2 = answer(21, txn(order(typ)));
        rid.value = 21;
        Event qend2 = end(rid);
        Check.ok(r.hand(ans2).equals(List.of(ans2)) && r.hand(qend2).equals(List.of(qend2)),
            "an answer whose layout settled reaches the app at once, and its end too");
        Check.ok(r.nasks() == before, "and the loader asks nothing more");
    }

    // Lose the connection while a key query is out, and check that the loader
    // asks again after the next login, and takes the answer to the new ask
    // alone:
    // 1. Log in, and hand the loader a record with an order of type
    //    0x80000007, and check that it asks for appmsg/2147483655.
    // 2. Hand it a lost connection, and check that the app sees it and that no
    //    ask goes out.
    // 3. Hand it the next login, and check that the app sees it and that no
    //    ask goes out until /sys/schema opens again.
    // 4. Hand it the answer to the open, and check that a second ask goes out
    //    under a new request id.
    // 5. Answer the first ask, and check that the answer reaches the app.
    // 6. Answer the second ask with the row and the layout, and check that the
    //    record reaches the app.
    static void lostAsksAgain(Harness h, FakeGw gw) throws Exception {
        Run r = new Run(h, gw);
        r.login();
        long typ = 0x80000007L;
        Event rec = new Event.Records(30, 0, txn(order(typ)));
        Check.ok(r.hand(rec).isEmpty() && r.asks(appmsgKey(typ), 1).size() == 1, "the record is held and its appmsg record asked");
        x2.UGQueryKeyMsg first = r.keyed(appmsgKey(typ)).get(0);
        Event lost = new Event.Disconnected(gw.addr(), "");
        Check.ok(r.hand(lost).equals(List.of(lost)), "the lost connection reaches the app");
        Event auth = new Event.AuthOk("u", "c", 1, 0, gw.addr());
        Check.ok(r.hand(auth).equals(List.of(auth)), "the next login reaches the app");
        Check.ok(r.nasks() == 1, "no ask goes out before /sys/schema opens again");
        Event reopened = new Event.Opened(r.openId, 5, 0, 0, 0, true, true, false, "/sys/schema");
        Check.ok(r.hand(reopened).isEmpty(), "the answer to the reopen reaches nobody");
        List<x2.UGQueryKeyMsg> again = r.asks(appmsgKey(typ), 2);
        Check.ok(again.size() == 2 && again.get(1).request_id.value != first.request_id.value,
            "the loader asks for appmsg/2147483655 again under a new request id");
        Event stale = answer(first, txn(keyed(appmsgKey(typ), appmsgRow("x2db.appmsg  appmsg:" + ORDER_ID + "  type:" + typ))));
        Check.ok(r.hand(stale).equals(List.of(stale)), "an answer to the lost ask reaches the app");
        String row = "x2db.appmsg  appmsg:" + ORDER_ID + "  type:" + typ;
        Check.ok(again.size() == 2 && r.hand(answer(again.get(1), txn(keyed(appmsgKey(typ), appmsgRow(row))))).isEmpty(),
            "the answer to the new ask settles the record and releases nothing yet");
        Check.ok(answerLayout(r, ORDER_NAME, ORDER).equals(List.of(rec)), "the layout releases the record");
    }

    // Refuse the loader's open of /sys/schema, and check that every schema is
    // unknown from then on:
    // 1. Make the gateway refuse an open of /sys/schema, and hand the loader
    //    the login.  Check that the app sees it and the open's refusal goes to
    //    the loader.
    // 2. Before the refusal, hand it a record with an order of type
    //    0x80000008, and check that it is held and that no ask goes out.
    // 3. Hand it the refusal, and check that it releases the record, and that
    //    the record's fields read as unparsed.
    // 4. Hand it a record of type 0x80000009, and check that it reaches the
    //    app at once with no ask.  Hand it an error of another request, and
    //    check that the app sees it.
    static void refusedOpen(Harness h, FakeGw gw) throws Exception {
        gw.alias("/sys/schema", "/sys/none");
        Run r = new Run(h, gw);
        Event auth = new Event.AuthOk("u", "c", 1, 0, gw.addr());
        Check.ok(r.hand(auth).equals(List.of(auth)), "the login reaches the app");
        Event.GwError refusal = h.next(Event.GwError.class, e -> e.text().equals("/sys/schema"));
        gw.alias("/sys/schema", "/sys/schema");
        byte[] msg = order(0x80000008L);
        Event rec = new Event.Records(40, 0, txn(msg));
        Check.ok(r.hand(rec).isEmpty(), "a record whose layout is missing is held while /sys/schema is not open");
        Check.ok(r.nasks() == 0, "no ask goes out before /sys/schema opens");
        List<Event> got = refusal == null ? List.of() : r.hand(refusal);
        Check.ok(refusal != null && got.equals(List.of(rec)), "the refused open releases the record: " + got);
        Check.ok(r.field(msg, "qty").equals(UNPARSED), "and its field reads as unparsed");
        Event rec2 = new Event.Records(41, 0, txn(order(0x80000009L)));
        Check.ok(r.hand(rec2).equals(List.of(rec2)), "a record of a new type reaches the app at once after the refusal");
        Check.ok(r.nasks() == 0, "and the loader asks nothing");
        Event other = new Event.GwError(99, Event.NO_STREAM, x2.Reason.Bad_stream_name, "other");
        Check.ok(r.hand(other).equals(List.of(other)), "an error of another request reaches the app");
    }

    // Answer the layout's ask with a layout whose text is not the one its id
    // names, and check that the layout settles unknown:
    // 1. Log in, hand the loader a record of type 0x8000000a, and answer the
    //    ask of its appmsg record.
    // 2. Answer the layout's ask with the text of ams.OtherAppMsg under the
    //    order's id, and check that the record is released.
    // 3. Check that the record's fields read as unparsed.
    static void badLayoutId(Harness h, FakeGw gw) throws Exception {
        Run r = new Run(h, gw);
        r.login();
        long typ = 0x8000000aL;
        byte[] msg = order(typ);
        Event rec = new Event.Records(50, 0, txn(msg));
        Check.ok(r.hand(rec).isEmpty() && answerAppmsg(r, typ).isEmpty(), "the record is held while its layout is asked");
        Check.ok(answerLayout(r, "ams.OtherAppMsg", OTHER).equals(List.of(rec)), "a layout whose text is not its id's releases the record");
        Check.ok(r.field(msg, "qty").equals(UNPARSED), "and its field reads as unparsed");
    }

    // Answer the ask of an appmsg record with bad rows and keys, and check
    // that each settles its number unknown or is ignored, as lib_x2cli does:
    // 1. Log in, hand the loader a record of type 0x8000000b, and answer its
    //    ask with a row that names type 0x8000000c.  Check that the record is
    //    released, with its field unparsed.
    // 2. Hand it a record of type 0x8000000d, and answer its ask with a keyed
    //    message under appmsg/01, a key of no type number.  Check that the
    //    record stays held.
    // 3. Hand it the end of that ask, and check that the end releases the
    //    record, with its field unparsed, and reaches nobody itself.
    // 4. Hand it a record of type 0x8000000e, and answer its ask with a
    //    tombstone.  Check that the record is released.
    static void badAppmsg(Harness h, FakeGw gw) throws Exception {
        Run r = new Run(h, gw);
        r.login();
        long typ = 0x8000000bL;
        byte[] msg = order(typ);
        Event rec = new Event.Records(60, 0, txn(msg));
        Check.ok(r.hand(rec).isEmpty(), "the record is held while its appmsg record is asked");
        List<x2.UGQueryKeyMsg> q = r.asks(appmsgKey(typ), 1);
        String row = "x2db.appmsg  appmsg:" + ORDER_ID + "  type:" + 0x8000000cL;
        List<Event> got = q.isEmpty() ? List.of() : r.hand(answer(q.get(0), txn(keyed(appmsgKey(typ), appmsgRow(row)))));
        Check.ok(got.equals(List.of(rec)), "a row that names another number releases the record");
        Check.ok(r.field(msg, "qty").equals(UNPARSED), "and its field reads as unparsed");
        long typ2 = 0x8000000dL;
        byte[] msg2 = order(typ2);
        Event rec2 = new Event.Records(61, 0, txn(msg2));
        Check.ok(r.hand(rec2).isEmpty(), "a record of another number is held");
        List<x2.UGQueryKeyMsg> q2 = r.asks(appmsgKey(typ2), 1);
        Check.ok(q2.size() == 1 && r.hand(answer(q2.get(0), txn(keyed("appmsg/01", appmsgRow(row))))).isEmpty(),
            "an answer under appmsg/01 releases nothing");
        List<Event> ended = q2.isEmpty() ? List.of() : r.hand(end(q2.get(0).request_id));
        Check.ok(ended.equals(List.of(rec2)), "the end of the ask releases the record and reaches nobody: " + ended);
        Check.ok(r.field(msg2, "qty").equals(UNPARSED), "and its field reads as unparsed");
        long typ3 = 0x8000000eL;
        Event rec3 = new Event.Records(62, 0, txn(order(typ3)));
        Check.ok(r.hand(rec3).isEmpty(), "a third record is held");
        List<x2.UGQueryKeyMsg> q3 = r.asks(appmsgKey(typ3), 1);
        x2.KeyedMsg tomb = new x2.KeyedMsg();
        tomb.key = appmsgKey(typ3).getBytes(StandardCharsets.UTF_8);
        tomb.flags.set_del(true);
        Check.ok(q3.size() == 1 && r.hand(answer(q3.get(0), FakeGw.frame(tomb))).equals(List.of(rec3)),
            "a tombstone of the appmsg record releases the record");
    }

    // Read the fields of orders by the layout the loader holds, and check the
    // values that the C++ x2read prints for the same order:
    // 1. Log in, hand the loader a record of type 0x8000000f, and answer the
    //    asks of its appmsg record and its layout.
    // 2. Check that qty, price, symbol, ioc and user read as the C++ x2read
    //    prints them, and that side reads as missing.
    // 3. Check that qty asked for as a string reads as a mismatch, and that
    //    qty of the order inside a keyed message reads through the wrapper,
    //    beside its @key.
    // 4. Cut the order at 20 bytes, and check that qty, inside the cut, reads,
    //    and that price, symbol and user, past it, read as unparsed.
    static void fields(Harness h, FakeGw gw) throws Exception {
        Run r = new Run(h, gw);
        r.login();
        long typ = 0x8000000fL;
        byte[] msg = order(typ);
        Event rec = new Event.Records(70, 0, txn(msg));
        Check.ok(r.hand(rec).isEmpty() && answerAppmsg(r, typ).isEmpty(), "the record is held while its layout is asked");
        Check.ok(answerLayout(r, ORDER_NAME, ORDER).equals(List.of(rec)), "the layout releases the record");
        String[][] want = {{"qty", QTY}, {"price", PRICE}, {"symbol", SYMBOL}, {"ioc", IOC}, {"user", USER}, {"side", MISSING}};
        for (String[] w : want) {
            String got = r.field(msg, w[0]);
            Check.ok(got.equals(w[1]), "field " + w[0] + " reads as the C++ x2read prints it: " + got);
        }
        Check.ok(r.field(msg, "qty", lib_x2cli.Fieldkind.string).equals(MISMATCH), "qty asked for as a string reads as a mismatch");
        byte[] k = keyed("k1", msg);
        Check.ok(r.field(k, "qty").equals(QTY), "qty reads through a keyed message");
        Check.ok(r.field(k, "@key").equals("lib_x2cli.Fieldval  kind:string  absent:none  i:0  d:0  str:k1"), "the keyed message's @key reads");
        byte[] cut = java.util.Arrays.copyOf(msg, 20);
        cut[4] = 20;
        Check.ok(r.field(cut, "qty").equals(QTY), "qty, inside a message cut at 20 bytes, reads");
        for (String path : new String[] {"price", "symbol", "user"}) {
            String got = r.field(cut, path);
            Check.ok(got.equals(UNPARSED), "field " + path + ", past the message end, reads as unparsed: " + got);
        }
    }

    // Answer the loader's ask of the record of TYP with no record, by ending
    // the ask, and return the events it hands on.
    static List<Event> missAppmsg(Run r, long typ, int n) throws Exception {
        List<x2.UGQueryKeyMsg> q = r.asks(appmsgKey(typ), n);
        return q.size() < n ? List.of() : r.hand(end(q.get(n - 1).request_id));
    }

    // Meet a type number that settled unknown, and check that a record a
    // second or more later asks again, while a record within the second and a
    // layout id's miss do not:
    // 1. Log in with the loader's clock held still, hand it a record of type
    //    0x80000010, and end the ask of its appmsg record with no answer.
    //    Check that the record is released.
    // 2. Hand it a second record of the type at the same instant, and check
    //    that it reaches the app at once and that no ask goes out.
    // 3. Move the clock a second on and hand it a third record.  Check that it
    //    is held and that a second ask of appmsg/2147483664 goes out.
    // 4. Answer that ask with the row and the layout's ask with the layout,
    //    and check that the third record is released and its qty reads.
    // 5. Hand it a record of type 0x80000011, answer its ask with a row that
    //    names another layout, and end the ask of that layout.  Move the clock
    //    two seconds on, hand it another record of the type, and check that it
    //    reaches the app at once and that no ask goes out.
    static void reask(Harness h, FakeGw gw) throws Exception {
        Run r = new Run(h, gw);
        AtomicLong now = new AtomicLong(1_000_000_000_000L);
        r.schema.clock = now::get;
        r.login();
        long typ = 0x80000010L;
        byte[] msg = order(typ);
        Event rec1 = new Event.Records(80, 0, txn(msg));
        Check.ok(r.hand(rec1).isEmpty(), "the first record is held while its appmsg record is asked");
        Check.ok(missAppmsg(r, typ, 1).equals(List.of(rec1)), "a miss of the appmsg record releases the record");
        int before = r.nasks();
        Event rec2 = new Event.Records(81, 0, txn(msg));
        Check.ok(r.hand(rec2).equals(List.of(rec2)), "a record within the second reaches the app at once");
        Check.ok(r.nasks() == before, "and asks nothing");
        now.addAndGet(Schema.REASK_NS);
        Event rec3 = new Event.Records(82, 0, txn(msg));
        Check.ok(r.hand(rec3).isEmpty(), "a record a second later is held");
        Check.ok(r.asks(appmsgKey(typ), 2).size() == 2, "and asks for appmsg/2147483664 again");
        List<x2.UGQueryKeyMsg> q = r.keyed(appmsgKey(typ));
        String row = "x2db.appmsg  appmsg:" + ORDER_ID + "  type:" + typ + "  ctype:" + ORDER_NAME;
        Check.ok(q.size() == 2 && r.hand(answer(q.get(1), txn(keyed(appmsgKey(typ), appmsgRow(row))))).isEmpty(),
            "the second ask's row releases nothing yet");
        Check.ok(answerLayout(r, ORDER_NAME, ORDER).equals(List.of(rec3)), "the layout releases the third record");
        Check.ok(r.field(msg, "qty").equals(QTY), "and its qty reads");
        long typ2 = 0x80000011L;
        String other = "0123abcd-0000-0000-0000-000000000001";
        Event rec4 = new Event.Records(83, 0, txn(order(typ2)));
        Check.ok(r.hand(rec4).isEmpty(), "a record of type 0x80000011 is held");
        List<x2.UGQueryKeyMsg> q2 = r.asks(appmsgKey(typ2), 1);
        String row2 = "x2db.appmsg  appmsg:" + other + "  type:" + typ2 + "  ctype:" + ORDER_NAME;
        Check.ok(q2.size() == 1 && r.hand(answer(q2.get(0), txn(keyed(appmsgKey(typ2), appmsgRow(row2))))).isEmpty(),
            "its row names another layout and releases nothing yet");
        List<x2.UGQueryKeyMsg> q3 = r.asks(other, 1);
        Check.ok(q3.size() == 1 && r.hand(end(q3.get(0).request_id)).equals(List.of(rec4)), "a miss of the layout releases the record");
        now.addAndGet(2 * Schema.REASK_NS);
        int before2 = r.nasks();
        Event rec5 = new Event.Records(84, 0, txn(order(typ2)));
        Check.ok(r.hand(rec5).equals(List.of(rec5)), "a record two seconds after a layout's miss reaches the app at once");
        Check.ok(r.nasks() == before2, "and asks nothing, since the gateway answered the layout's ask");
    }

    // Answer the ask of one type number's record with the records of two
    // numbers, and check that the loader learns the second without asking for
    // it:
    // 1. Log in, hand the loader a record of type 0x80000012, and answer its
    //    ask with the rows of 0x80000012 and 0x80000013, each naming the order
    //    layout.
    // 2. Answer the layout's ask, and check that the record is released.
    // 3. Hand it a record of type 0x80000013, and check that it reaches the
    //    app at once and that no ask of appmsg/2147483667 went out.
    static void learnUnasked(Harness h, FakeGw gw) throws Exception {
        Run r = new Run(h, gw);
        r.login();
        long typ = 0x80000012L;
        long typ2 = 0x80000013L;
        Event rec = new Event.Records(90, 0, txn(order(typ)));
        Check.ok(r.hand(rec).isEmpty(), "the record is held while its appmsg record is asked");
        List<x2.UGQueryKeyMsg> q = r.asks(appmsgKey(typ), 1);
        String row = "x2db.appmsg  appmsg:" + ORDER_ID + "  type:" + typ + "  ctype:" + ORDER_NAME;
        String row2 = "x2db.appmsg  appmsg:" + ORDER_ID + "  type:" + typ2 + "  ctype:" + ORDER_NAME;
        byte[] both = txn(keyed(appmsgKey(typ), appmsgRow(row)), keyed(appmsgKey(typ2), appmsgRow(row2)));
        Check.ok(q.size() == 1 && r.hand(answer(q.get(0), both)).isEmpty(), "the answer with two rows releases nothing yet");
        Check.ok(answerLayout(r, ORDER_NAME, ORDER).equals(List.of(rec)), "the layout releases the record");
        Event rec2 = new Event.Records(91, 0, txn(order(typ2)));
        Check.ok(r.hand(rec2).equals(List.of(rec2)), "a record of the learned number reaches the app at once");
        Check.ok(r.keyed(appmsgKey(typ2)).isEmpty(), "and appmsg/2147483667 was never asked for");
    }

    // A 12-byte message of type number TYP with the u32 USER at offset 8.
    static byte[] small(long typ, long user) {
        byte[] ret = new byte[12];
        for (int i = 0; i < 4; i++) {
            ret[i] = (byte)(typ >>> (8 * i));
            ret[8 + i] = (byte)(user >>> (8 * i));
        }
        ret[4] = 12;
        return ret;
    }

    // Load a layout of type number TYP whose text is TEXT, by answering the
    // asks of its appmsg record and its layout, and return the events the
    // loader hands on.
    static List<Event> loadLayout(Run r, long typ, String text) throws Exception {
        String id = lib_x2prot.schemaIdText(lib_x2prot.getSchemaId(x2.Schemakind.openacr, "ams.Order", text));
        List<x2.UGQueryKeyMsg> q = r.asks(appmsgKey(typ), 1);
        String row = "x2db.appmsg  appmsg:" + id + "  type:" + typ + "  ctype:ams.Order";
        List<Event> ret = q.isEmpty() ? List.of() : r.hand(answer(q.get(0), txn(keyed(appmsgKey(typ), appmsgRow(row)))));
        List<x2.UGQueryKeyMsg> q2 = r.asks(id, 1);
        return q2.isEmpty() ? List.of() : r.hand(answer(q2.get(0), txn(keyed(id, layout("ams.Order", text)))));
    }

    // Load layouts that the rules of lib_x2prot pass and refuse, and check how
    // their fields read:
    // 1. Log in, hand the loader a record of type 0x80000014, and load a layout
    //    of ams.Order with a computed field and a u32 user at offset 8.  Check
    //    that the record is released, that user reads, and that the computed
    //    field reads as a mismatch.
    // 2. Hand it a record of type 0x80000015, and load the same layout with
    //    its own type in the cluster's range.  Check that the record is
    //    released and that user reads as unparsed.
    static void layoutRules(Harness h, FakeGw gw) throws Exception {
        Run r = new Run(h, gw);
        r.login();
        String rows = "gendb.msgfield  msgfield:ams.Order/MsgType  fldtype:cppfunc  arg:algo.strptr  offset:0  width:0  aux:0\n"
            + "gendb.msgfield  msgfield:ams.Order/user  fldtype:fixed  arg:u32  offset:8  width:4  aux:0\n";
        String good = "gendb.msg  ctype:ams.Order  payloadhdr:ams.MsgHeader  type:2004  len:12  comment:\"\"\n" + rows;
        String cluster = "gendb.msg  ctype:ams.Order  payloadhdr:ams.MsgHeader  type:2147483648  len:12  comment:\"\"\n" + rows;
        long typ = 0x80000014L;
        byte[] msg = small(typ, 9);
        Event rec = new Event.Records(100, 0, txn(msg));
        Check.ok(r.hand(rec).isEmpty() && loadLayout(r, typ, good).equals(List.of(rec)), "a layout with a computed field releases the record");
        Check.ok(r.field(msg, "user").equals(USER), "user reads by it");
        Check.ok(r.field(msg, "MsgType").equals(MISMATCH), "the computed field reads as a mismatch");
        long typ2 = 0x80000015L;
        byte[] msg2 = small(typ2, 9);
        Event rec2 = new Event.Records(101, 0, txn(msg2));
        Check.ok(r.hand(rec2).isEmpty() && loadLayout(r, typ2, cluster).equals(List.of(rec2)),
            "a layout of a type in the cluster's range releases the record");
        String got = r.field(msg2, "user");
        Check.ok(got.equals(UNPARSED), "user of a layout in the cluster's range reads as unparsed: " + got);
    }

    // One layout store of the order layout in the run of harness H against
    // gateway GW, and the fetch it sent once its sync answered.
    static final class StoreRun {
        static final String CMD = "appmsg " + ORDER_ID + " -create";
        final Harness h;
        final FakeGw gw;
        final LayoutStore store = new LayoutStore(ORDER);
        Event.Opened opened;
        Event.SyncEnd sync;
        x2.UGFetchMsg fetch; // the fetch the store sent, null when none

        StoreRun(Harness h, FakeGw gw) {
            this.h = h;
            this.gw = gw;
        }

        // Hand the store event EV on the loop's thread, and return the events
        // it hands on.
        List<Event> hand(Event ev) throws Exception {
            return h.call(c -> store.handle(c, ev));
        }

        // Hand the store a login at ACKLEVEL, the answer and end of its write
        // open of /sys/schema, and its sync answer, and check that the app
        // sees the login alone.  Take the fetch the gateway got after the sync
        // answer.
        void synced(int acklevel) throws Exception {
            int nfetch = gw.fetchesGot().size();
            Event auth = new Event.AuthOk("u", "c", acklevel, 0, gw.addr());
            Check.ok(hand(auth).equals(List.of(auth)), "the login reaches the app");
            opened = h.next(Event.Opened.class, e -> e.name().equals("/sys/schema") && e.write());
            Event.OpenEnd end = opened == null ? null : h.next(Event.OpenEnd.class, e -> e.rid() == opened.rid());
            Check.ok(opened != null && end != null && hand(opened).isEmpty() && hand(end).isEmpty(),
                "the store's open of /sys/schema and its end reach nobody");
            sync = opened == null ? null : h.next(Event.SyncEnd.class, e -> e.sid() == opened.sid());
            Check.ok(sync != null && sync.why() == x2.UASyncEndMsg.why_answered && hand(sync).isEmpty(),
                "the sync answer reaches nobody");
            long deadline = System.nanoTime() + 5_000_000_000L;
            while (gw.fetchesGot().size() == nfetch && System.nanoTime() < deadline) {
                Thread.sleep(10);
            }
            List<x2.UGFetchMsg> got = gw.fetchesGot();
            fetch = got.size() > nfetch ? got.get(got.size() - 1) : null;
        }

        // The appmsg commands of the order layout that the gateway got.
        int nreg() {
            int ret = 0;
            for (String cmd : gw.cmds()) {
                ret += cmd.equals(CMD) ? 1 : 0;
            }
            return ret;
        }
    }

    // The eof report of /sys/schema at ACKLEVEL with eof_level EOF, under
    // request id RID, as a gateway sends it for an eof watch.
    static Event.GwMsg eofReport(x2.RequestId rid, int acklevel, long eof) {
        x2.GUEofMsg m = new x2.GUEofMsg();
        m.request_id = rid;
        m.acklevel = acklevel;
        m.eof.value = eof;
        m.eof_level.value = eof;
        return new Event.GwMsg(FakeGw.frame(m));
    }

    // Store the order layout, and check that the store registers it only once
    // a fetch of its last record at the cluster's acklevel ends, and leaves
    // every eof report to the app:
    // 1. Hand a new store of the order layout a login at acklevel 2, the
    //    answer and end of its open of /sys/schema, and its sync answer with
    //    eof E.  Check that the app sees the login alone.
    // 2. Check that the gateway gets a fetch of [E-1, E) of /sys/schema with
    //    acklevel 2.
    // 3. Hand the store an eof report with eof_level E under the fetch's
    //    request id, and one under another id.  Check that each reaches the
    //    app untouched, and that the store registers nothing.
    // 4. Hand it the record of the fetch, and check that the app does not see
    //    it and that the store registers nothing.
    // 5. Hand it the end of the fetch, and check that the app does not see it
    //    and that the gateway gets appmsg <id> -create once.
    static void storeCommit(Harness h, FakeGw gw) throws Exception {
        StoreRun r = new StoreRun(h, gw);
        int nreg = r.nreg();
        r.synced(2);
        long eof = r.sync == null ? 0 : r.sync.eof();
        x2.UGFetchMsg f = r.fetch;
        x2.FetchFlags flags = f == null ? new x2.FetchFlags() : f.flags;
        Check.ok(f != null && r.opened != null && f.stream_id.value == r.opened.sid() && f.beg_seq == eof - 1
            && f.end_seq == eof && flags.acklevel() == 2,
            "the store fetches [E-1, E) of /sys/schema at acklevel 2");
        x2.RequestId other = new x2.RequestId();
        other.value = 999;
        Event mine = eofReport(f == null ? other : f.request_id, 2, eof);
        Event theirs = eofReport(other, 2, eof);
        Check.ok(r.hand(mine).equals(List.of(mine)) && r.hand(theirs).equals(List.of(theirs)),
            "an eof report under any request id reaches the app");
        Event.Records rec = f == null ? null : h.next(Event.Records.class, e -> e.rid() == f.request_id.value);
        Check.ok(rec != null && r.hand(rec).isEmpty(), "the record of the store's fetch reaches nobody");
        Thread.sleep(100);
        Check.ok(r.nreg() == nreg, "the store registers nothing before its fetch ends");
        Event.FetchEnd end = f == null ? null : h.next(Event.FetchEnd.class, e -> e.rid() == f.request_id.value);
        Check.ok(end != null && end.retcode() == 0 && r.hand(end).isEmpty(), "the end of the store's fetch reaches nobody");
        long deadline = System.nanoTime() + 5_000_000_000L;
        while (r.nreg() == nreg && System.nanoTime() < deadline) {
            Thread.sleep(10);
        }
        Check.ok(r.nreg() == nreg + 1, "the store registers the order layout once its fetch ends");
    }

    // Fail the store's fetch of its last record, and check that the store
    // registers nothing:
    // 1. Make the gateway end a fetch with retcode 1 after one record, and
    //    take a new store of the order layout through its login, its open and
    //    its sync answer.
    // 2. Hand the store the record of its fetch and the end, and check that
    //    the end carries retcode 1 and that the app sees neither.
    // 3. Check that the gateway gets no appmsg command for 300 milliseconds.
    static void storeFetchFails(Harness h, FakeGw gw) throws Exception {
        gw.failAfter = 1;
        StoreRun r = new StoreRun(h, gw);
        int nreg = r.nreg();
        r.synced(1);
        x2.UGFetchMsg f = r.fetch;
        Event.Records rec = f == null ? null : h.next(Event.Records.class, e -> e.rid() == f.request_id.value);
        Event.FetchEnd end = f == null ? null : h.next(Event.FetchEnd.class, e -> e.rid() == f.request_id.value);
        Check.ok(rec != null && r.hand(rec).isEmpty(), "the record of the store's fetch reaches nobody");
        Check.ok(end != null && end.retcode() != 0 && r.hand(end).isEmpty(), "the failed end of the store's fetch reaches nobody");
        Thread.sleep(300);
        Check.ok(r.nreg() == nreg, "the store registers nothing after its fetch fails");
        gw.failAfter = 0;
    }

    // Answer the store's sync with eof 0, as when the gateway took none of its
    // records, and check that the store registers at once:
    // 1. Take a new store of the order layout through its login, its open and
    //    its sync answer.
    // 2. Hand the store a sync answer of eof 0 on its handle.
    // 3. Check that the gateway gets appmsg <id> -create of the order layout
    //    once, with no fetch end handed to the store.
    static void storeSyncZero(Harness h, FakeGw gw) throws Exception {
        StoreRun r = new StoreRun(h, gw);
        int nreg = r.nreg();
        r.synced(1);
        Event.SyncEnd zero = new Event.SyncEnd(r.opened.sid(), 0, x2.UASyncEndMsg.why_answered, 0, "");
        Check.ok(r.hand(zero).isEmpty(), "a sync answer of eof 0 reaches nobody");
        long deadline = System.nanoTime() + 5_000_000_000L;
        while (r.nreg() == nreg && System.nanoTime() < deadline) {
            Thread.sleep(10);
        }
        Check.ok(r.nreg() == nreg + 1, "a sync answer of eof 0 registers the order layout at once");
    }

    // Refuse the store's write open of /sys/schema, and check that the store
    // registers its layouts without publishing, and hides the refusal from the
    // app:
    // 1. Make the gateway refuse a writer open of /sys/schema, and hand a new
    //    store of the order layout the login.  Check that the app sees it.
    // 2. Hand the store the refusal and the end of its open, and check that
    //    the app sees neither.
    // 3. Check that the gateway gets appmsg <id> -create of the order layout,
    //    and that /sys/schema holds no record more than before.
    static void storeRefused(Harness h, FakeGw gw) throws Exception {
        gw.refuseWrites.add("/sys/schema");
        int nrec = gw.contents("/sys/schema").size();
        LayoutStore store = new LayoutStore(ORDER);
        Event auth = new Event.AuthOk("u", "c", 1, 0, gw.addr());
        Check.ok(h.call(c -> store.handle(c, auth)).equals(List.of(auth)), "the login reaches the app");
        Event.GwError refusal = h.next(Event.GwError.class, e -> e.text().equals("/sys/schema") && e.reason() == x2.Reason.Unauthorized);
        Event.OpenEnd end = refusal == null ? null : h.next(Event.OpenEnd.class, e -> e.rid() == refusal.rid());
        Check.ok(refusal != null && end != null, "the gateway refuses the store's open");
        Check.ok(refusal != null && h.call(c -> store.handle(c, refusal)).isEmpty(), "the refusal reaches nobody");
        Check.ok(end != null && h.call(c -> store.handle(c, end)).isEmpty(), "the end of the open reaches nobody");
        String cmd = "appmsg " + ORDER_ID + " -create";
        long deadline = System.nanoTime() + 5_000_000_000L;
        while (!gw.cmds().contains(cmd) && System.nanoTime() < deadline) {
            Thread.sleep(10);
        }
        Check.ok(gw.cmds().contains(cmd), "the store registers the order layout");
        Check.ok(gw.contents("/sys/schema").size() == nrec, "and publishes nothing");
        gw.refuseWrites.clear();
    }

    // Feed records of more fresh type numbers than the cap, and check that the
    // loader holds the cap, then delivers the parked records in order:
    // 1. Set maxSchemaMiss to 2, log in, and hand the loader one record each
    //    of five fresh type numbers on fetches 100 to 104.  Check that each is
    //    held, that the gateway got two key queries only, that two are
    //    outstanding, and that three asks found no room.
    // 2. End each key query, oldest first, with no record.  After each, check
    //    that the app gets the record of that number alone, in order, that
    //    the gateway got at most two key queries more than the ends so far,
    //    and that at most two unknown entries are held.
    // 3. Check that the five records came in order, that all five numbers were
    //    asked in the end, and that three unknown entries were deleted.
    static void cap(Harness h, FakeGw gw) throws Exception {
        Run r = new Run(h, gw);
        r.schema.maxSchemaMiss(2);
        r.login();
        long[] typ = {0x80000100L, 0x80000101L, 0x80000102L, 0x80000103L, 0x80000104L};
        List<Event> recs = new ArrayList<>();
        boolean held = true;
        for (int i = 0; i < typ.length; i++) {
            Event rec = new Event.Records(100 + i, 0, txn(order(typ[i])));
            recs.add(rec);
            held = r.hand(rec).isEmpty() && held;
        }
        Check.ok(held, "every record of a fresh number is held");
        Check.ok(r.nasks() == 2, "the loader sent two key queries, not five: " + r.nasks());
        Check.ok(r.schema.nAsking() == 2, "two key queries are outstanding: " + r.schema.nAsking());
        Check.ok(r.schema.nSchemaAskFull == 3, "three asks found no room: " + r.schema.nSchemaAskFull);
        List<Event> got = new ArrayList<>();
        boolean bounded = true;
        boolean unknownBounded = true;
        for (int i = 0; i < typ.length; i++) {
            List<Event> now = missAppmsg(r, typ[i], 1);
            got.addAll(now);
            Check.ok(now.equals(List.of(recs.get(i))), "the end of the query of number " + i + " releases its record alone: " + now.size());
            bounded = bounded && r.schema.nAsking() <= 2 && r.nasks() <= i + 1 + 2;
            unknownBounded = unknownBounded && r.schema.nUnknown() <= 2;
        }
        Check.ok(bounded, "at most two key queries were outstanding after each end");
        Check.ok(unknownBounded, "at most two unknown entries were held after each end");
        Check.ok(got.equals(recs), "the five records came in order");
        Check.ok(r.nasks() == 5, "all five numbers were asked in the end: " + r.nasks());
        Check.ok(r.schema.nSchemaEvict == 3, "three unknown entries were deleted: " + r.schema.nSchemaEvict);
        Check.ok(r.schema.nUnknown() == 2 && r.schema.nAsking() == 0, "two unknown entries are held and no query is out");
    }

    // Set the cap to 0 and check that it never makes a park wait: the loader
    // settles each fresh number unknown at once, as lib_x2cli's SchemaFullQ
    // leaves a cap of 0 free of room.
    static void zeroCap(Harness h, FakeGw gw) throws Exception {
        Run r = new Run(h, gw);
        r.schema.maxSchemaMiss(0);
        r.login();
        Event rec = new Event.Records(200, 0, txn(order(0x80000200L)));
        Check.ok(r.hand(rec).equals(List.of(rec)), "with a cap of 0 a record reaches the app at once");
        Check.ok(r.nasks() == 0 && r.schema.nAsking() == 0, "and no key query is sent");
    }

    // Hand the loader a record that names more unknown schemas than the cap,
    // and check that it reaches the app, as lib_x2cli.SchemaWalkResume does:
    // 1. Set maxSchemaMiss to 2, log in, and hand the loader one record of
    //    five messages that name five fresh type numbers.
    // 2. End the key query first in line with no record, until the record
    //    comes out, at most 20 times.
    // 3. Check that the gateway got exactly 5 key queries, that the record
    //    came out, and that 3 unknown entries were deleted.
    // 4. Set maxSchemaMiss to 0, hand the loader a record of one fresh type
    //    number, and check that it comes out at once and that the loader
    //    holds the number's entry unknown.
    static void walkResume(Harness h, FakeGw gw) throws Exception {
        Run r = new Run(h, gw);
        r.schema.maxSchemaMiss(2);
        r.login();
        Event rec = new Event.Records(300, 0, txn(order(0x80000300L), order(0x80000301L), order(0x80000302L),
                                                   order(0x80000303L), order(0x80000304L)));
        List<Event> out = new ArrayList<>(r.hand(rec));
        int ended = 0;
        while (out.isEmpty() && ended < 20) {
            long deadline = System.nanoTime() + 1_000_000_000L;
            while (gw.queries().size() - r.base <= ended && System.nanoTime() < deadline) {
                Thread.sleep(10);
            }
            if (gw.queries().size() - r.base <= ended) {
                break;
            }
            out.addAll(r.hand(end(gw.queries().get(r.base + ended).request_id)));
            ended++;
        }
        Check.ok(r.nasks() == 5, "five key queries went out, not more: " + r.nasks());
        Check.ok(out.equals(List.of(rec)), "the record reaches the app: " + out.size());
        Check.ok(r.schema.nSchemaEvict == 3, "three unknown entries were deleted: " + r.schema.nSchemaEvict);
        Run z = new Run(h, gw);
        z.schema.maxSchemaMiss(0);
        z.login();
        Event rec0 = new Event.Records(310, 0, txn(order(0x80000310L)));
        Check.ok(z.hand(rec0).equals(List.of(rec0)), "with a cap of 0 a record reaches the app at once");
        Check.ok(z.schema.nUnknown() == 1, "and the loader holds the number's entry unknown: " + z.schema.nUnknown());
    }

    // Hand the loader a record of two type numbers, end the query of the first
    // as unknown while the record waits, and check that the record does not ask
    // for the first again, but a later record does (lib_x2cli.SchemaWalkResume,
    // steps 5-7).  The test moves the loader's clock, so the record's arrival is
    // 3 seconds back and the first entry's unknown state 2 seconds back when the
    // second query ends:
    // 1. Set maxSchemaMiss to 2, log in with the clock held still, and hand the
    //    loader a record of two fresh type numbers.  Check that it is held.
    // 2. Move the clock a second on and end the ask of the first number with no
    //    answer.  Check that the record is still held.
    // 3. Move the clock two seconds on and end the ask of the second number.
    //    Check that the record is released and that the gateway got two key
    //    queries only.
    // 4. Hand the loader a record of the first number.  Check that it is held,
    //    and that a second ask of the first number goes out.
    // 5. End that ask with no answer, and check that the record is released.
    static void walkSince(Harness h, FakeGw gw) throws Exception {
        Run r = new Run(h, gw);
        AtomicLong now = new AtomicLong(1_000_000_000_000L);
        r.schema.clock = now::get;
        r.schema.maxSchemaMiss(2);
        r.login();
        long first = 0x80000320L;
        long second = 0x80000321L;
        Event rec = new Event.Records(320, 0, txn(order(first), order(second)));
        Check.ok(r.hand(rec).isEmpty(), "a record of two fresh numbers is held");
        Check.ok(r.asks(appmsgKey(first), 1).size() == 1 && r.asks(appmsgKey(second), 1).size() == 1,
            "both numbers are asked");
        now.addAndGet(Schema.REASK_NS);
        Check.ok(missAppmsg(r, first, 1).isEmpty(), "the miss of the first number releases nothing yet");
        now.addAndGet(2 * Schema.REASK_NS);
        Check.ok(missAppmsg(r, second, 1).equals(List.of(rec)), "the miss of the second number releases the record");
        Check.ok(r.nasks() == 2, "and the first number is not asked again: " + r.nasks());
        Event rec2 = new Event.Records(321, 0, txn(order(first)));
        Check.ok(r.hand(rec2).isEmpty(), "a record of the first number is held");
        Check.ok(r.asks(appmsgKey(first), 2).size() == 2, "and the first number is asked again");
        Check.ok(missAppmsg(r, first, 2).equals(List.of(rec2)), "the miss of that ask releases the record");
    }

    // Settle a layout unknown by a gateway error or by an end, hand a later
    // record that names it, and check that the loader asks again only after the
    // error (lib_x2cli.SchemaGet: the again rule, FSchema.answered).  Per case,
    // with the loader's clock held still:
    // 1. Log in, hand the loader a record of a fresh type number, and answer the
    //    ask of its appmsg record with the row of the order layout.  Check that
    //    the layout's ask goes out.
    // 2. Fail that ask with a gateway error, or end it with no record.  Check
    //    that the record is released.
    // 3. Move the clock two seconds on and hand the loader a record of the
    //    number.  Check that, after the error, it is held and the layout is
    //    asked again, and that, after the end, it reaches the app at once and
    //    no ask goes out.
    static void layoutAnswered(Harness h, FakeGw gw) throws Exception {
        for (int i = 0; i < 2; i++) {
            boolean answered = i == 1;
            Run r = new Run(h, gw);
            AtomicLong now = new AtomicLong(1_000_000_000_000L);
            r.schema.clock = now::get;
            r.login();
            long typ = 0x80000340L + i;
            Event rec1 = new Event.Records(340 + 2 * i, 0, txn(order(typ)));
            Check.ok(r.hand(rec1).isEmpty(), "answered=" + answered + ": the first record is held");
            List<x2.UGQueryKeyMsg> q = r.asks(appmsgKey(typ), 1);
            String row = "x2db.appmsg  appmsg:" + ORDER_ID + "  type:" + typ + "  ctype:" + ORDER_NAME;
            Check.ok(q.size() == 1 && r.hand(answer(q.get(0), txn(keyed(appmsgKey(typ), appmsgRow(row))))).isEmpty(),
                "answered=" + answered + ": the row releases nothing yet");
            List<x2.UGQueryKeyMsg> lq = r.asks(ORDER_ID, 1);
            Check.ok(lq.size() == 1, "answered=" + answered + ": the layout is asked");
            if (lq.size() != 1) {
                continue;
            }
            Event settle = answered ? end(lq.get(0).request_id)
                : new Event.GwError(lq.get(0).request_id.value, Event.NO_STREAM, x2.Reason.Bad_stream_name, "timeout");
            Check.ok(r.hand(settle).equals(List.of(rec1)), "answered=" + answered + ": the settle releases the record");
            now.addAndGet(2 * Schema.REASK_NS);
            int before = r.nasks();
            Event rec2 = new Event.Records(341 + 2 * i, 0, txn(order(typ)));
            if (answered) {
                Check.ok(r.hand(rec2).equals(List.of(rec2)), "after an end a later record reaches the app at once");
                Check.ok(r.nasks() == before, "and asks nothing");
            } else {
                Check.ok(r.hand(rec2).isEmpty(), "after an error a later record is held");
                Check.ok(r.asks(ORDER_ID, 2).size() == 2, "and the layout is asked again");
            }
        }
    }

    // Encode a keyed message dated 7, a bare one and a dated one that is not keyed,
    // and check that Message.eventTime gives 7, the fallback 1000 and 9.
    static void messageEventTime() {
        x2.RawMsg r = new x2.RawMsg();
        r.data = new byte[] {'a'};
        byte[] raw = FakeGw.frame(r);
        x2.EventTimeMsg d = new x2.EventTimeMsg();
        d.event_time.value = 7;
        d.payload = raw;
        byte[] keyed = keyed("k", FakeGw.frame(d));
        d.event_time.value = 9;
        byte[] bare = FakeGw.frame(d);
        long[] got = {Message.eventTime(keyed, 1000), Message.eventTime(raw, 1000), Message.eventTime(bare, 1000)};
        Check.ok(got[0] == 7 && got[1] == 1000 && got[2] == 9, "event times: got " + java.util.Arrays.toString(got) + ", want [7, 1000, 9]");
    }

    // Wrap MSG in N x2.EventTimeMsg.
    static byte[] eventTimes(byte[] msg, int n) {
        byte[] ret = msg;
        for (int i = 0; i < n; i++) {
            x2.EventTimeMsg w = new x2.EventTimeMsg();
            w.payload = ret;
            ret = FakeGw.frame(w);
        }
        return ret;
    }

    // Read fields through 400 nested wrappers, and check the values:
    // 1. Settle the order's layout.
    // 2. Wrap the order in 400 x2.EventTimeMsg and one x2.KeyedMsg of key k1.
    // 3. Check that qty reads as for the bare order, and that @key reads k1.
    // 4. Cut the innermost wrapper's length below its own size, and check
    //    that qty reads as unparsed.
    static void nested(Harness h, FakeGw gw) throws Exception {
        Run r = new Run(h, gw);
        r.login();
        long typ = 0x80000400L;
        byte[] msg = order(typ);
        Event rec = new Event.Records(400, 0, txn(msg));
        Check.ok(r.hand(rec).isEmpty() && answerAppmsg(r, typ).isEmpty(), "the record is held while its layout is asked");
        Check.ok(answerLayout(r, ORDER_NAME, ORDER).equals(List.of(rec)), "the layout releases the record");
        byte[] deep = keyed("k1", eventTimes(msg, 400));
        Check.ok(r.field(deep, "qty").equals(QTY), "qty reads through 400 nested wrappers");
        Check.ok(r.field(deep, "@key").equals("lib_x2cli.Fieldval  kind:string  absent:none  i:0  d:0  str:k1"), "@key reads above them");
        byte[] bad = eventTimes(msg, 1);
        bad[4] = 12;
        Check.ok(r.field(bad, "qty").equals(UNPARSED), "a wrapper cut below its own size reads as unparsed");
    }
}
