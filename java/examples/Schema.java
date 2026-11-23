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
// Source: java/examples/Schema.java
//

// schema gives a stream's records a schema.  It registers an Avro schema on
// /sys/schema, publishes fills encoded by it on a stream, and reads the stream
// back, decoding each record into a Fill.  It leaves once every fill it
// published came back.
//
// Usage: java -cp <classes> Schema --gw host:port --token t [--stream path]
//
// Writing /sys/schema takes a grant that root holds,
// so --token is root's token; for a local X2,
// x2cfg -token -user:root prints it.
//
// An Avro record carries its values and no field names.  Each record names its
// schema by an id instead: 16 bytes of the SHA-256 of the schema's kind, name and
// text.  The cluster keeps every schema on /sys/schema under its id, and a
// reader looks the id up to decode a record.  A producer therefore publishes a
// record only once the schema it names is committed, and the program goes
// through four steps, each started by the event that ends the one before:
//
//  0. create the stream of fills, which leaves a stream that exists as it is;
//  1. open /sys/schema, publish the schema keyed by its id, and read the
//     stream at the cluster's acklevel, which delivers only committed records;
//  2. once the schema comes back on that read, open the stream of fills, read
//     it from the start, and publish the fills;
//  3. print each record the read delivers, and leave once every fill came back.
//
// The program takes the id from port.lib_x2prot and encodes the Avro itself,
// since the client decodes no Avro.  Registering the same text again gives the
// same id and changes nothing.

import java.io.ByteArrayOutputStream;
import java.io.FileDescriptor;
import java.io.FileOutputStream;
import java.io.PrintStream;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.charset.StandardCharsets;
import java.util.ArrayDeque;
import java.util.Arrays;

import gen.x2;
import port.lib_x2prot;
import x2.Admin;
import x2.AdminEnd;
import x2.AdminLost;
import x2.Client;
import x2.Event;
import x2.Handler;
import x2.Loop;
import x2.Message;
import x2.Options;
import x2.X2Exception;

public final class Schema implements Handler {
    // The schema of a Fill, in the compact JSON that x2write registers, so both
    // register the same text under the same id.
    static final String FILL_SCHEMA = "{\"type\":\"record\",\"name\":\"Fill\",\"fields\":[{\"name\":\"symbol\",\"type\":\"string\"},{\"name\":\"qty\",\"type\":\"int\"},{\"name\":\"price\",\"type\":\"double\"}]}";

    // One trade, the Java value of a record of FILL_SCHEMA.
    record Fill(String symbol, int qty, double price) {
    }

    // The records the program publishes.
    static final Fill[] FILLS = {
        new Fill("ACME", 100, 12.5),
        new Fill("ACME", 40, 12.75),
        new Fill("INIT", 7, 101.25),
    };

    // The request ids the program picks: an open and a read of each stream,
    // and the create of the stream of fills.
    static final long OPEN_SCHEMA = 1;
    static final long FETCH_SCHEMA = 2;
    static final long OPEN_STREAM = 3;
    static final long FETCH = 4;
    static final long CREATE = 5;

    private final String stream;
    private final PrintStream out = new PrintStream(new FileOutputStream(FileDescriptor.out), false, StandardCharsets.UTF_8);
    // The id of FILL_SCHEMA, and the record that registers it.
    private final x2.SchemaId id;
    private final byte[] schemaRec;
    // The acklevel the cluster promises, from AuthOk.
    private int acklevel;
    // Creates the stream of fills, and the create went out.
    private final Admin admin = new Admin();
    private boolean asked;
    // The read of /sys/schema went out; /sys/schema's id from its first
    // Opened; the schema came back committed, so the fills may go out.
    private boolean reading;
    private long schemaSid;
    private boolean committed;
    // The stream's id once its first Opened came, and its eof then: a record
    // below it is history.
    private boolean opened;
    private long sid;
    private long historyEnd;
    // The seqno the next fill takes.
    private long next;
    // The fills encoded and not yet published, and the ones published that
    // have not come back, oldest first.
    private final ArrayDeque<byte[]> unsent = new ArrayDeque<>();
    private final ArrayDeque<byte[]> pending = new ArrayDeque<>();

