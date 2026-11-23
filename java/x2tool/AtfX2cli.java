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
// Source: java/x2tool/AtfX2cli.java
//

package x2tool;

import gen.ams;
import gen.x2;
import port.lib_x2prot;
import x2.Client;
import x2.Event;
import x2.Handler;
import x2.Input;
import x2.Loop;
import x2.Message;
import x2.Options;
import x2.x2cli.X2cli;

import java.io.IOException;
import java.io.PrintStream;
import java.nio.charset.StandardCharsets;
import java.time.Duration;
import java.util.ArrayList;
import java.util.HashMap;
import java.util.HashSet;
import java.util.List;
import java.util.Map;
import java.util.Set;

// The Java client's driver for the conformance comptests.  It runs the x2cli
// library on the loop (x2.Loop) against the gateways -gw names, runs one app
// request per line of stdin, and prints each event as one line on stdout, in
// the words and the format of the C++ atf_x2cli (cpp/atf_x2cli), so one
// comptest drives either.  Each function stands for one of the C++ driver's,
// and the loop takes the lines of stdin and the events in the order they come.
//
//   java/bin/atf_x2cli [-gw:<gateways>] [-token:TOKEN] [-cwd:DIR]
//
// The requests name streams as the opens named them, a name without a leading
// slash under -cwd, and the events print them the same way.  Ids are the app's
// request ids, which the test picks:
//
//   open <id> <mode> <stream> [<replica>]  open STREAM in MODE (read, lane, append, held, standby)
//   end <id>                               end the open request ID
//   fetch <id> <stream> <beg> [<end>]      read STREAM from BEG to END, or follow its tail
//   abort <id>                             abort the fetch ID
//   pub <stream> <text>...                 publish each TEXT as one record, at the next seqnos
//   fill <stream> <n> <bytes>              publish N records of BYTES bytes each, at the next seqnos
//   replay <stream> <from>                 publish again every record from seqno FROM on
//   seek <stream> <seq>                    publish the next record at seqno SEQ
//   puback <id> <stream> <text>            publish TEXT with an ack under request ID
//   sync <stream>                          ask where STREAM ends
//   close <stream>                         close STREAM
//   cmd <id> <text>...                     send TEXT as an x2 command under request ID, as it is
//   pubtype <stream> <type> <text>         publish one message of the app's type number TYPE, body TEXT
//   appmsg <file>                          register the openacr layout FILE holds
//
// The end of stdin ends the process.  A reason prints as its number.  The
// x2cli library refuses some requests that lib_x2cli carries out; a refusal
// prints refused.  A pubcredit refusal is the app's to wait out, so the driver
// publishes again from the refused record once PubRoom comes, and holds the
// lines of stdin meanwhile, as an app whose publish blocks.
public final class AtfX2cli implements Handler {
    // A stream an open answered: its name, its id, the producer's next seqno
    // after a write open, the text of each record published, by seqno, and the
    // seqno a pubcredit refusal stopped at, while it waits for PubRoom.
    // closeTold: the gateway's close of the write role printed closed, until a
    // write answer opens the role again.
    static final class Strm {
        final String name;
        final long sid;
        boolean write;
        long nextSeq;
        final List<String> source = new ArrayList<>();
        long roomSeq;
        boolean roomWait;
        boolean closeTold;

        Strm(String name, long sid) {
            this.name = name;
            this.sid = sid;
        }
    }

    private final String cwd;
    private final PrintStream out = new PrintStream(System.out, false, StandardCharsets.UTF_8);
    // The lines of stdin, held while a stream waits for PubRoom.
    final Input stdin;
    private final Map<String, Strm> byName = new HashMap<>();
    private final Map<Long, Strm> bySid = new HashMap<>();
    // the ids of the opens the driver made
    private final Set<Long> openIds = new HashSet<>();
    // the fetches the driver made, and the stream of each
    private final Set<Long> fetchIds = new HashSet<>();
    private final Map<Long, Strm> fetchOf = new HashMap<>();
    // stdin ended, and the driver prints no more events
    private boolean done;
    // the x2.Reason the x2cli library ended for, when not the driver's leave
    int endReason;

    AtfX2cli(String cwd) {
        this.cwd = cwd;
        this.stdin = Input.lines(System.in, this::line, this::end);
    }

