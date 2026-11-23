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
// Source: go/x2/x2cli/appmsg.go
//
// An app numbers its own openacr messages without regard to X2's numbers or to
// another app's, so two apps on one cluster can use one number.  The office
// gives each layout a number of its own from the range kept for them
// (x2db.Appmsg_type_first and up).  The app keeps its own numbers, and the
// x2cli library translates at the boundary, as lib_x2cli's appmsg.cpp does: a
// message the app publishes leaves with the cluster's number, and a record it
// reads arrives with its own.  Only the outermost app message is translated,
// the message inside any X2 wrappers.  An app that registered nothing sees the
// cluster's numbers, as every store does (txt/x2/x2cli.md, App type numbers).

package x2cli

import (
	"encoding/binary"
	"strconv"

	"algox2/go/algo_lib"
	"algox2/go/gen/x2"
	"algox2/go/gen/x2db"
	"algox2/go/lib_x2prot"
)

// appmsg is one layout the app registered (lib_x2cli's FAppmsg): its id, the
// app's own type number of its message, and the cluster's number once the
// office gives one, or the refusal that says why it has none.  A layout with
// neither is asked for under reqId, a request id of the x2cli library's, while
// the ask is out.
type appmsg struct {
	id        x2.SchemaId
	localType uint32
	ctype     string
	typ       uint32       // the cluster's number; 0 until the office gives one
	err       string       // the refusal; empty until there is one
	refusal   string       // the first stderr line of the ask; the refusal when no row answers
	reqId     x2.RequestId // the ask out; the zero id when none is out
}

// settledQ says whether layout A has a number or a refusal.
func (a *appmsg) settledQ() bool {
	return a.typ != 0 || a.err != ""
}

// appmsgTell tells the app that layout A settled (lib_x2cli's h_appmsg), once
// for each layout.
func (c *X2cli) appmsgTell(a *appmsg) {
	c.tell(&x2.UAAppmsgMsg{SchemaId: a.id, LocalType: a.localType, ClusterType: a.typ, Error: []byte(a.err)})
}

// AppmsgRegister registers TEXT, the canonical text of an openacr layout of one
// of the app's messages (lib_x2cli's AppmsgRegister), and returns at once.  The
// x2cli library asks the office for the layout's number once the connection is
// logged in, and the app hears UAAppmsgMsg when the layout gets its number or a
// refusal.  The layout must already be on /sys/schema, since the gateway
// fetches it from there for the office.  Registering a layout again asks
// nothing more, unless the office refused it: a refusal can be transient, such
// as a timeout, or end once an operator stores the layout or grants the
// capability, so the app asks again by registering the layout again.  A layout
// of a type number outside the app's numbers, and a second layout of a type
// number the app registered already, are refused at once and for good, through
// UAAppmsgMsg, and the second leaves the first translating.
// The call is refused why 1 before Start and after UAEndedMsg, and why 3 when
// TEXT starts with no gendb.msg row.  A publish of a registered layout's message
// is refused why 9 until the layout has its number.
func (c *X2cli) AppmsgRegister(text []byte) *Refusal {
	defer c.tidy()
	if !c.runningQ() {
		return refuse(x2.Refusal_why_not_running, 0)
	}
	msg, ok := lib_x2prot.ReadMsg(lib_x2prot.GetOpenacrFirstRow(string(text)))
	if !ok {
		return refuse(x2.Refusal_why_unknown, 0)
	}
	id := lib_x2prot.GetSchemaId(x2.Schemakind_openacr, msg.Ctype, string(text))
	if c.appmsgBy[id] == nil {
		a := &appmsg{id: id, localType: uint32(msg.Type), ctype: msg.Ctype}
		c.appmsgs = append(c.appmsgs, a)
		c.appmsgBy[id] = a
		if a.localType == 0 || a.localType >= uint32(x2db.Appmsg_type_first) {
			// a number of the cluster's range reads back as the cluster's
			// own, and 0 marks no type, so the app's numbers lie below the
			// range
			a.err = a.ctype + " has type " + strconv.FormatUint(uint64(a.localType), 10) + ", outside the app's numbers 1 to " + strconv.FormatUint(uint64(x2db.Appmsg_type_first)-1, 10)
			c.appmsgTell(a)
		} else if same := c.appmsgLocal[a.localType]; same != nil {
			// the x2cli library maps each of the app's numbers to one
			// cluster number, so a second layout of the number is refused,
			// and stays out of appmsgLocal, where the first one keeps
			// translating
			a.err = same.ctype + " registered type " + strconv.FormatUint(uint64(a.localType), 10) + " already, under layout " + lib_x2prot.SchemaIdText(same.id)
			c.appmsgTell(a)
		} else {
			c.appmsgLocal[a.localType] = a
		}
	} else if a := c.appmsgBy[id]; a.typ == 0 && a.err != "" && c.appmsgLocal[a.localType] == a {
		// a refusal of the office's is of a layout that appmsgLocal holds,
		// where the x2cli library's own refusals never go
		a.err = ""
		a.refusal = ""
	}
	c.appmsgAskDrain()
	return nil
}

