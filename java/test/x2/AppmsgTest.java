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
// Source: java/test/x2/AppmsgTest.java
//

package x2;

import gen.ams;
import gen.x2;
import gen.x2db;
import port.algo_lib;
import port.lib_x2prot;
import x2.x2cli.X2cli;

import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;

// The app type numbers of the x2cli library, driven by gateway frames, and the
// rules of lib_x2prot they rest on.  The conformance comptests
// atf_x2cli.Appmsg and atf_x2cli.AppmsgField check the rest against lib_x2cli.
// Run it as java -cp <classes> x2.AppmsgTest; it exits 1 on a failure.
public final class AppmsgTest {
    private AppmsgTest() {
    }

    static final String ORDER = ams.SampMengNewOrderReqMsg.OPENACR;
    static final String ORDER_ID = "88a362a7-18a1-d740-702f-3a23d1de1f8c";
    static final String OTHER = "gendb.msg  ctype:ams.OtherAppMsg  payloadhdr:ams.MsgHeader  type:2004  len:12  comment:\"\"\n";
    static final long PROC = 7;

    public static void main(String[] args) throws Exception {
        schemaId();
        appmsgKey();
        settle();
        loginAsksAgain();
        refuse();
        rowAfterStderr();
        outsideType();
        registerAgain();
        openacrLayout();
        publish();
        publishAckTail();
        queryAnswer();
        System.out.println(Check.nfail == 0 ? "PASS" : "FAILED " + Check.nfail);
        System.exit(Check.nfail == 0 ? 0 : 1);
    }

    // One x2cli library and the outputs of its last call.
    static final class Cli {
        final X2cli cli;
        List<X2cli.Output> out = new ArrayList<>();

        Cli() {
            X2cli.Config cfg = new X2cli.Config();
            cfg.procId = PROC;
            cfg.ngw = 1;
            cfg.connMaxRetry = 6;
            cfg.connTimeout = 10_000_000_000L;
            cli = new X2cli(cfg);
        }

        // Keep the outputs that the last call made.
        void take() {
            out = new ArrayList<>();
            for (X2cli.Output o = cli.poll(); o != null; o = cli.poll()) {
                out.add(o);
            }
        }

        // Hand the library the gateway message MSG.
        void gw(gen.Encode msg) {
            cli.gateway(FakeGw.frame(msg));
            take();
        }

        // Dial and log in, and keep what the login sent.
        void login() {
            cli.dialed(true);
            take();
            x2.GUConnectMsg c = new x2.GUConnectMsg();
            gw(c);
            x2.GUAuthMsg a = new x2.GUAuthMsg();
            a.status.value = x2.AuthStatus.success;
            gw(a);
        }

        // The commands that the last call sent the gateway.
        List<x2.UGCmdMsg> cmds() {
            List<x2.UGCmdMsg> ret = new ArrayList<>();
            for (byte[] f : frames()) {
                if (lib_x2prot.u32(f, 0) == x2.UGCmdMsg.TYPE) {
                    ret.add(x2.UGCmdMsg.decode(f, 0, f.length));
                }
            }
            return ret;
        }

        // The frames that the last call sent the gateway.
        List<byte[]> frames() {
            List<byte[]> ret = new ArrayList<>();
            for (X2cli.Output o : out) {
                if (o instanceof X2cli.Frame f) {
                    ret.add(f.bytes());
                }
            }
            return ret;
        }

        // The events of class CLS that the last call told the app.
        <T> List<T> events(Class<T> cls) {
            List<T> ret = new ArrayList<>();
            for (X2cli.Output o : out) {
                if (o instanceof X2cli.Event e && cls.isInstance(e.msg())) {
                    ret.add(cls.cast(e.msg()));
                }
            }
            return ret;
        }

        // Hand the library output TEXT of command ID on LOGCAT.
        void output(x2.RequestId id, String logcat, String text) {
            x2.GUCmdOutputMsg m = new x2.GUCmdOutputMsg();
            m.request_id = id;
            m.logcat = logcat.getBytes(StandardCharsets.UTF_8);
            m.text = text.getBytes(StandardCharsets.UTF_8);
            gw(m);
        }

