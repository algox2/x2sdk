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
// Source: java/x2/Client.java
//

package x2;

import gen.x2;
import x2.x2cli.X2cli;

import java.io.ByteArrayOutputStream;
import java.nio.charset.StandardCharsets;

// The app's handle on a run of the loop, through which it makes its requests
// of the x2cli library (txt/x2/x2cli.md).  The loop hands it to every handler
// and input function, and its calls are valid only there, on the loop's
// thread; a call from another thread throws IllegalStateException.
//
// Each request returns at once: null when the x2cli library took it, or its
// x2.Refusal, and a refused request stays with the app.  The answers arrive as
// events, which the loop hands the Handler once the current handler or input
// function has returned.  The app picks the request id of each open, fetch and
// publish with an ack: any value below 2^40 (X2cli.CLI_ID_BASE), which the
// client puts under Options.procId.  newId hands out fresh ones.
public final class Client {
    // The end of a fetch that reads the live tail.
    public static final long TAIL = -1L;

    private final Loop loop;
    private long nextId = 1;

    Client(Loop loop) {
        this.loop = loop;
    }

    // Open every stream NAME selects in MODE (x2.Openmode: read, lane, append,
    // held or standby) with append REPLICA tag, such as 'A', under request id
    // ID.  Each stream answers with Opened, and OpenEnd completes the open.
    // After a lost connection the x2cli library opens each held stream again,
    // and Opened arrives again with reopen set; the app opens each stream once.
    public x2.Refusal open(long id, String name, int mode, int replica) {
        check();
        return loop.cli.open(requestId(id), mode, replica, name.getBytes(StandardCharsets.UTF_8));
    }

    // End the open ID: its hold on each of its streams goes, and a stream no
    // other open holds is closed, with Closed.
    public x2.Refusal closeOpen(long id) {
        check();
        return loop.cli.closeOpen(requestId(id));
    }

    // Read positions [BEG, END) of stream id SID, which names a stream, a
    // partition or a lane that Opened gave, under request id ID.  END TAIL
    // reads the live tail.  FLAGS is an x2.FetchFlags value (acklevel,
    // hdronly).  Records arrive as Records, and FetchEnd ends the fetch.  The
    // fetch goes on from where it got to after a lost connection.
    public x2.Refusal fetch(long id, long sid, long beg, long end, int flags) {
        check();
        return loop.cli.fetch(requestId(id), sid, beg, end, flags);
    }

    // End the fetch ID early, with TEXT as the reason; FetchEnd follows.  For
    // an id that names no fetch, such as a watch the app sent, it sends the end
    // of the request as it is.
    public x2.Refusal fetchAbort(long id, String text) {
        check();
        return loop.cli.fetchAbort(requestId(id), text.getBytes(StandardCharsets.UTF_8));
    }

    // Publish RECORDS on stream SID, record k at seqno SEQ+k.  Each record is
    // one whole amc frame, as raw makes one.  The producer numbers its records,
    // and publishes from the eof of each Opened.  A refused record comes back
    // as Rejected.  With pubcredit, a publish that pubcredit stops part way is
    // refused why_no_room with the seqno of the first record not sent, and
    // PubRoom says when to publish again.
    public x2.Refusal publish(long sid, long seq, byte[]... records) {
        check();
        return loop.cli.publish(sid, seq, join(records));
    }

    // Publish MESSAGES on stream SID with an ack, under request id ID.  The
    // gateway numbers them, and Acked or Rejected answers.
    public x2.Refusal publishAck(long id, long sid, byte[]... messages) {
        check();
        return loop.cli.publishAck(requestId(id), sid, join(messages));
    }

    // Ask where stream SID ends once every record published before it is
    // sequenced.  One SyncEnd ends it, across a lost connection too.
    public x2.Refusal sync(long sid) {
        check();
        return loop.cli.sync(sid);
    }

    // Close stream SID.  Closed with reason userreq answers once every record
    // published before it is sequenced.
    public x2.Refusal closeStream(long sid) {
        check();
        return loop.cli.closeStream(sid);
    }

    // Send FRAME, one whole x2 message, as it is: a query, a command, a watch,
    // in-order delivery or the watch rate.  The answers that the x2cli library
    // does not consume arrive as GwMsg.  A request in FRAME takes its id from
    // requestId.
    public x2.Refusal send(byte[] frame) {
        check();
        return loop.cli.send(frame);
    }