    // Print the line atf_x2cli.EVENT with FIELDS, each a keyval.
    void print(String event, String... fields) {
        out.print("atf_x2cli." + event + String.join("", fields) + "\n");
    }

    // KEY and VALUE as a field of a line.
    static String kv(String key, Object value) {
        return X2tool.keyval(key, value);
    }

    // GetFullName: NAME, under -cwd when it has no leading slash.
    String fullName(String name) {
        return !cwd.isEmpty() && !name.startsWith("/") ? cwd + "/" + name : name;
    }

    // GetShownName: NAME as the events print it, without the -cwd directory.
    String shownName(String name) {
        return !cwd.isEmpty() && name.startsWith(cwd + "/") ? name.substring(cwd.length() + 1) : name;
    }

    // GetStreamName: the shown name of the stream SID, or the id when no
    // answer named it.
    String sidName(long sid) {
        Strm st = bySid.get(sid);
        return st != null ? shownName(st.name) : Long.toUnsignedString(sid);
    }

    // Refuse: print that the request VERB on stream NAME was not carried out.
    void refuse(String verb, String name) {
        print("refused", kv("verb", verb), kv("name", name));
    }

    // TRUE while a stream waits for PubRoom.
    boolean waiting() {
        boolean ret = false;
        for (Strm st : bySid.values()) {
            ret = ret || st.roomWait;
        }
        return ret;
    }

    // PublishText: keep TEXT as the record at ST's next seqno, for a replay,
    // and publish it for the request VERB.
    void publish(Client c, Strm st, String text, String verb) {
        while (st.source.size() <= st.nextSeq) {
            st.source.add("");
        }
        st.source.set((int)st.nextSeq, text);
        send(c, st, st.nextSeq, verb);
    }

    // SendRecord: publish the record ST's source holds at seqno SEQ, for the
    // request VERB.  A pubcredit refusal keeps the seqno, holds stdin, and
    // PubRoom publishes again from there; any other refusal prints.
    void send(Client c, Strm st, long seq, String verb) {
        st.nextSeq = seq + 1;
        if (!st.roomWait) {
            x2.Refusal r = c.publish(st.sid, seq, Client.raw(st.source.get((int)seq).getBytes(StandardCharsets.UTF_8)));
            if (r != null && r.why == x2.Refusal.why_no_room) {
                st.roomSeq = seq;
                st.roomWait = true;
                stdin.pause(true);
            } else if (r != null) {
                refuse(verb, shownName(st.name));
            }
        }
    }

    // GetPubConn: the stream NAME, when a write open of it was answered.
    Strm writer(String name) {
        Strm st = byName.get(fullName(name));
        return st != null && st.write ? st : null;
    }

    // WORD as a number, 0 when it is none.
    static long num(String word) {
        long ret = 0;
        try {
            ret = Long.parseLong(word);
        } catch (NumberFormatException e) {
            ret = 0;
        }
        return ret;
    }

    // The x2.Openmode that WORD names, 0 for none.
    static int modeOf(String word) {
        int ret = 0;
        switch (word) {
            case "read": ret = x2.Openmode.read; break;
            case "lane": ret = x2.Openmode.lane; break;
            case "append": ret = x2.Openmode.append; break;
            case "held": ret = x2.Openmode.held; break;
            case "standby": ret = x2.Openmode.standby; break;
            default: ret = 0; break;
        }
        return ret;
    }

