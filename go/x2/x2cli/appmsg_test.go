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
// Source: go/x2/x2cli/appmsg_test.go
//
// The app type numbers of the x2cli library, driven by gateway frames: the ask
// for a layout's number, its answer and its end, the ask again after a lost
// connection, and the translation of a message inside a wrapper.  The
// conformance comptest atf_x2cli.Appmsg checks the rest against lib_x2cli.

package x2cli

import (
	"bytes"
	"encoding/binary"
	"testing"

	"algox2/go/gen/ams"
	"algox2/go/gen/x2"
	"algox2/go/gen/x2db"
	"algox2/go/lib_x2prot"
)

// orderLayout is the canonical text of the layout of
// ams.SampMengNewOrderReqMsg, type 2004, as atf_x2cli.Appmsg stores it.
const orderLayout = "gendb.msg  ctype:ams.SampMengNewOrderReqMsg  payloadhdr:ams.MsgHeader  type:2004  len:33  comment:\"\"\n" +
	"gendb.msgfield  msgfield:ams.SampMengNewOrderReqMsg/ioc  fldtype:fixed  arg:bool  offset:8  width:1  aux:0\n"

// otherLayout is a second app's layout of type 2004.
const otherLayout = "gendb.msg  ctype:ams.OtherAppMsg  payloadhdr:ams.MsgHeader  type:2004  len:12  comment:\"\"\n"

// encode returns the frame of MSG.
func encode(msg cliMsg) []byte {
	buf := make([]byte, msg.Size())
	msg.Encode(buf)
	return buf
}

// login brings C, started or after a lost connection, to a logged-in
// connection: the dial answers, then the connect and the login.
func login(c *X2cli) {
	c.Dialed(true)
	var connect x2.GUConnectMsg
	connect.Init()
	c.Frame(encode(&connect))
	auth := x2.GUAuthMsg{Status: x2.AuthStatus{Value: x2.AuthStatus_success}}
	c.Frame(encode(&auth))
}

// cmds returns the commands among OUTS that went to the gateway.
func cmds(outs []Out) []x2.UGCmdMsg {
	var ret []x2.UGCmdMsg
	for _, out := range outs {
		for buf := out.Frame; out.Kind == OutSend && len(buf) >= 8; {
			n := int(binary.LittleEndian.Uint32(buf[4:]))
			var cmd x2.UGCmdMsg
			if cliType(buf) == x2.UGCmdMsg_Type && cmd.Decode(buf[:n]) == nil {
				ret = append(ret, cmd)
			}
			buf = buf[n:]
		}
	}
	return ret
}

// events returns the events among OUTS of type T.
func events[T any](outs []Out) []T {
	var ret []T
	for _, out := range outs {
		if ev, ok := out.Event.(T); ok {
			ret = append(ret, ev)
		}
	}
	return ret
}

// output returns the frame of an output message of command ID on LOGCAT.
func output(id x2.RequestId, logcat, text string) []byte {
	return encode(&x2.GUCmdOutputMsg{RequestId: id, Logcat: []byte(logcat), Text: []byte(text)})
}

// started returns an x2cli library that was started.
func started() *X2cli {
	c := New(Config{ProcId: ams.ProcId{Value: 7}, ConnMaxRetry: 5})
	c.Start()
	c.Take()
	return c
}

// Register a layout before the login, log in, answer the ask with the number
// and then the status line, and end it, and check that the app hears the
// layout once:
//  1. Register the order layout, and check that no command goes out.
//  2. Log in, and check that one appmsg -create command of the layout's id goes
//     out.
//  3. Answer it with the x2db.appmsg row the office prints for the first number
//     of the range, type:first, and check that one UAAppmsgMsg carries it.
//  4. Answer the status line and the end, and check that neither reaches the
//     app.
func TestAppmsgSettle(t *testing.T) {
	c := started()
	if r := c.AppmsgRegister([]byte(orderLayout)); r != nil {
		t.Fatalf("AppmsgRegister: %v", r)
	}
	if n := len(cmds(c.Take())); n != 0 {
		t.Fatalf("%d commands before the login", n)
	}
	login(c)
	sent := cmds(c.Take())
	id := lib_x2prot.SchemaIdText(lib_x2prot.GetSchemaId(x2.Schemakind_openacr, "ams.SampMengNewOrderReqMsg", orderLayout))
	if len(sent) != 1 || string(sent[0].Payload) != "appmsg "+id+" -create" {
		t.Fatalf("the login sent %+v", sent)
	}
	ask := sent[0].RequestId
	c.Frame(output(ask, "stdout", "x2db.appmsg  appmsg:"+id+"  type:first  ctype:ams.SampMengNewOrderReqMsg  comment:\"\"\n"))
	got := events[*x2.UAAppmsgMsg](c.Take())
	if len(got) != 1 || got[0].ClusterType != x2db.Appmsg_type_first || got[0].LocalType != 2004 || len(got[0].Error) != 0 {
		t.Fatalf("the answer told %+v", got)
	}
	c.Frame(output(ask, "stdout", "x2rest.Cmdstat  status:0  lines:1\n"))
	c.Frame(encode(&x2.GUEndRequestMsg{RequestId: ask}))
	outs := c.Take()
	if n := len(events[*x2.UAAppmsgMsg](outs)) + len(events[*x2.UAGwMsg](outs)); n != 0 {
		t.Fatalf("the status line and the end reached the app: %d events", n)
	}
}

