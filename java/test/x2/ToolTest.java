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
// Source: java/test/x2/ToolTest.java
//

package x2;

import gen.x2;
import port.algo_lib;
import x2tool.X2read;
import x2tool.X2tool;
import x2tool.X2write;

import java.io.BufferedReader;
import java.io.ByteArrayInputStream;
import java.io.ByteArrayOutputStream;
import java.io.InputStream;
import java.io.InputStreamReader;
import java.io.OutputStream;
import java.io.PipedInputStream;
import java.io.PipedOutputStream;
import java.io.PrintStream;
import java.nio.charset.StandardCharsets;
import java.nio.file.Path;
import java.time.Duration;
import java.util.ArrayList;
import java.util.List;
import java.util.function.BooleanSupplier;

// The Java x2write and x2read against the scripted gateway (FakeGw): the
// writer's judgment of a lane reopen when its Opened arrives, its exit at a
// gap, its lines for a refused record and a revoke, the lines about its
// connection, its -conn_max_retry, -conn_backoff and -conn_timeout, a read of a
// range, its refusal of a key address, the progress reports of a read, and the
// values the reports print as the C++ code prints them.  Run it with java -cp <classes> x2.ToolTest; it
// exits 1 on a failure.
public final class ToolTest {
    private ToolTest() {
    }

    public static void main(String[] args) throws Exception {
        laneResume();
        laneGap();
        rejectLine();
        revokeLine();
        connLines();
        connectError();
        retryFlags();
        firstDialBudget();
        readRange();
        keyAddrRefusal();
        progress();
        severalStreams();
        sigterm();
        values();
        instanceVars();
        instanceRefused();
        instanceAddr();
        effectiveUid();
        refusalPaths();
        intendedEnv();
        driver();
        System.out.println(Check.nfail == 0 ? "PASS" : "FAILED " + Check.nfail);
        System.exit(Check.nfail == 0 ? 0 : 1);
    }

    // Run the Java x2write with ARGS on the input IN on a thread of its own,
    // and return the thread.  The error that ends the run goes in ERR[0].
    static Thread start(String[] args, InputStream in, Throwable[] err) {
        Thread ret = new Thread(() -> {
            try {
                X2write.run(args, in);
            } catch (Throwable e) {
                err[0] = e;
            }
        }, "x2write");
        ret.start();
        return ret;
    }

    // Wait up to 10 seconds for COND, and return whether it holds.
    static boolean waitFor(BooleanSupplier cond) throws InterruptedException {
        long deadline = System.nanoTime() + 10_000_000_000L;
        while (!cond.getAsBoolean() && System.nanoTime() < deadline) {
            Thread.sleep(5);
        }
        return cond.getAsBoolean();
    }

    // The records A, B and so on, each the bytes of its text.
    static List<byte[]> recs(String... text) {
        return java.util.Arrays.stream(text).map(t -> t.getBytes(StandardCharsets.UTF_8)).toList();
    }

    // What printing ERR as the tool TOOL prints its error puts on stderr and
    // stdout, joined.
    static String printed(String tool, Throwable err) {
        ByteArrayOutputStream buf = new ByteArrayOutputStream();
        PrintStream savedErr = System.err;
        PrintStream savedOut = System.out;
        PrintStream to = new PrintStream(buf, true, StandardCharsets.UTF_8);
        System.setErr(to);
        System.setOut(to);
        try {
            X2tool.printError(tool, err);
        } finally {
            System.setErr(savedErr);
            System.setOut(savedOut);
        }
        return buf.toString(StandardCharsets.UTF_8);
    }

    // Cut the connection of an x2write between two records, and check that the
    // writer judges the reopen when its Opened arrives, as the C++ x2write
    // does:
    // 1. Start the x2write on /t/w with a backoff of 20 ms, and write record a.
    // 2. Wait until the gateway holds a, and cut every connection.
    // 3. Wait until the gateway answered the reopen, and check that the writer
    //    printed x2write.resume_unverified with held 1 and sent 1 before any
    //    more input came.
    // 4. Write record b and end the input, and check that the writer ends with
    //    no error, having printed the line once, and that the stream holds a
    //    and b once each.
    static void laneResume() throws Exception {
        String want = "x2write.resume_unverified  name:/t/w  held:1  sent:1"
            + "  comment:\"a lane eof counts every writer, so this resume cannot confirm the stream is whole\"\n";
        try (FakeGw gw = new FakeGw()) {
            PipedOutputStream feed = new PipedOutputStream();
            PipedInputStream in = new PipedInputStream(feed);
            ByteArrayOutputStream errout = new ByteArrayOutputStream();
            PrintStream saved = System.err;
            Throwable[] err = new Throwable[1];
            System.setErr(new PrintStream(errout, true, StandardCharsets.UTF_8));
            boolean atEvent = false;
            boolean ended = false;
            try {
                Thread t = start(new String[] {"-gw:" + gw.addr(), "-q", "-printacks:N", "-stream:/t/w", "-conn_backoff:0.02"}, in, err);
                feed.write("a\n".getBytes(StandardCharsets.UTF_8));
                feed.flush();
                waitFor(() -> gw.contents("/t/w").size() == 1);
                gw.cut();
                waitFor(() -> gw.nopen("/t/w") == 2);
                atEvent = waitFor(() -> errout.toString(StandardCharsets.UTF_8).equals(want));
                feed.write("b\n".getBytes(StandardCharsets.UTF_8));
                feed.close();
                t.join(10_000);
                ended = !t.isAlive();
            } finally {
                System.setErr(saved);
            }
            String printed = errout.toString(StandardCharsets.UTF_8);
            Check.ok(atEvent, "the writer judges the reopen when its Opened arrives, before more input");
            Check.ok(ended && err[0] == null, "an x2write whose connection was cut ends with no error at the end of its input (" + err[0] + ")");
            Check.ok(printed.equals(want), "it says once that its lane resume is unverified: " + printed.strip());
            Check.ok(Check.same(gw.contents("/t/w"), recs("a", "b")), "and the stream holds a and b once each");
        }
    }

    // Lose the second record of an x2write with the connection that took it,
    // and check that the writer ends at the gap when the reopen's Opened
    // arrives, as the C++ x2write does, with its input still open:
    // 1. Have the gateway cut the connection that takes its second record,
    //    before it applies the record.
    // 2. Write records a and b to the x2write on /t/v, with a backoff of 20 ms,
    //    and leave its input open.
    // 3. Check that the writer ends with an Exit whose line is x2write.gap,
    //    with held 1, sent 2 and nrecord 1, and that main prints that line.
    // 4. Check that the stream holds a alone: the writer published no record
    //    twice.
    static void laneGap() throws Exception {
        String want = "x2write.gap  name:/t/v  held:1  sent:2  nrecord:1"
            + "  comment:\"records published into the outage reached no sequencer\"";
        try (FakeGw gw = new FakeGw()) {
            gw.cutAfterSeq = 2;
            PipedOutputStream feed = new PipedOutputStream();
            PipedInputStream in = new PipedInputStream(feed);
            Throwable[] err = new Throwable[1];
            Thread t = start(new String[] {"-gw:" + gw.addr(), "-q", "-printacks:N", "-stream:/t/v", "-conn_backoff:0.02"}, in, err);
            feed.write("a\nb\n".getBytes(StandardCharsets.UTF_8));
            feed.flush();
            t.join(10_000);
            boolean ended = !t.isAlive();
            feed.close();
            Check.ok(ended, "the writer ends at the gap while its input is still open");
            Check.ok(err[0] instanceof X2tool.Exit && err[0].getMessage().equals(want), "a reopen below the records sent ends x2write: " + err[0]);
            Check.ok(err[0] != null && printed("x2write", err[0]).equals(want + "\n"), "and main prints its line whole");
            Check.ok(Check.same(gw.contents("/t/v"), recs("a")), "the stream holds a alone");
        }
    }

