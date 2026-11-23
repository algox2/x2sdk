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
// Source: java/x2tool/X2write.java
//

package x2tool;

import gen.x2;
import x2.Client;
import x2.Event;
import x2.Handler;
import x2.Input;
import x2.Options;
import x2.X2Exception;

import java.io.FileInputStream;
import java.io.IOException;
import java.io.InputStream;
import java.util.ArrayDeque;
import java.util.ArrayList;
import java.util.Iterator;
import java.util.List;

// The Java x2write: it takes the C++ x2write's command line and does what that
// x2write does with it, so a test may run either.  It publishes each line of
// its input as one record on a stream, skipping an empty line, closes the
// stream at the end of the input, and exits once the gateway answers the
// close, which says every record was sequenced.  It carries the options below
// and refuses any other.
//
//   java/bin/x2write [-gw:<gateways>] [<stream>] [-mode:lane] [-payload:text] [-in_file:FILE]
//                    [-max_batch_size:N] [-printacks:N] [-q] [-conn_max_retry:N]
//                    [-conn_backoff:SEC] [-conn_timeout:SEC] [-token:TOKEN] [-user:USER] [-r] [-env:ENV]
//
// The stream defaults to /public/anon.  -max_batch_size is taken and changes
// only how lines are read, since the loop packs the records into its send
// buffer.  -conn_max_retry, -conn_backoff and -conn_timeout set the client's
// retry budget, the least time between two dials of one gateway, and the time
// a dial has to answer, for the first dial as for a later outage.
//
// The tool runs on the loop (x2.Loop), and each handler below stands for a
// handler of the C++ x2write (cpp/x2write/main.cpp).  The writer holds the
// stream in a lane role.  After a lost connection the x2cli library opens the
// stream again, and the reopen's Opened reports the stream's eof.  The writer
// judges it there, as the C++ x2write judges the open answer of a stream it
// already writes.  An eof below the seqno past the last record it published
// ends the tool with x2write.gap, since the records published into the outage
// reached no sequencer.  A lane eof counts every writer's records, so an eof at
// or past it may still hide records of this writer that were lost.  The writer
// then prints x2write.resume_unverified and publishes on from the eof.  The
// reader of the stream judges whether the stream is whole.  The writer
// publishes no record twice.
//
// A record the gateway refuses, and a close of the stream by the gateway, end
// the tool with the C++ x2write's line for it, also while it waits for input.
// A line keeps every byte but its newline, as the C++ x2write's does.  The
// tool prints the lines of the C++ x2write about its connection, and -q
// silences the ones that lib_x2cli silences (X2tool.ConnLog).
public final class X2write implements Handler {
    // The request id of the tool's open.
    static final long OPEN = 1;
    // The most records that one publish takes.
    static final int BATCH = 1024;

    // The stream the command line names, the input's lines, which wait until
    // the open ends, and the log of the connection.
    private final String stream;
    final Input in;
    private final X2tool.ConnLog log;
    // The open went out, and a stream answered it, with its id and its
    // resolved name; the open ended.
    private boolean openSent;
    private boolean opened;
    private long sid;
    private String name = "";
    private boolean openEnded;
    // The gateway's refusal of the open, which the open's end reports.
    private Event.GwError openError;
    // The seqno past the last record published.
    private long next;
    // The records read and not yet published, oldest first.
    private final ArrayDeque<byte[]> pending = new ArrayDeque<>();
    // The input ended, and the close of the stream went out.
    private boolean eof;
    private boolean closing;

    X2write(String stream, InputStream src, X2tool.ConnLog log) {
        this.stream = stream;
        this.in = Input.rawLines(src, this::line, this::end);
        this.in.pause(true);
        this.log = log;
    }

    // MsgCb and the hooks: hand the event EV to the handler of the C++
    // x2write that takes it.
    @Override
    public void event(Client c, Event ev) {
        if (ev instanceof Event.AuthOk) {
            authOk(c);
        } else if (ev instanceof Event.Opened o && o.rid() == OPEN) {
            opened(c, o);
        } else if (ev instanceof Event.GwError g && g.rid() == OPEN && !opened) {
            openError = g;
        } else if (ev instanceof Event.OpenEnd e && e.rid() == OPEN) {
            openEnd(c);
        } else if (ev instanceof Event.Rejected r) {
            rejected(c, r);
        } else if (ev instanceof Event.WriteEnd w && w.rid() == OPEN) {
            writeEnd(c, w);
        } else if (ev instanceof Event.Closed cl) {
            closed(c, cl);
        } else if (ev instanceof Event.PubRoom p && opened && p.sid() == sid) {
            publish(c);
        }
    }

