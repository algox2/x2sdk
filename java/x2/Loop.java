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
// Source: java/x2/Loop.java
//

package x2;

import gen.Encode;
import gen.x2;
import x2.x2cli.X2cli;

import java.io.IOException;
import java.net.InetSocketAddress;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.channels.SelectionKey;
import java.nio.channels.Selector;
import java.nio.channels.SocketChannel;
import java.nio.charset.StandardCharsets;
import java.util.ArrayDeque;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;
import java.util.concurrent.atomic.AtomicBoolean;

// The Java client's event loop.  Loop.run runs the x2cli library and the app
// on the calling thread: the thread waits for the next input, which is bytes
// from the gateway, the clock's tick, or an item of an Input the app passed,
// and handles each one to completion before it takes the next.  The x2cli
// library answers each input with its outputs, in order: a frame goes to the
// connection's send buffer, an order to dial or to hang up is carried out, and
// an event goes to the app's Handler.  The handler and the input functions make
// their requests through the Client, so the app and the library act in one
// order, which is the order the loop took its inputs in.
//
//   Loop.run(new Options("127.0.0.1:12001"), (c, ev) -> {
//       if (ev instanceof Event.AuthOk) {
//           c.open(1, "/public/demo", x2.Openmode.read, 'A');
//       } else if (ev instanceof Event.Opened o) {
//           c.fetch(2, o.sid(), 0, o.eof(), 1);
//       } else if (ev instanceof Event.Records r) {
//           ...
//       } else if (ev instanceof Event.FetchEnd) {
//           c.leave();
//       }
//   });
//
// The loop owns the transport, the clock and the inputs.  It dials TCP with
// non-blocking channels, frames what the gateway sends, and writes what the
// x2cli library sends without waiting.  It takes no input while it holds more
// than Options.sendQueue bytes the connection has not taken.  A Lines input
// reads its stream on a thread of its own, and a Queue takes items from any
// thread; both only move items to the loop.  The loop keeps no protocol state.
public final class Loop {
    // The largest frame the loop takes from the gateway.
    static final int FRAME_MAX = 100 << 20;
    // The size of a buffer that small frames for the gateway are packed into.
    private static final int CHUNK = 1 << 16;
    // The most buffers that one write to the connection takes.
    private static final int GATHER = 64;
    // The socket's error text for a dial that the x2cli library hung up for
    // its deadline, as lib_x2cli prints it (strerror of ETIMEDOUT).
    private static final String TIMED_OUT = "Connection timed out";
    // The most input items the loop takes between two looks at the gateway.
    private static final int INPUT_BUDGET = 256;

    final Options opts;
    private final Handler handler;
    private final Input[] inputs;
    final X2cli cli;
    private final Client client;
    final Thread thread;
    // The gateways to dial, and each as Options.gw names it, by the index of
    // the dial.
    private final List<InetSocketAddress> addrs = new ArrayList<>();
    private final List<String> gws = new ArrayList<>();
    private final long nanoBase = System.nanoTime();
    private final long epochBase = System.currentTimeMillis() * 1_000_000L;
    private final long tickNs;
    private volatile Selector selector;
    private final AtomicBoolean woken = new AtomicBoolean();