    // Have the gateway refuse the record of an x2write, and check that the
    // writer ends with the C++ x2write's x2write.reject line.
    static void rejectLine() throws Exception {
        String want = "x2write.reject  stream_id:0.1  seq:0  reason:Unauthorized  comment:\"publish rejected; not recoverable\"\n";
        try (FakeGw gw = new FakeGw()) {
            gw.refuseSeqs = 1;
            Throwable err = null;
            try {
                X2write.run(new String[] {"-gw:" + gw.addr(), "-q", "-printacks:N", "-stream:/t/j", "-conn_backoff:0.02"},
                    new ByteArrayInputStream("a\n".getBytes(StandardCharsets.UTF_8)));
            } catch (Exception e) {
                err = e;
            }
            Check.ok(err != null && printed("x2write", err).equals(want), "a refused record ends x2write with x2write.reject: "
                + (err != null ? printed("x2write", err).strip() : null));
        }
    }

    // Revoke the stream of an x2write that waits for input, and check that the
    // writer ends at once with the C++ x2write's x2write.stream_closed line.
    static void revokeLine() throws Exception {
        String want = "x2write.stream_closed  stream_id:0.1  reason:revoked\n";
        try (FakeGw gw = new FakeGw()) {
            PipedOutputStream feed = new PipedOutputStream();
            PipedInputStream in = new PipedInputStream(feed);
            Throwable[] err = new Throwable[1];
            Thread t = start(new String[] {"-gw:" + gw.addr(), "-q", "-printacks:N", "-stream:/t/x", "-conn_backoff:0.02"}, in, err);
            feed.write("a\n".getBytes(StandardCharsets.UTF_8));
            feed.flush();
            waitFor(() -> gw.contents("/t/x").size() == 1);
            gw.closeStream("/t/x", x2.Closereason.revoked);
            t.join(10_000);
            boolean ended = !t.isAlive();
            feed.close();
            Check.ok(ended && err[0] != null && printed("x2write", err[0]).equals(want),
                "a revoke ends a waiting x2write with x2write.stream_closed: " + (err[0] != null ? printed("x2write", err[0]).strip() : null));
        }
    }

    // Cut the connection of an x2write that runs without -q, and check the
    // lines it prints about its connection, as lib_x2cli prints them:
    // 1. Start the x2write on /t/c with a backoff of 20 ms, write record a, and
    //    wait until the gateway holds it.
    // 2. Cut every connection, and wait until the gateway answered the reopen.
    // 3. End the input, and check that the writer ends with no error.
    // 4. Check that stderr holds x2write.disconnected naming the gateway, then
    //    x2write.connected naming it with an empty path, then the resume line,
    //    and no disconnected line for the writer's own close.
    static void connLines() throws Exception {
        try (FakeGw gw = new FakeGw()) {
            PipedOutputStream feed = new PipedOutputStream();
            PipedInputStream in = new PipedInputStream(feed);
            ByteArrayOutputStream errout = new ByteArrayOutputStream();
            PrintStream saved = System.err;
            Throwable[] err = new Throwable[1];
            System.setErr(new PrintStream(errout, true, StandardCharsets.UTF_8));
            boolean ended = false;
            try {
                Thread t = start(new String[] {"-gw:" + gw.addr(), "-printacks:N", "-stream:/t/c", "-conn_backoff:0.02"}, in, err);
                feed.write("a\n".getBytes(StandardCharsets.UTF_8));
                feed.flush();
                waitFor(() -> gw.contents("/t/c").size() == 1);
                gw.cut();
                waitFor(() -> gw.nopen("/t/c") == 2);
                waitFor(() -> errout.toString(StandardCharsets.UTF_8).contains("resume_unverified"));
                feed.close();
                t.join(10_000);
                ended = !t.isAlive();
            } finally {
                System.setErr(saved);
            }
            String[] lines = errout.toString(StandardCharsets.UTF_8).split("\n");
            Check.ok(ended && err[0] == null, "the writer ends with no error (" + err[0] + ")");
            Check.ok(lines.length == 3 && lines[0].startsWith("x2write.disconnected  gw:" + gw.addr() + "  err:")
                && lines[1].equals("x2write.connected  gw:" + gw.addr() + "  path:\"\"") && lines[2].startsWith("x2write.resume_unverified"),
                "it prints disconnected and connected for the cut, and nothing for its own close: " + String.join(" | ", lines));
        }
    }

    // Read a port nobody listens on with -conn_max_retry:0 and -q, and check
    // that x2read ends CLOSED after printing the connect_error line of its
    // last dial, as lib_x2cli prints it whatever -q says, and that main prints
    // no line after it, as the C++ x2read prints none.
    static void connectError() throws Exception {
        int port;
        try (java.net.ServerSocket ss = new java.net.ServerSocket(0, 1, java.net.InetAddress.getLoopbackAddress())) {
            port = ss.getLocalPort();
        }
        String want = "x2read.connect_error  gw:127.0.0.1:" + port + "  path:\"\"  err:\"Connection refused\"\n";
        ByteArrayOutputStream errout = new ByteArrayOutputStream();
        PrintStream saved = System.err;
        Throwable err = null;
        System.setErr(new PrintStream(errout, true, StandardCharsets.UTF_8));
        try {
            X2read.run(new String[] {"-gw:127.0.0.1:" + port, "-q", "-conn_max_retry:0", "/t/n"}, new PrintStream(new ByteArrayOutputStream()));
        } catch (Exception e) {
            err = e;
        } finally {
            System.setErr(saved);
        }
        boolean closed = err instanceof X2Exception && ((X2Exception)err).kind() == X2Exception.Kind.CLOSED;
        Check.ok(closed && errout.toString(StandardCharsets.UTF_8).equals(want),
            "a run whose last dial failed prints connect_error and ends CLOSED: " + errout.toString(StandardCharsets.UTF_8).strip() + " (" + err + ")");
        Check.ok(err != null && printed("x2read", err).isEmpty(), "and main prints no error line after it");
    }