    Schema(String stream) {
        this.stream = stream;
        this.id = schemaId(FILL_SCHEMA);
        this.schemaRec = schemaRecord(id, FILL_SCHEMA);
    }

    // Read the options, and run the program on the loop until every fill came
    // back, or until the run fails.
    public static void main(String[] argv) throws Exception {
        String gw = "", stream = "/public/fills", token = "";
        for (int i = 0; i < argv.length; i++) {
            String opt = argv[i].replaceFirst("^--?", "");
            String val = i + 1 < argv.length ? argv[i + 1] : null;
            switch (opt) {
                case "gw" -> gw = val;
                case "stream" -> stream = val;
                case "token" -> token = val;
                default -> fail(2, "unknown option " + argv[i]);
            }
            if (val == null) {
                fail(2, argv[i] + " needs a value");
            }
            i++;
        }
        Options opts = new Options(gw);
        opts.token = token;
        Schema s = new Schema(stream);
        s.out.println("schema " + uuidText(s.id));
        try {
            Loop.run(opts, s);
        } catch (X2Exception e) {
            s.out.flush();
            fail(1, e.getMessage());
        }
        s.out.flush();
        System.exit(0);
    }

    // Take one event of the client.
    @Override
    public void event(Client c, Event ev) {
        for (AdminEnd end : admin.handle(ev)) {
            created(c, end);
        }
        if (ev instanceof Event.AuthOk a) {
            acklevel = a.acklevel();
            if (!asked) {
                asked = true;
                check(c, admin.createStream(c, CREATE, stream));
            }
        } else if (ev instanceof Event.Opened o && o.rid() == OPEN_SCHEMA) {
            schemaOpened(c, o);
        } else if (ev instanceof Event.Opened o && o.rid() == OPEN_STREAM) {
            streamOpened(c, o);
        } else if (ev instanceof Event.Records r && r.rid() == FETCH_SCHEMA) {
            for (Message m : r.messages(schemaSid)) {
                schemaCommitMaybe(c, m.data());
            }
        } else if (ev instanceof Event.Records r && r.rid() == FETCH) {
            fills(c, r);
        } else if (ev instanceof Event.PubRoom) {
            publish(c);
        } else if (ev instanceof Event.GwError g) {
            c.fail(new X2Exception(X2Exception.Kind.REFUSED, "gateway reason " + g.reason() + ": " + g.text(), g));
        } else if (ev instanceof Event.WriteEnd w) {
            c.fail(new X2Exception(X2Exception.Kind.CLOSED, "the gateway ended a write role: " + w.text(), w));
        } else if (ev instanceof Event.FetchEnd e) {
            c.fail(new X2Exception(X2Exception.Kind.CLOSED, "the read ended: " + e.text(), e));
        }
    }

    // The END of the create of the stream of fills.  A create that a lost
    // connection ended goes again at the next login, and one that succeeds opens
    // /sys/schema, which the x2cli library opens again after a lost connection.
    private void created(Client c, AdminEnd end) {
        if (end.error() instanceof AdminLost) {
            asked = false;
        } else if (end.error() != null) {
            c.fail(end.error());
        } else {
            check(c, c.open(OPEN_SCHEMA, "/sys/schema", x2.Openmode.lane, 'A'));
        }
    }

    // An Opened of /sys/schema.  The first one reads the stream from its eof at
    // the cluster's acklevel, so the read delivers a record only once the
    // cluster holds it committed.  Until the schema comes back, every Opened
    // publishes it at the eof, again after a lost connection: a second copy is
    // the same bytes under the same key, so it changes nothing.
    private void schemaOpened(Client c, Event.Opened o) {
        if (!reading) {
            reading = true;
            schemaSid = o.sid();
            x2.FetchFlags flags = new x2.FetchFlags();
            flags.set_acklevel(acklevel);
            check(c, c.fetch(FETCH_SCHEMA, schemaSid, o.eof(), Client.TAIL, flags.value));
        }
        if (!committed) {
            check(c, c.publish(schemaSid, o.eof(), schemaRec));
        }
    }