    // cd_fdin_read_Step and RunCmd: run the request of one line of stdin.  A
    // line naming no request prints badcmd.
    void line(Client c, String raw) {
        String line = raw.trim();
        if (line.isEmpty()) {
            return;
        }
        String[] w = line.split("\\s+");
        String verb = w[0];
        String a1 = w.length > 1 ? w[1] : "";
        String a2 = w.length > 2 ? w[2] : "";
        String a3 = w.length > 3 ? w[3] : "";
        String a4 = w.length > 4 ? w[4] : "";
        if (verb.equals("open")) {
            int m = modeOf(a2);
            char replica = a4.isEmpty() ? 'A' : a4.charAt(0);
            openIds.add(num(a1));
            if (c.open(num(a1), fullName(a3), m, replica) != null) {
                refuse("open", a3);
            }
        } else if (verb.equals("end")) {
            if (!openIds.contains(num(a1)) || c.closeOpen(num(a1)) != null) {
                refuse("end", a1);
            }
        } else if (verb.equals("fetch")) {
            Strm st = byName.get(fullName(a2));
            long end = a4.isEmpty() ? Client.TAIL : num(a4);
            x2.FetchFlags flags = new x2.FetchFlags();
            flags.set_acklevel(1);
            if (st == null || c.fetch(num(a1), st.sid, num(a3), end, flags.value) != null) {
                refuse("fetch", st != null ? shownName(st.name) : a2);
            } else {
                fetchIds.add(num(a1));
                fetchOf.put(num(a1), st);
            }
        } else if (verb.equals("abort")) {
            if (!fetchIds.contains(num(a1)) || c.fetchAbort(num(a1), "") != null) {
                refuse("abort", a1);
            }
        } else if (verb.equals("pub") || verb.equals("fill") || verb.equals("replay") || verb.equals("seek")) {
            Strm st = writer(a1);
            if (st == null) {
                refuse(verb, a1);
            } else if (verb.equals("pub")) {
                for (int i = 2; i < w.length; i++) {
                    publish(c, st, w[i], "pub");
                }
            } else if (verb.equals("fill")) {
                for (long i = 0; i < num(a2); i++) {
                    char letter = (char)('a' + st.nextSeq % 26);
                    publish(c, st, String.valueOf(letter).repeat((int)num(a3)), "fill");
                }
            } else if (verb.equals("replay")) {
                for (long seq = num(a2); seq < st.source.size(); seq++) {
                    send(c, st, seq, "replay");
                }
            } else {
                // the next record goes at seqno SEQ, as a producer that restarts
                // from an older checkpoint numbers its records from there
                st.nextSeq = num(a2);
            }
        } else if (verb.equals("puback")) {
            Strm st = writer(a2);
            String text = String.join(" ", java.util.Arrays.copyOfRange(w, Math.min(3, w.length), w.length));
            if (st == null || c.publishAck(num(a1), st.sid, Client.raw(text.getBytes(StandardCharsets.UTF_8))) != null) {
                refuse("puback", st != null ? shownName(st.name) : a2);
            }
        } else if (verb.equals("sync")) {
            Strm st = byName.get(fullName(a1));
            if (st == null || c.sync(st.sid) != null) {
                refuse("sync", a1);
            }
        } else if (verb.equals("close")) {
            Strm st = byName.get(fullName(a1));
            if (st == null || c.closeStream(st.sid) != null) {
                refuse("close", a1);
            }
        } else if (verb.equals("pubtype")) {
            // one message of the app's type number, whose body after the
            // header is the text; a replay sends only the records of pub
            Strm st = writer(a1);
            String text = String.join(" ", java.util.Arrays.copyOfRange(w, Math.min(3, w.length), w.length));
            byte[] body = text.getBytes(StandardCharsets.UTF_8);
            byte[] rec = new byte[8 + body.length];
            ams.MsgHeader hdr = new ams.MsgHeader();
            hdr.type = num(a2);
            hdr.length = rec.length;
            hdr.encode(rec, 0);
            System.arraycopy(body, 0, rec, 8, body.length);
            if (st == null) {
                refuse("pubtype", a1);
            } else {
                long seq = st.nextSeq;
                st.nextSeq = seq + 1;
                if (c.publish(st.sid, seq, rec) != null) {
                    refuse("pubtype", shownName(st.name));
                }
            }
        } else if (verb.equals("appmsg")) {
            // a file that does not read is no layout, as lib_x2cli reads an
            // empty text, and the refusal names the file without its directory
            String text;
            try {
                text = java.nio.file.Files.readString(java.nio.file.Path.of(a1));
            } catch (IOException | RuntimeException e) {
                text = "";
            }
            if (c.appmsgRegister(text) != null) {
                refuse("appmsg", a1.substring(a1.lastIndexOf('/') + 1));
            }
        } else if (verb.equals("cmd")) {
            x2.UGCmdMsg msg = new x2.UGCmdMsg();
            msg.request_id = c.requestId(num(a1));
            String text = String.join(" ", java.util.Arrays.copyOfRange(w, Math.min(2, w.length), w.length));
            msg.payload = text.getBytes(StandardCharsets.UTF_8);
            byte[] f = new byte[msg.size()];
            msg.encode(f, 0);
            if (c.send(f) != null) {
                refuse("cmd", a1);
            }
        } else {
            print("badcmd", kv("line", line));
        }
        out.flush();
    }

