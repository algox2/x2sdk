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
// Source: java/x2/Event.java
//

package x2;

import gen.ams;
import gen.x2;
import x2.x2cli.X2cli;

import java.util.ArrayList;
import java.util.List;

// An event that the loop hands the app's Handler: one per UA message of the
// x2cli library (txt/x2/x2cli.md), in the order the library made them.  The
// loop adds what it knows of the transport to AuthOk, Disconnected,
// Unreachable and Ended, outside the contract: the gateway it dialed, as
// Options.gw names it, and the socket's error text.
//
// A request id is the long value of the app's x2.RequestId; NO_REQUEST (0) is
// the default request id, which names no request.  A stream id is the long
// value of an x2.StreamId; NO_STREAM (-1, all ones) is the null id, which names
// no stream.  Test an event with instanceof:
//
//   if (ev instanceof Event.Opened o) { ... o.sid() ... }
public sealed interface Event {
    // The request id an event carries when it answers no request.
    long NO_REQUEST = 0;
    // The stream id an event carries when it names no stream.
    long NO_STREAM = -1L;

    // A connection logged in (h_auth_ok), the first and after each lost one.
    // ADDR is the gateway the loop dialed for it.
    record AuthOk(String user, String clustername, int acklevel, long hbtimeout, String addr) implements Event {
    }

    // Open RID answered the stream SID, with its eof, the gateway's start
    // positions and its resolved name.  WRITE says the answer is of the write
    // role, an answer to a lane or append open.  A reopen after a lost
    // connection sends it again under the same RID, with REOPEN set: the open
    // held the stream before this answer.  A producer publishes from EOF.
    record Opened(long rid, long sid, long eof, long beg, long partBeg, boolean single, boolean reopen, boolean write,
        String name) implements Event {
    }

    // Open RID ended.  Refusals arrived before it as GwError.
    record OpenEnd(long rid, int retcode, String text) implements Event {
    }

    // Fetch RID took a record: TXNMSG is the whole x2.Txnmsg as the gateway
    // sent it, and SKIP counts its leading messages that the fetch already
    // delivered, after a fetch sent again from inside the record.  The x2cli
    // library computes SKIP; the app takes the messages from SKIP on.
    record Records(long rid, long skip, byte[] txnmsg) implements Event {
        // The decoded Txnmsg.
        public x2.Txnmsg txn() {
            return x2.Txnmsg.decode(txnmsg, 0, txnmsg.length);
        }

        // The messages of the record from SKIP on, each with its position on
        // the axis that stream id SID names (the id the fetch was made on: a
        // stream, a partition or a lane), its payload and the record's carrier
        // fields.
        public List<Message> messages(long sid) {
            x2.Txnmsg t = txn();
            List<Message> ret = new ArrayList<>();
            long first = X2cli.axisSeq(t, sid);
            byte[] p = t.payload;
            int off = 0;
            // a record whose nmsg is 0 carries one message, as the C++ reader
            // and the other clients read it
            long nmsg = Math.max(1, Integer.toUnsignedLong(t.nmsg));
            for (long i = 0; i < nmsg && off + 8 <= p.length; i++) {
                // the length word is a u32, and a message runs no further
                // than the payload, so a length near 2^31 is refused rather
                // than wrapped
                long len = ams.MsgHeader.decode(p, off, 8).length & 0xffffffffL;
                if (len < 8 || off + len > p.length) {
                    break;
                }
                if (i >= skip) {
                    ret.add(new Message(Message.add(first, i), t, i, java.util.Arrays.copyOfRange(p, off, off + (int)len)));
                }
                off += (int)len;
            }
            return ret;
        }
    }

    // Fetch RID ended: retcode 0 when its range was delivered, 1 when it ended
    // early (an abort, or a stream the x2cli library forgot).
    record FetchEnd(long rid, int retcode, String text) implements Event {
    }

