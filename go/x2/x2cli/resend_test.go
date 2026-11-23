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
// Source: go/x2/x2cli/resend_test.go
//

// The owed sync and the owed close of a stream after a lost connection, when
// the gateway answers the read reopen and the write reopen in either order.

package x2cli

import (
	"encoding/binary"
	"fmt"
	"strings"
	"testing"

	"algox2/go/gen/ams"
	"algox2/go/gen/lib_x2prot"
	"algox2/go/gen/x2"
)

// wire drives an x2cli library with the frames a gateway sends and the reports
// a loop makes, and writes down what the library sends and tells.
type wire struct {
	t     *testing.T
	c     *X2cli
	sid   x2.StreamId  // the stream the gateway answers every open with
	wopen x2.RequestId // the write reopen the library sent last
	ropen x2.RequestId // the read reopen the library sent last
}

// newWire starts an x2cli library and logs it in.
func newWire(t *testing.T) *wire {
	Check = true
	w := &wire{t: t, c: New(Config{ProcId: ams.ProcId{Value: 7}, ConnMaxRetry: 3})}
	w.sid.Init()
	w.sid.SetPart(1)
	w.sid.SetStream(1)
	w.c.Start()
	w.login()
	return w
}

// login answers the dial, the connect and the login of a connection, and
// returns what the library made after the login.
func (w *wire) login() string {
	w.c.Dialed(true)
	var connect x2.GUConnectMsg
	connect.Init()
	connect.Signature.Signature = lib_x2prot.Client_Signature
	w.frame(&connect)
	w.take()
	var auth x2.GUAuthMsg
	auth.Status.Value = x2.AuthStatus_success
	w.frame(&auth)
	return w.take()
}

// frame gives the library the frame of MSG, as the gateway sends it.
func (w *wire) frame(msg cliMsg) {
	buf := make([]byte, msg.Size())
	msg.Encode(buf)
	w.c.Frame(buf)
}

// take returns what the library made since the last take, as words in the order
// it made them.  A frame to the gateway is one word, such as sync, and an event
// is the name of its message, such as Opened.
func (w *wire) take() string {
	var words []string
	for _, out := range w.c.Take() {
		switch out.Kind {
		case OutSend:
			for frame := out.Frame; len(frame) >= 8; {
				n := int(binary.LittleEndian.Uint32(frame[4:]))
				words = append(words, w.name(frame[:n]))
				frame = frame[n:]
			}
		case OutEvent:
			word := strings.TrimSuffix(strings.TrimPrefix(fmt.Sprintf("%T", out.Event), "*x2.UA"), "Msg")
			if end, ok := out.Event.(*x2.UASyncEndMsg); ok {
				word = fmt.Sprintf("%s%d", word, end.Why)
			}
			if end, ok := out.Event.(*x2.UAFetchEndMsg); ok {
				word = fmt.Sprintf("%s%d", word, end.Retcode)
			}
			words = append(words, word)
		}
	}
	return strings.Join(words, " ")
}

// name returns the word for FRAME, a frame the library sent.  It notes the id
// of each reopen it finds.
func (w *wire) name(frame []byte) string {
	switch cliType(frame) {
	case x2.UGOpenStreamMsg_Type:
		var msg x2.UGOpenStreamMsg
		msg.Decode(frame)
		if msg.Mode.Value == x2.Openmode_read {
			w.ropen = msg.RequestId
			return "open-read"
		}
		w.wopen = msg.RequestId
		return "open-write"
	case x2.UGSyncMsg_Type:
		return "sync"
	case x2.UGCloseStreamMsg_Type:
		return "close"
	case x2.UGFetchMsg_Type:
		return "fetch"
	}
	return fmt.Sprintf("type%d", cliType(frame))
}

// answer gives the library the gateway's answer to the open under request id ID,
// for the stream at eof 3, and then the end of the open.
func (w *wire) answer(id x2.RequestId) {
	w.frame(&x2.GUOpenStreamResponseMsg{RequestId: id, StreamId: w.sid, EndSeq: 3, Name: []byte("w1")})
	w.frame(&x2.GUEndRequestMsg{RequestId: id})
}

