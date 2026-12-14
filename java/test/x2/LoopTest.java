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
// Source: java/test/x2/LoopTest.java
//

package x2;

import gen.x2;

import java.io.ByteArrayInputStream;
import java.net.InetAddress;
import java.net.InetSocketAddress;
import java.net.ServerSocket;
import java.net.Socket;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.time.Duration;
import java.util.ArrayList;
import java.util.Collections;
import java.util.List;
import java.util.concurrent.atomic.AtomicInteger;
import java.util.concurrent.atomic.AtomicReference;

// The loop (Loop.run) against the scripted gateway (FakeGw): the boundary of
// the x2cli library, the dial rotation, the retry budget and the backoff, the
// dial deadline, a cut connection, the facts of the transport that the events
// carry, the app's hold on the gateway's input, the inputs, the thread rule,
// the order of events and inputs, an app that fails the run, and the bound on
// the send buffer.  Run it from the top of the tree
// with java -cp <classes> x2.LoopTest; it exits 1 on a failure.
public final class LoopTest {
    private LoopTest() {
    }

    public static void main(String[] args) throws Exception {
        layering();
        rotation();
        budgetSpent();
        unavailable();
        clusterMismatch();
        dialFails();
        dialLoopbackIpv4();
        backoff();
        dialDeadline();
        gatewayCut();
        readPause();
        lines();
        queue();
        offThread();
        eventBeforeInput();
        appFails();
        handlerThrows();
        sendBound();
        System.out.println(Check.nfail == 0 ? "PASS" : "FAILED " + Check.nfail);
        System.exit(Check.nfail == 0 ? 0 : 1);
    }

    // The Options of a run against the gateways GW: no heartbeats, a 10 ms tick
    // and a 20 ms backoff.  -Dtrace prints the frames.
    static Options opts(String gw) {
        Options o = new Options(gw);
        o.heartbeat = false;
        o.tick = Duration.ofMillis(10);
        o.connBackoff = Duration.ofMillis(20);
        o.trace = System.getProperty("trace") != null;
        return o;
    }

    // The lines of SRC, the source of a file of the x2cli library, that break
    // its boundary: an import of anything but the generated codecs and the
    // JDK's collections and charsets, or a use of a thread, the clock, a
    // socket or a selector.  The library holds no IO, clock or thread.
    static List<String> layeringFaults(String src) {
        List<String> ret = new ArrayList<>();
        for (String line : src.split("\n")) {
            String code = line.contains("//") ? line.substring(0, line.indexOf("//")) : line;
            boolean badImport = code.startsWith("import ") && !code.startsWith("import gen.") && !code.startsWith("import port.")
                && !code.startsWith("import java.util.") && !code.startsWith("import java.nio.charset.");
            boolean badUse = code.matches(".*\\b(Thread|System\\.nanoTime|System\\.currentTimeMillis|Socket|SocketChannel|Selector|Instant|Clock)\\b.*");
            if (badImport || badUse) {
                ret.add(line.strip());
            }
        }
        return ret;
    }

    // Read each source file of the x2cli library, and check that it imports
    // only the generated codecs and the JDK's collections, and reaches for no
    // thread, clock or socket.  Then check that the check finds a library that
    // imports the loop and one that reads the clock.
    static void layering() throws Exception {
        List<String> faults = new ArrayList<>();
        try (java.util.stream.Stream<Path> files = Files.list(Path.of("java/x2/x2cli"))) {
            for (Path f : files.filter(f -> f.toString().endsWith(".java")).toList()) {
                faults.addAll(layeringFaults(Files.readString(f)));
            }
        }
        String x2cli = Files.readString(Path.of("java/x2/x2cli/X2cli.java"));
        Check.ok(faults.isEmpty(), "the x2cli library imports only the codecs, and holds no thread, clock or socket " + faults);
        boolean found = !layeringFaults(x2cli.replace("import gen.x2;", "import gen.x2;\nimport x2.Loop;")).isEmpty()
            && !layeringFaults(x2cli + "\n        long t = System.nanoTime();\n").isEmpty();
        Check.ok(found, "the layering check finds an import of the loop and a read of the clock");
    }

