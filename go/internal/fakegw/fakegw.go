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
// Source: go/internal/fakegw/fakegw.go
//

// Package fakegw is a gateway in memory, which answers the client protocol
// over net.Pipe, so a test drives the loop of package x2 through its real
// goroutines, its x2cli library and its link.  It serves tests only.
package fakegw

import (
	"context"
	"encoding/binary"
	"io"
	"net"
	"sync"
	"testing"

	"algox2/go/gen/algo"
	"algox2/go/gen/lib_x2prot"
	"algox2/go/gen/x2"
)

// fakeStream is one stream the fake gateway holds: its id and its records, one
// message each, at positions from 0.
type fakeStream struct {
	name string
	id   x2.StreamId
	recs [][]byte
}

// fakeFetch is a fetch the fake gateway serves on one connection.  A fetch of
// a partition reads its one stream at the partition positions, from PartBase.
type fakeFetch struct {
	req  x2.RequestId
	s    *fakeStream
	next uint64
	end  uint64
	part bool
}

// PartBase is the partition position of a stream's first record: the fake
// gateway holds one stream per partition, at a distinct offset, so a test can
// tell the two axes apart.
const PartBase = 1000

// fakeConn is the gateway's end of one connection.
type fakeConn struct {
	nc      net.Conn
	wmu     sync.Mutex
	fetches []*fakeFetch
}

// Gw is the gateway.  Its fields that a test sets go before the first
// dial.
type Gw struct {
	t       testing.TB
	mu      sync.Mutex
	streams map[string]*fakeStream
	Alias   map[string]string // a name that resolves to another
	Parts   map[string]string // a path that opens the partition of a stream
	Refuse  map[string]bool   // a path whose open the gateway refuses
	conns   []*fakeConn
	Ndial   int
	// stop reading a connection once it has answered an open, as a peer whose
	// buffers are full does
	DeafAfterOpen bool
	// cut the connection after delivering this many records of a fetch, once;
	// zero cuts nothing
	CutAfter int
	// end a fetch with retcode 1 after delivering this many records, once, as
	// a gateway that ends a fetch with an error does; zero ends none so
	FailAfter int
	// Refuse the login
	RefuseAuth bool
	// the acklevel the connect answer promises; zero promises none
	Acklevel uint8
	// deliver no record and end no fetch while true, as a gateway does while
	// the records a fetch waits for are not held at its acklevel
	holdFetch bool
	// answer an open only once this channel closes, as a gateway that stalls
	// does; nil answers at once
	HoldOpen chan struct{}
	// Grant this many bytes of pubcredit on each partition a connection opens
	// for writing, and as many again on each report of the count; zero grants
	// nothing
	Grant uint64
	// refuse this many syncs, the next ones to arrive, as a partition that does
	// not answer the eof query does: a GUErrorMsg under the default request id
	RefuseSync int
	// a command line that fails, with the stderr text the gateway returns for
	// it; every other command succeeds
	CmdFail map[string]string
	// leave every command unanswered
	HoldCmd bool
	// the command lines the gateway received, in order
	cmds []string
	// the key queries the gateway received, in order; it answers none of them
	queries []Query
	// every frame the gateway received, by type
	seen map[uint32]int
	// the positions of every Seqmsg the gateway received, landed or not
	Seqs []uint64
	// every fetch the gateway received, in order
	fetchReqs []x2.UGFetchMsg
	// the Seqmsgs the gateway dropped as resends: their position was one the
	// stream held already
	resent int
	deaf   chan struct{}
}

// Query is one key query the gateway received: its request id and its key.
type Query struct {
	RequestId x2.RequestId
	Key       string
}

// New returns a gateway with no streams.
func New(t testing.TB) *Gw {
	gw := &Gw{t: t, streams: map[string]*fakeStream{}, Alias: map[string]string{}, Parts: map[string]string{}, Refuse: map[string]bool{}, CmdFail: map[string]string{}, seen: map[uint32]int{}, deaf: make(chan struct{})}
	t.Cleanup(func() {
		close(gw.deaf)
		gw.Cut()
	})
	return gw
}

// stream returns the stream NAME, made empty when it does not exist.  The
// caller holds mu.
func (gw *Gw) stream(name string) *fakeStream {
	if to, ok := gw.Alias[name]; ok {
		name = to
	}
	s := gw.streams[name]
	if s == nil {
		var id x2.StreamId
		id.Init()
		id.SetPart(uint16(len(gw.streams) + 1))
		id.SetStream(uint64(len(gw.streams) + 1))
		s = &fakeStream{name: name, id: id}
		gw.streams[name] = s
	}
	return s
}

