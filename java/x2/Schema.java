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
// Source: java/x2/Schema.java
//

package x2;

import gen.algo;
import gen.lib_x2cli;
import gen.x2;
import port.algo_lib;
import port.lib_x2prot;

import java.nio.charset.StandardCharsets;
import java.util.ArrayDeque;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.HashMap;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;

// The schema loader of an app that reads fields of app messages, as
// lib_x2cli's schema.cpp loads them, and the field reader, as its field.cpp
// reads them.  A record of an app message carries the cluster's type number of
// its layout.  /sys/schema keeps the x2db.appmsg row of each number under
// appmsg/<type>, and the row names the layout's id, under which /sys/schema
// keeps the layout's text.  A reader that meets a number it has not met asks
// /sys/schema for the row, then for the layout, with one key query each, and
// holds back the records that need them until both settle.
//
// The loader runs in the loop beside the app, as Admin does, and the contract
// of the x2cli library leaves it out (txt/x2/x2cli.md, Out of scope).  The app
// hands it every event, and it returns the events to hand on: the event
// itself, none while the event waits behind a record that needs a schema, or
// the events a settled schema releases, in the order they came.
public final class Schema {
    // The states of a schema the loader knows of: waits for /sys/schema to
    // open, to be asked for; its key query is out; /sys/schema holds it;
    // /sys/schema holds none, or the read of it failed.
    static final int ASK = 0;
    static final int ASKED = 1;
    static final int KNOWN = 2;
    static final int UNKNOWN = 3;

    // One schema the loader knows of (lib_x2cli's FSchema): a layout filed by
    // its own id, or the record of a cluster type number, filed by
    // lib_x2prot.getAppmsgSchemaId of the number, which names the layout the
    // office gave the number.  Each park that waits for it is on waiting.
    static final class Entry {
        final String id;
        final long apptype; // the type number of a record; 0 for a layout
        int state = ASK;
        long reqId = -1; // the key query out
        String layoutId = ""; // the layout a known record names
        long unknownAt; // the clock's reading, in nanoseconds, when the entry settled unknown
        lib_x2prot.Msg msg; // the gendb.msg row of a known layout
        List<lib_x2prot.Msgfield> fields = new ArrayList<>();
        final List<Park> waiting = new ArrayList<>();

        Entry(String id, long apptype) {
            this.id = id;
            this.apptype = apptype;
        }

        // TRUE when the entry is known or unknown.
        boolean settledQ() {
            return state == KNOWN || state == UNKNOWN;
        }
    }

    // The events of one request held back (lib_x2cli's FPark): the records of
    // a fetch, or the answer of a query, in the order they came, behind the
    // first that needs a schema still missing.
    static final class Park {
        final long key;
        final ArrayDeque<Event> events = new ArrayDeque<>();
        Entry wait;

        Park(long key) {
            this.key = key;
        }
    }

    private boolean openSent;
    private long openId = -1;
    private long sid = -1; // /sys/schema's stream id, from the open's answer; -1 while closed
    private boolean refused; // the gateway refused this client /sys/schema
    private final Map<String, Entry> entries = new HashMap<>();
    private final ArrayDeque<Entry> asks = new ArrayDeque<>();
    private final Map<Long, Entry> askBy = new LinkedHashMap<>();
    private final Map<Long, Park> parks = new HashMap<>();
    private List<Event> out = new ArrayList<>();

    // The clock that times a type number's second ask, in nanoseconds; a test
    // sets its own.
    java.util.function.LongSupplier clock = System::nanoTime;

    // How long a type number that settled unknown stays unknown before a
    // record that meets it asks again.
    static final long REASK_NS = 1_000_000_000L;

    // The entry of schema ID, made unasked when no record named it before
    // (lib_x2cli's SchemaFind).  APPTYPE, when not 0, makes it the record of
    // that type number.
    private Entry find(byte[] id, long apptype) {
        String key = lib_x2prot.schemaIdText(id);
        Entry e = entries.get(key);
        if (e == null) {
            e = new Entry(key, apptype);
            entries.put(key, e);
        }
        return e;
    }