    // Dial two gateways, the first of which drops each connection before its
    // login, and check that the loop dials them in turn and logs in through the
    // second.
    static void rotation() throws Exception {
        try (FakeGw a = new FakeGw(); FakeGw b = new FakeGw()) {
            synchronized (a) {
                a.dropConns = 100;
            }
            try (Harness h = new Harness(opts(a.addr() + "," + b.addr()))) {
                Check.ok(h.next(Event.AuthOk.class) != null && a.nconn() == 1 && b.nconn() == 1,
                    "the loop dials gateway 0, then gateway 1, and logs in through it");
            }
        }
    }

    // Name the cluster the gateway must announce, against a gateway that
    // announces none, and check that the run ends before the login goes out,
    // as lib_x2cli ends with cluster_mismatch:
    // 1. Dial with env prod and a token.
    // 2. Check that Ended says Unauthorized and names prod and the empty
    //    announced cluster.
    // 3. Check that the tool's error line starts with cluster_mismatch.
    static void clusterMismatch() throws Exception {
        try (FakeGw gw = new FakeGw()) {
            Options o = opts(gw.addr());
            o.token = "tok";
            o.env = "prod";
            Harness h = new Harness(o);
            Event.Ended e = h.next(Event.Ended.class);
            Check.ok(e != null && e.reason() == x2.Reason.Unauthorized && e.intended().equals("prod") && e.announced().isEmpty(),
                "Ended says Unauthorized at a gateway announcing another cluster: " + e);
            h.join();
            java.io.ByteArrayOutputStream buf = new java.io.ByteArrayOutputStream();
            java.io.PrintStream saved = System.err;
            System.setErr(new java.io.PrintStream(buf, true, java.nio.charset.StandardCharsets.UTF_8));
            try {
                x2tool.X2tool.printError("x2read", new X2Exception(X2Exception.Kind.REFUSED, "ended", e));
            } finally {
                System.setErr(saved);
            }
            String line = buf.toString(java.nio.charset.StandardCharsets.UTF_8);
            Check.ok(line.startsWith("x2read.cluster_mismatch  intended:prod  announced:\"\""), "and the tool prints cluster_mismatch: " + line);
        }
    }

    // Spend the retry budget on a gateway that drops every connection before
    // its login, and check that the run ends:
    // 1. Run with connMaxRetry 1 over one such gateway.
    // 2. Check that Unreachable comes once, for a connection lost before login
    //    to the gateway, then Ended with Gateway_unreachable after two
    //    connections, naming no failed dial.
    // 3. Check that Loop.run throws CLOSED, naming the gateways.
    static void budgetSpent() throws Exception {
        try (FakeGw gw = new FakeGw()) {
            synchronized (gw) {
                gw.dropConns = 100;
            }
            Options o = opts(gw.addr());
            o.connMaxRetry = 1;
            Harness h = new Harness(o);
            Event.Unreachable u = h.next(Event.Unreachable.class);
            Event.Ended e = h.next(Event.Ended.class);
            Check.ok(u != null && u.why() == x2.UAUnreachableMsg.why_lost && u.addr().equals(gw.addr()),
                "Unreachable says the rotation failed, last by a connection to the gateway lost before login");
            Check.ok(e != null && e.reason() == x2.Reason.Gateway_unreachable && gw.nconn() == 2,
                "Ended says Gateway_unreachable after one pass past the first (" + gw.nconn() + " connections)");
            Check.ok(e != null && e.addr().isEmpty() && e.error().isEmpty(), "and names no failed dial, since each dial came up");
            boolean closed = h.join() && h.end instanceof X2Exception x && x.kind() == X2Exception.Kind.CLOSED
                && x.getMessage().contains("no gateway of " + gw.addr());
            Check.ok(closed, "and Loop.run throws CLOSED, naming the gateways: " + h.end);
        }
    }