// appmsgAskDrain asks the office, on the connection once it has logged in, for
// the number of each registered layout that has neither a number nor a refusal
// and is not asked for yet (lib_x2cli's AppmsgAskDrain).  Each ask is the
// command appmsg <id> -create under a request id of the x2cli library's.  It
// runs when a layout is registered and when the connection logs in.
func (c *X2cli) appmsgAskDrain() {
	if !c.loggedInQ() {
		return
	}
	for _, a := range c.appmsgs {
		if a.settledQ() || a.reqId != (x2.RequestId{}) {
			continue
		}
		a.reqId = c.cliId()
		c.appmsgReq[a.reqId] = a
		c.send(&x2.UGCmdMsg{RequestId: a.reqId, Payload: []byte("appmsg " + lib_x2prot.SchemaIdText(a.id) + " -create")})
	}
}

// appmsgLogin asks again, on the connection that just logged in, for every
// layout that has neither a number nor a refusal (lib_x2cli's AppmsgLogin).
// An ask out on a connection that is gone is answered nowhere.  An answer to
// an earlier ask names a request id the x2cli library no longer holds, and
// reaches the app as UAGwMsg.
func (c *X2cli) appmsgLogin() {
	for _, a := range c.appmsgs {
		if a.reqId != (x2.RequestId{}) {
			delete(c.appmsgReq, a.reqId)
			a.reqId = x2.RequestId{}
		}
		a.refusal = ""
	}
	c.appmsgAskDrain()
}

// cCmdOutput takes MSG, one output message of a command (lib_x2cli's
// In_GUCmdOutputMsg), and returns whether it was the x2cli library's own.  The
// answer to an appmsg ask is the x2cli library's.  The command runs on the
// office of every node, and only the writer's office answers with the
// x2db.appmsg row of the layout's id, so the row gives the layout its number as
// it arrives, and the app hears UAAppmsgMsg.  A stderr line may come from any
// office, or from the gateway, ahead of the writer's row, so it settles
// nothing: the first one is kept, and the end of the command makes it the
// refusal when no row came (appmsgEnd).  Any other output is the app's.
func (c *X2cli) cCmdOutput(msg *x2.GUCmdOutputMsg) bool {
	a := c.appmsgReq[msg.RequestId]
	if a == nil {
		return false
	}
	stderr := string(msg.Logcat) == "stderr"
	for _, line := range splitLines(string(msg.Text)) {
		tup := algo_lib.ReadTuple(line)
		switch {
		case stderr && line != "" && a.refusal == "":
			a.refusal = line
		case !stderr && tup.Head == "x2db.appmsg" && tup.Get("appmsg") == lib_x2prot.SchemaIdText(a.id) && a.typ == 0:
			a.typ = lib_x2prot.ReadAppmsgType(tup.Get("type"))
			if a.typ != 0 {
				c.appmsgType[a.typ] = a
				c.appmsgTell(a)
			}
		}
	}
	return true
}

// splitLines returns the lines of TEXT, as algo::Line_curs walks them: each
// ended by a newline, its carriage return dropped, and the last one ended by
// the end of TEXT.
func splitLines(text string) []string {
	var ret []string
	for len(text) > 0 {
		eol := len(text)
		next := len(text)
		for i := 0; i < len(text); i++ {
			if text[i] == '\n' {
				eol, next = i, i+1
				break
			}
		}
		line := text[:eol]
		if len(line) > 0 && line[len(line)-1] == '\r' {
			line = line[:len(line)-1]
		}
		ret = append(ret, line)
		text = text[next:]
	}
	return ret
}

// appmsgEnd takes MSG, the end of a request, and returns whether it ends an
// appmsg ask of the x2cli library's (lib_x2cli's AppmsgEnd).  The end closes
// the ask: a layout that got no number by then is refused, with the first
// stderr line of the command, so the app hears UAAppmsgMsg for it all the
// same.
func (c *X2cli) appmsgEnd(msg *x2.GUEndRequestMsg) bool {
	a := c.appmsgReq[msg.RequestId]
	if a != nil {
		delete(c.appmsgReq, msg.RequestId)
		a.reqId = x2.RequestId{}
		if !a.settledQ() {
			a.err = a.refusal
			if a.err == "" {
				a.err = "the office gave the layout no type number"
			}
			c.appmsgTell(a)
		}
	}
	return a != nil
}

// nextFrame returns the first amc frame of BUF and the bytes after it, and false
// when BUF does not start with a whole frame.
func nextFrame(buf []byte) ([]byte, []byte, bool) {
	if len(buf) < 8 {
		return nil, nil, false
	}
	n := int(binary.LittleEndian.Uint32(buf[4:]))
	if n < 8 || n > len(buf) {
		return nil, nil, false
	}
	return buf[:n], buf[n:], true
}