    // Ask /sys/schema for entry E now, or settle it unknown when the gateway
    // refused /sys/schema (lib_x2cli's SchemaAsk).
    private void ask(Client c, Entry e) {
        e.state = refused ? UNKNOWN : ASK;
        if (e.state == ASK) {
            asks.add(e);
            askDrain(c);
        }
    }

    // The entry of schema ID, made when no record named it before
    // (lib_x2cli's SchemaGet).  A new entry is asked for at once (ask).
    // APPTYPE is as for find.
    private Entry get(Client c, byte[] id, long apptype) {
        boolean fresh = !entries.containsKey(lib_x2prot.schemaIdText(id));
        Entry e = find(id, apptype);
        if (fresh) {
            ask(c, e);
        }
        return e;
    }

    // Send the key query of every schema waiting to be asked for, once
    // /sys/schema is open (lib_x2cli's SchemaAskDrain): one query per schema,
    // under a request id of its own, so an error names the schema it is about.
    private void askDrain(Client c) {
        while (sid != -1 && !asks.isEmpty()) {
            Entry e = asks.poll();
            e.reqId = c.newId();
            e.state = ASKED;
            askBy.put(e.reqId, e);
            x2.Key k = new x2.Key();
            k.key = (e.apptype != 0 ? lib_x2prot.getAppmsgKey(e.apptype) : e.id).getBytes(StandardCharsets.UTF_8);
            x2.UGQueryKeyMsg q = new x2.UGQueryKeyMsg();
            q.request_id = c.requestId(e.reqId);
            q.stream_id.value = sid;
            q.key = frame(k);
            c.send(frame(q));
        }
    }

    // The wire form of MSG.
    private static byte[] frame(gen.Encode msg) {
        byte[] ret = new byte[msg.size()];
        msg.encode(ret, 0);
        return ret;
    }

    // Settle entry E in STATE, known or unknown, and hand on every park that
    // waited for it (lib_x2cli's SchemaSettle).
    private void settle(Client c, Entry e, int state) {
        e.state = state;
        if (state == UNKNOWN) {
            e.unknownAt = clock.getAsLong();
        }
        if (e.reqId != -1) {
            askBy.remove(e.reqId);
            e.reqId = -1;
        }
        asks.remove(e);
        List<Park> waiting = new ArrayList<>(e.waiting);
        e.waiting.clear();
        for (Park p : waiting) {
            p.wait = null;
            deliver(c, p);
        }
    }

    // Settle schema ID unknown when it is still asked for: a key query that
    // found nothing, or failed (lib_x2cli's SchemaMissed).
    private void missed(Client c, String id) {
        Entry e = entries.get(id);
        if (e != null && !e.settledQ()) {
            settle(c, e, UNKNOWN);
        }
    }

    // The length of the frame at byte AT of BUF, or 0 when no frame starts
    // there.
    private static int headLen(byte[] buf, int at) {
        long n = at + 8 <= buf.length ? lib_x2prot.u32(buf, at + 4) : 0;
        return n >= 8 && at + n <= buf.length ? (int)n : 0;
    }

    // The frames of BUF back to back, up to the first that does not fit.
    private static List<byte[]> frames(byte[] buf) {
        List<byte[]> ret = new ArrayList<>();
        int at = 0;
        for (int n = headLen(buf, at); n > 0; n = headLen(buf, at)) {
            ret.add(Arrays.copyOfRange(buf, at, at + n));
            at += n;
        }
        return ret;
    }

    // The payload of the Txnmsg TXN, or null when it does not decode.
    private static byte[] txnPayload(byte[] txn) {
        byte[] ret = null;
        try {
            ret = x2.Txnmsg.decode(txn, 0, txn.length).payload;
        } catch (IllegalArgumentException | IndexOutOfBoundsException e) {
            ret = null;
        }
        return ret;
    }

    // The query answer that the gateway message MSG is, or null.
    private static x2.GUQueryRecMsg queryRec(byte[] msg) {
        x2.GUQueryRecMsg ret = null;
        try {
            ret = msg.length >= 8 && lib_x2prot.u32(msg, 0) == x2.GUQueryRecMsg.TYPE ? x2.GUQueryRecMsg.decode(msg, 0, msg.length) : null;
        } catch (IllegalArgumentException | IndexOutOfBoundsException e) {
            ret = null;
        }
        return ret;
    }