    // Read -conn_max_retry, -conn_backoff and -conn_timeout as the C++ tools
    // read them, and check that they reach the Options:
    // 1. Read a command line without them, and check the defaults of 6
    //    passes, 10 seconds and 10 seconds.
    // 2. Read -conn_max_retry:0, -conn_backoff:0.25 and -conn_timeout:2.5, and
    //    check that the Options carry 0, 250 ms and 2.5 s.
    // 3. Read -conn_backoff:0 and -conn_timeout:0, and check that it dials at
    //    once and leaves the dial's deadline to the system.
    // 4. Check that a negative or a non-numeric value of each is refused.
    static void retryFlags() throws Exception {
        String gw = "-gw:127.0.0.1:1";
        Options dflt = X2tool.options(X2tool.parse(new String[] {gw}, "gw"), "x2write", "lb");
        Check.ok(dflt.connMaxRetry == 6 && dflt.connBackoff.equals(Duration.ofSeconds(10)) && dflt.connTimeout.equals(Duration.ofSeconds(10)),
            "a tool retries 6 passes at a 10 s backoff, and a dial has 10 s: " + dflt.connMaxRetry + " " + dflt.connBackoff + " " + dflt.connTimeout);
        String[] args = {gw, "-conn_max_retry:0", "-conn_backoff:0.25", "-conn_timeout:2.5"};
        Options o = X2tool.options(X2tool.parse(args, "gw", "conn_max_retry", "conn_backoff", "conn_timeout"), "x2write", "lb");
        Check.ok(o.connMaxRetry == 0 && o.connBackoff.equals(Duration.ofMillis(250)) && o.connTimeout.equals(Duration.ofMillis(2500)),
            "-conn_max_retry:0 -conn_backoff:0.25 -conn_timeout:2.5 reach the Options: " + o.connMaxRetry + " " + o.connBackoff + " " + o.connTimeout);
        args = new String[] {gw, "-conn_max_retry:4294967295", "-conn_backoff:0", "-conn_timeout:0"};
        o = X2tool.options(X2tool.parse(args, "gw", "conn_max_retry", "conn_backoff", "conn_timeout"), "x2write", "lb");
        Check.ok(o.connMaxRetry == 0xffffffffL && o.connBackoff.isZero() && o.connTimeout.isZero(), "a u32 budget, a backoff of 0 and a timeout of 0 reach them too");
        for (String bad : List.of("-conn_max_retry:-1", "-conn_max_retry:4294967296", "-conn_max_retry:x", "-conn_backoff:-1", "-conn_backoff:x",
            "-conn_timeout:-1", "-conn_timeout:x")) {
            String got = null;
            try {
                X2tool.options(X2tool.parse(new String[] {gw, bad}, "gw", "conn_max_retry", "conn_backoff", "conn_timeout"), "x2write", "lb");
            } catch (X2tool.ToolError e) {
                got = e.getMessage();
            }
            Check.ok(got != null, bad + " is refused: " + got);
        }
    }

    // Dial a gateway that drops its first two connections before they log in,
    // and check that the x2write's dial spends the budget that
    // -conn_max_retry gives it:
    // 1. Write record a on /t/u with -conn_max_retry:2.  Check that the writer
    //    logs in on the third connection and publishes a.
    // 2. Write record a on /t/u of a second such gateway with
    //    -conn_max_retry:1.  Check that the writer ends CLOSED after two
    //    connections.
    static void firstDialBudget() throws Exception {
        try (FakeGw gw = new FakeGw()) {
            synchronized (gw) {
                gw.dropConns = 2;
            }
            Throwable err = null;
            try {
                X2write.run(new String[] {"-gw:" + gw.addr(), "-q", "-printacks:N", "-stream:/t/u", "-conn_max_retry:2", "-conn_backoff:0.02"},
                    new ByteArrayInputStream("a\n".getBytes(StandardCharsets.UTF_8)));
            } catch (Exception e) {
                err = e;
            }
            Check.ok(err == null && gw.nconn() == 3, "the first dial of x2write retries two passes and logs in on connection "
                + gw.nconn() + " (" + err + ")");
            Check.ok(Check.same(gw.contents("/t/u"), recs("a")), "and publishes");
        }
        try (FakeGw gw = new FakeGw()) {
            synchronized (gw) {
                gw.dropConns = 2;
            }
            Throwable err = null;
            try {
                X2write.run(new String[] {"-gw:" + gw.addr(), "-q", "-printacks:N", "-stream:/t/u", "-conn_max_retry:1", "-conn_backoff:0.02"},
                    new ByteArrayInputStream("a\n".getBytes(StandardCharsets.UTF_8)));
            } catch (Exception e) {
                err = e;
            }
            boolean closed = err instanceof X2Exception && ((X2Exception)err).kind() == X2Exception.Kind.CLOSED;
            Check.ok(closed && gw.nconn() == 2, "with one pass past the first it ends CLOSED after " + gw.nconn() + " connections (" + err + ")");
        }
    }

    // Read ranges of a stream with the Java x2read, and check what it prints:
    // 1. Append records a to e to /t/r.
    // 2. Read @1..3, and check that it prints b and c.
    // 3. Read @-2..eof with -report, and check that it prints d and e, and the
    //    report line with two messages and their bytes.
    static void readRange() throws Exception {
        try (FakeGw gw = new FakeGw()) {
            for (String t : List.of("a", "b", "c", "d", "e")) {
                gw.append("/t/r", t.getBytes(StandardCharsets.UTF_8));
            }
            ByteArrayOutputStream out = new ByteArrayOutputStream();
            X2read.run(new String[] {"-gw:" + gw.addr(), "-q", "/t/r@1..3"}, new PrintStream(out, false, StandardCharsets.UTF_8));
            Check.ok(out.toString(StandardCharsets.UTF_8).equals("b\nc\n"), "x2read @1..3 prints b and c: " + out.toString(StandardCharsets.UTF_8).strip().replace("\n", " "));
            out.reset();
            X2read.run(new String[] {"-gw:" + gw.addr(), "-q", "-report", "/t/r@-2..eof"}, new PrintStream(out, false, StandardCharsets.UTF_8));
            String[] lines = out.toString(StandardCharsets.UTF_8).split("\n");
            java.util.Map<String, String> rep = lines.length == 3 ? reportFields(lines[2]) : null;
            Check.ok(rep != null && lines[0].equals("d") && lines[1].equals("e") && rep.get("stream").equals("/t/r@-2..eof")
                && rep.get("gw").equals(gw.addr()) && rep.get("tot_bytes").equals(String.valueOf(2 * Client.raw(new byte[1]).length))
                && rep.get("tot_msgs").equals("2") && rep.get("n_connect").equals("1"),
                "x2read @-2..eof -report prints d, e and the report: " + String.join(" | ", lines));
        }
    }