    // The channel of the dial in flight or of the connection, and whether it
    // connected.
    private SocketChannel ch;
    private SelectionKey key;
    private boolean connected;
    // The gateway dialed last, an index into addrs.
    private int lastGw = -1;
    // The last failure of a dial or a connection, which the events of the
    // transport carry: the gateway, the socket's error text, and whether it
    // was a dial that did not come up, which a dial that comes up clears.
    private String failAddr = "";
    private String failError = "";
    private boolean dialFailed;
    // The frames for the gateway that the connection has not taken: whole
    // buffers in order, then the chunk that small frames are packed into,
    // whose first chunkSent bytes the connection took, and their bytes.
    private final ArrayDeque<ByteBuffer> sendq = new ArrayDeque<>();
    private byte[] chunk = new byte[CHUNK];
    private int nchunk;
    private int chunkSent;
    private long unsent;
    // The buffers of one write to the connection, kept from write to write.
    private final ByteBuffer[] gather = new ByteBuffer[GATHER];
    // The bytes read from the connection and not yet framed, in write mode.
    private ByteBuffer inbuf = ByteBuffer.allocate(CHUNK * 4).order(ByteOrder.LITTLE_ENDIAN);
    // The app holds the gateway's input (Client.readPause).
    boolean readPaused;
    // Taking the x2cli library's outputs, which a nested call leaves to the
    // outer one.
    private boolean draining;
    // A connection logged in, and the x2cli library ended, with this event.
    private boolean authed;
    private boolean ended;
    private Event.Ended endEvent;
    // The app's failure (Client.fail).
    Exception failure;

    private Loop(Options opts, Handler handler, Input[] inputs) {
        this.opts = opts;
        this.handler = handler;
        this.inputs = inputs.clone();
        this.thread = Thread.currentThread();
        this.tickNs = Math.max(1_000_000L, opts.tick.toNanos());
        for (String one : opts.gw.split(",")) {
            addrs.add(parseAddr(one.trim()));
            gws.add(one.trim());
        }
        X2cli.Config cfg = new X2cli.Config();
        cfg.procId = opts.procId;
        cfg.ngw = addrs.size();
        cfg.hb = opts.heartbeat;
        cfg.hbtimeout = opts.hbtimeout;
        cfg.pubcredit = opts.pubcredit;
        cfg.connMaxRetry = Math.max(0, Math.min(opts.connMaxRetry, 0xffffffffL));
        cfg.connBackoff = opts.connBackoff.toNanos();
        cfg.connTimeout = opts.connTimeout.toNanos();
        cfg.fsid = opts.fsidBytes();
        cfg.token = opts.token.getBytes(StandardCharsets.UTF_8);
        cfg.env = opts.env;
        this.cli = new X2cli(cfg);
        this.client = new Client(this);
    }

    // Run the x2cli library with OPTS on this thread, handing each event to
    // HANDLER and each item of INPUTS to its function, until the library ends.
    // The library starts at once and dials the first gateway, and the app makes
    // its first requests from the handler, such as the opens on the first
    // AuthOk.  Return when the app left (Client.leave).  Throw the exception
    // the app passed to Client.fail, or one that a handler or an input function
    // threw, or an X2Exception for an x2cli library that ended for any other
    // reason: CLOSED once the retry budget is spent, REFUSED for a refused
    // login, PROTOCOL for a gateway the library will not talk to.  Throw
    // IllegalArgumentException for a gateway list that does not parse.
    public static void run(Options opts, Handler handler, Input... inputs) throws Exception {
        new Loop(opts, handler, inputs).loop();
    }

    // The host:port A as an unresolved address.  An empty host is this host,
    // as lib_x2cli dials it.
    private static InetSocketAddress parseAddr(String a) {
        int colon = a.lastIndexOf(':');
        int port = -1;
        try {
            port = colon < 0 ? -1 : Integer.parseInt(a.substring(colon + 1));
        } catch (NumberFormatException e) {
            port = -1;
        }
        if (port < 0 || port > 0xffff) {
            throw new IllegalArgumentException("x2: gateway address " + a + " is not host:port");
        }
        String host = colon == 0 ? "127.0.0.1" : a.substring(0, colon);
        return InetSocketAddress.createUnresolved(host, port);
    }

    // U, an unresolved host:port, resolved to its first IPv4 address, as
    // lib_x2cli resolves a gateway address: a loopback name (localhost) reaches
    // 127.0.0.1, the address the instance judge took for the instance's
    // gateway, never an [::1] socket another account may bind.
    private static InetSocketAddress ipv4Addr(InetSocketAddress u) throws IOException {
        java.net.InetAddress found = null;
        try {
            for (java.net.InetAddress a : java.net.InetAddress.getAllByName(u.getHostString())) {
                if (found == null && a instanceof java.net.Inet4Address) {
                    found = a;
                }
            }
        } catch (java.net.UnknownHostException e) {
            found = null;
        }
        if (found == null) {
            throw new IOException("unknown host " + u.getHostString());
        }
        return new InetSocketAddress(found, u.getPort());
    }