    // The end of a request that the gateway message MSG is, or null.
    private static x2.GUEndRequestMsg endRequest(byte[] msg) {
        x2.GUEndRequestMsg ret = null;
        try {
            ret = msg.length >= 8 && lib_x2prot.u32(msg, 0) == x2.GUEndRequestMsg.TYPE ? x2.GUEndRequestMsg.decode(msg, 0, msg.length) : null;
        } catch (IllegalArgumentException | IndexOutOfBoundsException e) {
            ret = null;
        }
        return ret;
    }

    // The first schema the messages of record TXN need that has not settled,
    // or null (lib_x2cli's SchemaMiss).  An app's message waits for the record
    // of its cluster type number, then for the layout the record names.  Every
    // schema a message names is asked for, so one needed after the first is on
    // its way too.  A number that settled unknown a second or more ago is asked
    // again, and the record waits for the answer; a layout id's miss is final.
    // An avro body is not decoded here, so it waits for nothing.
    private Entry miss(Client c, byte[] txn) {
        byte[] payload = txnPayload(txn);
        Entry ret = null;
        for (byte[] m : payload == null ? List.<byte[]>of() : frames(payload)) {
            long apptype = c.appmsgClusterType(m);
            if (apptype != 0) {
                Entry record = get(c, lib_x2prot.getAppmsgSchemaId(apptype), apptype);
                // A number is known to its app once its record is acked, but a
                // key query can reach a committer that does not hold the
                // record yet.  So a number that settled unknown is asked again
                // by a record that meets it a second or more later.
                if (record.state == UNKNOWN && clock.getAsLong() - record.unknownAt >= REASK_NS) {
                    ask(c, record);
                }
                Entry layout = record.state == KNOWN ? get(c, algo_lib.readUuid(record.layoutId), 0) : null;
                if (ret == null && !record.settledQ()) {
                    ret = record;
                } else if (ret == null && layout != null && !layout.settledQ()) {
                    ret = layout;
                }
            }
        }
        return ret;
    }

    // The first schema that event EV needs and that has not settled, or null
    // (lib_x2cli's ParkedMiss): a fetched record needs those of its messages,
    // and a query answer those of every record it carries.
    private Entry parkedMiss(Client c, Event ev) {
        Entry ret = null;
        if (ev instanceof Event.Records r) {
            ret = miss(c, r.txnmsg());
        } else if (ev instanceof Event.GwMsg g && queryRec(g.msg()) != null) {
            for (byte[] rec : frames(queryRec(g.msg()).rec)) {
                Entry m = lib_x2prot.u32(rec, 0) == x2.Txnmsg.TYPE ? miss(c, rec) : null;
                ret = ret == null ? m : ret;
            }
        }
        return ret;
    }

    // Put event EV of request KEY behind the events held for KEY, making a
    // park that waits for MISS when none holds any (lib_x2cli's SchemaRecord),
    // and return TRUE when it did.  An event of a request nothing holds back,
    // and that needs nothing missing, is not parked.
    private boolean park(long key, Event ev, Entry miss) {
        Park p = parks.get(key);
        if (p == null && miss != null) {
            p = new Park(key);
            p.wait = miss;
            miss.waiting.add(p);
            parks.put(key, p);
        }
        if (p != null) {
            p.events.add(ev);
        }
        return p != null;
    }

    // Hand on the events of park P in order, up to the first that needs a
    // schema still missing, and make the park wait for that schema
    // (lib_x2cli's ParkDeliver).  A park that empties is dropped.
    private void deliver(Client c, Park p) {
        Entry miss = null;
        while (miss == null && !p.events.isEmpty()) {
            miss = parkedMiss(c, p.events.peek());
            if (miss != null) {
                p.wait = miss;
                miss.waiting.add(p);
            } else {
                out.add(p.events.poll());
            }
        }
        if (p.events.isEmpty()) {
            parks.remove(p.key);
        }
    }