    // Run the Java x2read on a key address, on a malformed one and on bad
    // ranges, and check that it refuses each before it dials, with the error
    // the tool prints:
    // 1. Read /t/k[a], and check that the error says to read it with the C++
    //    x2read.
    // 2. Read /t/k[a, and check that the error is bad key address /t/k[a.
    // 3. Read /t/k@abc, and check that the error is bad range abc.
    // 4. Read /t/k@1x and /t/k@+5, and check that each is a bad range, since a
    //    number in a range is decimal digits alone.
    static void keyAddrRefusal() {
        String[][] cases = {
            {"/t/k[a]", "key address /t/k[a]: read it with the C++ x2read"},
            {"/t/k[a", "bad key address /t/k[a"},
            {"/t/k@abc", "bad range abc"},
            {"/t/k@1x", "bad range 1x"},
            {"/t/k@+5", "bad range +5"},
        };
        for (String[] c : cases) {
            Throwable err = null;
            try {
                X2read.run(new String[] {"-gw:127.0.0.1:1", "-q", "-conn_max_retry:0", c[0]}, new PrintStream(new ByteArrayOutputStream()));
            } catch (Exception e) {
                err = e;
            }
            Check.ok(err instanceof X2tool.ToolError && err.getMessage().equals(c[1]), "x2read " + c[0] + " is refused: " + err);
        }
    }

    // The fields of the report.x2read line LINE, by name in their order, or
    // null for another line.
    static java.util.Map<String, String> reportFields(String line) {
        String[] parts = line.split("  ");
        java.util.Map<String, String> ret = null;
        if (parts[0].equals("report.x2read")) {
            ret = new java.util.LinkedHashMap<>();
            for (int i = 1; i < parts.length; i++) {
                int colon = parts[i].indexOf(':');
                ret.put(parts[i].substring(0, colon), parts[i].substring(colon + 1));
            }
        }
        return ret;
    }

    // The fields of every report.x2read line that OUT holds.
    static List<java.util.Map<String, String>> reports(ByteArrayOutputStream out) {
        List<java.util.Map<String, String>> ret = new ArrayList<>();
        for (String line : out.toString(StandardCharsets.UTF_8).split("\n")) {
            java.util.Map<String, String> rep = reportFields(line);
            if (rep != null) {
                ret.add(rep);
            }
        }
        return ret;
    }

    // The reports of OUT whose tot_msgs is N.
    static List<java.util.Map<String, String>> reportsAt(ByteArrayOutputStream out, String n) {
        return reports(out).stream().filter(r -> r.get("tot_msgs").equals(n)).toList();
    }

    // Read with -progress, and check that the reports print at the interval
    // with the C++ x2read's fields, and that the final one counts the whole
    // run:
    // 1. Append records a, b and c to /t/p, and read /t/p@..5 with
    //    -progress:0.05 on a thread, so the read waits past the eof for two
    //    more.
    // 2. Wait for two progress reports with tot_msgs:3, and check that the
    //    second one's msg_sec is 0, since no message came in its interval.
    // 3. Append d and e, which the gateway serves to the open fetch, and check
    //    that the read ends with no error.
    // 4. Check that every report carries the C++ fields in their order and
    //    names the read, and that elapsed never falls.
    // 5. Check that the final report counts 5 messages, one login and no lost
    //    connection, and that its msg_sec runs over the whole run.
    static void progress() throws Exception {
        try (FakeGw gw = new FakeGw()) {
            for (String t : List.of("a", "b", "c")) {
                gw.append("/t/p", t.getBytes(StandardCharsets.UTF_8));
            }
            ByteArrayOutputStream out = new ByteArrayOutputStream();
            Throwable[] err = new Throwable[1];
            Thread t = new Thread(() -> {
                try {
                    X2read.run(new String[] {"-gw:" + gw.addr(), "-q", "-format:none", "-progress:0.05", "/t/p@..5"},
                        new PrintStream(out, false, StandardCharsets.UTF_8));
                } catch (Throwable e) {
                    err[0] = e;
                }
            }, "x2read");
            t.start();
            Check.ok(waitFor(() -> reportsAt(out, "3").size() >= 2), "two progress reports count 3 messages: " + reports(out));
            List<java.util.Map<String, String>> at3 = reportsAt(out, "3");
            Check.ok(at3.size() >= 2 && at3.get(1).get("msg_sec").equals("0"), "a report after an interval with no message has msg_sec 0: " + at3);
            for (String m : List.of("d", "e")) {
                gw.append("/t/p", m.getBytes(StandardCharsets.UTF_8));
            }
            t.join(10_000);
            Check.ok(!t.isAlive() && err[0] == null, "the read ends with no error (" + err[0] + ")");
            List<java.util.Map<String, String>> reps = reports(out);
            List<String> order = List.of("id", "stream", "gw", "msg_sec", "mb_sec", "tot_bytes", "tot_msgs", "elapsed", "time", "n_connect", "n_disconnect");
            double prev = 0;
            boolean ok = !reps.isEmpty();
            for (java.util.Map<String, String> rep : reps) {
                double elapsed = Double.parseDouble(rep.get("elapsed"));
                ok = ok && new ArrayList<>(rep.keySet()).equals(order) && rep.get("id").equals("x2write-0-0") && rep.get("stream").equals("/t/p@..5")
                    && rep.get("gw").equals(gw.addr()) && elapsed >= prev;
                prev = elapsed;
            }
            Check.ok(ok, "every report carries the C++ fields in their order, names the read, and elapsed never falls: " + reps);
            java.util.Map<String, String> last = reps.isEmpty() ? java.util.Map.of() : reps.get(reps.size() - 1);
            double rate = Double.parseDouble(last.getOrDefault("msg_sec", "0"));
            Check.ok("5".equals(last.get("tot_msgs")) && "1".equals(last.get("n_connect")) && "0".equals(last.get("n_disconnect"))
                && Math.abs(rate * prev - 5) < 0.01, "the final report counts 5 messages over the whole run and one login: " + last);
        }
    }

    // Read two streams in one run across a cut connection, and check that each
    // read resumes from its own position and that the run ends once both ranges
    // are read:
    // 1. Append a to f to /t/a and g to j to /t/b, one record each, and have the
    //    gateway cut the connection that sends its second record.
    // 2. Read /t/a@..6 and /t/b@1..eof with -report.
    // 3. Check that the run ends with no error, and that it printed a to f and
    //    h to j once each.
    // 4. Check that the report counts the 9 messages and two logins, and names
    //    both streams as the command line does.
    static void severalStreams() throws Exception {
        try (FakeGw gw = new FakeGw()) {
            for (String t : List.of("a", "b", "c", "d", "e", "f")) {
                gw.append("/t/a", t.getBytes(StandardCharsets.UTF_8));
            }
            for (String t : List.of("g", "h", "i", "j")) {
                gw.append("/t/b", t.getBytes(StandardCharsets.UTF_8));
            }
            synchronized (gw) {
                gw.cutAfterTxn = 2;
            }
            ByteArrayOutputStream out = new ByteArrayOutputStream();
            Throwable err = null;
            try {
                X2read.run(new String[] {"-gw:" + gw.addr(), "-q", "-report", "-conn_backoff:0", "/t/a@..6", "/t/b@1..eof"},
                    new PrintStream(out, false, StandardCharsets.UTF_8));
            } catch (Exception e) {
                err = e;
            }
            List<String> data = new ArrayList<>();
            for (String line : out.toString(StandardCharsets.UTF_8).split("\n")) {
                if (reportFields(line) == null) {
                    data.add(line);
                }
            }
            java.util.Collections.sort(data);
            List<java.util.Map<String, String>> reps = reports(out);
            Check.ok(err == null && data.equals(List.of("a", "b", "c", "d", "e", "f", "h", "i", "j")),
                "x2read of two streams prints each message once across a cut: " + data + " (" + err + ")");
            Check.ok(reps.size() == 1 && reps.get(0).get("tot_msgs").equals("9") && reps.get(0).get("n_connect").equals("2")
                && reps.get(0).get("stream").equals("/t/a@..6,/t/b@1..eof"), "and its report counts 9 messages over two logins: " + reps);
        }
    }