    // The x2cli library's clock: nanoseconds since the epoch, moving with the
    // monotonic clock.
    private long now() {
        return epochBase + (System.nanoTime() - nanoBase);
    }

    // Wake the loop from its wait, for an item put on an input, from any
    // thread.  Of the wakes between two waits, the first alone wakes the
    // selector.
    void wake() {
        Selector s = selector;
        if (s != null && woken.compareAndSet(false, true)) {
            s.wakeup();
        }
    }

    // Wait for the next input and handle it, until the x2cli library ends.
    private void loop() throws Exception {
        selector = Selector.open();
        try {
            for (Input in : inputs) {
                in.start(this);
            }
            cli.tick(now());
            cli.start();
            drain();
            long nextTick = System.nanoTime() + tickNs;
            while (!ended) {
                woken.set(false);
                long wait = nextTick - System.nanoTime();
                if (wait <= 0 || framesReadyQ() || inputReadyQ()) {
                    selector.selectNow();
                } else {
                    selector.select(Math.max(1, wait / 1_000_000L));
                }
                handleKeys();
                drain();
                if (!ended && System.nanoTime() - nextTick >= 0) {
                    nextTick = System.nanoTime() + tickNs;
                    cli.tick(now());
                    drain();
                }
                readFrames();
                drain();
                takeInputs();
                writeOut();
                drain();
                interest();
            }
        } finally {
            for (Input in : inputs) {
                in.stop();
            }
            close();
            selector.close();
        }
        if (failure != null) {
            throw failure;
        }
        if (endEvent.reason() != x2.Reason.Success) {
            throw endedError(endEvent);
        }
    }

    // The error for an x2cli library that ended with EV.
    private X2Exception endedError(Event.Ended ev) {
        X2Exception ret;
        switch (ev.reason()) {
        case x2.Reason.Gateway_unreachable:
            ret = authed ? new X2Exception(X2Exception.Kind.CLOSED, "connection lost and every dial failed", ev)
                : new X2Exception(X2Exception.Kind.CLOSED, "no gateway of " + opts.gw + " could be reached", ev);
            break;
        case x2.Reason.Bad_signature:
            ret = new X2Exception(X2Exception.Kind.PROTOCOL, "the gateway refuses this client's protocol version or signature", ev);
            break;
        case x2.Reason.Unauthorized:
            ret = new X2Exception(X2Exception.Kind.REFUSED, "login refused", ev);
            break;
        case x2.Reason.Protocol_error:
            ret = new X2Exception(X2Exception.Kind.PROTOCOL, "gateway broke the protocol", ev);
            break;
        case x2.Reason.Bad_filesystem:
            ret = new X2Exception(X2Exception.Kind.PROTOCOL, "gateway names another filesystem", ev);
            break;
        default:
            ret = new X2Exception(X2Exception.Kind.CLOSED, "client closed", ev);
            break;
        }
        return ret;
    }

    // ---------------------------------------------------------------------
    // The x2cli library's outputs.

    // Take every output of the x2cli library, in order: a frame goes to the
    // send buffer, Dial dials the next gateway, Hangup closes the channel, and
    // an event goes to the handler.  A request the handler makes queues more
    // outputs, which this call takes in turn.  A drain that runs already takes
    // them, so a nested call returns at once.
    private void drain() {
        if (!draining) {
            draining = true;
            try {
                for (X2cli.Output o = cli.poll(); o != null; o = cli.poll()) {
                    if (o instanceof X2cli.Frame f) {
                        queueOut(f.bytes());
                    } else if (o instanceof X2cli.Dial) {
                        dial();
                    } else if (o instanceof X2cli.Hangup) {
                        hangup();
                    } else if (o instanceof X2cli.Event e) {
                        deliver(e.msg());
                    }
                }
            } finally {
                draining = false;
            }
        }
    }