    // Learn KEYED, the /sys/schema record of the type number APPTYPE
    // (lib_x2cli's AppmsgLearn): an x2.SsimMsg of the x2db.appmsg row that
    // names the layout the office gave the number.  The record settles known,
    // and the layout it names is asked for next.  A record that names another
    // number, or no row, settles the number unknown.  A record of a number no
    // record named before is learned here, so it is never asked for.
    private void learnAppmsg(Client c, long apptype, x2.KeyedMsg keyed) {
        x2.SsimMsg ssim = null;
        try {
            ssim = !keyed.flags.del() && keyed.payload.length >= 8 ? x2.SsimMsg.decode(keyed.payload, 0, keyed.payload.length) : null;
        } catch (IllegalArgumentException | IndexOutOfBoundsException e) {
            ssim = null;
        }
        algo_lib.Tuple tup = algo_lib.readTuple(ssim == null ? "" : new String(ssim.data, StandardCharsets.UTF_8));
        byte[] layout = algo_lib.readUuid(tup.get("appmsg"));
        boolean read = ssim != null && tup.head.equals("x2db.appmsg") && layout != null
            && lib_x2prot.readAppmsgType(tup.get("type")) == apptype;
        Entry record = find(lib_x2prot.getAppmsgSchemaId(apptype), apptype);
        if (read) {
            record.layoutId = lib_x2prot.schemaIdText(layout);
            settle(c, record, KNOWN);
        } else {
            settle(c, record, UNKNOWN);
        }
    }

    // Learn MSG, the schema /sys/schema holds under key ID, and settle the id
    // (lib_x2cli's SchemaLearn).  A schema whose key is not the id of its own
    // text settles unknown, since decoding with it would read every field
    // wrong.  An openacr layout is loaded, and one whose text does not parse
    // leaves its records' fields unparsed.  A schema no record named before is
    // learned here, so it is never asked for.  An id already settled stays as
    // it is.
    private void learnSchema(Client c, byte[] id, x2.SchemaMsg msg) {
        Entry e = find(id, 0);
        if (!e.settledQ()) {
            String name = new String(msg.name, StandardCharsets.UTF_8);
            String text = new String(msg.text, StandardCharsets.UTF_8);
            boolean badid = !lib_x2prot.schemaIdText(lib_x2prot.getSchemaId(msg.kind.value, name, text)).equals(e.id);
            if (!badid && msg.kind.value == x2.Schemakind.openacr) {
                layoutLoad(e, name, text);
            }
            settle(c, e, badid ? UNKNOWN : KNOWN);
        }
    }

    // Load the openacr layout TEXT of ctype NAME into entry E (lib_x2cli's
    // LayoutLoad).  A text that does not parse leaves E with no layout.
    private static void layoutLoad(Entry e, String name, String text) {
        lib_x2prot.Msg[] msg = new lib_x2prot.Msg[1];
        String why = lib_x2prot.openacrMsgMaybe(name, text, msg);
        List<lib_x2prot.Msgfield> fields = new ArrayList<>();
        String[] lines = text.split("\n", -1);
        for (int i = 1; why.isEmpty() && i < lines.length; i++) {
            lib_x2prot.Msgfield row = lines[i].isEmpty() ? null : lib_x2prot.readMsgfield(lines[i]);
            if (lines[i].isEmpty()) {
                // the text ends with a newline
            } else if (row == null) {
                why = "a row after the first is no gendb.msgfield row";
            } else if (!row.msg().equals(msg[0].ctype)) {
                why = "the row of " + row.msgfield + " lays out another ctype than " + msg[0].ctype;
            } else {
                fields.add(row);
            }
        }
        if (why.isEmpty()) {
            e.msg = msg[0];
            e.fields = fields;
        }
    }

    // Learn each record of ANSWER, an answer to a key query of the loader's
    // (lib_x2cli's In_GUQueryRecMsg and SchemaRecord): each keyed x2.SchemaMsg
    // settles its id, a record of a type number settles the number, and a miss
    // or a tombstone settles its key unknown.
    private void learnAnswer(Client c, x2.GUQueryRecMsg answer) {
        for (byte[] rec : frames(answer.rec)) {
            long typ = lib_x2prot.u32(rec, 0);
            byte[] payload = typ == x2.Txnmsg.TYPE ? txnPayload(rec) : null;
            List<byte[]> keyeds = typ == x2.KeyedMsg.TYPE ? List.of(rec) : payload != null ? frames(payload) : List.of();
            for (byte[] k : keyeds) {
                learnKeyed(c, k);
            }
        }
    }