        // Hand the library the end of request ID.
        void end(x2.RequestId id) {
            x2.GUEndRequestMsg m = new x2.GUEndRequestMsg();
            m.request_id = id;
            gw(m);
        }
    }

    // The request id VALUE of the app's.
    static x2.RequestId rid(long value) {
        x2.RequestId ret = new x2.RequestId();
        ret.proc_id.value = PROC;
        ret.value = value;
        return ret;
    }

    // A 12-byte message of type number TYP.
    static byte[] order(long typ) {
        byte[] ret = new byte[12];
        ams.MsgHeader h = new ams.MsgHeader();
        h.type = typ;
        h.length = 12;
        h.encode(ret, 0);
        return ret;
    }

    // Start C, register the order layout, log in, and return the ask.
    static x2.RequestId ask(Cli c) {
        c.cli.start();
        Check.ok(c.cli.appmsgRegister(ORDER) == null, "the order layout registers");
        c.take();
        Check.ok(c.cmds().isEmpty(), "no ask goes out before the login");
        c.login();
        List<x2.UGCmdMsg> sent = c.cmds();
        Check.ok(sent.size() == 1 && new String(sent.get(0).payload, StandardCharsets.UTF_8).equals("appmsg " + ORDER_ID + " -create"),
            "the login sends one appmsg -create of the layout's id");
        return sent.isEmpty() ? new x2.RequestId() : sent.get(0).request_id;
    }

    // Compute the id of the order layout, and check that it is the id the C++
    // x2write printed for the same rows, and that a uuid reads back as
    // algo::Uuid reads it.
    static void schemaId() {
        byte[] sid = lib_x2prot.getSchemaId(x2.Schemakind.openacr, "ams.SampMengNewOrderReqMsg", ORDER);
        Check.ok(lib_x2prot.schemaIdText(sid).equals(ORDER_ID), "the order layout's id is the C++ one");
        Check.ok(Arrays.equals(algo_lib.readUuid(ORDER_ID), sid), "a uuid reads back");
        Check.ok(Arrays.equals(algo_lib.readUuid("-" + ORDER_ID.replace("-", "").toUpperCase()), sid),
            "a uuid reads in capitals, with a dash ahead");
        for (String bad : new String[] {"8-8a362a7-18a1-d740-702f-3a23d1de1f8c", ORDER_ID + "-", ORDER_ID.substring(1), ""}) {
            Check.ok(algo_lib.readUuid(bad) == null, "a uuid " + bad + " reads nothing");
        }
    }

    // Read the type numbers of /sys/schema keys and of the office's rows, and
    // check that a key outside the decimal form reads nothing.
    static void appmsgKey() {
        Check.ok(lib_x2prot.appmsgKeyMaybe("appmsg/2147483648") == x2db.Appmsg.type_first, "appmsg/2147483648 is the first number");
        for (String key : new String[] {"appmsg/", "appmsg/01", "appmsg/4294967296", ORDER_ID}) {
            Check.ok(lib_x2prot.appmsgKeyMaybe(key) == null, "key " + key + " names no type number");
        }
        Check.ok(lib_x2prot.readAppmsgType("first") == x2db.Appmsg.type_first, "type:first reads as the first number");
        Check.ok(lib_x2prot.readAppmsgType("2147483653") == 0x80000005L, "a decimal type reads");
    }

    // Register a layout before the login, answer its ask, and check that the
    // app hears it once:
    // 1. Register the order layout, and check that no command goes out until
    //    the login, which sends one appmsg -create of its id.
    // 2. Answer with the x2db.appmsg row the office prints for the first
    //    number, type:first, and check that one UAAppmsgMsg carries it.
    // 3. Answer the status line and the end, and check that neither reaches
    //    the app.
    static void settle() {
        Cli c = new Cli();
        x2.RequestId ask = ask(c);
        c.output(ask, "stdout", "x2db.appmsg  appmsg:" + ORDER_ID + "  type:first  ctype:ams.SampMengNewOrderReqMsg");
        List<x2.UAAppmsgMsg> got = c.events(x2.UAAppmsgMsg.class);
        Check.ok(got.size() == 1 && got.get(0).local_type == 2004 && got.get(0).cluster_type == x2db.Appmsg.type_first
            && got.get(0).error.length == 0, "one UAAppmsgMsg gives the layout the first number");
        c.output(ask, "stdout", "x2rest.Cmdstat  status:0  lines:1");
        Check.ok(c.out.isEmpty(), "the status line reaches nobody");
        c.end(ask);
        Check.ok(c.out.isEmpty(), "the end reaches nobody");
    }