    // A record DATA of the read of /sys/schema.  The first record equal to the
    // program's own schema record says the schema is committed, and the
    // program opens the stream of fills.
    private void schemaCommitMaybe(Client c, byte[] data) {
        if (!committed && Arrays.equals(data, schemaRec)) {
            committed = true;
            out.println("committed");
            out.flush();
            check(c, c.open(OPEN_STREAM, stream, x2.Openmode.lane, 'A'));
        }
    }

    // An Opened of the stream of fills.  The first one reads the stream from
    // the start and follows its tail, and encodes the fills.  Every one
    // publishes what waits, from the eof: a fill sent before a lost connection
    // may not have landed, so it goes again.
    private void streamOpened(Client c, Event.Opened o) {
        if (!opened) {
            opened = true;
            sid = o.sid();
            historyEnd = o.eof();
            x2.FetchFlags flags = new x2.FetchFlags();
            flags.set_acklevel(1);
            check(c, c.fetch(FETCH, sid, 0, Client.TAIL, flags.value));
            for (Fill f : FILLS) {
                unsent.add(avroRecord(id, encodeFill(f)));
            }
        }
        next = o.eof();
        while (!pending.isEmpty()) {
            unsent.addFirst(pending.pollLast());
        }
        publish(c);
    }

    // A record R that the read of the stream of fills delivered.  Print each
    // message, and leave once every fill the program published came back.
    private void fills(Client c, Event.Records r) {
        for (Message m : r.messages(sid)) {
            byte[] data = m.data();
            print(data);
            // a record at or past the history equal to the oldest pending fill
            // is the program's own coming back
            if (Long.compareUnsigned(m.seq, historyEnd) >= 0 && !pending.isEmpty() && Arrays.equals(pending.peek(), data)) {
                pending.poll();
            }
        }
        out.flush();
        if (opened && unsent.isEmpty() && pending.isEmpty()) {
            c.leave();
        }
    }

    // Publish the fills that wait, each at the next seqno.  A refusal leaves
    // the rest to wait: for PubRoom when pubcredit had no room, and for the
    // next Opened when the stream is not open.
    private void publish(Client c) {
        boolean more = opened;
        while (more && !unsent.isEmpty()) {
            x2.Refusal r = c.publish(sid, next, unsent.peek());
            if (r == null) {
                pending.add(unsent.poll());
                next++;
            } else {
                more = false;
                if (r.why != x2.Refusal.why_not_open && r.why != x2.Refusal.why_no_room) {
                    check(c, r);
                }
            }
        }
    }

    // Print one record DATA of the stream: a Fill when it is an Avro record of
    // FILL_SCHEMA, and its length otherwise.
    private void print(byte[] data) {
        x2.AvroMsg msg = null;
        try {
            msg = x2.AvroMsg.decode(data, 0, data.length);
        } catch (IllegalArgumentException e) {
            out.println("other len:" + data.length);
        }
        if (msg != null && !Arrays.equals(msg.schema.value.value, id.value.value)) {
            out.println("other schema:" + uuidText(msg.schema));
        } else if (msg != null) {
            try {
                Fill f = decodeFill(msg.data);
                out.println("fill symbol:" + f.symbol() + " qty:" + f.qty() + " price:" + f.price());
            } catch (IllegalArgumentException e) {
                out.println("bad fill: " + e.getMessage());
            }
        }
    }

    // Return the id of the Avro schema TEXT, as lib_x2prot computes it: the
    // first 16 bytes of the SHA-256 of the kind's byte, the name, one zero
    // byte and the text.  An Avro schema has an empty name.
    static x2.SchemaId schemaId(String text) {
        x2.SchemaId ret = new x2.SchemaId();
        ret.value.value = lib_x2prot.getSchemaId(x2.Schemakind.avsc, "", text);
        return ret;
    }

    // Return ID as /sys/schema keys it: lowercase hex in the groups of a UUID.
    static String uuidText(x2.SchemaId id) {
        return lib_x2prot.schemaIdText(id.value.value);
    }