    // Learn MSG, one message of /sys/schema under a key the loader asked for:
    // the record of a type number, a schema, or a miss.
    private void learnKeyed(Client c, byte[] msg) {
        x2.KeyedMsg keyed = null;
        try {
            keyed = lib_x2prot.u32(msg, 0) == x2.KeyedMsg.TYPE ? x2.KeyedMsg.decode(msg, 0, msg.length) : null;
        } catch (IllegalArgumentException | IndexOutOfBoundsException e) {
            keyed = null;
        }
        String key = keyed == null ? "" : new String(keyed.key, StandardCharsets.UTF_8);
        Long apptype = keyed == null ? null : lib_x2prot.appmsgKeyMaybe(key);
        byte[] id = keyed == null || apptype != null ? null : algo_lib.readUuid(key);
        if (apptype != null) {
            learnAppmsg(c, apptype, keyed);
        } else if (id != null) {
            x2.SchemaMsg schema = null;
            try {
                schema = !keyed.flags.del() && keyed.payload.length >= 8 ? x2.SchemaMsg.decode(keyed.payload, 0, keyed.payload.length) : null;
            } catch (IllegalArgumentException | IndexOutOfBoundsException e) {
                schema = null;
            }
            if (schema != null) {
                learnSchema(c, id, schema);
            } else {
                missed(c, lib_x2prot.schemaIdText(id));
            }
        }
    }

    // Take event EV of client C and return the events the app acts on, in
    // order.  The loader's own events -- the open of /sys/schema, its key
    // queries and their answers -- return none.  A fetched record, or a query
    // answer, that needs a schema not settled yet is held back with every
    // later event of its request, and the events a settled schema releases
    // return with the event that settled it.  The login opens /sys/schema for
    // read once; the x2cli library opens it again after a lost connection.
    public List<Event> handle(Client c, Event ev) {
        out = new ArrayList<>();
        if (ev instanceof Event.AuthOk) {
            if (!openSent) {
                openSent = true;
                openId = c.newId();
                c.open(openId, "/sys/schema", x2.Openmode.read, 'A');
            }
            out.add(ev);
        } else if (ev instanceof Event.Opened o) {
            if (o.rid() != openId) {
                out.add(ev);
            } else {
                sid = o.sid();
                askDrain(c);
            }
        } else if (ev instanceof Event.OpenEnd o) {
            if (o.rid() != openId) {
                out.add(ev);
            }
        } else if (ev instanceof Event.Disconnected) {
            // a key query out on the lost connection is answered nowhere, so
            // it is asked again once /sys/schema opens again
            for (Entry a : new ArrayList<>(askBy.values())) {
                a.reqId = -1;
                a.state = ASK;
                asks.add(a);
            }
            askBy.clear();
            sid = -1;
            out.add(ev);
        } else if (ev instanceof Event.GwError g) {
            gwError(c, g);
        } else if (ev instanceof Event.GwMsg g) {
            gwMsg(c, g);
        } else if (ev instanceof Event.Records r) {
            if (!park(r.rid(), ev, miss(c, r.txnmsg()))) {
                out.add(ev);
            }
        } else if (ev instanceof Event.FetchEnd f) {
            if (!park(f.rid(), ev, null)) {
                out.add(ev);
            }
        } else if (ev instanceof Event.Gap g) {
            if (!park(g.rid(), ev, null)) {
                out.add(ev);
            }
        } else {
            out.add(ev);
        }
        return out;
    }

    // Take the gateway's error E (lib_x2cli's SchemaError).  A refused open of
    // /sys/schema makes every schema unknown, from now on, and a failed key
    // query makes its schema unknown.  Any other error is the app's.
    private void gwError(Client c, Event.GwError e) {
        if (openSent && e.rid() == openId) {
            refused = true;
            List<Entry> all = new ArrayList<>(asks);
            all.addAll(askBy.values());
            for (Entry a : all) {
                missed(c, a.id);
            }
        } else if (askBy.containsKey(e.rid())) {
            missed(c, askBy.get(e.rid()).id);
        } else {
            out.add(e);
        }
    }