// Lose the connection while an ask is out, and check that the next login asks
// again under a new id, and that an answer to the first ask reaches the app:
//  1. Register the order layout and log in.
//  2. Lose the connection, and log in again.
//  3. Check that a second ask goes out under another request id.
//  4. Answer the first ask, and check that the answer reaches the app as a
//     UAGwMsg, and no UAAppmsgMsg comes.
func TestAppmsgLoginAsksAgain(t *testing.T) {
	c := started()
	c.AppmsgRegister([]byte(orderLayout))
	login(c)
	first := cmds(c.Take())
	c.Lost()
	c.Tick(1)
	c.Take()
	login(c)
	second := cmds(c.Take())
	if len(first) != 1 || len(second) != 1 || first[0].RequestId == second[0].RequestId {
		t.Fatalf("asks %+v then %+v", first, second)
	}
	c.Frame(output(first[0].RequestId, "stderr", "late"))
	outs := c.Take()
	if len(events[*x2.UAGwMsg](outs)) != 1 || len(events[*x2.UAAppmsgMsg](outs)) != 0 {
		t.Fatalf("the late answer told %+v", outs)
	}
}

// End an ask with no answer, register a second layout of the app's number,
// and register texts that are no layout, and check each refusal:
//  1. Register the order layout, log in, refuse it on stderr twice, and end the
//     ask.  Check that one UAAppmsgMsg carries the first line.
//  2. Register a second layout, log in again after a loss, and end its ask with
//     no output.  Check that the end refuses it.
//  3. Register a second layout of type 2004, and check that it is refused at
//     once, naming the first, and that no ask goes out for it.
//  4. Check that a text with no gendb.msg row is refused why 3.
func TestAppmsgRefuse(t *testing.T) {
	c := started()
	c.AppmsgRegister([]byte(orderLayout))
	login(c)
	ask := cmds(c.Take())[0].RequestId
	c.Frame(output(ask, "stderr", "appmsg: no layout"))
	c.Frame(output(ask, "stderr", "a second line"))
	c.Frame(encode(&x2.GUEndRequestMsg{RequestId: ask}))
	got := events[*x2.UAAppmsgMsg](c.Take())
	if len(got) != 1 || string(got[0].Error) != "appmsg: no layout" || got[0].ClusterType != 0 {
		t.Fatalf("the refusal told %+v", got)
	}
	c2 := started()
	c2.AppmsgRegister([]byte(orderLayout))
	login(c2)
	ask = cmds(c2.Take())[0].RequestId
	c2.Frame(encode(&x2.GUEndRequestMsg{RequestId: ask}))
	got = events[*x2.UAAppmsgMsg](c2.Take())
	if len(got) != 1 || string(got[0].Error) != "the office gave the layout no type number" {
		t.Fatalf("the end told %+v", got)
	}
	c2.AppmsgRegister([]byte(otherLayout))
	outs := c2.Take()
	got = events[*x2.UAAppmsgMsg](outs)
	if len(got) != 1 || !bytes.HasPrefix(got[0].Error, []byte("ams.SampMengNewOrderReqMsg registered type 2004 already, under layout ")) || len(cmds(outs)) != 0 {
		t.Fatalf("the second layout told %+v", got)
	}
	if r := c2.AppmsgRegister([]byte("no layout here")); r == nil || r.Why != x2.Refusal_why_unknown {
		t.Fatalf("a text with no gendb.msg row: %v", r)
	}
	if r := New(Config{}).AppmsgRegister([]byte(orderLayout)); r == nil || r.Why != x2.Refusal_why_not_running {
		t.Fatalf("a register before Start: %v", r)
	}
}