    // Send SIGTERM to a Java x2read in a process of its own that follows the
    // tail, and check that it exits 0 and prints the final report, as the C++
    // x2read does:
    // 1. Append a, b and c to /t/s, and start the read of /t/s with
    //    -progress:0.05 and -format:none.
    // 2. Wait for a progress report with tot_msgs:3, and send the process
    //    SIGTERM.
    // 3. Check that it exits 0, and that its last report counts the 3 messages.
    static void sigterm() throws Exception {
        try (FakeGw gw = new FakeGw()) {
            for (String t : List.of("a", "b", "c")) {
                gw.append("/t/s", t.getBytes(StandardCharsets.UTF_8));
            }
            String javaBin = Path.of(System.getProperty("java.home"), "bin", "java").toString();
            Process p = new ProcessBuilder(javaBin, "-cp", System.getProperty("java.class.path"), "x2tool.X2read", "-gw:" + gw.addr(),
                "-format:none", "-progress:0.05", "/t/s").start();
            BufferedReader from = new BufferedReader(new InputStreamReader(p.getInputStream(), StandardCharsets.UTF_8));
            String last = null;
            for (String line = from.readLine(); line != null && last == null; line = from.readLine()) {
                java.util.Map<String, String> rep = reportFields(line);
                last = rep != null && rep.get("tot_msgs").equals("3") ? line : null;
            }
            // the handle's destroy sends SIGTERM and leaves the pipes open, where
            // the Process's own closes them
            p.toHandle().destroy();
            for (String line = from.readLine(); line != null; line = from.readLine()) {
                last = line;
            }
            boolean exited = p.waitFor(10, java.util.concurrent.TimeUnit.SECONDS);
            java.util.Map<String, String> rep = last != null ? reportFields(last) : null;
            Check.ok(exited && p.exitValue() == 0 && rep != null && rep.get("tot_msgs").equals("3"),
                "x2read ends at SIGTERM with exit 0 and the final report: " + last + " (exit " + (exited ? p.exitValue() : -1) + ")");
        }
    }

    // Read an instance's files without x2cfg, and check what the tool takes from
    // them:
    // 1. Write an instance with x2env env1, x2 gateway 0-1 and a token for alice.
    // 2. Check that the port vars hold x2env, the gateway's port and initdir.
    // 3. Check that the token vars hold alice's token.
    // 4. Read a directory with no instance, and then one whose var.ssim is a
    //    directory, and check that each reads no var.
    static void instanceVars() throws Exception {
        Path dir = java.nio.file.Files.createTempDirectory("jx2tool-inst");
        java.nio.file.Files.createDirectories(dir.resolve("data/atfdb"));
        java.nio.file.Files.writeString(dir.resolve("data/atfdb/var.ssim"), "atfdb.var  var:x2env  value:env1\natfdb.var  var:x201ip  value:''\natfdb.var  var:x201port  value:10002\n");
        java.nio.file.Files.writeString(dir.resolve("data/atfdb/token.ssim"), "x2db.token  user:alice  token:t0ken\n");
        java.util.Map<String, String> var = X2tool.instanceVarsIn(dir.toString(), false);
        Check.ok("env1".equals(var.get("x2env")) && "10002".equals(var.get("x201port")) && dir.toString().equals(var.get("initdir")), "the port vars come from var.ssim: " + var);
        Check.ok(!var.containsKey("x2token_alice"), "and no token without asking: " + var);
        var = X2tool.instanceVarsIn(dir.toString(), true);
        Check.ok("t0ken".equals(var.get("x2token_alice")), "the token comes from token.ssim: " + var);
        Check.ok(X2tool.instanceVarsIn(dir.resolve("none").toString(), true).isEmpty(), "a directory with no instance reads no var");
        java.nio.file.Files.createDirectories(dir.resolve("unreadable/data/atfdb/var.ssim"));
        Check.ok(X2tool.instanceVarsIn(dir.resolve("unreadable").toString(), true).isEmpty(), "a var.ssim that can not be read reads as no file");
    }