    // [beg, end) of stream id SID under fetch RID holds no record for its reader:
    // retention freed it, or the reader may not read its keys.
    record Gap(long rid, long sid, long beg, long end) implements Event {
    }

    // The sync of stream SID ended, for WHY, an x2.UASyncEndMsg.why value.
    // Answered (why_answered), every publish before it is sequenced and EOF is
    // where the stream ends; otherwise it was refused, or dropped with the
    // write role or the x2cli library, with the gateway's REASON (an x2.Reason)
    // and TEXT when it gave one.  Every sync the x2cli library accepts ends
    // once.
    record SyncEnd(long sid, long eof, int why, int reason, String text) implements Event {
    }

    // The write role of open RID on stream SID ended without the app asking,
    // for WHY, an x2.UAWriteEndMsg.why value: the gateway closed the stream for
    // CLOSEREASON (why_closed, with an x2.Closereason), or refused its reopen
    // for REASON (why_refused, with an x2.Reason) with TEXT.
    record WriteEnd(long rid, long sid, int why, int closereason, int reason, String text) implements Event {
    }

    // Stream SID closed.  Reason userreq (x2.Closereason) answers a close the
    // x2cli library sent; preempted is the gateway taking the stream.
    record Closed(long sid, int reason) implements Event {
    }

    // Publish with an ack RID took positions [beg, end) of stream SID.
    record Acked(long rid, long sid, long beg, long end) implements Event {
    }

    // The gateway refused a publish: a Seqmsg (RID NO_REQUEST, BEG the
    // seqno) or the publish with an ack RID (BEG 0).  REASON is an x2.Reason.
    record Rejected(long rid, long sid, long beg, int reason) implements Event {
    }

    // Stream SID may have pubcredit room again after a publish refused for it.
    record PubRoom(long sid) implements Event {
    }

    // A layout the app registered got its type number, or a refusal, once for
    // each layout.  SID is the layout's id, LOCALTYPE the app's own number of
    // its message, and CLUSTERTYPE the number the office gave the layout, 0
    // when ERROR says why it has none.
    record Appmsg(byte[] sid, long localType, long clusterType, String error) implements Event {
    }

    // A gateway error, under the request it refuses, or NO_REQUEST.  SID
    // names the stream a refused reopen drops.  REASON is an x2.Reason.
    record GwError(long rid, long sid, int reason, String text) implements Event {
    }

    // A gateway message the x2cli library does not consume, as the gateway
    // sent it.
    record GwMsg(byte[] msg) implements Event {
    }

    // Every gateway of the list failed once before the first login.  WHY is
    // the last failure, an x2.UAUnreachableMsg.why value: a failed dial
    // (why_dial), a dial hung up for its deadline (why_timeout), or a
    // connection lost before login (why_lost).  ADDR is the gateway of that
    // failure, and ERROR the socket's error text for it, empty when the
    // gateway closed the connection.  It comes once, while the x2cli library
    // keeps dialing.  An app that fails fast ends the run on it.
    record Unreachable(int why, String addr, String error) implements Event {
    }

    // A connection that came up ended (h_disconnect).  ADDR is the gateway it
    // went to, and ERROR the socket's error text, empty when the gateway
    // closed the connection or the loop hung it up.
    record Disconnected(String addr, String error) implements Event {
    }

    // The x2cli library ended for good, for REASON, a gen.x2.Reason value:
    // Success when the app left, Gateway_unreachable when the retry budget ran
    // out, Unauthorized for a refused login, or Bad_signature, Bad_filesystem
    // or Protocol_error for a gateway that the x2cli library refuses to talk
    // to.  When the last dial failed, ADDR is the gateway it went to and ERROR
    // the socket's error text for it; both are empty when the last dial came
    // up.  INTENDED, set only when a gateway's connect answer named a cluster
    // other than Options.env, is Options.env, and ANNOUNCED is the cluster the
    // answer named.  It is the last event of a run.
    record Ended(int reason, String addr, String error, String intended, String announced) implements Event {
    }
}