// Translate a message of the order layout inside a keyed message both ways,
// and check that only the inner type changes and the app's bytes stay as
// written:
//  1. Register the order layout, and settle it with the number 0x80000005.
//  2. Check that a keyed message wrapping a 2004 message is unsettled before the
//     answer and settled after it.
//  3. Translate the payload out, and check that the copy carries 0x80000005 in
//     the inner header and the original 2004.
//  4. Translate the copy in as a record's payload, and check that it reads 2004
//     again.
func TestAppmsgTranslate(t *testing.T) {
	c := started()
	c.AppmsgRegister([]byte(orderLayout))
	login(c)
	ask := cmds(c.Take())[0].RequestId
	inner := make([]byte, 12)
	binary.LittleEndian.PutUint32(inner[0:], 2004)
	binary.LittleEndian.PutUint32(inner[4:], 12)
	keyed := encode(&x2.KeyedMsg{Key: []byte("k1"), Payload: inner})
	if c.appmsgOutQ(keyed) {
		t.Fatal("an unsettled layout's message may go out")
	}
	id := lib_x2prot.SchemaIdText(lib_x2prot.GetSchemaId(x2.Schemakind_openacr, "ams.SampMengNewOrderReqMsg", orderLayout))
	c.Frame(output(ask, "stdout", "x2db.appmsg  appmsg:"+id+"  type:2147483653\n"))
	if !c.appmsgOutQ(keyed) {
		t.Fatal("a settled layout's message may not go out")
	}
	out := c.appmsgOut(keyed)
	at := len(keyed) - len(inner)
	if binary.LittleEndian.Uint32(out[at:]) != 0x80000005 || binary.LittleEndian.Uint32(keyed[at:]) != 2004 || binary.LittleEndian.Uint32(out) != x2.KeyedMsg_Type {
		t.Fatalf("out %x from %x", out, keyed)
	}
	c.appmsgInTxn(out)
	if binary.LittleEndian.Uint32(out[at:]) != 2004 {
		t.Fatalf("in %x", out)
	}
}

// Answer an ask with a stderr line from another office ahead of the writer's
// row, and check that the row settles the layout:
//  1. Register the order layout and log in.
//  2. Answer with a timeout of node 1's office on stderr, and check that the
//     app hears nothing.
//  3. Answer with the writer's x2db.appmsg row, and check that one UAAppmsgMsg
//     carries the number and no refusal.
//  4. End the ask, and check that the app hears nothing more.
func TestAppmsgRowAfterStderr(t *testing.T) {
	c := started()
	c.AppmsgRegister([]byte(orderLayout))
	login(c)
	ask := cmds(c.Take())[0].RequestId
	id := lib_x2prot.SchemaIdText(lib_x2prot.GetSchemaId(x2.Schemakind_openacr, "ams.SampMengNewOrderReqMsg", orderLayout))
	c.Frame(output(ask, "stderr", "timed out: at x2txn-1-0 appmsg"))
	if got := events[*x2.UAAppmsgMsg](c.Take()); len(got) != 0 {
		t.Fatalf("the stderr line told %+v", got)
	}
	c.Frame(output(ask, "stdout", "x2db.appmsg  appmsg:"+id+"  type:first  ctype:ams.SampMengNewOrderReqMsg  comment:\"\"\n"))
	got := events[*x2.UAAppmsgMsg](c.Take())
	if len(got) != 1 || got[0].ClusterType != x2db.Appmsg_type_first || len(got[0].Error) != 0 {
		t.Fatalf("the row told %+v", got)
	}
	c.Frame(encode(&x2.GUEndRequestMsg{RequestId: ask}))
	if got := events[*x2.UAAppmsgMsg](c.Take()); len(got) != 0 {
		t.Fatalf("the end told %+v", got)
	}
}

// Register layouts whose type numbers lie outside the app's numbers, and check
// that each is refused at once with no ask:
//  1. Register a layout of type 0 and one of type 0x80000000.
//  2. Check that each is told once, refused with the range in its text, and
//     that no command goes out after the login.
func TestAppmsgOutsideType(t *testing.T) {
	c := started()
	c.AppmsgRegister([]byte("gendb.msg  ctype:ams.Zero  payloadhdr:ams.MsgHeader  type:0  len:8  comment:\"\"\n"))
	c.AppmsgRegister([]byte("gendb.msg  ctype:ams.High  payloadhdr:ams.MsgHeader  type:2147483648  len:8  comment:\"\"\n"))
	got := events[*x2.UAAppmsgMsg](c.Take())
	if len(got) != 2 || string(got[0].Error) != "ams.Zero has type 0, outside the app's numbers 1 to 2147483647" || string(got[1].Error) != "ams.High has type 2147483648, outside the app's numbers 1 to 2147483647" {
		t.Fatalf("the layouts told %+v", got)
	}
	login(c)
	if n := len(cmds(c.Take())); n != 0 {
		t.Fatalf("%d asks for refused layouts", n)
	}
}