// Put appends RECS to stream NAME.
func (gw *Gw) Put(name string, recs ...string) {
	gw.mu.Lock()
	defer gw.mu.Unlock()
	s := gw.stream(name)
	for _, r := range recs {
		s.recs = append(s.recs, []byte(r))
	}
}

// Truncate keeps the first N records of stream NAME, as a gateway does whose
// later records went with a link before the txn sequenced them.
func (gw *Gw) Truncate(name string, n int) {
	gw.mu.Lock()
	defer gw.mu.Unlock()
	s := gw.stream(name)
	s.recs = s.recs[:min(n, len(s.recs))]
}

// Records returns the data of every record of stream NAME.
func (gw *Gw) Records(name string) []string {
	gw.mu.Lock()
	defer gw.mu.Unlock()
	var ret []string
	for _, r := range gw.stream(name).recs {
		ret = append(ret, string(r))
	}
	return ret
}

// Count returns how many frames of type T the gateway received.
func (gw *Gw) Count(t uint32) int {
	gw.mu.Lock()
	defer gw.mu.Unlock()
	return gw.seen[t]
}

// Cmds returns the command lines the gateway received, in order.
func (gw *Gw) Cmds() []string {
	gw.mu.Lock()
	defer gw.mu.Unlock()
	return append([]string(nil), gw.cmds...)
}

// Queries returns the key queries the gateway received, in order.
func (gw *Gw) Queries() []Query {
	gw.mu.Lock()
	defer gw.mu.Unlock()
	return append([]Query(nil), gw.queries...)
}

// Resent returns how many Seqmsgs the gateway dropped as resends.
func (gw *Gw) Resent() int {
	gw.mu.Lock()
	defer gw.mu.Unlock()
	return gw.resent
}

// Fetches returns every fetch the gateway received, in order.
func (gw *Gw) Fetches() []x2.UGFetchMsg {
	gw.mu.Lock()
	defer gw.mu.Unlock()
	return append([]x2.UGFetchMsg(nil), gw.fetchReqs...)
}

// HoldFetches holds every fetch when HOLD, and serves what the fetches are
// owed when it lets them go.
func (gw *Gw) HoldFetches(hold bool) {
	gw.mu.Lock()
	gw.holdFetch = hold
	gw.mu.Unlock()
	gw.serveFetches()
}

// Send sends MSG on every connection, as a gateway does with a report it
// makes on its own, such as an eof report.
func (gw *Gw) Send(msg encoder) {
	gw.mu.Lock()
	conns := append([]*fakeConn(nil), gw.conns...)
	gw.mu.Unlock()
	for _, fc := range conns {
		fc.send(msg)
	}
}

// Cut closes every connection, as a gateway that went away does.
func (gw *Gw) Cut() {
	gw.mu.Lock()
	conns := gw.conns
	gw.conns = nil
	gw.mu.Unlock()
	for _, fc := range conns {
		fc.nc.Close()
	}
}

// Close closes stream NAME on every connection on its own, for REASON (an x2
// Closereason), as a gateway does when it revokes, deletes or preempts.
func (gw *Gw) Close(name string, reason uint8) {
	gw.mu.Lock()
	s := gw.stream(name)
	conns := append([]*fakeConn(nil), gw.conns...)
	gw.mu.Unlock()
	msg := x2.GUCloseStreamMsg{StreamId: s.id}
	msg.Reason.Value = reason
	for _, fc := range conns {
		fc.send(&msg)
	}
}

// Accept returns the client's end of a new connection, and serves the other.
func (gw *Gw) Accept() net.Conn {
	a, b := net.Pipe()
	fc := &fakeConn{nc: b}
	gw.mu.Lock()
	gw.conns = append(gw.conns, fc)
	gw.Ndial++
	gw.mu.Unlock()
	go gw.serve(fc)
	return a
}

// Dialer is an x2.Options.Dialer that dials GW.
func (gw *Gw) Dialer(ctx context.Context, _ int) (net.Conn, error) {
	return gw.Accept(), nil
}

// send writes the frame of MSG to FC.
func (fc *fakeConn) send(msg encoder) {
	buf := make([]byte, msg.Size())
	msg.Encode(buf)
	fc.wmu.Lock()
	defer fc.wmu.Unlock()
	fc.nc.Write(buf)
}

