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
// Source: java/x2tool/X2read.java
//

package x2tool;

import gen.lib_x2cli;
import gen.x2;
import port.algo_lib;
import port.lib_x2prot;
import x2.Client;
import x2.Event;
import x2.Handler;
import x2.Input;
import x2.Message;
import x2.Options;
import x2.Schema;
import x2.X2Exception;

import java.io.BufferedOutputStream;
import java.io.FileDescriptor;
import java.io.FileOutputStream;
import java.io.PrintStream;
import java.time.Duration;
import java.time.Instant;
import java.lang.reflect.Proxy;
import java.util.ArrayList;
import java.util.List;

// The Java x2read: it takes the C++ x2read's command line and does what that
// x2read does with it, so a test may run either.  It reads one or more streams,
// each over a range of its own, and prints one line per message: the data of an
// x2.RawMsg, and the raw bytes of any other payload.  It carries the options
// below and refuses any other.
//
//   java/bin/x2read [-gw:<gateways>] <stream>[@<range>]... [-format:human|none] [-report] [-progress:SEC] [-q]
//                   [-conn_max_retry:N] [-conn_backoff:SEC] [-conn_timeout:SEC] [-token:TOKEN] [-user:USER]
//                   [-r] [-env:ENV] [-schema:none|lazy] [-field:PATH] [-watch:0]
//
// -conn_max_retry, -conn_backoff and -conn_timeout set the client's retry
// budget, the least time between two dials of one gateway, and the time a dial
// has to answer, for the first dial as for a later outage.  The tool prints the
// lines of the C++ x2read about its connection, and -q silences the ones that
// lib_x2cli silences (X2tool.ConnLog).  -format:none prints no message and
// turns on -q, as in the C++ x2read.
//
// -field prints the field at PATH of each message in place of the message, as
// a lib_x2cli.Fieldval row.  -schema:lazy loads the layout of each app message
// the read meets from /sys/schema, and holds its record back until the layout
// arrives, so a field of an app message reads by its layout (x2.Schema).  A
// field of a JSON or Avro body reads as unparsed.
//
// A range takes every form of a position range that the x2read README defines,
// eof-relative ones included, and a bare stream name reads as "..".
// port.lib_x2prot, the Java port of the lib_x2prot functions that the C++
// x2read calls, splits each address and parses and resolves its range.  The
// tool refuses an address with a key part, which the C++ x2read reads.  Each
// range resolves against the eof that its own open answers.  The lines of several
// streams interleave as their records arrive, and no line names its stream, as
// in the C++ x2read.  The run ends once every read has reached the end of its
// range, so a read that follows the tail keeps it going.
//
// The tool prints the C++ x2read's report.x2read line with the same fields in
// the same order.  It counts the messages read (tot_msgs) and their bytes,
// headers included (tot_bytes), over every stream, and its stream field joins
// the streams as the command line names them with commas.  -progress prints the
// line as the loop starts and every SEC seconds after, with the rates since the
// last line.  -report or -progress prints it once more when the run ends,
// however it ends, with the rates over the whole run.  SIGTERM and SIGUSR1 end
// the run, as they end the C++ x2read, so a caller that bounds a read with
// timeout reads its count from that line.  The tool runs on the loop (x2.Loop),
// and each handler of Read stands for a handler of the C++ x2read
// (cpp/x2read/x2read.cpp).
public final class X2read {
    private X2read() {
    }

    // One stream the command line names: its text, range included, the stream,
    // the range, its open's request id once the open went out, whether an
    // answer came and the open ended, and the gateway's refusal under the
    // open's id: of the open before an answer, or of a read reopen after one.
    static final class Spec {
        final String text;
        final String name;
        final x2.Msgrange rng;
        long open = -1;
        boolean opened;
        boolean ended;
        Event.GwError openError;

        Spec(String text, String name, x2.Msgrange rng) {
            this.text = text;
            this.name = name;
            this.rng = rng;
        }
    }