    // cd_fdin_eof_Step: stdin ended, so the requests are done, and so is the
    // process.  The driver leaves and prints no more events.
    void end(Client c, IOException err) {
        done = true;
        c.leave();
    }

    // The message type of the amc frame that starts BUF.
    static long msgType(byte[] buf) {
        return ams.MsgHeader.decode(buf, 0, 8).type;
    }

    // The hooks and MsgCb: print the event EV, and keep what the requests after
    // it need.  An Ended that is not the driver's leave prints ended.
    @Override
    public void event(Client c, Event ev) {
        if (ev instanceof Event.Ended e && e.reason() != x2.Reason.Success) {
            endReason = e.reason();
            print("ended", kv("reason", e.reason()));
        } else if (!done) {
            take(c, ev);
        }
        out.flush();
    }

    // Print the event EV, as the C++ driver's hooks print what lib_x2cli
    // handed them.
    void take(Client c, Event ev) {
        if (ev instanceof Event.AuthOk) {
            print("auth");
        } else if (ev instanceof Event.Disconnected) {
            print("disconnected");
        } else if (ev instanceof Event.Opened o) {
            // Answer: remember the stream, and after a write answer the eof
            // the producer publishes from
            Strm st = byName.get(o.name());
            if (st == null) {
                st = new Strm(o.name(), o.sid());
                byName.put(o.name(), st);
                bySid.put(o.sid(), st);
            }
            boolean write = o.write();
            if (write) {
                st.write = true;
                st.nextSeq = o.eof();
                st.roomWait = false;
                st.closeTold = false;
                stdin.pause(waiting());
            }
            print("opened", kv("request", o.rid()), kv("name", shownName(o.name())), kv("write", write ? "Y" : "N"), kv("eof", o.eof()));
        } else if (ev instanceof Event.OpenEnd o) {
            print("end", kv("request", o.rid()), kv("retcode", o.retcode()));
        } else if (ev instanceof Event.FetchEnd f) {
            print("end", kv("request", f.rid()), kv("retcode", f.retcode()));
        } else if (ev instanceof Event.Records r) {
            // PrintRecord: a RawMsg prints its text, and any other message its
            // type
            Strm st = fetchOf.get(r.rid());
            for (Message m : st != null ? r.messages(st.sid) : List.<Message>of()) {
                long typ = msgType(m.payload);
                String field = typ == x2.RawMsg.TYPE ? kv("data", new String(m.data(), StandardCharsets.UTF_8)) : kv("type", typ);
                print("record", kv("name", shownName(st.name)), kv("seq", m.seq), field);
            }
        } else if (ev instanceof Event.Gap g) {
            print("gap", kv("name", sidName(g.sid())), kv("beg", g.beg()), kv("end", g.end()));
        } else if (ev instanceof Event.SyncEnd y) {
            // the C++ driver prints the gateway's frames: the sync's answer, or
            // its refusal, an error under the default id.  A sync that ended
            // with the write role or the x2cli library had no frame of its own
            if (y.why() == x2.UASyncEndMsg.why_answered) {
                print("synced", kv("name", sidName(y.sid())), kv("eof", y.eof()));
            } else if (y.why() == x2.UASyncEndMsg.why_refused) {
                print("error", kv("request", Event.NO_REQUEST), kv("reason", y.reason()));
            }
        } else if (ev instanceof Event.WriteEnd w) {
            // a refused write reopen is the gateway's error under the open's
            // id.  The gateway's close is one frame, which the x2cli library
            // tells each write holder of the stream once: closed prints at the
            // first of them.  A preemption prints at the Closed that follows.
            Strm st = bySid.get(w.sid());
            if (w.why() == x2.UAWriteEndMsg.why_refused) {
                print("error", kv("request", w.rid()), kv("reason", w.reason()));
            } else if (w.closereason() != x2.Closereason.preempted && (st == null || !st.closeTold)) {
                print("closed", kv("name", sidName(w.sid())), kv("reason", w.closereason()));
                if (st != null) {
                    st.closeTold = true;
                }
            }
        } else if (ev instanceof Event.Closed cl) {
            print("closed", kv("name", sidName(cl.sid())), kv("reason", cl.reason()));
        } else if (ev instanceof Event.Acked a) {
            print("ack", kv("request", a.rid()), kv("reason", 0));
        } else if (ev instanceof Event.Rejected r) {
            if (r.rid() != Event.NO_REQUEST) {
                print("ack", kv("request", r.rid()), kv("reason", r.reason()));
            } else {
                print("rejected", kv("name", sidName(r.sid())), kv("seq", r.beg()), kv("reason", r.reason()));
            }
        } else if (ev instanceof Event.PubRoom p) {
            Strm st = bySid.get(p.sid());
            if (st != null && st.roomWait) {
                st.roomWait = false;
                for (long seq = st.roomSeq; seq < st.source.size() && !st.roomWait; seq++) {
                    send(c, st, seq, "pub");
                }
                stdin.pause(waiting());
            }
        } else if (ev instanceof Event.Appmsg m) {
            print("appmsg", kv("schema", lib_x2prot.schemaIdText(m.sid())), kv("local_type", m.localType()),
                kv("cluster_type", m.clusterType()), kv("error", m.error()));
        } else if (ev instanceof Event.GwError g) {
            print("error", kv("request", g.rid()), kv("reason", g.reason()));
        } else if (ev instanceof Event.GwMsg g) {
            // a request the x2cli library does not format is answered by
            // messages it passes through: a command's output and its end
            long typ = msgType(g.msg());
            if (typ == x2.GUCmdOutputMsg.TYPE) {
                x2.GUCmdOutputMsg o = x2.GUCmdOutputMsg.decode(g.msg(), 0, g.msg().length);
                print("cmdout", kv("request", appValue(c, o.request_id)), kv("logcat", new String(o.logcat, StandardCharsets.UTF_8)));
            } else if (typ == x2.GUEndRequestMsg.TYPE) {
                x2.GUEndRequestMsg o = x2.GUEndRequestMsg.decode(g.msg(), 0, g.msg().length);
                print("end", kv("request", appValue(c, o.request_id)), kv("retcode", o.retcode));
            }
        }
    }