    // Judge instance directories that other accounts may or may not write, as
    // lib_x2cli's GetInitdir judges them (InstanceRefusedPath):
    // 1. Make an instance below a fresh directory and check that it passes.
    // 2. Check that the instance directory o+w is refused, as itself.
    // 3. Check that its parent o+w is refused, as the parent.
    // 4. Check that a sticky parent o+w passes above an entry the user owns.
    // 5. Check that a var.ssim o+w is refused, as the file.
    // 6. Link an own directory's entry data to a data directory under a
    //    world-writable parent, and check that the parent is refused.  Link
    //    another own directory's data to the link cur in that parent, cur
    //    leading to an own release, and check that the parent is refused: the
    //    directory holding an intermediate link is judged.
    // 7. Check that the instance directory g+w is refused, as itself: this
    //    tool reads no POSIX ACL, so it admits no group write bit.
    // 8. Make a working directory whose temp is a link to a directory under a
    //    world-writable parent, holding a pointer, and check that the pointer
    //    test refuses that parent: temp is judged where it leads.
    static void instanceRefused() throws Exception {
        Path base = java.nio.file.Files.createTempDirectory("jx2tool-own").toRealPath();
        Path inst = base.resolve("inst");
        java.nio.file.Files.createDirectories(inst.resolve("data/atfdb"));
        Path var = inst.resolve("data/atfdb/var.ssim");
        java.nio.file.Files.writeString(var, "atfdb.var  var:x2env  value:env1\n");
        mode(base, 0700);
        mode(inst, 0755);
        mode(inst.resolve("data"), 0755);
        mode(inst.resolve("data/atfdb"), 0755);
        mode(var, 0644);
        Check.ok(X2tool.instanceRefusedPath(inst.toString()).isEmpty(), "an own instance passes: " + X2tool.instanceRefusedPath(inst.toString()));
        mode(inst, 0777);
        Check.ok(X2tool.instanceRefusedPath(inst.toString()).equals(inst.toString()), "an o+w instance directory is refused");
        Check.ok(X2tool.pathRefusal(inst.toString()).contains("chmod g-w,o-w"), "the refusal names the chmod");
        mode(inst, 0755);
        mode(base, 0777);
        Check.ok(X2tool.instanceRefusedPath(inst.toString()).equals(base.toString()), "an o+w parent is refused");
        mode(base, 01777);
        Check.ok(X2tool.instanceRefusedPath(inst.toString()).isEmpty(), "a sticky parent passes above an own entry");
        mode(base, 0700);
        mode(var, 0666);
        Check.ok(X2tool.instanceRefusedPath(inst.toString()).equals(var.toString()), "an o+w var.ssim is refused");
        mode(var, 0644);
        Path open = base.resolve("open");
        java.nio.file.Files.createDirectories(open.resolve("inst2/data/atfdb"));
        for (String dir : List.of("inst2", "inst2/data", "inst2/data/atfdb")) {
            mode(open.resolve(dir), 0755);
        }
        mode(open, 0777);
        Path linked = base.resolve("linked");
        java.nio.file.Files.createDirectories(linked);
        mode(linked, 0755);
        java.nio.file.Files.createSymbolicLink(linked.resolve("data"), open.resolve("inst2/data"));
        Check.ok(X2tool.instanceRefusedPath(linked.toString()).equals(open.toString()), "a data link that leads under an o+w parent is refused: " + X2tool.instanceRefusedPath(linked.toString()));
        Path rel = base.resolve("rel");
        java.nio.file.Files.createDirectories(rel.resolve("data/atfdb"));
        for (String dir : List.of("rel", "rel/data", "rel/data/atfdb")) {
            mode(base.resolve(dir), 0755);
        }
        java.nio.file.Files.createSymbolicLink(open.resolve("cur"), rel.resolve("data"));
        Path chained = base.resolve("chained");
        java.nio.file.Files.createDirectories(chained);
        mode(chained, 0755);
        java.nio.file.Files.createSymbolicLink(chained.resolve("data"), open.resolve("cur"));
        Check.ok(X2tool.instanceRefusedPath(chained.toString()).equals(open.toString()), "a data link through a link in an o+w directory is refused: " + X2tool.instanceRefusedPath(chained.toString()));
        // a link target holding the byte 0xff, no UTF-8, names a file Java
        // names otherwise than the kernel, so the link itself is refused; the
        // shell makes the byte name, which no Java String spells
        Path bytelinked = base.resolve("bytelinked");
        java.nio.file.Files.createDirectories(bytelinked);
        mode(bytelinked, 0755);
        // macOS's APFS refuses such a name, so there no link can be named by the byte
        String probe = "f=\"$1/$(printf '\\377')\"; touch \"$f\" 2>/dev/null && rm \"$f\"";
        if (new ProcessBuilder("sh", "-c", probe, "sh", base.toString()).start().waitFor() != 0) {
            Check.ok(true, "the filesystem refuses a name that is no UTF-8, so no data link is named by a byte");
        } else {
            String ln = "ff=\"$2/$(printf '\\377')\"; ln -s \"$1/inst2\" \"$ff\" && ln -s \"$ff/data\" \"$3/data\"";
            new ProcessBuilder("sh", "-c", ln, "sh", open.toString(), base.toString(), bytelinked.toString()).inheritIO().start().waitFor();
            Check.ok(X2tool.instanceRefusedPath(bytelinked.toString()).equals(bytelinked.resolve("data").toString()), "a data link through a link named by a byte is refused: " + X2tool.instanceRefusedPath(bytelinked.toString()));
        }
        new ProcessBuilder("sh", "-c", "rm -f \"$1/$(printf '\\377')\"", "sh", base.toString()).inheritIO().start().waitFor();
        // a link target that ends in a slash, or holds two slashes in a row, as a
        // shell's tab completion writes one, names the directory the kernel
        // follows, so it passes
        for (String target : List.of("rel/data/", "rel//data")) {
            Path slashlinked = base.resolve("slashlinked");
            java.nio.file.Files.createDirectories(slashlinked);
            mode(slashlinked, 0755);
            new ProcessBuilder("sh", "-c", "ln -sfn \"$1/$2\" \"$3/data\"", "sh", base.toString(), target, slashlinked.toString()).inheritIO().start().waitFor();
            Check.ok(X2tool.instanceRefusedPath(slashlinked.toString()).isEmpty(), "a data link to " + target + " passes: " + X2tool.instanceRefusedPath(slashlinked.toString()));
        }
        mode(open, 0755);
        mode(inst, 0775);
        Check.ok(X2tool.instanceRefusedPath(inst.toString()).equals(inst.toString()), "a g+w instance directory is refused");
        mode(inst, 0755);
        Path tmpopen = base.resolve("tmpopen");
        java.nio.file.Files.createDirectories(tmpopen.resolve("temp"));
        mode(tmpopen.resolve("temp"), 0755);
        java.nio.file.Files.writeString(tmpopen.resolve("temp/x2dir"), inst + "\n");
        mode(tmpopen.resolve("temp/x2dir"), 0644);
        mode(tmpopen, 0777);
        Path work = base.resolve("work");
        java.nio.file.Files.createDirectories(work);
        mode(work, 0755);
        java.nio.file.Files.createSymbolicLink(work.resolve("temp"), tmpopen.resolve("temp"));
        Check.ok(X2tool.pointerRefused(work.toString()).equals(tmpopen.toString()), "a temp link that leads under an o+w parent is refused: " + X2tool.pointerRefused(work.toString()));
        mode(tmpopen, 0755);
    }

    // Name gateways by address, and check which the instance's variables name
    // as its own (lib_x2cli InstanceGwQ):
    // 1. Give gateway 0-0 port 10002 and an empty ip, and gateway 0-1 port 10012
    //    and ip 10.0.0.5.
    // 2. Check that the loopback and an empty host at 10002, 10.0.0.5:10012 and
    //    the socket path are the instance's.
    // 3. Check that the loopback at 10012, and 10.0.0.5 at 10002, are not: a host
    //    and a port name a gateway only when one gateway's variables hold both.
    // 4. Check that the lists 0, and 0, 1 name the instance's gateways.
    // 5. Check that random|0 names an address, which keeps the stored token
    //    home, and that the dial list reads its terms trimmed, as the gate does.
    static void instanceAddr() throws Exception {
        java.util.Map<String, String> vars = new java.util.HashMap<>(java.util.Map.of("x200port", "10002", "x200ip", "", "x201port", "10012",
                                                                                      "x201ip", "10.0.0.5", "x2l00path", "/run/x2/gw.sock"));
        for (String term : List.of(":10002", "127.0.0.1:10002", "localhost:10002", "10.0.0.5:10012", "/run/x2/gw.sock")) {
            Check.ok(X2tool.instanceAddrQ(term, vars), "the instance's gateway: " + term);
        }
        for (String term : List.of("localhost:10012", ":10012", "10.0.0.5:10002", "203.0.113.5:10002", "127.0.0.1:10003")) {
            Check.ok(!X2tool.instanceAddrQ(term, vars), "no gateway of the instance: " + term);
        }
        // an empty element names nothing, and an element is read trimmed
        Check.ok(X2tool.instanceGwQ("0,", vars) && X2tool.instanceGwQ("0, 1", vars), "a -gw list is read as lib_x2cli reads it");
        Check.ok(!X2tool.instanceGwQ("random|0", vars), "a policy word joined by | is an address");
        Check.ok(X2tool.resolveGw("random|127.0.0.1:2, 127.0.0.1:3 ", "random").equals(List.of("random", "127.0.0.1:2", "127.0.0.1:3")),
                 "the dial list reads -gw as the gate does");
    }