    // The read of one stream that an open answered, as the C++ x2read keeps it
    // in an FFetch: the stream whose open answered it, its id, the range
    // [BEG, STOP) resolved against the answer, a STOP of TAIL following the
    // tail, and its fetch's request id once the fetch went out.  LIVE says the
    // range reaches past the eof at the open, so each message prints as it
    // comes, and DONE that the range is read.
    static final class Fetch {
        final Spec spec;
        final long sid;
        long beg;
        long stop;
        boolean live;
        long rid = -1;
        boolean done;

        Fetch(Spec spec, long sid) {
            this.spec = spec;
            this.sid = sid;
        }
    }

    // The read of every stream the command line names, whose handlers stand for
    // the C++ x2read's.  It opens every stream on the first login, fetches the
    // ranges an open's answers resolved once that open ends, prints each message
    // the fetches deliver, and leaves once every range is read.
    static final class Read implements Handler {
        private final List<Spec> specs;
        private final List<Fetch> fetches = new ArrayList<>();
        private final String gw;
        private final boolean print;
        private final PrintStream out;
        private final X2tool.ConnLog log;
        // The proc id of the client's request ids, as the report names it.
        private final String id;
        // When the run started, in System.nanoTime, and what the last report
        // counted: when it printed, the messages read by then and their bytes.
        private final long start = System.nanoTime();
        private long lastAt = start;
        private long lastMsg;
        private long lastByte;
        // The opens went out.
        private boolean asked;
        // The messages read, and their bytes, headers included.
        private long nmsg;
        private long nbyte;
        // The run is over, and the tool leaves.
        private boolean done;
        // -field: the path printed in place of each message, or "".
        String field = "";
        // The schema loader; -schema:lazy hands it every event.
        final Schema schema = new Schema();
        boolean lazy;

        // The read of SPECS through the gateways GW, whose requests carry the
        // proc id PROCID.  PRINT prints each message to OUT, and LOG is the
        // connection's log.
        Read(List<Spec> specs, String gw, long procId, boolean print, PrintStream out, X2tool.ConnLog log) {
            this.specs = specs;
            this.gw = gw;
            this.id = X2tool.procIdText(procId);
            this.print = print;
            this.out = out;
            this.log = log;
        }

        // Print the report.x2read line and flush OUT, as the C++ x2read's
        // ProgressReport prints it: the messages read and their bytes, their
        // rates since the last report, the seconds since the run started, the
        // time, the logins, and the connections lost.  The line names the read
        // as the C++ line does: by the proc id of its requests, its streams as
        // the command line names them, joined by commas, and the gateways the
        // loop dials.
        void progressReport() {
            long now = System.nanoTime();
            double dt = Math.max(1e-10, (now - lastAt) / 1e9);
            List<String> texts = new ArrayList<>();
            for (Spec sp : specs) {
                texts.add(sp.text);
            }
            out.print("report.x2read" + X2tool.keyval("id", id) + X2tool.keyval("stream", String.join(",", texts)) + X2tool.keyval("gw", gw)
                + X2tool.keyval("msg_sec", algo_lib.doubleText((nmsg - lastMsg) / dt))
                + X2tool.keyval("mb_sec", algo_lib.doubleText((nbyte - lastByte) / dt / 1e6))
                + X2tool.keyval("tot_bytes", nbyte) + X2tool.keyval("tot_msgs", nmsg)
                + X2tool.keyval("elapsed", algo_lib.doubleText((now - start) / 1e9))
                + X2tool.keyval("time", X2tool.unTime(Instant.now()))
                + X2tool.keyval("n_connect", log.logins()) + X2tool.keyval("n_disconnect", log.drops()) + "\n");
            out.flush();
            lastAt = now;
            lastMsg = nmsg;
            lastByte = nbyte;
        }