    // Take the gateway message E.  An answer to a key query of the loader's is
    // the loader's, and so is its end, which settles a schema still asked
    // unknown, since the answer came first.  An answer to the app's query is
    // held back while one of its records needs a schema, and the end of that
    // query is held behind it (lib_x2cli's SchemaQueryEnd).  Any other message
    // is the app's.
    private void gwMsg(Client c, Event.GwMsg e) {
        x2.GUQueryRecMsg answer = queryRec(e.msg());
        x2.GUEndRequestMsg end = endRequest(e.msg());
        if (answer != null && askBy.containsKey(answer.request_id.value)) {
            learnAnswer(c, answer);
        } else if (answer != null) {
            if (!park(answer.request_id.value, e, parkedMiss(c, e))) {
                out.add(e);
            }
        } else if (end != null && askBy.containsKey(end.request_id.value)) {
            missed(c, askBy.get(end.request_id.value).id);
        } else if (end != null) {
            if (!park(end.request_id.value, e, null)) {
                out.add(e);
            }
        } else {
            out.add(e);
        }
    }

    // ---------------------------------------------------------------------
    // Field reads (lib_x2cli's field.cpp).  A wrapper exposes its own
    // attributes under names that begin with @: a keyed message its key as
    // @key, and a headers message each header as @<name>.  Every other path
    // goes on to the message the wrapper carries.  An app's openacr message
    // reads by the layout the loader holds for its type number.  A field that
    // is not there reads as absent, with the reason.  A JSON or Avro body is
    // not decoded here yet, and reads as unparsed.

    // A Fieldval that holds the string TEXT.
    private static lib_x2cli.Fieldval fieldString(byte[] text) {
        lib_x2cli.Fieldval ret = new lib_x2cli.Fieldval();
        ret.kind.value = lib_x2cli.Fieldkind.string;
        ret.str = new String(text, StandardCharsets.UTF_8);
        return ret;
    }

    // A Fieldval that is absent for the reason ABSENT.
    private static lib_x2cli.Fieldval fieldAbsent(int absent) {
        lib_x2cli.Fieldval ret = new lib_x2cli.Fieldval();
        ret.absent.value = absent;
        return ret;
    }

    // A Fieldval of kind KIND that holds the integer I.
    private static lib_x2cli.Fieldval fieldInt(int kind, long i) {
        lib_x2cli.Fieldval ret = new lib_x2cli.Fieldval();
        ret.kind.value = kind;
        ret.i = i;
        return ret;
    }

    // VAL as the C++ code prints a lib_x2cli.Fieldval row, as x2read -field
    // prints it.
    public static String fieldvalText(lib_x2cli.Fieldval val) {
        return "lib_x2cli.Fieldval" + algo_lib.keyval("kind", lib_x2cli.Fieldkind.print(val.kind.value))
            + algo_lib.keyval("absent", lib_x2cli.Absent.print(val.absent.value)) + algo_lib.keyval("i", Long.toString(val.i))
            + algo_lib.keyval("d", algo_lib.doubleText(val.d)) + algo_lib.keyval("str", val.str);
    }

    // The header named NAME in HDR, a canonical header block of repeated u16
    // name-len, name, u32 value-len and value (lib_x2prot's HdrPairNext), or
    // null when HDR holds none.  Names compare without regard to ASCII case,
    // and a repeated name reads as its first.
    private static byte[] findHeader(byte[] hdr, String name) {
        byte[] ret = null;
        int at = 0;
        boolean more = true;
        while (more && ret == null && at + 2 <= hdr.length) {
            int nl = (hdr[at] & 0xff) | (hdr[at + 1] & 0xff) << 8;
            long vl = at + 2 + nl + 4 <= hdr.length ? lib_x2prot.u32(hdr, at + 2 + nl) : -1;
            more = vl >= 0 && at + 2 + nl + 4 + vl <= hdr.length;
            if (more) {
                String hname = new String(hdr, at + 2, nl, StandardCharsets.UTF_8);
                if (hname.equalsIgnoreCase(name)) {
                    ret = Arrays.copyOfRange(hdr, at + 2 + nl + 4, at + 2 + nl + 4 + (int)vl);
                }
                at += 2 + nl + 4 + (int)vl;
            }
        }
        return ret;
    }