// refuse gives the library the gateway's refusal of the open under request id
// ID, and then the end of the open.
func (w *wire) refuse(id x2.RequestId) {
	var e x2.GUErrorMsg
	e.RequestId = id
	e.Reason.Value = x2.Reason_Bad_stream_name
	w.frame(&e)
	w.frame(&x2.GUEndRequestMsg{RequestId: id})
}

// answerSyncAndClose gives the library the gateway's answers to the sync and
// the close it sent, in that order.
func (w *wire) answerSyncAndClose() {
	w.frame(&x2.GUSyncMsg{StreamId: w.sid, Eof: 3})
	closed := x2.GUCloseStreamMsg{StreamId: w.sid}
	closed.Reason.Value = x2.Closereason_userreq
	w.frame(&closed)
}

// check fails the test unless WANT is what the library made since the last take.
func (w *wire) check(what, want string) {
	w.t.Helper()
	if got := w.take(); got != want {
		w.t.Fatalf("%s: got %q, want %q", what, got, want)
	}
}

// open opens the stream under the app's request id VALUE in MODE, and answers
// it.
func (w *wire) open(value uint64, mode uint8) {
	w.t.Helper()
	id := x2.RequestId{ProcId: ams.ProcId{Value: 7}, Value: value}
	if r := w.c.Open(id, mode, 'A', "w1"); r != nil {
		w.t.Fatalf("open refused: %v", r)
	}
	w.take()
	w.answer(id)
	w.check("open answer", "Opened OpenEnd")
}

// lose loses the connection and logs in again, and checks that the login
// reopens the write role and then the read role.
func (w *wire) lose() {
	w.t.Helper()
	w.c.Lost()
	w.check("lost", "Disconnected")
	w.c.Tick(1)
	if got := w.login(); got != "AuthOk open-write open-read" {
		w.t.Fatalf("login: got %q", got)
	}
}

// Lose the connection while the app owes the sync and the close of a stream it
// appends to, and answer the two reopens on the next connection.  Check that
// the close goes out right behind the sync, at the write answer, whether the
// read answer or the write answer comes first:
// 1. Open a stream for append, sync it and close it, and lose the connection
// before either is answered.
// 2. Log in again, which reopens the write role under one request id and the
// read role under the next.
// 3. Answer the read reopen first, and check that nothing goes out, because the
// sync waits for the write role and the close waits behind the sync.
// 4. Answer the write reopen, and check that the sync goes out, and the close
// right behind it.
// 5. Answer the sync and the close, and check that the app hears both.
// 6. Do the same with the write answer first, and check that the sync and the
// close go out at once and the read answer sends nothing more.
func TestResendCloseBehindSync(t *testing.T) {
	for _, readFirst := range []bool{true, false} {
		w := newWire(t)
		w.open(1, x2.Openmode_append)
		w.c.Sync(w.sid)
		w.c.CloseStream(w.sid)
		w.check("sync and close", "sync close")
		w.lose()
		if readFirst {
			w.answer(w.ropen)
			w.check("read answer", "")
			w.answer(w.wopen)
			w.check("write answer", "sync close Opened")
		} else {
			w.answer(w.wopen)
			w.check("write answer", "sync close Opened")
			w.answer(w.ropen)
			w.check("read answer", "")
		}
		w.answerSyncAndClose()
		w.check("sync and close answers", "SyncEnd0 Closed")
	}
}

// Refuse the write reopen of a stream whose read reopen answered first, while the
// app owes the sync and the close, and check that the sync ends and the close
// goes out at the refusal's end:
// 1. Open a stream for append, sync it and close it, and lose the connection
// before either is answered.
// 2. Log in again, and answer the read reopen, and check that nothing goes out.
// 3. Refuse the write reopen, and check that the app hears its sync end with
// reason 2, that no sync goes out, and that the close goes out at the end.
// 4. Answer the close, and check that the app hears it.
func TestResendRefusedWriteReopenSendsClose(t *testing.T) {
	w := newWire(t)
	w.open(1, x2.Openmode_append)
	w.c.Sync(w.sid)
	w.c.CloseStream(w.sid)
	w.check("sync and close", "sync close")
	w.lose()
	w.answer(w.ropen)
	w.check("read answer", "")
	w.refuse(w.wopen)
	w.check("write refusal", "WriteEnd GwError SyncEnd2 close")
	closed := x2.GUCloseStreamMsg{StreamId: w.sid}
	closed.Reason.Value = x2.Closereason_userreq
	w.frame(&closed)
	w.check("close answer", "Closed")
}