        // Print the report that ends the run, as the C++ x2read prints it once
        // its main loop ends: its rates run over the whole run.
        void finalReport() {
            lastAt = start;
            lastMsg = 0;
            lastByte = 0;
            progressReport();
        }

        // Take the event EV of the client.  Under -schema:lazy the loader takes
        // it first, and hands on the events to act on, holding a record back
        // until the layouts it needs arrive, as lib_x2cli's loader parks one.
        @Override
        public void event(Client c, Event ev) {
            for (Event e : lazy ? schema.handle(c, ev) : List.of(ev)) {
                take(c, e);
            }
        }

        // Act on the event EV, as the C++ x2read's handlers act on the
        // messages lib_x2cli hands them.
        private void take(Client c, Event ev) {
            if (done) {
                return;
            }
            if (ev instanceof Event.AuthOk && !asked) {
                authOk(c);
            } else if (ev instanceof Event.Opened o && openOf(o.rid()) != null) {
                opened(openOf(o.rid()), o);
            } else if (ev instanceof Event.GwError g && specOf(g.rid()) != null) {
                specOf(g.rid()).openError = g;
            } else if (ev instanceof Event.OpenEnd e && openOf(e.rid()) != null) {
                openEnd(c, openOf(e.rid()));
            } else if (ev instanceof Event.Records r && fetchOf(r.rid()) != null) {
                records(c, fetchOf(r.rid()), r);
            } else if (ev instanceof Event.Gap g && fetchOf(g.rid()) != null) {
                Fetch f = fetchOf(g.rid());
                if (f.stop != Client.TAIL && Long.compareUnsigned(g.end(), f.stop) >= 0) {
                    f.done = true;
                    doneMaybe(c);
                }
            } else if (ev instanceof Event.FetchEnd e && fetchOf(e.rid()) != null) {
                fetchEnd(c, fetchOf(e.rid()), e);
            } else if (ev instanceof Event.GwError g && fetchOf(g.rid()) != null) {
                log.fail(c, new X2Exception(X2Exception.Kind.REFUSED, "read " + fetchOf(g.rid()).spec.name + ": " + gwText(g), g));
            } else if (ev instanceof Event.Closed cl && cl.reason() == x2.Closereason.preempted && fetches.stream().anyMatch(f -> f.sid == cl.sid())) {
                log.fail(c, new X2Exception(X2Exception.Kind.CLOSED, "stream " + X2tool.streamIdText(cl.sid()) + " closed, reason " + cl.reason(), cl));
            }
        }

        // The stream whose open has request id RID and has not ended, or null.
        private Spec openOf(long rid) {
            Spec ret = specOf(rid);
            return ret != null && !ret.ended ? ret : null;
        }

        // The stream whose open has request id RID, or null.
        private Spec specOf(long rid) {
            Spec ret = null;
            for (Spec sp : specs) {
                ret = ret == null && sp.open == rid ? sp : ret;
            }
            return ret;
        }

        // The read whose fetch has request id RID, or null.
        private Fetch fetchOf(long rid) {
            Fetch ret = null;
            for (Fetch f : fetches) {
                ret = ret == null && f.rid == rid ? f : ret;
            }
            return ret;
        }

        // h_auth_ok and SendOpenStream: open every stream for reading on the
        // first login, one open per stream the command line names.  The x2cli
        // library opens each stream again after a lost connection, and reads
        // on from where its fetch got to.
        private void authOk(Client c) {
            asked = true;
            for (Spec sp : specs) {
                sp.open = c.newId();
                x2.Refusal r = c.open(sp.open, sp.name, x2.Openmode.read, 'A');
                if (r != null) {
                    log.fail(c, new X2Exception(X2Exception.Kind.REFUSED, "open " + sp.name + ": refused, why "
                        + x2.Refusal.why_print(r.why)));
                    return;
                }
            }
        }