// answerCmd answers the command LINE under ID as x2gw does: stderr text for a
// failed command, the x2rest.Cmdstat footer with its status on stdout, and the
// end of the request with retcode 0, whose text echoes the line.
func (gw *Gw) answerCmd(fc *fakeConn, id x2.RequestId, line string) {
	gw.mu.Lock()
	gw.cmds = append(gw.cmds, line)
	text, fail := gw.CmdFail[line]
	hold := gw.HoldCmd
	gw.mu.Unlock()
	if !hold {
		status := "0"
		if fail {
			fc.send(&x2.GUCmdOutputMsg{RequestId: id, Logcat: []byte("stderr"), Text: []byte(text + "\n")})
			status = "1"
		}
		fc.send(&x2.GUCmdOutputMsg{RequestId: id, Logcat: []byte("stdout"), Text: []byte("x2rest.Cmdstat  lines:0  status:" + status + "  benign:N\n")})
		fc.send(&x2.GUEndRequestMsg{RequestId: id, Text: []byte(line)})
	}
}

// encoder is what every generated message is.
type encoder interface {
	Size() int
	Encode(buf []byte) int
}

// serve answers the frames of FC until it closes.
func (gw *Gw) serve(fc *fakeConn) {
	hdr := make([]byte, 8)
	for {
		if _, err := io.ReadFull(fc.nc, hdr); err != nil {
			return
		}
		n := int(binary.LittleEndian.Uint32(hdr[4:]))
		frame := make([]byte, n)
		copy(frame, hdr)
		if _, err := io.ReadFull(fc.nc, frame[8:]); err != nil {
			return
		}
		if gw.answer(fc, frame) {
			<-gw.deaf
			return
		}
	}
}