    // Lose the connection while an ask is out, and check that the next login
    // asks again under another id, and that an answer to the first ask reaches
    // the app as a UAGwMsg:
    // 1. Register the order layout and log in.
    // 2. Lose the connection, and log in again; check that a second ask goes
    //    out under a new id.
    // 3. Answer the first ask, and check that it reaches the app as UAGwMsg.
    static void loginAsksAgain() {
        Cli c = new Cli();
        x2.RequestId first = ask(c);
        c.cli.lost();
        c.take();
        c.cli.tick(20_000_000_000L);
        c.take();
        c.login();
        List<x2.UGCmdMsg> second = c.cmds();
        Check.ok(second.size() == 1 && second.get(0).request_id.value != first.value, "the next login asks again under a new id");
        c.output(first, "stderr", "late");
        Check.ok(c.events(x2.UAGwMsg.class).size() == 1 && c.events(x2.UAAppmsgMsg.class).isEmpty(),
            "an answer to the lost ask reaches the app as UAGwMsg");
    }

    // Refuse layouts, and check each refusal:
    // 1. Refuse the order layout on stderr twice and end the ask, and check
    //    that one UAAppmsgMsg carries the first line.
    // 2. Register a second layout of type 2004, and check that it is refused
    //    at once, naming the first, with no ask.
    // 3. On another client, end an ask with no output, and check that the end
    //    refuses it.
    // 4. Check that a text with no gendb.msg row is refused why 3.
    static void refuse() {
        Cli c = new Cli();
        x2.RequestId ask = ask(c);
        List<x2.UAAppmsgMsg> got = new ArrayList<>();
        c.output(ask, "stderr", "appmsg: no layout");
        got.addAll(c.events(x2.UAAppmsgMsg.class));
        c.output(ask, "stderr", "a second line");
        got.addAll(c.events(x2.UAAppmsgMsg.class));
        c.end(ask);
        got.addAll(c.events(x2.UAAppmsgMsg.class));
        Check.ok(got.size() == 1 && new String(got.get(0).error, StandardCharsets.UTF_8).equals("appmsg: no layout"),
            "one UAAppmsgMsg carries the first stderr line");
        c.cli.appmsgRegister(OTHER);
        c.take();
        List<x2.UAAppmsgMsg> other = c.events(x2.UAAppmsgMsg.class);
        Check.ok(other.size() == 1 && new String(other.get(0).error, StandardCharsets.UTF_8)
            .startsWith("ams.SampMengNewOrderReqMsg registered type 2004 already, under layout "), "a second layout of 2004 is refused at once");
        Check.ok(c.cmds().isEmpty(), "and asks nothing");
        Cli c2 = new Cli();
        c2.end(ask(c2));
        List<x2.UAAppmsgMsg> ended = c2.events(x2.UAAppmsgMsg.class);
        Check.ok(ended.size() == 1 && new String(ended.get(0).error, StandardCharsets.UTF_8).equals("the office gave the layout no type number"),
            "an end with no output refuses the layout");
        x2.Refusal r = c2.cli.appmsgRegister("no layout here");
        Check.ok(r != null && r.why == x2.Refusal.why_unknown, "a text with no gendb.msg row is refused why 3");
    }

    // Answer an ask with a stderr line from another office ahead of the
    // writer's row, and check that the row settles the layout:
    // 1. Register the order layout and log in.
    // 2. Answer with a timeout of node 1's office on stderr, and check that the
    //    app hears nothing.
    // 3. Answer with the writer's x2db.appmsg row, and check that one
    //    UAAppmsgMsg carries the number and no refusal.
    // 4. End the ask, and check that the app hears nothing more.
    static void rowAfterStderr() {
        Cli c = new Cli();
        x2.RequestId ask = ask(c);
        c.output(ask, "stderr", "timed out: at x2txn-1-0 appmsg");
        Check.ok(c.events(x2.UAAppmsgMsg.class).isEmpty(), "a stderr line settles nothing");
        c.output(ask, "stdout", "x2db.appmsg  appmsg:" + ORDER_ID + "  type:first  ctype:ams.SampMengNewOrderReqMsg");
        List<x2.UAAppmsgMsg> got = c.events(x2.UAAppmsgMsg.class);
        Check.ok(got.size() == 1 && got.get(0).cluster_type == x2db.Appmsg.type_first && got.get(0).error.length == 0,
            "the writer's row settles the layout after a stderr line");
        c.end(ask);
        Check.ok(c.events(x2.UAAppmsgMsg.class).isEmpty(), "the end tells nothing more");
    }