    // Answer logins unavailable, as a cluster booting below multiuser answers a
    // valid credential, and check that the loop takes each as a lost
    // connection:
    // 1. Answer the first two logins unavailable with connMaxRetry 2, and check
    //    AuthOk on the third connection.
    // 2. Answer every login unavailable with connMaxRetry 1, and check Ended
    //    with Gateway_unreachable, not Unauthorized, after two connections.
    static void unavailable() throws Exception {
        try (FakeGw gw = new FakeGw()) {
            synchronized (gw) {
                gw.unavailLogins = 2;
            }
            Options o = opts(gw.addr());
            o.connMaxRetry = 2;
            try (Harness h = new Harness(o)) {
                Check.ok(h.next(Event.AuthOk.class) != null && gw.nconn() == 3,
                    "the loop logs in on the third connection after two unavailable logins (" + gw.nconn() + " connections)");
            }
        }
        try (FakeGw gw = new FakeGw()) {
            synchronized (gw) {
                gw.unavailLogins = 100;
            }
            Options o = opts(gw.addr());
            o.connMaxRetry = 1;
            Harness h = new Harness(o);
            Event.Ended e = h.next(Event.Ended.class);
            Check.ok(e != null && e.reason() == x2.Reason.Gateway_unreachable && gw.nconn() == 2,
                "Ended says Gateway_unreachable after unavailable logins spend the budget (" + gw.nconn() + " connections): " + e);
            h.join();
        }
    }

    // Dial a port nobody listens on with connMaxRetry 0, and check that
    // Unreachable says a dial to the port failed, with the socket's error text,
    // and that the run ends with an Ended that names the same failed dial.
    static void dialFails() throws Exception {
        int port;
        try (ServerSocket ss = new ServerSocket(0, 1, InetAddress.getLoopbackAddress())) {
            port = ss.getLocalPort();
        }
        String addr = "127.0.0.1:" + port;
        Options o = opts(addr);
        o.connMaxRetry = 0;
        Harness h = new Harness(o);
        Event.Unreachable u = h.next(Event.Unreachable.class);
        Check.ok(u != null && u.why() == x2.UAUnreachableMsg.why_dial && u.addr().equals(addr) && u.error().equals("Connection refused"),
            "a refused dial is Unreachable why_dial, with the gateway and the socket's error text: " + u);
        Event.Ended e = h.next(Event.Ended.class);
        Check.ok(e != null && e.addr().equals(addr) && e.error().equals("Connection refused"), "Ended names the failed dial: " + e);
        Check.ok(h.join() && h.end instanceof X2Exception x && x.event() == e, "and the run ends, throwing that Ended");
    }

    // Listen on [::1] alone, at a port 127.0.0.1 leaves closed, and run the loop
    // against localhost at that port with connMaxRetry 0.  Check that the dial is
    // Unreachable why_dial with Connection refused, and that the [::1] socket
    // accepts nothing: a loopback name reaches 127.0.0.1 alone, the address the
    // instance judge took for the instance's gateway.
    static void dialLoopbackIpv4() throws Exception {
        ServerSocket v6 = new ServerSocket();
        try {
            v6.bind(new InetSocketAddress(InetAddress.getByName("::1"), 0), 1);
        } catch (java.io.IOException e) {
            v6.close();
            return;
        }
        try (v6) {
            Options o = opts("localhost:" + v6.getLocalPort());
            o.connMaxRetry = 0;
            o.connTimeout = Duration.ofMillis(500);
            Harness h = new Harness(o);
            Event.Unreachable u = h.next(Event.Unreachable.class);
            Check.ok(u != null && u.why() == x2.UAUnreachableMsg.why_dial && u.error().equals("Connection refused"),
                "a dial of localhost reaches 127.0.0.1 alone, where nothing listens: " + u);
            h.join();
            v6.setSoTimeout(100);
            boolean accepted;
            try (Socket s = v6.accept()) {
                accepted = true;
            } catch (java.net.SocketTimeoutException e) {
                accepted = false;
            }
            Check.ok(!accepted, "and the [::1] socket accepts nothing");
        }
    }