    // h_auth_ok (AuthOkCb): open the stream in lane mode on the first login.
    // The x2cli library holds the open from then on and opens the stream again
    // after every lost connection, so only the first login opens.
    private void authOk(Client c) {
        if (!openSent) {
            openSent = true;
            x2.Refusal r = c.open(OPEN, stream, x2.Openmode.lane, 'A');
            if (r != null) {
                log.fail(c, new X2Exception(X2Exception.Kind.REFUSED, "open " + stream + ": refused, why "
                    + x2.Refusal.why_print(r.why)));
            }
        }
    }

    // In_GUOpenStreamResponseMsg: the first answer gives the stream and the
    // seqno to publish from, its eof.  A later answer of the same stream is a
    // reopen after a lost connection, which the writer judges: an eof below
    // NEXT ends the tool with x2write.gap, and any other eof prints
    // x2write.resume_unverified and moves NEXT to the eof, where the records
    // still to publish go.
    private void opened(Client c, Event.Opened o) {
        if (!opened) {
            opened = true;
            sid = o.sid();
            name = o.name();
            next = o.eof();
        } else if (o.sid() == sid && Long.compareUnsigned(o.eof(), next) < 0) {
            String held = Long.toUnsignedString(o.eof());
            String sent = Long.toUnsignedString(next);
            log.fail(c, new X2tool.Exit("x2write.gap" + X2tool.keyval("name", name) + X2tool.keyval("held", held)
                + X2tool.keyval("sent", sent) + X2tool.keyval("nrecord", Long.toUnsignedString(next - o.eof()))
                + X2tool.keyval("comment", "records published into the outage reached no sequencer")));
        } else if (o.sid() == sid) {
            System.err.println("x2write.resume_unverified" + X2tool.keyval("name", name)
                + X2tool.keyval("held", Long.toUnsignedString(o.eof())) + X2tool.keyval("sent", Long.toUnsignedString(next))
                + X2tool.keyval("comment", "a lane eof counts every writer, so this resume cannot confirm the stream is whole"));
            next = o.eof();
            publish(c);
        }
    }

    // In_GUEndRequestMsg: the open ended.  With a stream answered, the input
    // starts; with none, the tool ends with the gateway's refusal of the open.
    private void openEnd(Client c) {
        if (!opened && openError != null) {
            log.fail(c, new X2Exception(X2Exception.Kind.REFUSED, "open " + stream + ": gateway reason " + openError.reason()
                + ": " + openError.text(), openError));
        } else if (!opened) {
            log.fail(c, new X2Exception(X2Exception.Kind.REFUSED, "open " + stream + ": no stream answered"));
        } else {
            openEnded = true;
            in.pause(false);
        }
    }

    // In_GUAckMsg: the gateway refused a record, which ends the tool with
    // x2write.reject.  A duplicate is no refusal, as in the C++ x2write.
    private void rejected(Client c, Event.Rejected r) {
        if (r.rid() == Event.NO_REQUEST && r.sid() == sid && r.reason() != x2.Reason.Duplicate_seqno) {
            log.fail(c, new X2Exception(X2Exception.Kind.REFUSED, "record at seqno " + r.beg() + " refused, reason " + r.reason(), r));
        }
    }

    // In_GUCloseStreamMsg, for a close that is not the writer's: the gateway
    // closed the stream or refused the write reopen, which ends the tool with
    // x2write.stream_closed or x2write.gw_error.
    private void writeEnd(Client c, Event.WriteEnd w) {
        if (w.why() == x2.UAWriteEndMsg.why_closed) {
            log.fail(c, new X2Exception(X2Exception.Kind.CLOSED, "stream closed by the gateway, reason " + w.closereason(), w));
        } else {
            log.fail(c, new X2Exception(X2Exception.Kind.REFUSED, "gateway refused the writer's reopen, reason " + w.reason()
                + ": " + w.text(), w));
        }
    }

    // In_GUCloseStreamMsg, userreq: the gateway answered the writer's close
    // once every record before it was sequenced, and the tool is done.
    private void closed(Client c, Event.Closed cl) {
        if (closing && cl.sid() == sid && cl.reason() == x2.Closereason.userreq) {
            log.leave(c);
        }
    }