    // Hand the UA message MSG to the handler as its Event.
    private void deliver(Encode msg) {
        Event ev = toEvent(msg);
        if (ev instanceof Event.AuthOk) {
            authed = true;
        } else if (ev instanceof Event.Ended e) {
            ended = true;
            endEvent = e;
        }
        if (ev != null) {
            handler.event(client, ev);
        }
    }

    // The event for MSG, a UA message of the x2cli library, with the facts of
    // the transport that the loop adds; null for a message that is no event.
    private Event toEvent(Encode msg) {
        Event ret = null;
        if (msg instanceof x2.UAAuthOkMsg m) {
            ret = new Event.AuthOk(text(m.user), text(m.clustername), m.acklevel, m.hbtimeout, gws.get(lastGw));
        } else if (msg instanceof x2.UAOpenedMsg m) {
            ret = new Event.Opened(rid(m.request_id), m.stream_id.value, m.eof, m.beg_seq, m.part_beg_seq, m.single, m.reopen, m.write,
                text(m.name));
        } else if (msg instanceof x2.UAOpenEndMsg m) {
            ret = new Event.OpenEnd(rid(m.request_id), m.retcode, text(m.text));
        } else if (msg instanceof x2.UARecordsMsg m) {
            ret = new Event.Records(rid(m.request_id), m.skip, m.txnmsg);
        } else if (msg instanceof x2.UAFetchEndMsg m) {
            ret = new Event.FetchEnd(rid(m.request_id), m.retcode, text(m.text));
        } else if (msg instanceof x2.UAGapMsg m) {
            ret = new Event.Gap(rid(m.request_id), m.stream_id.value, m.beg, m.end);
        } else if (msg instanceof x2.UASyncEndMsg m) {
            ret = new Event.SyncEnd(m.stream_id.value, m.eof, m.why, m.reason.value, text(m.text));
        } else if (msg instanceof x2.UAWriteEndMsg m) {
            ret = new Event.WriteEnd(rid(m.request_id), m.stream_id.value, m.why, m.closereason.value, m.reason.value, text(m.text));
        } else if (msg instanceof x2.UAClosedMsg m) {
            ret = new Event.Closed(m.stream_id.value, m.reason.value);
        } else if (msg instanceof x2.UAAckedMsg m) {
            ret = new Event.Acked(rid(m.request_id), m.stream_id.value, m.beg, m.end);
        } else if (msg instanceof x2.UARejectedMsg m) {
            ret = new Event.Rejected(rid(m.request_id), m.stream_id.value, m.beg, m.reason.value);
        } else if (msg instanceof x2.UAPubRoomMsg m) {
            ret = new Event.PubRoom(m.stream_id.value);
        } else if (msg instanceof x2.UAAppmsgMsg m) {
            ret = new Event.Appmsg(m.schema_id.value.value.clone(), m.local_type, m.cluster_type, text(m.error));
        } else if (msg instanceof x2.UAGwErrorMsg m) {
            ret = new Event.GwError(rid(m.request_id), m.stream_id.value, m.reason.value, text(m.text));
        } else if (msg instanceof x2.UAGwMsg m) {
            ret = new Event.GwMsg(m.msg);
        } else if (msg instanceof x2.UAUnreachableMsg m) {
            ret = new Event.Unreachable(m.why, failAddr, failError);
        } else if (msg instanceof x2.UADisconnectedMsg) {
            ret = new Event.Disconnected(failAddr, failError);
        } else if (msg instanceof x2.UAEndedMsg m) {
            String[] mismatch = cli.mismatch();
            ret = new Event.Ended(m.reason.value, dialFailed ? failAddr : "", dialFailed ? failError : "",
                mismatch != null ? mismatch[0] : "", mismatch != null ? mismatch[1] : "");
        }
        return ret;
    }