    // Register TEXT, the canonical text of an openacr layout of one of the
    // app's messages, such as ams.SampMengNewOrderReqMsg.OPENACR.  The layout
    // must already be on /sys/schema.  The client asks the cluster for the
    // layout's type number, and asks again after a lost connection; the app
    // hears Appmsg once the layout has its number or a refusal.  The client
    // then sends each message of the layout under the cluster's number, and
    // hands the app each record under the app's own.  A publish of the
    // layout's message before Appmsg is refused why_unsettled.
    public x2.Refusal appmsgRegister(String text) {
        check();
        return loop.cli.appmsgRegister(text);
    }

    // Define the metric NAME, <client>.<name>, of TYPE (an x2.MetricType value) in UNIT
    // (an x2.Unit value), which the app publishes through its session at the gateway,
    // and return it; a name defined already returns its metric.  The gateway keeps it
    // as client.<principal>.<client>.<name>, and the client restates the table on every
    // login.  LABEL is the label tuple, empty to keep the metric off /metrics.  A
    // refusal comes back as GwError under the metric's requestId (X2cli.metricIdQ) and
    // ends nothing.
    public X2cli.Metric metricDef(String name, int type, int unit, String label) {
        check();
        return loop.cli.metricDef(name, type, unit, label);
    }

    // Set M to VALUE, counting one update, when it differs from M's value.  Values set
    // before the loop next writes go out once.
    public void metricSet(X2cli.Metric m, long value) {
        check();
        loop.cli.metricSet(m, value);
    }

    // Set M to VALUE with N updates in all.
    public void metricSetN(X2cli.Metric m, long value, long n) {
        check();
        loop.cli.metricSetN(m, value, n);
    }

    // Retire M.
    public void metricUndef(X2cli.Metric m) {
        check();
        loop.cli.metricUndef(m);
    }

    // Ask to hear that the gateway handled every metric message sent so far, refusals
    // included; metricSettledQ turns true once it did.  A process that ends after its
    // last metric waits for it.
    public void metricSettleAsk() {
        check();
        loop.cli.metricSettleAsk();
    }

    // TRUE when the settle the app asked for is done.
    public boolean metricSettledQ() {
        check();
        return loop.cli.metricSettledQ();
    }

    // The cluster's type number of the outermost app message in MSG: its own
    // type when that is a number of the cluster's range, the number the
    // cluster gave the app's registered layout of it, or 0.
    public long appmsgClusterType(byte[] msg) {
        check();
        return loop.cli.appmsgClusterType(msg);
    }

    // Hold the gateway's input while PAUSED is set: the loop stops reading the
    // connection until the app releases it, and the x2cli library counts no
    // silence meanwhile.
    public x2.Refusal readPause(boolean paused) {
        check();
        x2.Refusal ret = loop.cli.readPause(paused);
        if (ret == null) {
            loop.readPaused = paused;
        }
        return ret;
    }

    // End the run on purpose: the x2cli library hangs up and dials no more, the
    // app hears Disconnected and Ended, and Loop.run returns.
    public x2.Refusal leave() {
        check();
        return loop.cli.leave();
    }

    // End the run with ERR: the client leaves, and once the x2cli library has
    // ended, Loop.run throws ERR.  The first failure wins.
    public void fail(Exception err) {
        check();
        if (loop.failure == null) {
            loop.failure = err;
        }
        loop.cli.leave();
    }

    // A fresh request id value, counting from 1, which no earlier call of
    // newId returned.
    public long newId() {
        check();
        return nextId++;
    }

    // The x2.RequestId of value ID under Options.procId, for a request the app
    // formats into send.
    public x2.RequestId requestId(long id) {
        x2.RequestId ret = new x2.RequestId();
        ret.proc_id.value = loop.opts.procId;
        ret.value = id;
        return ret;
    }

    // DATA as one x2.RawMsg frame, as publish and publishAck take a record.
    public static byte[] raw(byte[] data) {
        x2.RawMsg m = new x2.RawMsg();
        m.data = data;
        byte[] ret = new byte[m.size()];
        m.encode(ret, 0);
        return ret;
    }

    // Throw unless the call runs on the loop's thread.
    private void check() {
        if (Thread.currentThread() != loop.thread) {
            throw new IllegalStateException("x2: a Client call off the loop's thread");
        }
    }

    // FRAMES back to back.
    private static byte[] join(byte[]... frames) {
        byte[] ret;
        if (frames.length == 1) {
            ret = frames[0];
        } else {
            ByteArrayOutputStream all = new ByteArrayOutputStream();
            for (byte[] f : frames) {
                all.write(f, 0, f.length);
            }
            ret = all.toByteArray();
        }
        return ret;
    }
}