        // In_GUOpenStreamResponseMsg and OpenAnswer: an answer to the open of
        // SP resolves its range against where the answer says a reader starts
        // and the stream's eof, and the stream it names gets a read.  A read
        // that the stream already has, of another stream on the command line
        // or of the same open sent again after a lost connection, takes the new
        // end while its fetch has not gone out.
        private void opened(Spec sp, Event.Opened o) {
            sp.opened = true;
            lib_x2prot.ResolvedRange range = lib_x2prot.msgrangeResolve(sp.rng, o.eof(), o.beg());
            Fetch f = null;
            for (Fetch g : fetches) {
                f = f == null && g.sid == o.sid() ? g : f;
            }
            if (f == null) {
                f = new Fetch(sp, o.sid());
                f.beg = range.begSeq();
                fetches.add(f);
            }
            if (f.rid == -1) {
                // a range that follows the tail ends at TAIL
                f.stop = sp.rng.follow ? Client.TAIL : range.endSeq();
                f.live = Long.compareUnsigned(f.stop, o.eof()) > 0;
            }
        }

        // In_GUEndRequestMsg of an open, and IssueHeldWork: every read whose
        // fetch has not gone out fetches its range, and a read whose range is
        // empty is done.  An open that answered no stream ends the run.
        private void openEnd(Client c, Spec sp) {
            sp.ended = true;
            if (!sp.opened) {
                log.fail(c, new X2Exception(X2Exception.Kind.REFUSED, "open " + sp.name + ": "
                    + (sp.openError != null ? gwText(sp.openError) : "no stream answered"), sp.openError));
                return;
            }
            x2.FetchFlags flags = new x2.FetchFlags();
            flags.set_acklevel(1);
            for (Fetch f : fetches) {
                if (f.rid != -1 || f.done) {
                    continue;
                }
                if (f.stop != Client.TAIL && Long.compareUnsigned(f.beg, f.stop) >= 0) {
                    f.done = true;
                    continue;
                }
                f.rid = c.newId();
                x2.Refusal r = c.fetch(f.rid, f.sid, f.beg, f.stop, flags.value);
                if (r != null) {
                    log.fail(c, new X2Exception(X2Exception.Kind.REFUSED, "read " + f.spec.name + ": refused, why "
                        + x2.Refusal.why_print(r.why)));
                    return;
                }
            }
            doneMaybe(c);
        }

        // In_Txnmsg: print each message of read F's record from its skip on, up
        // to the end of the range: the data of an x2.RawMsg, and any other
        // message whole.  The message at the end of the range finishes the read.
        private void records(Client c, Fetch f, Event.Records r) {
            for (Message m : r.messages(f.sid)) {
                boolean in = !f.done && (f.stop == Client.TAIL || Long.compareUnsigned(m.seq, f.stop) < 0);
                if (in) {
                    nmsg++;
                    nbyte += m.payload.length;
                    if (print && !field.isEmpty()) {
                        out.print(Schema.fieldvalText(schema.field(c, m.payload, field, lib_x2cli.Fieldkind.any)) + "\n");
                    } else if (print) {
                        byte[] data = m.data();
                        out.write(data, 0, data.length);
                        out.write('\n');
                    }
                }
                if (in && f.stop != Client.TAIL && Long.compareUnsigned(m.seq + 1, f.stop) >= 0) {
                    f.done = true;
                }
            }
            if (f.live) {
                out.flush();
            }
            doneMaybe(c);
        }

        // In_GUEndRequestMsg of read F's fetch: retcode 0 finishes the read,
        // and any other ends the run early, which the tool reports with the
        // reason the gateway gave, under the open or the fetch.
        private void fetchEnd(Client c, Fetch f, Event.FetchEnd e) {
            if (e.retcode() == 0) {
                f.done = true;
                doneMaybe(c);
            } else {
                String why = f.spec.openError != null ? gwText(f.spec.openError) : e.text();
                log.fail(c, new X2Exception(X2Exception.Kind.CLOSED, "read " + f.spec.name + " ended early: " + why));
            }
        }