    // The value of request id ID, or NO_REQUEST for the default id.
    private static long rid(x2.RequestId id) {
        return id.proc_id.value == 0 ? Event.NO_REQUEST : id.value;
    }

    // The bytes B as UTF-8 text.
    private static String text(byte[] b) {
        return new String(b, StandardCharsets.UTF_8);
    }

    // ---------------------------------------------------------------------
    // The transport.

    // Dial the gateway after the one dialed last.  A dial that fails at once
    // is reported at once; one that connects later is reported when its
    // channel is ready (handleKeys).
    private void dial() {
        close();
        lastGw = (lastGw + 1) % addrs.size();
        InetSocketAddress u = addrs.get(lastGw);
        try {
            InetSocketAddress addr = ipv4Addr(u);
            ch = opts.dialer != null ? opts.dialer.dial(addr) : Options.dialTcp(addr);
            ch.configureBlocking(false);
            if (ch.isConnected() || !ch.isConnectionPending() && ch.connect(addr)) {
                connected();
            } else {
                key = ch.register(selector, SelectionKey.OP_CONNECT);
            }
        } catch (IOException | RuntimeException e) {
            dialFail(errText(e));
        }
    }

    // The channel of the dial in flight connected.
    private void connected() throws IOException {
        connected = true;
        dialFailed = false;
        key = ch.register(selector, SelectionKey.OP_READ);
        cli.dialed(true);
    }

    // The dial in flight failed with the socket's error text ERROR: close its
    // channel, and tell the x2cli library.
    private void dialFail(String error) {
        failed(error, true);
        close();
        cli.dialed(false);
    }

    // A dial or the connection to the gateway dialed last failed with the
    // socket's error text ERROR, as a dial that did not come up when DIAL is
    // set.  The events of the transport carry it.
    private void failed(String error, boolean dial) {
        failAddr = gws.get(lastGw);
        failError = error;
        dialFailed = dial;
    }

    // The socket's error text of E, as lib_x2cli prints a socket error: the
    // system's text, without the detail " (connect failed)" that some JDKs add.
    private static String errText(Exception e) {
        String msg = e.getMessage() != null ? e.getMessage() : e.toString();
        int detail = msg.indexOf(" (");
        return detail > 0 ? msg.substring(0, detail) : msg;
    }

    // Hangup: close the connection, after writing what it takes now, or the
    // dial in flight.  The x2cli library hangs a dial up at its deadline or
    // when the library ends, so the loop counts the dial as one that timed
    // out.
    private void hangup() {
        if (connected) {
            writeOut();
            failed("", false);
        } else if (ch != null) {
            failed(TIMED_OUT, true);
        }
        close();
    }

    // Close the channel, the dial's or the connection's, and drop what it had
    // not sent and what was not framed.  The x2cli library hears of it from
    // the caller.
    private void close() {
        if (ch != null) {
            try {
                ch.close();
            } catch (IOException e) {
                // closing is all we wanted
            }
        }
        ch = null;
        key = null;
        connected = false;
        sendq.clear();
        nchunk = 0;
        chunkSent = 0;
        unsent = 0;
        inbuf.clear();
    }

    // The connection ended under the loop with the socket's error text ERROR,
    // empty when the gateway closed it, or BAD when its bytes did not frame:
    // close it, and tell the x2cli library.  The caller takes the library's
    // outputs (drain), once the handler or input function it runs in, if any,
    // has returned.
    private void fault(boolean bad, String error) {
        failed(error, false);
        close();
        if (bad) {
            cli.badFrame();
        } else {
            cli.lost();
        }
    }

    // Act on the channel's readiness: finish a dial, read the connection, or
    // write to it.
    private void handleKeys() {
        for (SelectionKey k : selector.selectedKeys()) {
            if (k == key && k.isValid() && k.isConnectable()) {
                finishDial();
            } else if (k == key && k.isValid() && k.isReadable()) {
                readIn();
            }
            if (k == key && key != null && k.isValid() && k.isWritable()) {
                writeOut();
            }
        }
        selector.selectedKeys().clear();
    }