    // Register layouts whose type numbers lie outside the app's numbers, and
    // check that each is refused at once with no ask:
    // 1. Register a layout of type 0 and one of type 0x80000000.
    // 2. Check that each is told once, refused with the range in its text, and
    //    that no command goes out after the login.
    static void outsideType() {
        Cli c = new Cli();
        c.cli.start();
        c.take();
        List<String> got = new ArrayList<>();
        for (String text : new String[] {
            "gendb.msg  ctype:ams.Zero  payloadhdr:ams.MsgHeader  type:0  len:8  comment:\"\"\n",
            "gendb.msg  ctype:ams.High  payloadhdr:ams.MsgHeader  type:2147483648  len:8  comment:\"\"\n"}) {
            c.cli.appmsgRegister(text);
            c.take();
            for (x2.UAAppmsgMsg m : c.events(x2.UAAppmsgMsg.class)) {
                got.add(new String(m.error, StandardCharsets.UTF_8));
            }
        }
        Check.ok(got.equals(List.of("ams.Zero has type 0, outside the app's numbers 1 to 2147483647",
            "ams.High has type 2147483648, outside the app's numbers 1 to 2147483647")), "a type outside the app's numbers is refused: " + got);
        c.login();
        Check.ok(c.cmds().isEmpty(), "and asks nothing");
    }

    // Register a layout the office refused, register it again, and check that
    // the second registration asks again and a refusal of the library's does
    // not:
    // 1. Register the order layout, log in, and end its ask with a stderr line,
    //    as the office's refusal.  Check that the app hears the refusal once.
    // 2. Register the same text again, and check that a second ask goes out.
    //    Answer it with the writer's row, and check that the app hears the
    //    number.
    // 3. Register a layout of type 0, then the same text again, and check that
    //    no ask goes out and the app hears its refusal once.
    static void registerAgain() {
        Cli c = new Cli();
        x2.RequestId ask = ask(c);
        c.output(ask, "stderr", "timed out: no ack for a type record");
        c.end(ask);
        List<x2.UAAppmsgMsg> refused = c.events(x2.UAAppmsgMsg.class);
        Check.ok(refused.size() == 1 && new String(refused.get(0).error, StandardCharsets.UTF_8).equals("timed out: no ack for a type record"),
            "the office's refusal reaches the app once");
        c.cli.appmsgRegister(ORDER);
        c.take();
        List<x2.UGCmdMsg> again = c.cmds();
        Check.ok(again.size() == 1 && again.get(0).request_id.value != ask.value
            && new String(again.get(0).payload, StandardCharsets.UTF_8).equals("appmsg " + ORDER_ID + " -create"),
            "registering the refused layout again asks again under a new id");
        x2.RequestId ask2 = again.isEmpty() ? new x2.RequestId() : again.get(0).request_id;
        c.output(ask2, "stdout", "x2db.appmsg  appmsg:" + ORDER_ID + "  type:first  ctype:ams.SampMengNewOrderReqMsg");
        List<x2.UAAppmsgMsg> got = c.events(x2.UAAppmsgMsg.class);
        Check.ok(got.size() == 1 && got.get(0).cluster_type == x2db.Appmsg.type_first && got.get(0).error.length == 0,
            "the second ask's row gives the layout its number");
        String zero = "gendb.msg  ctype:ams.Zero  payloadhdr:ams.MsgHeader  type:0  len:12  comment:\"\"\n";
        c.cli.appmsgRegister(zero);
        c.take();
        int nzero = c.events(x2.UAAppmsgMsg.class).size();
        c.cli.appmsgRegister(zero);
        c.take();
        Check.ok(nzero == 1 && c.events(x2.UAAppmsgMsg.class).isEmpty() && c.cmds().isEmpty(),
            "a layout of type 0 stays refused when registered again, and asks nothing");
    }