    // Dial a gateway that drops its first three connections, with a backoff of
    // 150 ms, and check that the loop logs in on the fourth and that no two
    // dials of the gateway came closer than the backoff.
    static void backoff() throws Exception {
        try (FakeGw gw = new FakeGw()) {
            synchronized (gw) {
                gw.dropConns = 3;
            }
            Options o = opts(gw.addr());
            o.connBackoff = Duration.ofMillis(150);
            o.connMaxRetry = 5;
            try (Harness h = new Harness(o)) {
                Check.ok(h.next(Event.AuthOk.class) != null && gw.nconn() == 4, "the loop logs in on the fourth connection");
                List<Long> at = gw.acceptedAt();
                long least = Long.MAX_VALUE;
                for (int i = 1; i < at.size(); i++) {
                    least = Math.min(least, at.get(i) - at.get(i - 1));
                }
                Check.ok(least >= 140_000_000L, "and the dials of one gateway are a backoff apart (" + least / 1_000_000L + " ms)");
            }
        }
    }

    // Dial a gateway whose accept queue is full, so the connect never answers,
    // with a dial deadline of 300 ms and connMaxRetry 0, and check that
    // Unreachable says a dial was hung up for its deadline, with the text that
    // lib_x2cli prints for it.
    static void dialDeadline() throws Exception {
        try (ServerSocket ss = new ServerSocket(0, 1, InetAddress.getLoopbackAddress())) {
            List<Socket> fill = new ArrayList<>();
            for (int i = 0; i < 4; i++) {
                Socket s = new Socket();
                try {
                    s.connect(new InetSocketAddress(InetAddress.getLoopbackAddress(), ss.getLocalPort()), 200);
                } catch (java.io.IOException e) {
                    // the queue is full
                }
                fill.add(s);
            }
            Options o = opts("127.0.0.1:" + ss.getLocalPort());
            o.connMaxRetry = 0;
            o.connTimeout = Duration.ofMillis(300);
            Harness h = new Harness(o);
            Event.Unreachable u = h.next(Event.Unreachable.class);
            Check.ok(u != null && u.why() == x2.UAUnreachableMsg.why_timeout && u.error().equals("Connection timed out"),
                "a dial that does not answer in time is Unreachable why_timeout: " + u);
            h.join();
            for (Socket s : fill) {
                s.close();
            }
        }
    }

    // Cut the connection at the gateway, and check that the app hears
    // Disconnected and logs in again on a second connection, each event naming
    // the gateway.
    static void gatewayCut() throws Exception {
        try (FakeGw gw = new FakeGw(); Harness h = new Harness(opts(gw.addr()))) {
            Event.AuthOk first = h.next(Event.AuthOk.class);
            gw.cut();
            Event.Disconnected d = h.next(Event.Disconnected.class);
            Event.AuthOk again = h.next(Event.AuthOk.class);
            Check.ok(d != null && again != null && gw.nconn() == 2, "a cut connection is Disconnected, and the loop logs in again");
            Check.ok(first != null && first.addr().equals(gw.addr()) && d != null && d.addr().equals(gw.addr()) && again != null
                && again.addr().equals(gw.addr()),
                "AuthOk and Disconnected name the gateway the loop dialed");
        }
    }

    // Hold the gateway's input while records arrive, and check that no record
    // reaches the app until the input is released:
    // 1. Open /l/p to read and fetch its tail.
    // 2. Hold the input, append three records, and check that no Records came
    //    within 300 ms.
    // 3. Release the input, and check that the records come.
    static void readPause() throws Exception {
        try (FakeGw gw = new FakeGw(); Harness h = new Harness(opts(gw.addr()))) {
            gw.append("/l/p", Check.rec("p", 0));
            h.next(Event.AuthOk.class);
            h.call(c -> c.open(1, "/l/p", x2.Openmode.read, 'A'));
            Event.Opened o = h.next(Event.Opened.class);
            h.call(c -> c.fetch(2, o.sid(), 1, Client.TAIL, 1));
            x2.Refusal held = h.call(c -> c.readPause(true));
            for (int i = 1; i < 4; i++) {
                gw.append("/l/p", Check.rec("p", i));
            }
            boolean quiet = true;
            for (Event ev = h.poll(Duration.ofMillis(300)); ev != null; ev = h.poll(Duration.ofMillis(300))) {
                quiet = quiet && !(ev instanceof Event.Records);
            }
            Check.ok(held == null && quiet, "no record reaches the app while it holds the input");
            h.call(c -> c.readPause(false));
            Check.ok(h.next(Event.Records.class) != null, "and the records come once it releases the input");
        }
    }

