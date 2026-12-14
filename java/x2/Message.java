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
// Source: java/x2/Message.java
//

package x2;

import gen.x2;
import port.lib_x2prot;
import x2.x2cli.X2cli;

// One message of a record that a Records event carries, with what the
// record's x2.Txnmsg says about it: its position on the fetch's axis and on
// each axis, numbered from the record's own, the record's times, ids and
// origin.
public final class Message {
    // The position on an axis the record has none on.
    public static final long SEQ_NONE = X2cli.SEQ_NONE;

    // The message's position on the axis the fetch was made on, or SEQ_NONE
    // when the stream id that Records.messages took names no axis of the
    // record.
    public final long seq;
    // The message's position on its partition, its stream and its lane, or
    // SEQ_NONE.
    public final long partSeq;
    public final long streamSeq;
    public final long laneSeq;
    // When the sequencer sequenced the record, and the message's event time
    // (eventTime), in nanoseconds since the Unix epoch.
    public final long seqTime;
    public final long eventTime;
    // The record's ids, overlaid on its axes (x2.StreamId): partition, stream
    // and lane.
    public final long streamId;
    // The node of the txn that emitted the record, and its sequencing epoch.
    public final int src;
    public final long epoch;
    // The message whole, header included.
    public final byte[] payload;

    Message(long seq, x2.Txnmsg txn, long i, byte[] payload) {
        this.seq = seq;
        this.partSeq = add(txn.part_seq.value, i);
        this.streamSeq = add(txn.stream_seq.value, i);
        this.laneSeq = add(txn.lane_seq.value, i);
        this.seqTime = txn.seq_time.value;
        this.eventTime = eventTime(payload, txn.event_time.value);
        this.streamId = txn.stream_id.value;
        this.src = txn.src;
        this.epoch = txn.epoch;
        this.payload = payload;
    }

    // The event time of the stored message MSG: the one its x2.EventTimeMsg
    // carries, under its key when it is keyed, else DFLT (x2::GetEventTime).
    static long eventTime(byte[] msg, long dflt) {
        int len = msg.length;
        int at = 0;
        long ret = dflt;
        if (len >= 24 && lib_x2prot.u32(msg, 0) == x2.KeyedMsg.TYPE) {
            long length = Math.min(lib_x2prot.u32(msg, 4), len);
            long keyEnd = lib_x2prot.u32(msg, 20);
            at = keyEnd <= length - 24 ? 24 + (int)keyEnd : len;
        }
        boolean dated = at + 16 <= len && lib_x2prot.u32(msg, at) == x2.EventTimeMsg.TYPE
            && lib_x2prot.u32(msg, at + 4) >= 16 && at + lib_x2prot.u32(msg, at + 4) <= len;
        if (dated) {
            ret = lib_x2prot.u32(msg, at + 8) | lib_x2prot.u32(msg, at + 12) << 32;
        }
        return ret;
    }

    // SEQ advanced by I, leaving an absent position absent.
    static long add(long seq, long i) {
        return seq == SEQ_NONE ? seq : seq + i;
    }

    // The data of the message: the data of an x2.RawMsg, or the message whole.
    public byte[] data() {
        byte[] ret = payload;
        if (payload.length >= 8 && ams().type == x2.RawMsg.TYPE) {
            try {
                ret = x2.RawMsg.decode(payload, 0, payload.length).data;
            } catch (IllegalArgumentException e) {
                ret = payload;
            }
        }
        return ret;
    }

    // The header of the message.
    private gen.ams.MsgHeader ams() {
        return gen.ams.MsgHeader.decode(payload, 0, 8);
    }
}