    // Judge four openacr layouts of one message, and check that the rules of
    // lib_x2prot take only the ones every reader can load:
    // 1. Judge a layout with an inline field and a computed field (cppfunc),
    //    which amc writes at offset 0 and width 0; check that it passes.
    // 2. Judge the same layout with a stray row of another ctype; check that it
    //    is refused.
    // 3. Judge it with a row that is no gendb.msgfield row; check that it is
    //    refused.
    // 4. Judge it with the message's own type in the cluster's range; check
    //    that it is refused, naming the app's range.
    static void openacrLayout() {
        String head = "gendb.msg  ctype:ams.Order  payloadhdr:ams.MsgHeader  type:2004  len:12  comment:''\n";
        String rows = "gendb.msgfield  msgfield:ams.Order/MsgType  fldtype:cppfunc  arg:algo.strptr  offset:0  width:0  aux:0\n"
            + "gendb.msgfield  msgfield:ams.Order/user  fldtype:fixed  arg:u32  offset:8  width:4  aux:0\n";
        String stray = "gendb.msgfield  msgfield:ams.Other/user  fldtype:fixed  arg:u32  offset:8  width:4  aux:0\n";
        String cluster = "gendb.msg  ctype:ams.Order  payloadhdr:ams.MsgHeader  type:2147483648  len:12  comment:''\n";
        lib_x2prot.Msg[] msg = new lib_x2prot.Msg[1];
        Check.ok(lib_x2prot.openacrLayoutMaybe("ams.Order", head + rows, msg).isEmpty(), "a layout with a computed field passes");
        Check.ok(!lib_x2prot.openacrLayoutMaybe("ams.Order", head + rows + stray, msg).isEmpty(), "a stray row of another ctype is refused");
        Check.ok(!lib_x2prot.openacrLayoutMaybe("ams.Order", head + rows + "dmmeta.ns  ns:ams\n", msg).isEmpty(),
            "a row that is no gendb.msgfield row is refused");
        String inrange = lib_x2prot.openacrLayoutMaybe("ams.Order", cluster + rows, msg);
        Check.ok(inrange.equals("ams.Order has type 2147483648, and an app's own type lies between 1 and 2147483647, below the cluster's range"),
            "a type in the cluster's range is refused: " + inrange);
    }

    // Publish with an ack a payload whose frames end in bytes that no length
    // frames, and check that the frames before them are checked and
    // translated, as lib_x2cli walks them:
    // 1. Open a writer, and register the order layout.
    // 2. Publish an order followed by three stray bytes, and check that it is
    //    refused why 9.
    // 3. Settle the layout with 0x80000005, publish it again, and check that
    //    the record goes out with 0x80000005 in the order and the stray bytes
    //    as written.
    static void publishAckTail() {
        Cli c = new Cli();
        x2.RequestId ask = ask(c);
        c.cli.open(rid(1), x2.Openmode.lane, 'A', "/s".getBytes(StandardCharsets.UTF_8));
        c.take();
        x2.GUOpenStreamResponseMsg ans = new x2.GUOpenStreamResponseMsg();
        ans.request_id = rid(1);
        ans.stream_id.set_part(0);
        ans.stream_id.set_stream(1);
        ans.stream_id.set_lane(3);
        ans.name = "/s".getBytes(StandardCharsets.UTF_8);
        c.gw(ans);
        List<x2.UAOpenedMsg> opened = c.events(x2.UAOpenedMsg.class);
        c.end(rid(1));
        long sid = opened.isEmpty() ? 0 : opened.get(0).stream_id.value;
        byte[] app = Arrays.copyOf(order(2004), 15);
        app[12] = 1;
        app[13] = 2;
        app[14] = 3;
        x2.Refusal early = c.cli.publishAck(rid(9), sid, app);
        Check.ok(early != null && early.why == x2.Refusal.why_unsettled, "a publish with an ack and a stray tail is refused why 9 before the layout settles");
        c.output(ask, "stdout", "x2db.appmsg  appmsg:" + ORDER_ID + "  type:2147483653");
        Check.ok(c.cli.publishAck(rid(9), sid, app) == null, "it goes out once the layout settles");
        c.take();
        byte[] pf = c.frames().isEmpty() ? new byte[0] : c.frames().get(0);
        byte[] rec = pf.length > 0 ? x2.UGPubMsg.decode(pf, 0, pf.length).record : new byte[0];
        Check.ok(rec.length == 15 && lib_x2prot.u32(rec, 0) == 0x80000005L && rec[12] == 1 && rec[13] == 2 && rec[14] == 3,
            "the order goes out under the cluster's number, and the stray bytes as written");
    }