    // Read the lines of a reader through a lines input, and check that each
    // line reaches its function in order, an empty line and a carriage return
    // included, the last line with no newline too, and then its end, once.
    static void lines() throws Exception {
        try (FakeGw gw = new FakeGw()) {
            List<String> got = Collections.synchronizedList(new ArrayList<>());
            List<String> raw = Collections.synchronizedList(new ArrayList<>());
            Input text = Input.lines(new ByteArrayInputStream("a\n\nb\r\nc".getBytes(StandardCharsets.UTF_8)),
                (c, line) -> got.add(line), (c, err) -> got.add("<end " + err + ">"));
            Input bytes = Input.rawLines(new ByteArrayInputStream("x\ny\n".getBytes(StandardCharsets.UTF_8)),
                (c, line) -> raw.add(new String(line, StandardCharsets.UTF_8)), (c, err) -> raw.add("<end>"));
            try (Harness h = new Harness(opts(gw.addr()), null, text, bytes)) {
                long deadline = System.nanoTime() + 5_000_000_000L;
                while ((got.size() < 5 || raw.size() < 3) && System.nanoTime() < deadline) {
                    Thread.sleep(5);
                }
                Thread.sleep(50);
                Check.ok(got.equals(List.of("a", "", "b\r", "c", "<end null>")), "a lines input hands over each line, then its end: " + got);
                Check.ok(raw.equals(List.of("x", "y", "<end>")), "a raw lines input hands over each line's bytes: " + raw);
                Check.ok(h.end == null, "and the run goes on after its inputs ended");
            }
        }
    }

    // Put items on a queue input from another thread, holding the input for a
    // while, and check that the items reach the function in order, and none
    // while the input is held.
    static void queue() throws Exception {
        try (FakeGw gw = new FakeGw()) {
            List<Integer> got = Collections.synchronizedList(new ArrayList<>());
            Input.Queue<Integer> q = Input.queue((c, i) -> got.add(i));
            try (Harness h = new Harness(opts(gw.addr()), null, q)) {
                Thread t = new Thread(() -> {
                    for (int i = 0; i < 1000; i++) {
                        q.put(i);
                    }
                });
                t.start();
                t.join();
                long deadline = System.nanoTime() + 5_000_000_000L;
                while (got.size() < 1000 && System.nanoTime() < deadline) {
                    Thread.sleep(5);
                }
                boolean inorder = got.size() == 1000;
                for (int i = 0; i < got.size(); i++) {
                    inorder = inorder && got.get(i) == i;
                }
                Check.ok(inorder, "a queue input hands over every item in the order it was put");
                h.call(c -> {
                    q.pause(true);
                    return null;
                });
                q.put(1000);
                Thread.sleep(200);
                int held = got.size();
                h.call(c -> {
                    q.pause(false);
                    return null;
                });
                while (got.size() < 1001 && System.nanoTime() < deadline) {
                    Thread.sleep(5);
                }
                Check.ok(held == 1000 && got.size() == 1001, "a held queue keeps its items until the app releases it");
            }
        }
    }

    // Call the client and pause an input from a thread other than the loop's,
    // and check that each throws IllegalStateException.
    static void offThread() throws Exception {
        try (FakeGw gw = new FakeGw()) {
            AtomicReference<Client> client = new AtomicReference<>();
            Input.Queue<Integer> q = Input.queue((c, i) -> { });
            try (Harness h = new Harness(opts(gw.addr()), (c, ev) -> client.set(c), q)) {
                h.next(Event.AuthOk.class);
                boolean threw = false;
                try {
                    client.get().open(1, "/l/x", x2.Openmode.read, 'A');
                } catch (IllegalStateException e) {
                    threw = true;
                }
                Check.ok(threw, "a Client call off the loop's thread throws");
                threw = false;
                try {
                    q.pause(true);
                } catch (IllegalStateException e) {
                    threw = true;
                }
                Check.ok(threw, "an Input.pause off the loop's thread throws");
            }
        }
    }

