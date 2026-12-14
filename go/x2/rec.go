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
// Target: golib_x2cli (custom) -- The Go client of X2: the x2cli library, its loop, its tools and its tests
// Source: go/x2/rec.go
//

// The messages of a record, and the record a publish takes.

package x2

import (
	"fmt"
	"math"

	x2gen "algox2/go/gen/x2"
	"algox2/go/x2/x2cli"
)

// SeqNone is the position a record carries on an axis it has none on.  Counting
// from it would name a real position, so a reader tests for it before doing
// arithmetic.
const SeqNone = uint64(math.MaxUint64)

// Rec is one message of a record, as EachMessage hands it over.  EachMessage
// hands its function the same Rec for every message of a record, so what the
// function keeps past its own return is a copy it made, never the pointer.
type Rec struct {
	// the message's position on the axis the fetch read
	Seq uint64
	// the message's position on its partition, its stream and its lane, or
	// SeqNone on an axis it has none on
	PartSeq   uint64
	StreamSeq uint64
	LaneSeq   uint64
	// the record's stream id, overlaid on its partition, stream and lane, and
	// the epoch that sequenced it
	StreamId x2gen.StreamId
	Epoch    uint32
	// when the sequencer sequenced the record, in nanoseconds since the Unix
	// epoch; the partition's order agrees with it
	SeqTime int64
	// the message's event time, its x2.EventTimeMsg's, else the record's publish
	// time, in nanoseconds since the Unix epoch
	EventTime int64
	// the data of an x2.RawMsg, or any other payload whole, header included
	Data []byte
	// the payload whole, header included
	Payload []byte
}

// EachMessage calls FN for every message of the record that EV carries, past
// the EV.Skip messages the fetch delivered before, in order, and stops when FN
// returns false.  SID is the stream id the fetch read, a stream, a partition or
// a lane, and each message is numbered on its axis.  The bytes FN sees are
// valid only during the handler that EV reached.  It returns an error when the
// record does not decode.
func EachMessage(ev Records, sid x2gen.StreamId, fn func(rec *Rec) bool) error {
	var msg x2gen.Txnmsg
	if err := msg.Decode(ev.Txnmsg); err != nil {
		return fmt.Errorf("x2: %w", err)
	}
	base, ok := x2cli.AxisPos(sid, &msg)
	if !ok {
		return nil
	}
	nmsg := uint64(msg.Nmsg)
	if nmsg == 0 {
		nmsg = 1
	}
	rest := msg.Payload
	// one record for the whole batch, since its address goes to the callback
	// and a record made inside the loop is one allocation per message
	var rec Rec
	// a payload that runs out, or a length that does not fit what is left, ends
	// the record: the rest of the batch is dropped and nothing is reported
	for k := uint64(0); k < nmsg && len(rest) > 0; k++ {
		length := messageLength(rest)
		if length == 0 {
			break
		}
		data := rest[:length]
		rest = rest[length:]
		if k < uint64(ev.Skip) {
			continue
		}
		rec = Rec{
			Seq:       base + k,
			PartSeq:   seqAdd(msg.PartSeq.Value, k),
			StreamSeq: seqAdd(msg.StreamSeq.Value, k),
			LaneSeq:   seqAdd(msg.LaneSeq.Value, k),
			StreamId:  msg.StreamId,
			Epoch:     msg.Epoch,
			SeqTime:   msg.SeqTime.Value,
			EventTime: eventTime(data, msg.EventTime.Value),
			Data:      recordData(data),
			Payload:   data,
		}
		if !fn(&rec) {
			break
		}
	}
	return nil
}

// seqAdd returns SEQ advanced by K, leaving an absent position absent.  A record
// states a position on each axis it has one on, and the axes it has none on
// carry the absent value, which counting from would name a real position.
func seqAdd(seq, k uint64) uint64 {
	if seq == SeqNone {
		return seq
	}
	return seq + k
}

// messageLength returns the length of the message at the head of BUF, and zero
// when BUF is shorter than a header or the length it declares runs past BUF.
func messageLength(buf []byte) int {
	if len(buf) < 8 {
		return 0
	}
	n := frameLength(buf)
	if n < 8 || n > len(buf) {
		return 0
	}
	return n
}

// recordData returns the bytes of the record PAYLOAD holds: the data of an
// x2.RawMsg, and any other payload whole.
func recordData(payload []byte) []byte {
	var rec x2gen.RawMsg
	if len(payload) >= 8 && frameType(payload) == x2gen.RawMsg_Type && rec.Decode(payload) == nil {
		return rec.Data
	}
	return payload
}

// eventTime returns the event time of the stored message PAYLOAD: the one its
// x2.EventTimeMsg carries, under its key when it is keyed, else DFLT
// (x2::GetEventTime).
func eventTime(payload []byte, dflt int64) int64 {
	var keyed x2gen.KeyedMsg
	var dated x2gen.EventTimeMsg
	body := payload
	ret := dflt
	if len(payload) >= 8 && frameType(payload) == x2gen.KeyedMsg_Type && keyed.Decode(payload) == nil {
		body = keyed.Payload
	}
	if len(body) >= 8 && frameType(body) == x2gen.EventTimeMsg_Type && dated.Decode(body) == nil {
		ret = dated.EventTime.Value
	}
	return ret
}

// RawRecord returns DATA as one x2.RawMsg frame, the record a Publish takes.
func RawRecord(data []byte) []byte {
	rec := x2gen.RawMsg{Data: data}
	buf := make([]byte, rec.Size())
	rec.Encode(buf)
	return buf
}