    // Publish messages of a registered layout, and check that the client
    // refuses them until the layout settles and then sends them with the
    // cluster's number, the message inside a keyed message too:
    // 1. Open a writer, and register the order layout.
    // 2. Publish an order, and check that it is refused why 9.
    // 3. Settle the layout with 0x80000005, publish the order and a keyed
    //    message wrapping one, and publish one with an ack.  Check that each
    //    goes out with 0x80000005 inside, and that the app's bytes keep 2004.
    // 4. Fetch the stream, hand the client a record of the two sent messages,
    //    and check that the app reads them under 2004 again.
    static void publish() {
        Cli c = new Cli();
        x2.RequestId ask = ask(c);
        c.cli.open(rid(1), x2.Openmode.lane, 'A', "/s".getBytes(StandardCharsets.UTF_8));
        c.take();
        x2.GUOpenStreamResponseMsg ans = new x2.GUOpenStreamResponseMsg();
        ans.request_id = rid(1);
        ans.stream_id.set_part(0);
        ans.stream_id.set_stream(1);
        ans.stream_id.set_lane(3);
        ans.name = "/s".getBytes(StandardCharsets.UTF_8);
        c.gw(ans);
        List<x2.UAOpenedMsg> opened = c.events(x2.UAOpenedMsg.class);
        Check.ok(opened.size() == 1, "the writer opens");
        c.end(rid(1));
        long sid = opened.isEmpty() ? 0 : opened.get(0).stream_id.value;
        x2.Refusal early = c.cli.publish(sid, 0, order(2004));
        Check.ok(early != null && early.why == x2.Refusal.why_unsettled, "a publish before the layout settles is refused why 9");
        c.output(ask, "stdout", "x2db.appmsg  appmsg:" + ORDER_ID + "  type:2147483653");
        x2.KeyedMsg keyed = new x2.KeyedMsg();
        keyed.key = "k1".getBytes(StandardCharsets.UTF_8);
        keyed.payload = order(2004);
        byte[] kf = FakeGw.frame(keyed);
        byte[] app = new byte[12 + kf.length];
        System.arraycopy(order(2004), 0, app, 0, 12);
        System.arraycopy(kf, 0, app, 12, kf.length);
        byte[] kept = app.clone();
        Check.ok(c.cli.publish(sid, 0, app) == null, "a publish after the layout settles goes out");
        c.take();
        Check.ok(Arrays.equals(app, kept), "the app's bytes keep its own numbers");
        List<byte[]> sent = new ArrayList<>();
        for (byte[] f : c.frames()) {
            sent.add(x2.Seqmsg.decode(f, 0, f.length).payload);
        }
        Check.ok(sent.size() == 2 && lib_x2prot.u32(sent.get(0), 0) == 0x80000005L
            && lib_x2prot.u32(sent.get(1), sent.get(1).length - 12) == 0x80000005L, "each message goes out under the cluster's number");
        Check.ok(c.cli.publishAck(rid(9), sid, order(2004)) == null, "a publish with an ack goes out");
        c.take();
        byte[] pf = c.frames().isEmpty() ? new byte[0] : c.frames().get(0);
        Check.ok(pf.length > 0 && lib_x2prot.u32(x2.UGPubMsg.decode(pf, 0, pf.length).record, 0) == 0x80000005L,
            "a publish with an ack goes out under the cluster's number");
        c.cli.fetch(rid(2), sid, 0, 2, 0);
        c.take();
        x2.Txnmsg txn = new x2.Txnmsg();
        txn.stream_id.value = ans.stream_id.value;
        txn.part_seq.value = 0;
        txn.stream_seq.value = 0;
        txn.lane_seq.value = 0;
        txn.nmsg = 2;
        byte[] payload = new byte[sent.isEmpty() ? 0 : sent.get(0).length + sent.get(1).length];
        if (sent.size() == 2) {
            System.arraycopy(sent.get(0), 0, payload, 0, sent.get(0).length);
            System.arraycopy(sent.get(1), 0, payload, sent.get(0).length, sent.get(1).length);
        }
        txn.payload = payload;
        c.gw(txn);
        List<x2.UARecordsMsg> recs = c.events(x2.UARecordsMsg.class);
        byte[] got = recs.size() == 1 ? x2.Txnmsg.decode(recs.get(0).txnmsg, 0, recs.get(0).txnmsg.length).payload : new byte[12];
        Check.ok(recs.size() == 1 && lib_x2prot.u32(got, 0) == 2004 && lib_x2prot.u32(got, got.length - 12) == 2004,
            "the app reads the record under its own number");
    }