    // Read the effective uid three ways, and check that they agree:
    // 1. Check that statusEuid takes the second number of a status text's Uid
    //    line, the effective uid, and -1 from a text with no Uid line.
    // 2. Run `id -u`, and check that euid() is its answer, which the process
    //    reads from /proc on Linux, never from a file's owner.
    // 3. Check that a Cred prints the token's id and masks its secret.
    static void effectiveUid() throws Exception {
        Check.ok(X2tool.statusEuid("Name:\tjava\nUid:\t1000\t1001\t1002\t1003\n") == 1001, "statusEuid reads the effective uid");
        Check.ok(X2tool.statusEuid("Name:\tjava\n") == -1, "statusEuid answers -1 with no Uid line");
        Process id = new ProcessBuilder("id", "-u").start();
        long uid = Long.parseLong(new String(id.getInputStream().readAllBytes()).trim());
        id.waitFor();
        Check.ok(X2tool.euid() == uid, "euid is the effective uid id -u prints: " + X2tool.euid() + " " + uid);
        String shown = new X2tool.Cred("x2-abc.secret", "dev", false).toString();
        Check.ok(shown.contains("x2-abc.***") && !shown.contains("secret"), "a Cred masks its token's secret: " + shown);
    }

    // Name refused paths through a `.` component, and check that each refusal
    // names the path normalized, as lib_x2cli does:
    // 1. Make a working directory whose temp is o+w, and check that the
    //    pointer test of DIR/. refuses DIR/temp, without the `.`.
    // 2. Check that the chmod remedy for DIR/./temp names DIR/temp.
    // 3. Walk the relative path temp from DIR, and check that it is refused
    //    at temp; walk it from an unresolved working directory, and check that
    //    the walk refuses `.`.
    static void refusalPaths() throws Exception {
        Path base = java.nio.file.Files.createTempDirectory("jx2tool-norm").toRealPath();
        mode(base, 0700);
        Path temp = base.resolve("temp");
        java.nio.file.Files.createDirectories(temp);
        java.nio.file.Files.writeString(temp.resolve("x2dir"), "/nonexistent\n");
        mode(temp, 0777);
        String refused = X2tool.pointerRefused(base + "/.");
        Check.ok(refused.equals(temp.toString()), "the pointer test names temp normalized: " + refused);
        String remedy = X2tool.pathRefusal(base + "/./temp");
        Check.ok(remedy.contains("chmod g-w,o-w " + temp + ","), "the chmod names the path normalized: " + remedy);
        String walked = X2tool.linkWalkRefusedPath("temp/x2dir", base.toString());
        Check.ok(walked.equals(temp.toString()), "a relative walk from the working directory refuses temp: " + walked);
        String nowd = X2tool.linkWalkRefusedPath("temp/x2dir", "");
        Check.ok(nowd.equals("."), "a relative walk with no working directory refuses .: " + nowd);
        mode(temp, 0755);
    }

    // Set the mode bits of PATH to MODE, the sticky bit included, as chmod does.
    static void mode(Path path, int mode) throws Exception {
        java.nio.file.Files.setAttribute(path, "unix:mode", mode);
    }

    // Pick a principal's token by the cluster the operator means
    // (intendedEnv), as lib_x2cli picks it:
    // 1. Name an instance of cluster dev1 by X2INITDIR, holding root's token,
    //    and a token file holding root's token on prod.
    // 2. Check that a short -gw takes the instance's token, for dev1.
    // 3. Check that X2ENV, and then -env, of prod take the token file's prod row.
    // 4. Check that an address -gw names no cluster, so no stored token goes
    //    out, and that X2ENV, and then -env, of prod name one there.
    // 5. Drop x2env from the instance, and check that a short -gw with no X2ENV
    //    names no cluster either (noenv), though the token file holds a row
    //    with an empty env.
    static void intendedEnv() throws Exception {
        Path dir = java.nio.file.Files.createTempDirectory("jx2tool-env");
        java.nio.file.Files.createDirectories(dir.resolve("inst/data/atfdb"));
        java.nio.file.Files.createDirectories(dir.resolve("home/.x2"));
        Path var = dir.resolve("inst/data/atfdb/var.ssim");
        java.nio.file.Files.writeString(var, "atfdb.var  var:x2env  value:dev1\natfdb.var  var:x200ip  value:\"\"\natfdb.var  var:x200port  value:10002\n");
        java.nio.file.Files.writeString(dir.resolve("inst/data/atfdb/token.ssim"), "x2db.token  user:root  token:frominst\n");
        java.nio.file.Files.writeString(dir.resolve("home/.x2/token.ssim"), "x2db.token  user:root  token:homeprod  env:prod\nx2db.token  user:root  token:homenone  env:\"\"\n");
        java.util.Map<String, String> env = new java.util.HashMap<>();
        env.put("X2INITDIR", dir.resolve("inst").toString());
        env.put("HOME", dir.resolve("home").toString());
        String[] known = {"gw", "token", "user", "r", "env"};
        Check.ok(X2tool.token(X2tool.parse(new String[] {"-r", "-gw:0"}, known), "random", env).equals(new X2tool.Cred("frominst", "dev1", false)), "the instance's env picks its token");
        env.put("X2ENV", "prod");
        Check.ok(X2tool.token(X2tool.parse(new String[] {"-r", "-gw:0"}, known), "random", env).equals(new X2tool.Cred("homeprod", "prod", false)), "X2ENV picks the token file's row");
        env.remove("X2ENV");
        Check.ok(X2tool.token(X2tool.parse(new String[] {"-r", "-gw:0", "-env:prod"}, known), "random", env).equals(new X2tool.Cred("homeprod", "prod", false)), "-env picks the token file's row");
        Check.ok(X2tool.intendedEnv(X2tool.parse(new String[] {"-gw:203.0.113.5:10002"}, known), "203.0.113.5:10002", env).isEmpty(), "an address names no cluster");
        Check.ok(X2tool.intendedEnv(X2tool.parse(new String[] {"-gw:127.0.0.1:10002"}, known), "127.0.0.1:10002", env).equals("dev1"), "the instance's own address names its cluster");
        Check.ok(X2tool.token(X2tool.parse(new String[] {"-r", "-gw:203.0.113.5:10002"}, known), "random", env).equals(new X2tool.Cred("", "", true)), "an address -gw names no cluster, so no stored token goes out");
        env.put("X2ENV", "prod");
        Check.ok(X2tool.token(X2tool.parse(new String[] {"-r", "-gw:203.0.113.5:10002"}, known), "random", env).equals(new X2tool.Cred("homeprod", "prod", false)), "X2ENV names the cluster of an address -gw");
        env.remove("X2ENV");
        Check.ok(X2tool.token(X2tool.parse(new String[] {"-r", "-gw:203.0.113.5:10002", "-env:prod"}, known), "random", env).equals(new X2tool.Cred("homeprod", "prod", false)), "-env names the cluster of an address -gw");
        java.nio.file.Files.writeString(var, "atfdb.var  var:x200ip  value:\"\"\natfdb.var  var:x200port  value:10002\n");
        Check.ok(X2tool.token(X2tool.parse(new String[] {"-r", "-gw:0"}, known), "random", env).equals(new X2tool.Cred("", "", true)), "no env sends no stored token");
    }