    // The field at PATH of BODY, an app's openacr message whose type number on
    // the cluster is MSGTYPE, read by the layout LAYOUT, null when the loader
    // holds none (lib_x2cli's OpenacrField).  An unsigned integer and a string
    // of bytes are read as a store cuts a key (lib_x2prot), and a signed
    // integer, a bool and a float are decoded here, once the field lies inside
    // the body.
    private static lib_x2cli.Fieldval openacrField(byte[] body, long msgtype, Entry layout, String path) {
        lib_x2prot.Msgfield row = null;
        for (lib_x2prot.Msgfield f : layout == null || layout.msg == null ? List.<lib_x2prot.Msgfield>of() : layout.fields) {
            if (row == null && f.name().equals(path)) {
                row = f;
            }
        }
        lib_x2cli.Fieldval ret = fieldAbsent(lib_x2cli.Absent.mismatch);
        if (layout == null || layout.msg == null) {
            ret = fieldAbsent(lib_x2cli.Absent.unparsed);
        } else if (row == null) {
            ret = fieldAbsent(lib_x2cli.Absent.missing);
        } else {
            // the reads below check the header's type against the field's,
            // and a record reaches the app under the app's own number
            byte[] msg = body.clone();
            for (int i = 0; i < 4; i++) {
                msg[i] = (byte)(msgtype >>> (8 * i));
            }
            x2.Indexfld fld = lib_x2prot.openacrFieldFill(row, msgtype);
            long ln = Math.min(lib_x2prot.u32(msg, 4), msg.length);
            boolean fixed = fld.fldtype.value == algo.Fldtype.fixed;
            boolean inside = fld.offset >= 0 && fld.width >= 0 && (long)fld.offset + fld.width <= ln;
            String arg = fld.arg;
            lib_x2cli.Fieldval unparsed = fieldAbsent(lib_x2cli.Absent.unparsed);
            boolean signed = arg.equals("i8") || arg.equals("i16") || arg.equals("i32") || arg.equals("i64");
            boolean real = arg.equals("f32") || arg.equals("float") || arg.equals("f64") || arg.equals("double");
            if (lib_x2prot.indexfldIntQ(fld)) {
                Long id = lib_x2prot.indexfldIdMaybe(fld, msg);
                ret = id != null ? fieldInt(lib_x2cli.Fieldkind.int_, id) : unparsed;
            } else if (fixed && signed && fld.width >= 1 && fld.width <= 8) {
                long raw = 0;
                for (int i = 0; inside && i < fld.width; i++) {
                    raw |= (msg[fld.offset + i] & 0xffL) << (8 * i);
                }
                int shift = 64 - fld.width * 8;
                ret = inside ? fieldInt(lib_x2cli.Fieldkind.int_, raw << shift >> shift) : unparsed;
            } else if (fixed && arg.equals("bool") && fld.width == 1) {
                ret = inside ? fieldInt(lib_x2cli.Fieldkind.bool_, msg[fld.offset] != 0 ? 1 : 0) : unparsed;
            } else if (fixed && real && (fld.width == 4 || fld.width == 8)) {
                long raw = 0;
                for (int i = 0; inside && i < fld.width; i++) {
                    raw |= (msg[fld.offset + i] & 0xffL) << (8 * i);
                }
                ret = unparsed;
                if (inside) {
                    ret = new lib_x2cli.Fieldval();
                    ret.kind.value = lib_x2cli.Fieldkind.float_;
                    ret.d = fld.width == 8 ? Double.longBitsToDouble(raw) : Float.intBitsToFloat((int)raw);
                }
            } else if (lib_x2prot.indexfldBytesQ(fld)) {
                byte[] key = lib_x2prot.indexfldKeyMaybe(fld, msg);
                ret = key != null ? fieldString(key) : unparsed;
            }
        }
        return ret;
    }