    // Hand the library an answer to the app's query, and check that each
    // record of the answer that is a Txnmsg reaches the app under the app's
    // own numbers, as lib_x2cli's AppmsgIn translates it:
    // 1. Register the order layout, and settle it with 0x80000005.
    // 2. Hand the library the answer to query 3: a Txnmsg of an order of
    //    0x80000005, a keyed message that wraps one and an order of
    //    0x80000006, then a bare keyed message that wraps an order of
    //    0x80000005.
    // 3. Check that one UAGwMsg carries the answer under query 3, that both
    //    orders of 0x80000005 in the Txnmsg read 2004, that the order of
    //    0x80000006 keeps its number, and that the bare keyed message keeps
    //    0x80000005.
    static void queryAnswer() {
        Cli c = new Cli();
        x2.RequestId ask = ask(c);
        c.output(ask, "stdout", "x2db.appmsg  appmsg:" + ORDER_ID + "  type:2147483653");
        x2.KeyedMsg keyed = new x2.KeyedMsg();
        keyed.key = "k1".getBytes(StandardCharsets.UTF_8);
        keyed.payload = order(0x80000005L);
        byte[] kf = FakeGw.frame(keyed);
        x2.Txnmsg txn = new x2.Txnmsg();
        txn.nmsg = 3;
        byte[] payload = new byte[12 + kf.length + 12];
        System.arraycopy(order(0x80000005L), 0, payload, 0, 12);
        System.arraycopy(kf, 0, payload, 12, kf.length);
        System.arraycopy(order(0x80000006L), 0, payload, 12 + kf.length, 12);
        txn.payload = payload;
        byte[] tf = FakeGw.frame(txn);
        x2.GUQueryRecMsg ans = new x2.GUQueryRecMsg();
        ans.request_id = rid(3);
        ans.rec = new byte[tf.length + kf.length];
        System.arraycopy(tf, 0, ans.rec, 0, tf.length);
        System.arraycopy(kf, 0, ans.rec, tf.length, kf.length);
        c.gw(ans);
        List<x2.UAGwMsg> got = c.events(x2.UAGwMsg.class);
        x2.GUQueryRecMsg back = got.size() == 1 ? x2.GUQueryRecMsg.decode(got.get(0).msg, 0, got.get(0).msg.length) : new x2.GUQueryRecMsg();
        byte[] rec = back.rec;
        Check.ok(got.size() == 1 && back.request_id.value == 3 && rec.length == tf.length + kf.length, "one UAGwMsg carries the answer to query 3");
        byte[] p = rec.length == tf.length + kf.length ? x2.Txnmsg.decode(rec, 0, tf.length).payload : new byte[payload.length];
        Check.ok(lib_x2prot.u32(p, 0) == 2004 && lib_x2prot.u32(p, 12 + kf.length - 12) == 2004,
            "both orders of 0x80000005 in the Txnmsg read under the app's number");
        Check.ok(lib_x2prot.u32(p, 12 + kf.length) == 0x80000006L, "an order of a number the app did not register keeps it");
        Check.ok(rec.length == tf.length + kf.length && lib_x2prot.u32(rec, rec.length - 12) == 0x80000005L,
            "an order in a keyed record outside a Txnmsg keeps the cluster's number");
    }
}