// answer answers FRAME on FC, and returns true when the connection goes deaf.
func (gw *Gw) answer(fc *fakeConn, frame []byte) bool {
	t := frameType(frame)
	gw.mu.Lock()
	gw.seen[t]++
	gw.mu.Unlock()
	switch t {
	case x2.UGConnectMsg_Type:
		var in x2.UGConnectMsg
		in.Decode(frame)
		var msg x2.GUConnectMsg
		msg.Init()
		msg.Heartbeat = in.Heartbeat
		msg.Signature.Signature = lib_x2prot.Client_Signature
		msg.Acklevel = gw.Acklevel
		fc.send(&msg)
	case x2.UGAuthMsg_Type:
		msg := x2.GUAuthMsg{Username: []byte("anon")}
		msg.Status.Value = x2.AuthStatus_success
		if gw.RefuseAuth {
			msg.Status.Value = x2.AuthStatus_bad_credentials
		}
		fc.send(&msg)
	case x2.UGCmdMsg_Type:
		var in x2.UGCmdMsg
		in.Decode(frame)
		gw.answerCmd(fc, in.RequestId, string(in.Payload))
	case x2.UGQueryKeyMsg_Type:
		// recorded and left unanswered, so a test answers it when it chooses
		var in x2.UGQueryKeyMsg
		in.Decode(frame)
		var key x2.Key
		key.Decode(in.Key)
		gw.mu.Lock()
		gw.queries = append(gw.queries, Query{RequestId: in.RequestId, Key: string(key.Key)})
		gw.mu.Unlock()
	case x2.UGOpenStreamMsg_Type:
		var in x2.UGOpenStreamMsg
		in.Decode(frame)
		if gw.HoldOpen != nil {
			<-gw.HoldOpen
		}
		if gw.Refuse[string(in.Name)] {
			var e x2.GUErrorMsg
			e.RequestId = in.RequestId
			e.Reason.Value = x2.Reason_Bad_stream_name
			e.Text = in.Name
			fc.send(&e)
			fc.send(&x2.GUEndRequestMsg{RequestId: in.RequestId})
			return false
		}
		gw.mu.Lock()
		name := string(in.Name)
		part, isPart := gw.Parts[name]
		if isPart {
			name = part
		}
		s := gw.stream(name)
		id := s.id
		if isPart {
			id = partOf(id)
		} else if in.Mode.Value == x2.Openmode_lane {
			id.SetLane(2)
		}
		eof := uint64(len(s.recs))
		gw.mu.Unlock()
		if gw.Grant > 0 && in.Mode.Value != x2.Openmode_read {
			fc.send(&x2.GUPubcreditMsg{StreamId: partOf(id), Maxbyte: gw.Grant})
		}
		fc.send(&x2.GUOpenStreamResponseMsg{RequestId: in.RequestId, StreamId: id, EndSeq: eof, Name: []byte(s.name)})
		fc.send(&x2.GUEndRequestMsg{RequestId: in.RequestId})
		return gw.DeafAfterOpen
	case x2.Seqmsg_Type:
		var in x2.Seqmsg
		in.Decode(frame)
		gw.mu.Lock()
		gw.Seqs = append(gw.Seqs, in.Seq.Value)
		s := gw.byId(in.StreamId)
		switch {
		case s == nil:
		case in.Seq.Value < uint64(len(s.recs)):
			gw.resent++
		case in.Seq.Value == uint64(len(s.recs)):
			s.recs = append(s.recs, recordData(in.Payload))
		case in.Seq.Value > uint64(len(s.recs)):
			var ack x2.GUAckMsg
			ack.StreamId = in.StreamId
			ack.BegSeq = in.Seq.Value
			ack.Reason.Value = x2.Reason_Future_seqno
			gw.mu.Unlock()
			fc.send(&ack)
			gw.mu.Lock()
		}
		gw.mu.Unlock()
		gw.serveFetches()
	case x2.UGSyncMsg_Type:
		var in x2.UGSyncMsg
		in.Decode(frame)
		gw.mu.Lock()
		s := gw.byId(in.StreamId)
		eof := uint64(len(s.recs))
		refuse := gw.RefuseSync > 0
		if refuse {
			gw.RefuseSync--
		}
		gw.mu.Unlock()
		if refuse {
			var e x2.GUErrorMsg
			e.RequestId.Init()
			e.Reason.Value = x2.Reason_Request_timeout
			e.Text = []byte(s.name)
			fc.send(&e)
		} else {
			fc.send(&x2.GUSyncMsg{StreamId: s.id, Eof: eof})
		}
	case x2.UGCloseStreamMsg_Type:
		var in x2.UGCloseStreamMsg
		in.Decode(frame)
		msg := x2.GUCloseStreamMsg{StreamId: streamOf(in.StreamId)}
		msg.Reason.Value = x2.Closereason_userreq
		fc.send(&msg)
	case x2.UGFetchMsg_Type:
		var in x2.UGFetchMsg
		in.Decode(frame)
		gw.mu.Lock()
		gw.fetchReqs = append(gw.fetchReqs, in)
		f := &fakeFetch{req: in.RequestId, s: gw.byId(in.StreamId), next: in.BegSeq, end: in.EndSeq}
		if in.StreamId.Stream() == partOf(in.StreamId).Stream() {
			f.part = true
			f.next -= PartBase
			if f.end != ^uint64(0) {
				f.end -= PartBase
			}
		}
		fc.fetches = append(fc.fetches, f)
		gw.mu.Unlock()
		gw.serveFetches()
	case x2.UGPubMsg_Type:
		var in x2.UGPubMsg
		in.Decode(frame)
		gw.mu.Lock()
		s := gw.byId(in.StreamId)
		beg := uint64(len(s.recs))
		for rest := in.Record; len(rest) >= 8; {
			n := messageLength(rest)
			if n == 0 {
				break
			}
			s.recs = append(s.recs, recordData(rest[:n]))
			rest = rest[n:]
		}
		end := uint64(len(s.recs))
		gw.mu.Unlock()
		ack := x2.GUAckMsg{RequestId: in.RequestId, StreamId: in.StreamId, BegSeq: beg, EndSeq: end}
		ack.Reason.Value = x2.Reason_Success
		fc.send(&ack)
		gw.serveFetches()
	case x2.UGPubcreditMsg_Type:
		var in x2.UGPubcreditMsg
		in.Decode(frame)
		fc.send(&x2.GUPubcreditMsg{StreamId: in.StreamId, Maxbyte: in.Nbyte + gw.Grant})
	case x2.UGEndRequestMsg_Type:
		var in x2.UGEndRequestMsg
		in.Decode(frame)
		retcode := int32(0)
		gw.mu.Lock()
		for i, f := range fc.fetches {
			if f.req == in.RequestId {
				fc.fetches = append(fc.fetches[:i], fc.fetches[i+1:]...)
				retcode = 1
				break
			}
		}
		gw.mu.Unlock()
		fc.send(&x2.GUEndRequestMsg{RequestId: in.RequestId, Retcode: retcode, Text: in.Text})
	}
	return false
}

// byId returns the stream ID names, lane axis absent, or the one stream of
// the partition ID names.  The caller holds mu.
func (gw *Gw) byId(id x2.StreamId) *fakeStream {
	for _, s := range gw.streams {
		if s.id.Value == streamOf(id).Value || (id.Stream() == partOf(id).Stream() && s.id.Part() == id.Part()) {
			return s
		}
	}
	return nil
}