// unwrapMsg returns the one message the X2 wrapper MSG carries -- the payload
// of a keyed message, of an event-time message or of a headers message -- and
// false when MSG is no wrapper, or carries none (lib_x2cli's UnwrapMsg).  The
// message aliases MSG.
func unwrapMsg(msg []byte) ([]byte, bool) {
	var payload []byte
	var err error
	switch cliType(msg) {
	case x2.KeyedMsg_Type:
		var keyed x2.KeyedMsg
		err = keyed.Decode(msg)
		payload = keyed.Payload
	case x2.EventTimeMsg_Type:
		var dated x2.EventTimeMsg
		err = dated.Decode(msg)
		payload = dated.Payload
	case x2.HeadersMsg_Type:
		var headers x2.HeadersMsg
		err = headers.Decode(msg)
		payload = headers.Payload
	default:
		return nil, false
	}
	inner, _, ok := nextFrame(payload)
	return inner, err == nil && ok
}

// outermostMsg returns the outermost app message MSG carries: the message
// inside its X2 wrappers, or MSG itself when it wraps nothing.  The message
// aliases MSG.
func outermostMsg(msg []byte) []byte {
	for {
		inner, ok := unwrapMsg(msg)
		if !ok {
			return msg
		}
		msg = inner
	}
}

// appmsgOutQ says whether every app message among the frames of PAYLOAD, a
// publish, has its number (lib_x2cli's AppmsgOut with apply false): the
// outermost app message of each frame whose type is one of a layout the app
// registered.  A message sent under the app's own number would stay on the
// stream under a number another app may use.
func (c *X2cli) appmsgOutQ(payload []byte) bool {
	for len(c.appmsgLocal) > 0 {
		frame, rest, ok := nextFrame(payload)
		if !ok {
			break
		}
		if a := c.appmsgLocal[cliType(outermostMsg(frame))]; a != nil && a.typ == 0 {
			return false
		}
		payload = rest
	}
	return true
}

// appmsgOut returns PAYLOAD, a publish, with the cluster's numbers (lib_x2cli's
// AppmsgOut with apply true): the outermost app message of each frame takes the
// number the office gave its layout.  A payload that changes is copied first, so
// the app's bytes keep its own numbers, and a payload that does not is returned
// as it is.
func (c *X2cli) appmsgOut(payload []byte) []byte {
	ret := payload
	copied := false
	for at := 0; len(c.appmsgLocal) > 0; {
		frame, _, ok := nextFrame(ret[at:])
		if !ok {
			break
		}
		leaf := outermostMsg(frame)
		if a := c.appmsgLocal[cliType(leaf)]; a != nil && a.typ != 0 {
			if !copied {
				ret = append([]byte(nil), payload...)
				copied = true
				frame, _, _ = nextFrame(ret[at:])
				leaf = outermostMsg(frame)
			}
			binary.LittleEndian.PutUint32(leaf, a.typ)
		}
		at += len(frame)
	}
	return ret
}

// AppmsgClusterType returns the cluster's type number of the outermost app
// message in MSG (lib_x2cli's AppmsgClusterType): its own type when that is a
// number of the cluster's range, the number the office gave it when the app
// registered its layout, or 0 when it is neither.  A reader of an app
// message's fields finds the message's layout by it.
func (c *X2cli) AppmsgClusterType(msg []byte) uint32 {
	leaf := outermostMsg(msg)
	typ := cliType(leaf)
	ret := uint32(0)
	if typ >= x2db.Appmsg_type_first {
		ret = typ
	} else if a := c.appmsgLocal[typ]; a != nil {
		ret = a.typ
	}
	return ret
}

// appmsgInOne gives MSG, a message the app reads, the app's own number, in
// place: the outermost app message, when its type is the number the office
// gave a layout the app registered, takes the app's number back.
func (c *X2cli) appmsgInOne(msg []byte) {
	leaf := outermostMsg(msg)
	if typ := cliType(leaf); typ >= x2db.Appmsg_type_first {
		if a := c.appmsgType[typ]; a != nil {
			binary.LittleEndian.PutUint32(leaf, a.localType)
		}
	}
}

// appmsgInTxn gives each message of PAYLOAD, the messages of a record back to
// back, the app's own number, in place (appmsgInOne).
func (c *X2cli) appmsgInTxn(payload []byte) {
	for len(c.appmsgType) > 0 {
		frame, rest, ok := nextFrame(payload)
		if !ok {
			break
		}
		c.appmsgInOne(frame)
		payload = rest
	}
}

// appmsgInQueryRec gives each record of MSG, an answer to a query, the app's
// own numbers, in place (lib_x2cli's AppmsgIn): the messages of each Txnmsg
// among the records.
func (c *X2cli) appmsgInQueryRec(msg *x2.GUQueryRecMsg) {
	recs := msg.Rec
	for len(c.appmsgType) > 0 {
		frame, rest, ok := nextFrame(recs)
		if !ok {
			break
		}
		var txn x2.Txnmsg
		if cliType(frame) == x2.Txnmsg_Type && txn.Decode(frame) == nil {
			c.appmsgInTxn(txn.Payload)
		}
		recs = rest
	}
}
