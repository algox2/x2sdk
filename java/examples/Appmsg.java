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
// Source: java/examples/Appmsg.java
//
// Publish an app's own openacr messages, the orders of
// ams.SampMengNewOrderReqMsg, and read their fields back by the message's
// layout.
//
// The app numbers the message 2004, a number X2 or another app may use too, so
// it registers the layout, and the cluster gives the layout a type number of
// its own, from 0x80000000 up.  The client sends each order under that number
// and hands the app each record under 2004 again.  The example also declares
// an index over the user field, as <schemaid>/user.
//
// Usage: java -cp <classes> Appmsg --gw host:port [--stream path] [--token t]
//
// It creates the stream when it is missing, stores and registers the layout,
// declares the index, publishes three orders, reads them back, prints each
// order's user, qty and symbol, and exits.  The index is declared on a stream
// that holds no record yet, so run it against a fresh stream.

import gen.ams;
import gen.lib_x2cli;
import gen.x2;
import port.lib_x2prot;
import x2.Admin;
import x2.AdminEnd;
import x2.Client;
import x2.Event;
import x2.Handler;
import x2.LayoutStore;
import x2.Loop;
import x2.Message;
import x2.Options;
import x2.Schema;
import x2.X2Exception;

import java.io.FileDescriptor;
import java.io.FileOutputStream;
import java.io.PrintStream;
import java.nio.charset.StandardCharsets;

public final class Appmsg implements Handler {
    private final String stream;
    private final PrintStream out = new PrintStream(new FileOutputStream(FileDescriptor.out), false, StandardCharsets.UTF_8);
    // The layout store and the schema loader take each event first, and hand
    // on the rest.
    private final LayoutStore layout = new LayoutStore(ams.SampMengNewOrderReqMsg.OPENACR);
    private final Schema schema = new Schema();
    private final Admin admin = new Admin();
    // The orders, and the request ids of the create, the index, the open and
    // the read, -1 until they go out.
    private final byte[][] orders = {
        order(100, 1250000000L, "ACME", 7, false),
        order(-40, 1275000000L, "ACME", 9, false),
        order(5, 10125000000L, "INIT", 7, true),
    };
    private long create = -1;
    private long index = -1;
    private long open = -1;
    private long fetch = -1;
    private boolean indexed;
    // The stream's write handle once it opened, and its eof then.
    private long sid = -1;
    private long eof;

    Appmsg(String stream) {
        this.stream = stream;
    }

    // The frame of one order.
    static byte[] order(int qty, long price, String symbol, long user, boolean ioc) {
        ams.SampMengNewOrderReqMsg m = new ams.SampMengNewOrderReqMsg();
        m.ioc = ioc;
        m.qty = qty;
        m.price.value = price;
        m.symbol.symbol.ch = symbol;
        m.user = user;
        byte[] ret = new byte[m.size()];
        m.encode(ret, 0);
        return ret;
    }

    // Read the options, and run the program on the loop until it read its
    // orders back, or until the run fails.
    public static void main(String[] argv) throws Exception {
        String gw = "", stream = "/public/orders", token = "";
        for (int i = 0; i + 1 < argv.length; i += 2) {
            String opt = argv[i].replaceFirst("^--?", "");
            if (opt.equals("gw")) {
                gw = argv[i + 1];
            } else if (opt.equals("stream")) {
                stream = argv[i + 1];
            } else if (opt.equals("token")) {
                token = argv[i + 1];
            } else {
                fail("unknown option " + argv[i]);
            }
        }
        Options opts = new Options(gw);
        opts.token = token;
        Appmsg app = new Appmsg(stream);
        try {
            Loop.run(opts, app);
        } catch (X2Exception e) {
            app.out.flush();
            fail(e.getMessage());
        }
        app.out.flush();
        System.exit(0);
    }

    // End the program with the error TEXT.
    static void fail(String text) {
        System.err.println("appmsg: " + text);
        System.exit(1);
    }

    // Take one event of the client.
    @Override
    public void event(Client c, Event ev) {
        for (Event e1 : layout.handle(c, ev)) {
            for (Event e2 : schema.handle(c, e1)) {
                take(c, e2);
            }
        }
    }

    // Act on one event.
    private void take(Client c, Event ev) {
        for (AdminEnd end : admin.handle(ev)) {
            if (end.error() != null) {
                c.fail(end.error());
            } else if (end.requestId() == create) {
                open = c.newId();
                c.open(open, stream, x2.Openmode.append, 'A');
            } else if (end.requestId() == index) {
                indexed = true;
                publish(c);
            }
        }
        if (ev instanceof Event.AuthOk && create == -1) {
            create = c.newId();
            admin.createStream(c, create, stream);
        } else if (ev instanceof Event.Appmsg m) {
            if (m.clusterType() == 0) {
                c.fail(new X2Exception(X2Exception.Kind.REFUSED, "the cluster gave the layout no type number: " + m.error(), m));
            } else {
                String id = lib_x2prot.schemaIdText(m.sid());
                out.println("layout " + id + " type " + m.localType() + " is cluster type " + m.clusterType());
                // a keyed index is declared on a stream that holds no record
                // yet, so the orders wait for the declaration to end
                index = c.newId();
                admin.createIndex(c, index, stream + ":byuser", id + "/user");
            }
        } else if (ev instanceof Event.Opened o && o.rid() == open && o.write() && sid == -1) {
            sid = o.sid();
            eof = o.eof();
            publish(c);
        } else if (ev instanceof Event.SyncEnd s && s.why() == x2.UASyncEndMsg.why_answered && fetch == -1) {
            fetch = c.newId();
            x2.FetchFlags flags = new x2.FetchFlags();
            flags.set_acklevel(1);
            c.fetch(fetch, s.sid(), eof, eof + orders.length, flags.value);
        } else if (ev instanceof Event.Records r && sid != -1) {
            for (Message m : r.messages(sid)) {
                lib_x2cli.Fieldval user = schema.field(c, m.payload, "user", lib_x2cli.Fieldkind.int_);
                lib_x2cli.Fieldval qty = schema.field(c, m.payload, "qty", lib_x2cli.Fieldkind.int_);
                lib_x2cli.Fieldval sym = schema.field(c, m.payload, "symbol", lib_x2cli.Fieldkind.string);
                // the record reaches the app under its own number, and the
                // cluster keeps it under the layout's
                long typ = lib_x2prot.u32(m.payload, 0);
                out.println("order type " + typ + " cluster type " + c.appmsgClusterType(m.payload) + " user " + user.i + " qty " + qty.i
                    + " symbol " + sym.str);
            }
        } else if (ev instanceof Event.FetchEnd) {
            c.leave();
        } else if (ev instanceof Event.GwError g) {
            c.fail(new X2Exception(X2Exception.Kind.REFUSED, "the gateway refused: " + g.text(), g));
        }
    }

    // Publish the orders once the stream is open and the index is declared,
    // and sync.  Each order goes out under its own type number, 2004, and the
    // client sends it under the cluster's.
    private void publish(Client c) {
        if (sid != -1 && indexed) {
            x2.Refusal r = c.publish(sid, eof, orders);
            if (r != null) {
                c.fail(new X2Exception(X2Exception.Kind.REFUSED, "the publish was refused, why " + r.why, null));
            } else {
                c.sync(sid);
            }
        }
    }
}