    // Print doubles, times and proc ids, and check each against what the C++
    // code prints: a double as printf %g does, a local time with its
    // nanoseconds and without them, the times around two clock changes, and a
    // proc id with a named process type and with type 0.
    static void values() {
        double[] v = {0, 6.7e-07, 1234.5678, 123456, 1234567, 0.0001, 1.234e-05, 100, 2.5, 1e21, 9.9999996};
        String[] want = {"0", "6.7e-07", "1234.57", "123456", "1.23457e+06", "0.0001", "1.234e-05", "100", "2.5", "1e+21", "10"};
        for (int i = 0; i < v.length; i++) {
            Check.ok(algo_lib.doubleText(v[i]).equals(want[i]), "a double prints as %g does: " + v[i] + " as " + algo_lib.doubleText(v[i]));
        }
        java.time.Instant t = java.time.Instant.ofEpochSecond(1792940867L, 618956280L);
        String whole = java.time.LocalDateTime.ofInstant(t, java.time.ZoneId.systemDefault()).withNano(0).toString();
        String zone = java.time.ZoneId.systemDefault().getRules().getOffset(t).getId().replace("Z", "+00:00");
        Check.ok(X2tool.unTime(t).equals(whole + ".61895628" + zone), "a time prints its nanoseconds and offset: " + X2tool.unTime(t));
        Check.ok(X2tool.unTime(t.minusNanos(618956280L)).equals(whole + zone), "and none on the second: " + X2tool.unTime(t.minusNanos(618956280L)));
        Check.ok(X2tool.unTime(java.time.Instant.EPOCH).equals(""), "the zero time prints empty: " + X2tool.unTime(java.time.Instant.EPOCH));
        // every time carries the offset in force, as algo::UnTime_Print prints
        // it, both passes of 01:30 on the night the clocks go back included
        java.time.ZoneId ny = java.time.ZoneId.of("America/New_York");
        long first = 1793511000L;
        long[] sec = {first - 3600, first, first + 3600, first + 7200, 1772955000L};
        String[] text = {"2026-11-01T00:30:00-04:00", "2026-11-01T01:30:00-04:00", "2026-11-01T01:30:00-05:00", "2026-11-01T02:30:00-05:00",
            "2026-03-08T03:30:00-04:00"};
        for (int i = 0; i < sec.length; i++) {
            String got = X2tool.unTime(java.time.Instant.ofEpochSecond(sec[i]), ny);
            Check.ok(got.equals(text[i]), "a time near a clock change prints as the C++ code prints it: " + got);
        }
        gen.ams.ProcId id = new gen.ams.ProcId();
        id.set_proctype(gen.ams.Proctype.x2read);
        id.set_nodeidx(2);
        id.set_procidx(3);
        Check.ok(X2tool.procIdText(id.value).equals("x2read-2-3") && X2tool.procIdText(0).equals("-0-0"),
            "a proc id prints as the C++ code prints it: " + X2tool.procIdText(id.value));
    }

    // Read lines from IN until one starts with PREFIX, and return the lines
    // read, that one included; stop at the end of IN.
    static List<String> readUntil(BufferedReader in, String prefix) throws java.io.IOException {
        List<String> ret = new ArrayList<>();
        String line = in.readLine();
        while (line != null) {
            ret.add(line);
            line = line.startsWith(prefix) ? null : in.readLine();
        }
        return ret;
    }

    // Drive the Java atf_x2cli in a process of its own, and check the lines it
    // prints, which are the C++ atf_x2cli's:
    // 1. Open /t/a for writing, and check auth, opened with write Y and eof 0,
    //    and the open's end.
    // 2. Publish x and y and sync, and check synced at eof 2.
    // 3. Fetch [0, 2), and check one record line per message and the fetch's
    //    end.
    // 4. Send a line that names no request, and check badcmd.
    // 5. End stdin, and check that the driver exits with code 0, printing
    //    no more lines.
    static void driver() throws Exception {
        try (FakeGw gw = new FakeGw()) {
            String javaBin = Path.of(System.getProperty("java.home"), "bin", "java").toString();
            Process p = new ProcessBuilder(javaBin, "-cp", System.getProperty("java.class.path"), "x2tool.AtfX2cli", "-gw:" + gw.addr())
                .redirectErrorStream(true).start();
            OutputStream to = p.getOutputStream();
            BufferedReader from = new BufferedReader(new InputStreamReader(p.getInputStream(), StandardCharsets.UTF_8));
            List<String> got = new ArrayList<>();
            to.write("open 1 lane /t/a\n".getBytes(StandardCharsets.UTF_8));
            to.flush();
            got.addAll(readUntil(from, "atf_x2cli.end"));
            to.write("pub /t/a x y\nsync /t/a\n".getBytes(StandardCharsets.UTF_8));
            to.flush();
            got.addAll(readUntil(from, "atf_x2cli.synced"));
            to.write("fetch 2 /t/a 0 2\n".getBytes(StandardCharsets.UTF_8));
            to.flush();
            got.addAll(readUntil(from, "atf_x2cli.end"));
            to.write("bogus\n".getBytes(StandardCharsets.UTF_8));
            to.flush();
            got.addAll(readUntil(from, "atf_x2cli.badcmd"));
            to.close();
            got.addAll(readUntil(from, "\u0000"));
            boolean exited = p.waitFor(10, java.util.concurrent.TimeUnit.SECONDS);
            List<String> want = List.of(
                "atf_x2cli.auth",
                "atf_x2cli.opened  request:1  name:/t/a  write:Y  eof:0",
                "atf_x2cli.end  request:1  retcode:0",
                "atf_x2cli.synced  name:/t/a  eof:2",
                "atf_x2cli.record  name:/t/a  seq:0  data:x",
                "atf_x2cli.record  name:/t/a  seq:1  data:y",
                "atf_x2cli.end  request:2  retcode:0",
                "atf_x2cli.badcmd  line:bogus");
            Check.ok(got.equals(want), "the Java atf_x2cli prints the C++ driver's lines: " + got);
            Check.ok(exited && p.exitValue() == 0, "and exits with code 0 at the end of stdin");
            if (!exited) {
                p.destroyForcibly();
            }
        }
    }
}