    // The field at PATH of MSG on client C, looking through every wrapper on
    // the way (lib_x2cli's FindField).
    private lib_x2cli.Fieldval findField(Client c, byte[] msg, String path) {
        boolean attr = path.startsWith("@");
        String attrname = attr ? path.substring(1) : path;
        lib_x2cli.Fieldval ret = null;
        while (ret == null) {
            long typ = msg.length >= 8 ? lib_x2prot.u32(msg, 0) : 0;
            byte[] payload = null;
            try {
                if (msg.length < 8) {
                    ret = fieldAbsent(lib_x2cli.Absent.missing);
                } else if (typ == x2.KeyedMsg.TYPE) {
                    x2.KeyedMsg keyed = x2.KeyedMsg.decode(msg, 0, msg.length);
                    payload = keyed.payload;
                    ret = attr && attrname.equals("key") ? fieldString(keyed.key) : null;
                } else if (typ == x2.HeadersMsg.TYPE) {
                    x2.HeadersMsg headers = x2.HeadersMsg.decode(msg, 0, msg.length);
                    byte[] value = attr ? findHeader(headers.hdr, attrname) : null;
                    payload = headers.payload;
                    ret = value != null ? fieldString(value) : null;
                } else if (typ == x2.EventTimeMsg.TYPE) {
                    payload = x2.EventTimeMsg.decode(msg, 0, msg.length).payload;
                } else if (attr) {
                    ret = fieldAbsent(lib_x2cli.Absent.missing);
                } else if (typ == x2.RawMsg.TYPE) {
                    byte[] data = x2.RawMsg.decode(msg, 0, msg.length).data;
                    ret = path.isEmpty() ? fieldString(data) : fieldAbsent(lib_x2cli.Absent.missing);
                } else if (typ == x2.TextMsg.TYPE) {
                    byte[] data = x2.TextMsg.decode(msg, 0, msg.length).data;
                    ret = path.isEmpty() ? fieldString(data) : fieldAbsent(lib_x2cli.Absent.missing);
                } else if (c.appmsgClusterType(msg) != 0) {
                    // an app's message: its type number names a record on
                    // /sys/schema, and the record names the layout
                    long apptype = c.appmsgClusterType(msg);
                    Entry record = entries.get(lib_x2prot.schemaIdText(lib_x2prot.getAppmsgSchemaId(apptype)));
                    Entry layout = record != null && record.state == KNOWN ? entries.get(record.layoutId) : null;
                    ret = openacrField(msg, apptype, layout, path);
                } else {
                    // a JSON, Avro or protobuf body is not decoded here, and
                    // every other message is no payload format a field read
                    // reads
                    ret = fieldAbsent(lib_x2cli.Absent.unparsed);
                }
            } catch (IllegalArgumentException | IndexOutOfBoundsException e) {
                ret = fieldAbsent(lib_x2cli.Absent.unparsed);
            }
            if (ret == null) {
                // a wrapper carries one message
                int n = headLen(payload, 0);
                ret = n == 0 ? fieldAbsent(lib_x2cli.Absent.missing) : null;
                msg = n == 0 ? msg : Arrays.copyOf(payload, n);
            }
        }
        return ret;
    }

    // The field at PATH of MSG, a message the app read on client C, a payload
    // or a wrapper around one, with the value as WANT asks for it: a
    // lib_x2cli.Fieldkind value, or Fieldkind.any for any type (lib_x2cli's
    // FieldGet).  A field reads as absent, with the reason, when no field is at
    // the path, when its value is of another type or is no scalar, and when
    // the payload does not decode.  An app's openacr message reads by the
    // layout the loader holds for its type number, and the loader holds a
    // record back until that layout settles, so a record the app is handed
    // never waits for one.
    public lib_x2cli.Fieldval field(Client c, byte[] msg, String path, int want) {
        lib_x2cli.Fieldval ret = findField(c, msg, path);
        if (ret.absent.value == lib_x2cli.Absent.none && want != lib_x2cli.Fieldkind.any && ret.kind.value != want) {
            ret = fieldAbsent(lib_x2cli.Absent.mismatch);
        }
        return ret;
    }
}