    // Finish the dial in flight, and report its outcome.
    private void finishDial() {
        try {
            if (ch.finishConnect()) {
                connected();
            }
        } catch (IOException e) {
            dialFail(errText(e));
        }
    }

    // Read what the connection holds into the input buffer, growing it to
    // hold the frame at its start.  The end of the connection, or an error,
    // is a lost connection.
    private void readIn() {
        try {
            if (!inbuf.hasRemaining()) {
                inbuf = grow(inbuf, inbuf.capacity() * 2);
            }
            if (ch.read(inbuf) < 0) {
                fault(false, "");
            }
        } catch (IOException e) {
            fault(false, errText(e));
        }
    }

    // A buffer of at least CAP bytes holding what BUF holds, in write mode.
    private static ByteBuffer grow(ByteBuffer buf, int cap) {
        ByteBuffer ret = ByteBuffer.allocate(cap).order(ByteOrder.LITTLE_ENDIAN);
        buf.flip();
        ret.put(buf);
        return ret;
    }

    // TRUE when the input buffer holds a whole frame at its start, or a header
    // there that the loop refuses, and the app does not hold the input.
    private boolean framesReadyQ() {
        return frameAtQ(0);
    }

    // TRUE when the input buffer holds a whole frame at offset OFF, or a header
    // there that the loop refuses, and the app does not hold the input.
    private boolean frameAtQ(int off) {
        boolean ret = false;
        if (connected && !readPaused && inbuf.position() - off >= 8) {
            long len = inbuf.getInt(off + 4) & 0xffffffffL;
            ret = len < 8 || len > FRAME_MAX || inbuf.position() - off >= len;
        }
        return ret;
    }

    // Hand each whole frame of the input buffer to the x2cli library, and its
    // outputs to where they go, one frame at a time, while the app does not
    // hold the input.  A length out of range, or a type in the x2cli library's
    // own range, which the library would take for one of its calls, is a bad
    // frame.  A frame that ends the connection, or holds the input, stops the
    // rest, which wait.  The frames taken leave the buffer at once, at the
    // end.
    private void readFrames() {
        SocketChannel at = ch;
        int off = 0;
        while (ch == at && frameAtQ(off) && !ended) {
            long type = inbuf.getInt(off) & 0xffffffffL;
            long len = inbuf.getInt(off + 4) & 0xffffffffL;
            if (len < 8 || len > FRAME_MAX || type >= 3200 && type < 3300) {
                fault(true, "");
            } else {
                byte[] f = Arrays.copyOfRange(inbuf.array(), off, off + (int)len);
                off += (int)len;
                if (opts.trace) {
                    trace("in", f);
                }
                cli.gateway(f);
            }
            drain();
        }
        // a connection that ended or changed took its buffer with it
        if (ch == at && off > 0) {
            inbuf.flip();
            inbuf.position(off);
            inbuf.compact();
        }
        if (ch == at && connected && inbuf.position() >= 8) {
            long len = inbuf.getInt(4) & 0xffffffffL;
            if (len > inbuf.capacity() && len <= FRAME_MAX) {
                inbuf = grow(inbuf, (int)len);
            }
        }
    }

    // ---------------------------------------------------------------------
    // The send buffer.

    // Queue frame F for the connection.  Small frames are packed into one
    // chunk.  A frame while no connection is up goes nowhere: the x2cli library
    // takes the connection as lost already.
    private void queueOut(byte[] f) {
        if (connected) {
            if (opts.trace) {
                trace("out", f);
            }
            if (f.length > CHUNK - nchunk) {
                sealChunk();
            }
            if (f.length >= CHUNK) {
                sendq.add(ByteBuffer.wrap(f));
            } else {
                System.arraycopy(f, 0, chunk, nchunk, f.length);
                nchunk += f.length;
            }
            unsent += f.length;
            if (unsent >= opts.sendQueue) {
                writeOut();
            }
        }
    }