        // AllDoneQ: leave once every open has ended and every read is done.
        private void doneMaybe(Client c) {
            boolean all = true;
            for (Spec sp : specs) {
                all = all && sp.ended;
            }
            for (Fetch f : fetches) {
                all = all && f.done;
            }
            if (all) {
                finish(c);
            }
        }

        // The run is over: leave, once.
        void finish(Client c) {
            if (!done) {
                done = true;
                out.flush();
                log.leave(c);
            }
        }

        // The text of the gateway's refusal G.
        private static String gwText(Event.GwError g) {
            return "gateway reason " + g.reason() + ": " + g.text();
        }
    }

    // The signals that end a read, as they end the C++ x2read.
    static final List<String> STOP_SIGNALS = List.of("TERM", "USR1");

    // Make HANDLER, a sun.misc.SignalHandler, the handler of the signal NAME,
    // and return the handler it replaced, or null when the JVM keeps the signal
    // for itself.  The JDK exports sun.misc.Signal from jdk.unsupported for a
    // program to take a signal, and reflection reaches it, since javac warns at
    // every build about a class of sun.misc that the source names.
    static Object handleSignal(String name, Object handler) {
        Object ret = null;
        try {
            Class<?> sig = Class.forName("sun.misc.Signal");
            Class<?> type = Class.forName("sun.misc.SignalHandler");
            ret = sig.getMethod("handle", sig, type).invoke(null, sig.getConstructor(String.class).newInstance(name), handler);
        } catch (ReflectiveOperationException | IllegalArgumentException e) {
            // the JVM keeps the signal, or lacks sun.misc.Signal
        }
        return ret;
    }

    // A sun.misc.SignalHandler that runs ACTION, or null when the JVM lacks
    // sun.misc.Signal.
    static Object signalHandler(Runnable action) {
        Object ret = null;
        try {
            Class<?> type = Class.forName("sun.misc.SignalHandler");
            ret = Proxy.newProxyInstance(type.getClassLoader(), new Class<?>[] {type}, (proxy, method, args) -> switch (method.getName()) {
                case "handle" -> {
                    action.run();
                    yield null;
                }
                case "hashCode" -> System.identityHashCode(proxy);
                case "equals" -> proxy == args[0];
                default -> "x2read.stop";
            });
        } catch (ClassNotFoundException e) {
            // the JVM lacks sun.misc.Signal
        }
        return ret;
    }

    // Put an item on the queue Q every EVERY, until the thread is interrupted:
    // the clock of the progress reports.  The thread that runs it touches the
    // queue alone.
    static void ticks(Input.Queue<Boolean> q, Duration every) {
        try {
            while (!Thread.currentThread().isInterrupted()) {
                Thread.sleep(every.toMillis(), every.toNanosPart() % 1_000_000);
                q.put(Boolean.TRUE);
            }
        } catch (InterruptedException e) {
            // the run ended
        }
    }