// Register a layout the office refused, register it again, and check that the
// second registration asks again and a refusal of the x2cli library's does not:
//  1. Register the order layout, log in, and end its ask with a stderr line, as
//     the office's refusal.  Check that one UAAppmsgMsg carries the line.
//  2. Register the same text again.  Check that a second ask goes out under
//     another request id, and that the app hears nothing yet.
//  3. Answer it with the number, and check that one UAAppmsgMsg carries the
//     number and no refusal.
//  4. Register a layout of type 0, then the same text again.  Check that it is
//     told once and that no ask goes out for it.
func TestAppmsgRegisterAgain(t *testing.T) {
	c := started()
	c.AppmsgRegister([]byte(orderLayout))
	login(c)
	first := cmds(c.Take())[0].RequestId
	c.Frame(output(first, "stderr", "timed out: no ack for a type record"))
	c.Frame(encode(&x2.GUEndRequestMsg{RequestId: first}))
	got := events[*x2.UAAppmsgMsg](c.Take())
	if len(got) != 1 || string(got[0].Error) != "timed out: no ack for a type record" {
		t.Fatalf("the refusal told %+v", got)
	}
	c.AppmsgRegister([]byte(orderLayout))
	outs := c.Take()
	again := cmds(outs)
	if len(again) != 1 || again[0].RequestId == first || len(events[*x2.UAAppmsgMsg](outs)) != 0 {
		t.Fatalf("the second registration sent %+v and told %+v", again, events[*x2.UAAppmsgMsg](outs))
	}
	id := lib_x2prot.SchemaIdText(lib_x2prot.GetSchemaId(x2.Schemakind_openacr, "ams.SampMengNewOrderReqMsg", orderLayout))
	c.Frame(output(again[0].RequestId, "stdout", "x2db.appmsg  appmsg:"+id+"  type:first  ctype:ams.SampMengNewOrderReqMsg  comment:\"\"\n"))
	got = events[*x2.UAAppmsgMsg](c.Take())
	if len(got) != 1 || got[0].ClusterType != x2db.Appmsg_type_first || len(got[0].Error) != 0 {
		t.Fatalf("the second answer told %+v", got)
	}
	zero := []byte("gendb.msg  ctype:ams.Zero  payloadhdr:ams.MsgHeader  type:0  len:8  comment:\"\"\n")
	c.AppmsgRegister(zero)
	c.AppmsgRegister(zero)
	outs = c.Take()
	if n := len(events[*x2.UAAppmsgMsg](outs)); n != 1 || len(cmds(outs)) != 0 {
		t.Fatalf("the type 0 layout told %d times and sent %+v", n, cmds(outs))
	}
}

// Hand the x2cli library the answer of a query whose records carry a message of
// a registered layout under the cluster's number, and check that the app reads
// the answer with its own number, as lib_x2cli's AppmsgIn gives it:
//  1. Register the order layout, and settle it with the number 0x80000005.
//  2. Hand a GUQueryRecMsg whose records are a Txnmsg that carries a keyed
//     message around a 0x80000005 message and a 0x80000006 message, and a
//     keyed message with no payload, a key miss.
//  3. Check that one UAGwMsg reaches the app, and that in it the first inner
//     message reads 2004, the second keeps 0x80000006, and the rest of the
//     bytes are as the gateway sent them.
func TestAppmsgQueryRec(t *testing.T) {
	c := started()
	c.AppmsgRegister([]byte(orderLayout))
	login(c)
	ask := cmds(c.Take())[0].RequestId
	id := lib_x2prot.SchemaIdText(lib_x2prot.GetSchemaId(x2.Schemakind_openacr, "ams.SampMengNewOrderReqMsg", orderLayout))
	c.Frame(output(ask, "stdout", "x2db.appmsg  appmsg:"+id+"  type:2147483653\n"))
	c.Take()
	mine := make([]byte, 12)
	binary.LittleEndian.PutUint32(mine[0:], 0x80000005)
	binary.LittleEndian.PutUint32(mine[4:], 12)
	other := make([]byte, 12)
	binary.LittleEndian.PutUint32(other[0:], 0x80000006)
	binary.LittleEndian.PutUint32(other[4:], 12)
	keyed := encode(&x2.KeyedMsg{Key: []byte("k1"), Payload: mine})
	txn := encode(&x2.Txnmsg{Nmsg: 2, Payload: append(append([]byte(nil), keyed...), other...)})
	miss := encode(&x2.KeyedMsg{Key: []byte("k2")})
	answer := encode(&x2.GUQueryRecMsg{RequestId: x2.RequestId{Value: 9}, Rec: append(append([]byte(nil), txn...), miss...)})
	want := append([]byte(nil), answer...)
	binary.LittleEndian.PutUint32(want[bytes.Index(want, mine):], 2004)
	c.Frame(answer)
	got := events[*x2.UAGwMsg](c.Take())
	if len(got) != 1 {
		t.Fatalf("the answer reached the app as %d messages", len(got))
	}
	if !bytes.Equal(got[0].Msg, want) {
		t.Fatalf("the app read %x, want %x", got[0].Msg, want)
	}
}