    // Move what the connection has not taken of the chunk of small frames to
    // the send buffer, and start an empty chunk: a new one when the send
    // buffer holds part of the old one, and the old one again otherwise.
    private void sealChunk() {
        if (nchunk > chunkSent) {
            sendq.add(ByteBuffer.wrap(chunk, chunkSent, nchunk - chunkSent));
            chunk = new byte[CHUNK];
        }
        nchunk = 0;
        chunkSent = 0;
    }

    // Write what the send buffer holds, as far as the connection takes it now:
    // the whole buffers in order, then the chunk.  A chunk that the connection
    // took whole is packed again from its start.  A failed write is a lost
    // connection.
    private void writeOut() {
        try {
            long n = 1;
            while (connected && unsent > 0 && n > 0) {
                int nbuf = 0;
                for (ByteBuffer b : sendq) {
                    if (nbuf < GATHER) {
                        gather[nbuf++] = b;
                    }
                }
                ByteBuffer tail = null;
                if (nbuf == sendq.size() && nbuf < GATHER && nchunk > chunkSent) {
                    tail = ByteBuffer.wrap(chunk, chunkSent, nchunk - chunkSent);
                    gather[nbuf++] = tail;
                }
                n = ch.write(gather, 0, nbuf);
                unsent -= n;
                Arrays.fill(gather, 0, nbuf, null);
                while (!sendq.isEmpty() && !sendq.peek().hasRemaining()) {
                    sendq.poll();
                }
                if (tail != null) {
                    chunkSent = tail.position();
                }
                if (chunkSent == nchunk) {
                    nchunk = 0;
                    chunkSent = 0;
                }
            }
        } catch (IOException e) {
            fault(false, errText(e));
        }
    }

    // Ask the selector for what the channel waits on: a dial's connect, the
    // gateway's bytes unless the app holds the input, and room to write while
    // the send buffer holds bytes.
    private void interest() {
        if (key != null && key.isValid()) {
            int ops = !connected ? SelectionKey.OP_CONNECT
                : (readPaused ? 0 : SelectionKey.OP_READ) | (unsent > 0 ? SelectionKey.OP_WRITE : 0);
            if (key.interestOps() != ops) {
                key.interestOps(ops);
            }
        }
    }

    // ---------------------------------------------------------------------
    // The app's inputs.

    // TRUE when an input holds an item the loop may take now.
    private boolean inputReadyQ() {
        boolean ret = false;
        if (unsent <= opts.sendQueue) {
            for (Input in : inputs) {
                ret = ret || in.readyQ();
            }
        }
        return ret;
    }

    // Take the items of the inputs, one of each in turn, each to its function
    // and the outputs of its requests to where they go, up to INPUT_BUDGET
    // items and while the send buffer is within Options.sendQueue.
    private void takeInputs() {
        int budget = INPUT_BUDGET;
        boolean more = true;
        while (more && budget > 0) {
            more = false;
            for (Input in : inputs) {
                if (!ended && unsent <= opts.sendQueue && in.readyQ()) {
                    Object item = in.items.poll();
                    if (item != null) {
                        in.take(client, item);
                        drain();
                        more = true;
                        budget--;
                    }
                }
            }
        }
    }

    // Print the type, the length and the first bytes of frame F to stderr,
    // going DIR.
    private static void trace(String dir, byte[] f) {
        long type = (f[0] & 0xffL) | (f[1] & 0xffL) << 8 | (f[2] & 0xffL) << 16 | (f[3] & 0xffL) << 24;
        StringBuilder sb = new StringBuilder();
        sb.append("x2java ").append(dir).append(" type:").append(type).append(" len:").append(f.length).append(' ');
        for (int i = 8; i < Math.min(f.length, 40); i++) {
            sb.append(String.format("%02x", f[i]));
        }
        System.err.println(sb);
    }
}