// serveFetches delivers every record a fetch of any connection is owed, ends every fetch whose range is
// read, and cuts once when CutAfter says so.
func (gw *Gw) serveFetches() {
	gw.mu.Lock()
	conns := append([]*fakeConn(nil), gw.conns...)
	if gw.holdFetch {
		conns = nil
	}
	gw.mu.Unlock()
	for _, fc := range conns {
		for {
			gw.mu.Lock()
			var f *fakeFetch
			var txn x2.Txnmsg
			ended := false
			cut := false
			failed := false
			for i, ff := range fc.fetches {
				have := uint64(len(ff.s.recs))
				if ff.next >= ff.end {
					fc.fetches = append(fc.fetches[:i], fc.fetches[i+1:]...)
					f, ended = ff, true
					break
				}
				if ff.next < have {
					// a record is whole, and holds the two messages at 2k and
					// 2k+1 when both are there, so a fetch from 2k+1 starts
					// with a record whose head it read before
					f = ff
					first, nmsg := ff.next, uint64(1)
					if pair := ff.next &^ 1; pair+1 < have {
						first, nmsg = pair, 2
					}
					var payload []byte
					for k := uint64(0); k < nmsg; k++ {
						payload = append(payload, encodeRaw(ff.s.recs[first+k])...)
					}
					txn = x2.Txnmsg{StreamId: ff.s.id, PartSeq: algo.SeqType{Value: 1000 + first}, StreamSeq: algo.SeqType{Value: first},
						LaneSeq: algo.SeqType{Value: seqNone}, Nmsg: uint16(nmsg), Payload: payload,
						SeqTime: algo.UnTime{Value: 7}, EventTime: algo.UnTime{Value: 8}}
					ff.next = first + nmsg
					if gw.FailAfter > 0 {
						gw.FailAfter -= int(nmsg)
						if gw.FailAfter <= 0 {
							gw.FailAfter = 0
							failed = true
							fc.fetches = append(fc.fetches[:i], fc.fetches[i+1:]...)
						}
					}
					if gw.CutAfter > 0 {
						gw.CutAfter -= int(nmsg)
						cut = gw.CutAfter <= 0
						if cut {
							gw.CutAfter = 0
						}
					}
					break
				}
			}
			gw.mu.Unlock()
			if f == nil {
				break
			}
			if ended {
				fc.send(&x2.GUEndRequestMsg{RequestId: f.req})
				continue
			}
			fc.send(&txn)
			if failed {
				fc.send(&x2.GUEndRequestMsg{RequestId: f.req, Retcode: 1, Text: []byte("fetch failed")})
			}
			if cut {
				gw.Cut()
				return
			}
		}
	}
}

// encodeRaw returns DATA as an x2.RawMsg frame.
func encodeRaw(data []byte) []byte {
	rec := x2.RawMsg{Data: data}
	buf := make([]byte, rec.Size())
	rec.Encode(buf)
	return buf
}

// frameType returns the type word of the frame at the head of FRAME.
func frameType(frame []byte) uint32 {
	return binary.LittleEndian.Uint32(frame)
}

// messageLength returns the length of the message at the head of BUF, and zero
// when BUF is shorter than a header or the length it declares runs past BUF.
func messageLength(buf []byte) int {
	if len(buf) < 8 {
		return 0
	}
	n := int(binary.LittleEndian.Uint32(buf[4:]))
	if n < 8 || n > len(buf) {
		return 0
	}
	return n
}

// recordData returns the data of an x2.RawMsg, and any other payload whole.
func recordData(payload []byte) []byte {
	var rec x2.RawMsg
	if len(payload) >= 8 && frameType(payload) == x2.RawMsg_Type && rec.Decode(payload) == nil {
		return rec.Data
	}
	return payload
}

// partOf returns the partition container of ID.
func partOf(id x2.StreamId) x2.StreamId {
	var ret x2.StreamId
	ret.Init()
	ret.SetPart(id.Part())
	return ret
}

// streamOf returns the stream container of ID: its lane axis absent.
func streamOf(id x2.StreamId) x2.StreamId {
	var ret x2.StreamId
	ret.Init()
	ret.SetPart(id.Part())
	ret.SetStream(id.Stream())
	return ret
}

// seqNone is the position a record carries on an axis it has none on.
const seqNone = ^uint64(0)