    // cd_fdin_read_Step: one line of the input, which goes out as a record at
    // NEXT.  An empty line is skipped.
    private void line(Client c, byte[] line) {
        if (line.length > 0) {
            pending.add(line);
            publish(c);
        }
    }

    // cd_fdin_eof_Step: the input ended.  A read error ends the tool; at the end
    // of file the stream closes once every record is published (CloseStreams).
    private void end(Client c, IOException err) {
        if (err != null) {
            log.fail(c, new X2tool.ToolError("input ended in error, so not all of it was published"));
        } else {
            eof = true;
            publish(c);
        }
    }

    // PubWrite: publish every pending record from NEXT on, BATCH records a
    // call.  A publish that pubcredit holds back, or that finds the stream open
    // on no connection, holds the input until PubRoom or the reopen's Opened
    // publishes the rest.  Once every record is published, the input flows
    // again, and after the end of the input the stream closes.
    private void publish(Client c) {
        boolean more = opened;
        while (more && !pending.isEmpty()) {
            List<byte[]> batch = new ArrayList<>();
            Iterator<byte[]> it = pending.iterator();
            while (it.hasNext() && batch.size() < BATCH) {
                batch.add(Client.raw(it.next()));
            }
            x2.Refusal r = c.publish(sid, next, batch.toArray(new byte[0][]));
            long nsent = r == null ? batch.size() : r.why == x2.Refusal.why_no_room ? r.seq - next : 0;
            for (long i = 0; i < nsent; i++) {
                pending.poll();
            }
            next += nsent;
            if (r != null && (r.why == x2.Refusal.why_no_room || r.why == x2.Refusal.why_not_open)) {
                more = false;
                in.pause(true);
            } else if (r != null) {
                more = false;
                log.fail(c, new X2Exception(X2Exception.Kind.REFUSED, "publish to " + stream + " refused, why "
                    + x2.Refusal.why_print(r.why)));
            }
        }
        if (opened && pending.isEmpty()) {
            in.pause(!openEnded);
            if (eof && !closing) {
                closing = true;
                x2.Refusal r = c.closeStream(sid);
                if (r != null) {
                    log.fail(c, new X2Exception(X2Exception.Kind.REFUSED, "close of " + stream + " refused, why "
                        + x2.Refusal.why_print(r.why)));
                }
            }
        }
    }

    // Read the command line and publish the input, which is STDIN unless
    // -in_file names a file.  Return once the gateway answered the close;
    // throw what ended the tool otherwise.
    public static void run(String[] args, InputStream stdin) throws Exception {
        X2tool.Cmdline cmd = X2tool.parse(args, "gw", "stream", "mode", "payload", "in_file", "max_batch_size",
            "printacks", "q", "conn_max_retry", "conn_backoff", "conn_timeout", "token", "user", "r", "env");
        List<String> streams = new ArrayList<>(cmd.list("stream"));
        streams.addAll(cmd.pos);
        if (streams.size() > 1) {
            throw new X2tool.ToolError("one stream to write, got " + streams.size());
        }
        String stream = streams.isEmpty() || streams.get(0).isEmpty() ? "/public/anon" : streams.get(0);
        if (!cmd.str("mode", "lane").equals("lane")) {
            throw new X2tool.ToolError("-mode:" + cmd.str("mode", "") + " is not supported");
        }
        if (!cmd.str("payload", "text").equals("text")) {
            throw new X2tool.ToolError("-payload:" + cmd.str("payload", "") + " is not supported");
        }
        // the C++ x2write prints acks unless told not to, and this one prints none
        String printacks = cmd.str("printacks", "Y");
        if (!printacks.equals("N") && !printacks.equals("false") && !printacks.equals("0")) {
            throw new X2tool.ToolError("-printacks:" + printacks + " is not supported; pass -printacks:N");
        }
        String path = cmd.str("in_file", "-");
        Options opts = X2tool.options(cmd, "x2write", "lb");
        X2tool.ConnLog log = new X2tool.ConnLog("x2write", cmd);
        InputStream src = path.equals("-") ? stdin : new FileInputStream(path);
        try {
            X2write app = new X2write(stream, src, log);
            log.run(opts, app, app.in);
        } finally {
            if (src != stdin) {
                src.close();
            }
        }
    }

    public static void main(String[] args) {
        X2tool.main("x2write", () -> run(args, System.in));
    }
}