    // GetAppValue: the value of request id ID when the driver picked it, and 0
    // for an id of the gateway's or of the x2cli library's own.
    static long appValue(Client c, x2.RequestId id) {
        boolean app = id.proc_id.value == c.requestId(0).proc_id.value && Long.compareUnsigned(id.value, X2cli.CLI_ID_BASE) < 0;
        return app ? id.value : 0;
    }

    // Main: connect to -gw, run the requests on stdin, and leave at its end.
    // The gateways of -gw resolve as the tools' do (X2tool.resolveGw), and an
    // absent -gw names gateway 0 of node 0, as the C++ driver's does.  A lost
    // connection is dialed again, up to six passes.  A test may wait longer
    // than the gateway's idle drop between two requests, so the driver asks
    // for heartbeats as an app does.  When the passes run out, or the gateway
    // refuses the login, the driver prints atf_x2cli.ended with the x2.Reason
    // the x2cli library ended for, as a number, and leaves with code 1.
    public static void main(String[] args) {
        AtfX2cli d = null;
        int rc = 0;
        try {
            X2tool.Cmdline cmd = X2tool.parse(args, "gw", "token", "cwd");
            Options opts = new Options(String.join(",", X2tool.resolveGw(cmd.str("gw", ""), "0-0")));
            opts.token = cmd.str("token", "");
            opts.heartbeat = true;
            opts.pubcredit = true;
            opts.connMaxRetry = 6;
            opts.connBackoff = Duration.ofSeconds(1);
            opts.connTimeout = Duration.ofSeconds(10);
            d = new AtfX2cli(cmd.str("cwd", ""));
            Loop.run(opts, d, d.stdin);
        } catch (Exception e) {
            if (d == null || d.endReason == 0) {
                System.err.println("atf_x2cli.error  " + e.getMessage());
            }
            rc = 1;
        }
        if (d != null) {
            d.out.flush();
        }
        System.exit(rc);
    }
}