    // Put two items on a queue input, the first of which leaves, and check that
    // the events of the leave reach the handler before the loop takes the
    // second item, which it then never takes, since the run ended.
    static void eventBeforeInput() throws Exception {
        try (FakeGw gw = new FakeGw()) {
            List<String> log = Collections.synchronizedList(new ArrayList<>());
            Input.Queue<String> q = Input.queue((c, item) -> {
                log.add(item);
                if (item.equals("leave")) {
                    c.leave();
                }
            });
            Handler app = (c, ev) -> {
                if (ev instanceof Event.AuthOk) {
                    q.put("leave");
                    q.put("after");
                } else if (ev instanceof Event.Disconnected || ev instanceof Event.Ended) {
                    log.add(ev.getClass().getSimpleName());
                }
            };
            Harness h = new Harness(opts(gw.addr()), app, q);
            Check.ok(h.join() && log.equals(List.of("leave", "Disconnected", "Ended")),
                "the events of a request reach the handler before the loop takes the next input: " + log);
        }
    }

    // Fail the run from the handler on the first AuthOk, and check that
    // Loop.run throws the app's own exception and the client hung up.
    static void appFails() throws Exception {
        try (FakeGw gw = new FakeGw()) {
            IllegalStateException mine = new IllegalStateException("the app's reason");
            Harness h = new Harness(opts(gw.addr()), (c, ev) -> {
                if (ev instanceof Event.AuthOk) {
                    c.fail(mine);
                }
            });
            Check.ok(h.join() && h.end == mine, "Loop.run throws the exception the app failed the run with");
            long deadline = System.nanoTime() + 5_000_000_000L;
            boolean gone = false;
            while (!gone && System.nanoTime() < deadline) {
                synchronized (gw) {
                    gone = gw.conns.isEmpty();
                }
                Thread.sleep(5);
            }
            Check.ok(gone, "and the client hung up");
        }
    }

    // Throw from the handler, and check that Loop.run throws it.
    static void handlerThrows() throws Exception {
        try (FakeGw gw = new FakeGw()) {
            RuntimeException boom = new RuntimeException("boom");
            Harness h = new Harness(opts(gw.addr()), (c, ev) -> {
                if (ev instanceof Event.AuthOk) {
                    throw boom;
                }
            });
            Check.ok(h.join() && h.end == boom, "an exception from the handler ends the run, and Loop.run throws it");
        }
    }

    // Stall the gateway's reads while a queue input publishes large records, and
    // check that the loop stops taking input once its send buffer passes
    // Options.sendQueue, and takes the rest once the gateway reads again:
    // 1. Open /l/s for writing, with a send queue of 256 KB.
    // 2. Stall the gateway's reads, and put 200 items that each publish a 64 KB
    //    record.
    // 3. Check that the loop took fewer than 200 within 500 ms.
    // 4. Let the gateway read, sync, and check that every record landed.
    static void sendBound() throws Exception {
        try (FakeGw gw = new FakeGw()) {
            Options o = opts(gw.addr());
            o.sendQueue = 256 << 10;
            long[] sid = {-1};
            AtomicInteger taken = new AtomicInteger();
            byte[] big = new byte[64 << 10];
            Input.Queue<Integer> q = Input.queue((c, i) -> {
                taken.incrementAndGet();
                c.publish(sid[0], i, Client.raw(big));
            });
            try (Harness h = new Harness(o, null, q)) {
                h.next(Event.AuthOk.class);
                h.call(c -> c.open(1, "/l/s", x2.Openmode.lane, 'A'));
                sid[0] = h.next(Event.Opened.class).sid();
                gw.stallReads = true;
                for (int i = 0; i < 200; i++) {
                    q.put(i);
                }
                Thread.sleep(500);
                int stalled = taken.get();
                gw.stallReads = false;
                long deadline = System.nanoTime() + 10_000_000_000L;
                while (taken.get() < 200 && System.nanoTime() < deadline) {
                    Thread.sleep(10);
                }
                h.call(c -> c.sync(sid[0]));
                Event.SyncEnd y = h.next(Event.SyncEnd.class);
                Check.ok(stalled < 200, "the loop takes no input while its send buffer is full (" + stalled + " of 200 taken)");
                Check.ok(y != null && y.eof() == 200, "and takes the rest once the gateway reads again");
            }
        }
    }
}