    // Return the record that registers schema TEXT under ID: a KeyedMsg keyed
    // by the id's text, holding the SchemaMsg.
    static byte[] schemaRecord(x2.SchemaId id, String text) {
        x2.SchemaMsg schema = new x2.SchemaMsg();
        schema.kind.value = x2.Schemakind.avsc;
        schema.text = text.getBytes(StandardCharsets.UTF_8);
        x2.KeyedMsg keyed = new x2.KeyedMsg();
        keyed.key = uuidText(id).getBytes(StandardCharsets.UTF_8);
        keyed.payload = frame(schema);
        return frame(keyed);
    }

    // Return the record that carries the Avro body BODY of schema ID.
    static byte[] avroRecord(x2.SchemaId id, byte[] body) {
        x2.AvroMsg msg = new x2.AvroMsg();
        msg.schema = id;
        msg.data = body;
        return frame(msg);
    }

    // Return the Avro binary encoding of F, field by field in the schema's
    // order: a string is its length and its bytes, an int a zigzag varint, and
    // a double 8 bytes little-endian.
    static byte[] encodeFill(Fill f) {
        ByteArrayOutputStream b = new ByteArrayOutputStream();
        byte[] symbol = f.symbol().getBytes(StandardCharsets.UTF_8);
        writeLong(b, symbol.length);
        b.writeBytes(symbol);
        writeLong(b, f.qty());
        b.writeBytes(ByteBuffer.allocate(8).order(ByteOrder.LITTLE_ENDIAN).putDouble(f.price()).array());
        return b.toByteArray();
    }

    // Write V to B as an Avro long: zigzag, then a varint of 7 bits per byte.
    static void writeLong(ByteArrayOutputStream b, long v) {
        long z = (v << 1) ^ (v >> 63);
        while ((z & ~0x7FL) != 0) {
            b.write((int) ((z & 0x7F) | 0x80));
            z >>>= 7;
        }
        b.write((int) z);
    }

    // Return the Fill that the Avro body BODY encodes, and throw
    // IllegalArgumentException when BODY does not hold one.
    static Fill decodeFill(byte[] body) {
        ByteBuffer buf = ByteBuffer.wrap(body).order(ByteOrder.LITTLE_ENDIAN);
        long n = readLong(buf);
        if (n < 0 || n > buf.remaining()) {
            throw new IllegalArgumentException("symbol runs past the record");
        }
        byte[] symbol = new byte[(int) n];
        buf.get(symbol);
        long qty = readLong(buf);
        if (qty < Integer.MIN_VALUE || qty > Integer.MAX_VALUE) {
            throw new IllegalArgumentException("qty is not an int");
        }
        if (buf.remaining() != 8) {
            throw new IllegalArgumentException("price is not a double");
        }
        return new Fill(new String(symbol, StandardCharsets.UTF_8), (int) qty, buf.getDouble());
    }

    // Read an Avro long from BUF, and throw IllegalArgumentException when BUF
    // ends inside it.
    static long readLong(ByteBuffer buf) {
        long z = 0;
        int shift = 0;
        int b = 0x80;
        while ((b & 0x80) != 0) {
            if (!buf.hasRemaining() || shift > 63) {
                throw new IllegalArgumentException("a varint runs past the record");
            }
            b = buf.get() & 0xFF;
            z |= (long) (b & 0x7F) << shift;
            shift += 7;
        }
        return (z >>> 1) ^ -(z & 1);
    }

    // Return MSG in its wire form.
    static byte[] frame(gen.Encode msg) {
        byte[] buf = new byte[msg.size()];
        msg.encode(buf, 0);
        return buf;
    }

    // End the run when the x2cli library refused the request R.
    private void check(Client c, x2.Refusal r) {
        if (r != null) {
            c.fail(new X2Exception(X2Exception.Kind.REFUSED, "request refused, why " + x2.Refusal.why_print(r.why)));
        }
    }

    // Print MSG on standard error and exit with CODE.
    private static void fail(int code, String msg) {
        System.err.println("schema: " + msg);
        System.exit(code);
    }
}