    // Read the command line, the stream and the range, and print what it read
    // to OUT.  Under -progress the first report prints before the loop starts,
    // as the C++ x2read's recurring timer first runs at once, and a queue of the
    // loop prints the rest, fed at the interval by a thread of its own.  The
    // final report prints once the loop returns, as the C++ x2read prints it
    // after its main loop.
    public static void run(String[] args, PrintStream out) throws Exception {
        X2tool.Cmdline cmd = X2tool.parse(args, "gw", "stream", "format", "report", "progress", "q", "conn_max_retry",
            "conn_backoff", "conn_timeout", "token", "schema", "field", "watch", "user", "r", "env");
        // amc writes an enum option even at its default, so these come with
        // every command line a test builds; only their defaults are carried out
        String schemaMode = cmd.str("schema", "none");
        if (!schemaMode.equals("none") && !schemaMode.equals("lazy")) {
            throw new X2tool.ToolError("-schema:" + cmd.str("schema", "") + " is not supported");
        }
        if (!cmd.str("watch", "").isEmpty() && !cmd.str("watch", "").equals("0")) {
            throw new X2tool.ToolError("-watch:" + cmd.str("watch", "") + " is not supported");
        }
        List<String> streams = new ArrayList<>(cmd.list("stream"));
        streams.addAll(cmd.pos);
        if (streams.isEmpty()) {
            throw new X2tool.ToolError("no stream to read");
        }
        String fmt = cmd.str("format", "human");
        if (!fmt.equals("human") && !fmt.equals("none")) {
            throw new X2tool.ToolError("-format:" + fmt + " is not supported");
        }
        boolean report = cmd.bool("report");
        Duration progress = cmd.seconds("progress", 0.0);
        List<Spec> specs = new ArrayList<>();
        for (String text : streams) {
            lib_x2prot.KeyAddr addr = lib_x2prot.splitKeyAddr(text);
            if (!addr.ok()) {
                throw new X2tool.ToolError("bad key address " + text);
            }
            if (addr.keyspec().keyed) {
                throw new X2tool.ToolError("key address " + text + ": read it with the C++ x2read");
            }
            // no range reads from where the open says to start, and follows
            // the tail, as in the C++ x2read
            x2.Msgrange rng = new x2.Msgrange();
            rng.beg.symbol = x2.Seqexpr.symbol_open;
            rng.follow = true;
            rng.end.symbol = x2.Seqexpr.symbol_inf;
            if (!addr.range().isEmpty()) {
                lib_x2prot.ParsedMsgrange parsed = lib_x2prot.msgrangeParseStr(addr.range());
                if (!parsed.ok()) {
                    throw new X2tool.ToolError("bad range " + addr.range());
                }
                rng = parsed.out();
            }
            specs.add(new Spec(text, addr.name(), rng));
        }
        Options opts = X2tool.options(cmd, "x2read", "random");
        // the C++ x2read prints no text beside output that is not text
        X2tool.ConnLog log = new X2tool.ConnLog("x2read", cmd.bool("q") || fmt.equals("none"));
        // the C++ x2read names the gateways it resolved, as it dials them
        Read read = new Read(specs, opts.gw, opts.procId, !fmt.equals("none"), out, log);
        read.field = cmd.str("field", "");
        read.lazy = schemaMode.equals("lazy");
        // SIGTERM and SIGUSR1 put an item on a queue of the loop, and the run
        // leaves when the loop takes it, as the C++ x2read's handler asks its
        // main loop to end
        Input.Queue<Boolean> stop = Input.queue((c, sig) -> read.finish(c));
        List<Input> inputs = new ArrayList<>(List.of(stop));
        Object handler = signalHandler(() -> stop.put(Boolean.TRUE));
        List<Object> saved = new ArrayList<>();
        for (String name : STOP_SIGNALS) {
            saved.add(handler != null ? handleSignal(name, handler) : null);
        }
        Thread clock = null;
        if (!progress.isZero()) {
            read.progressReport();
            Input.Queue<Boolean> q = Input.queue((c, tick) -> read.progressReport());
            clock = new Thread(() -> ticks(q, progress), "x2read-progress");
            clock.setDaemon(true);
            clock.start();
            inputs.add(q);
        }
        try {
            log.run(opts, read, inputs.toArray(new Input[0]));
        } finally {
            for (int i = 0; i < STOP_SIGNALS.size(); i++) {
                if (saved.get(i) != null) {
                    handleSignal(STOP_SIGNALS.get(i), saved.get(i));
                }
            }
            if (clock != null) {
                clock.interrupt();
            }
            if (report || !progress.isZero()) {
                read.finalReport();
            }
            out.flush();
        }
    }

    public static void main(String[] args) {
        PrintStream out = new PrintStream(new BufferedOutputStream(new FileOutputStream(FileDescriptor.out), 1 << 16), false);
        X2tool.main("x2read", () -> run(args, out));
    }
}