// Close a stream while its sync waits for the write reopen, and check that the
// close goes out behind the sync at the write answer:
// 1. Open a stream for append and for read, and sync it, and lose the
// connection before the sync is answered.
// 2. Log in again, and answer the read reopen first, which opens the stream on
// the connection with its write role still to come.
// 3. Close the stream, and check that nothing goes out.
// 4. Answer the write reopen, and check that the sync goes out, and the close
// right behind it.
func TestCloseWaitsBehindWaitingSync(t *testing.T) {
	w := newWire(t)
	w.open(1, x2.Openmode_append)
	w.open(2, x2.Openmode_read)
	w.c.Sync(w.sid)
	w.check("sync", "sync")
	w.lose()
	w.answer(w.ropen)
	w.check("read answer", "Opened")
	if r := w.c.CloseStream(w.sid); r != nil {
		t.Fatalf("close refused: %v", r)
	}
	w.check("close", "")
	w.answer(w.wopen)
	w.check("write answer", "sync close Opened")
	w.answerSyncAndClose()
	w.check("sync and close answers", "SyncEnd0 Closed")
}

// Name the cluster the gateway must announce, and check that an answer for
// another cluster ends the library before the login goes out, as lib_x2cli
// ends with cluster_mismatch:
//  1. Set Env prod and a token, dial, and answer the connect as cluster dev.
//  2. Check that the library sends no login, ends, and names dev in Mismatch.
//  3. Do it again with an answer as prod, and check that the login goes out.
func TestClusterMismatch(t *testing.T) {
	for _, c := range []struct {
		announced string
		want      string
		mismatch  string
	}{{"dev", "Disconnected Ended", "prod dev"}, {"prod", fmt.Sprintf("type%d", x2.UGAuthMsg_Type), " "}} {
		w := &wire{t: t, c: New(Config{ProcId: ams.ProcId{Value: 7}, ConnMaxRetry: 3, Token: []byte("tok"), Env: "prod"})}
		w.c.Start()
		w.c.Dialed(true)
		w.take()
		var connect x2.GUConnectMsg
		connect.Init()
		connect.Signature.Signature = lib_x2prot.Client_Signature
		connect.Clustername = []byte(c.announced)
		w.frame(&connect)
		if got := w.take(); got != c.want {
			t.Errorf("announced %s: made %q, want %q", c.announced, got, c.want)
		}
		if intended, announced := w.c.Mismatch(); intended+" "+announced != c.mismatch {
			t.Errorf("announced %s: Mismatch = %q %q", c.announced, intended, announced)
		}
	}
}

// Lose the connection while the app reads a stream it holds for read and for
// append, and answer the write reopen before the read reopen.  Check that the
// fetch waits for the read reopen, which sends it when it opens the read role
// and ends it with retcode 1 when it is refused (lib_x2cli's StreamReread):
// 1. Open a stream for read and for append, fetch it from 0, and lose the
// connection.
// 2. Answer the write reopen, and check that the app hears it and that no fetch
// goes out.
// 3. Refuse the read reopen, and check that the app hears the refusal and then
// the fetch's end with retcode 1, and that no fetch goes out.
// 4. Do the same with the read reopen answered, and check that the fetch goes out
// at the read reopen's end.
func TestFetchWaitsForReadReopen(t *testing.T) {
	for _, refused := range []bool{true, false} {
		w := newWire(t)
		w.open(1, x2.Openmode_read)
		w.open(2, x2.Openmode_append)
		id := x2.RequestId{ProcId: ams.ProcId{Value: 7}, Value: 3}
		if r := w.c.Fetch(id, w.sid, 0, 10, x2.FetchFlags{}); r != nil {
			t.Fatalf("fetch refused: %v", r)
		}
		w.check("fetch", "fetch")
		w.lose()
		w.answer(w.wopen)
		w.check("write answer", "Opened")
		if refused {
			w.refuse(w.ropen)
			w.check("read refusal", "GwError FetchEnd1")
		} else {
			w.answer(w.ropen)
			w.check("read answer", "Opened fetch")
		}
	}
}
