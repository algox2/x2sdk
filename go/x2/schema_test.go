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
// Source: go/x2/schema_test.go
//
// The schema loader, driven through the loop against the fake gateway.  The
// gateway opens /sys/schema and records each key query the loader sends, and
// leaves it unanswered.  A test hands the loader the records of a fetch, the
// answers of a query and the answers of its key queries as constructed events,
// on the loop's goroutine, and reads the events the loader returns.  The
// expected behavior is lib_x2cli's schema.cpp and field.cpp.

package x2

import (
	"encoding/binary"
	"fmt"
	"math"
	"reflect"
	"strconv"
	"testing"
	"time"

	"algox2/go/gen/algo"
	"algox2/go/gen/lib_x2cli"
	x2gen "algox2/go/gen/x2"
	"algox2/go/gen/x2db"
	"algox2/go/internal/fakegw"
	"algox2/go/lib_x2prot"
)

// schemaBase is the first request id value of the loader's requests.
const schemaBase = 1 << 30

// schemaType is the cluster type number of the app message these tests read.
const schemaType = x2db.Appmsg_type_first + 5

// schemaLayout is the canonical text of the layout of ams.SchemaTestMsg, a
// message of 27 bytes: a u32, an i16, a bool, a double and four chars, a u32
// the layout places past the message end, and a computed field, which amc
// writes at offset 0 and width 0.
const schemaLayout = "gendb.msg  ctype:ams.SchemaTestMsg  payloadhdr:ams.MsgHeader  type:2005  len:27  comment:\"\"\n" +
	"gendb.msgfield  msgfield:ams.SchemaTestMsg/qty  fldtype:fixed  arg:u32  offset:8  width:4  aux:0\n" +
	"gendb.msgfield  msgfield:ams.SchemaTestMsg/delta  fldtype:fixed  arg:i16  offset:12  width:2  aux:0\n" +
	"gendb.msgfield  msgfield:ams.SchemaTestMsg/ioc  fldtype:fixed  arg:bool  offset:14  width:1  aux:0\n" +
	"gendb.msgfield  msgfield:ams.SchemaTestMsg/px  fldtype:fixed  arg:double  offset:15  width:8  aux:0\n" +
	"gendb.msgfield  msgfield:ams.SchemaTestMsg/sym  fldtype:fixed  arg:char  offset:23  width:4  aux:0\n" +
	"gendb.msgfield  msgfield:ams.SchemaTestMsg/far  fldtype:fixed  arg:u32  offset:40  width:4  aux:0\n" +
	"gendb.msgfield  msgfield:ams.SchemaTestMsg/MsgType  fldtype:cppfunc  arg:algo.strptr  offset:0  width:0  aux:0\n"

// schemaLayoutId returns the id /sys/schema keeps schemaLayout under.
func schemaLayoutId() x2gen.SchemaId {
	return lib_x2prot.GetSchemaId(x2gen.Schemakind_openacr, "ams.SchemaTestMsg", schemaLayout)
}

// schemaHarness runs the loop against a fake gateway, with a Schema in the
// handler, and lets a test hand the Schema events on the loop's goroutine.
type schemaHarness struct {
	t    *testing.T
	gw   *fakegw.Gw
	s    *Schema
	reqc chan func(c *Client)
	evc  chan string // the events the Schema returned for the loop's own events
}

// schemaStart runs the loop against GW with a Schema in the handler, and
// returns once the Schema has /sys/schema open, unless WAITOPEN is false.
func schemaStart(t *testing.T, gw *fakegw.Gw, waitopen bool) *schemaHarness {
	t.Helper()
	h := &schemaHarness{t: t, gw: gw, s: NewSchema(schemaBase), reqc: make(chan func(c *Client)), evc: make(chan string, 4096)}
	go Run(Options{Dialer: gw.Dialer, ConnMaxRetry: 5}, func(c *Client, ev Event) {
		for _, e := range h.s.Handle(c, ev) {
			h.evc <- schemaEventText(e)
		}
	}, Chan(h.reqc, func(c *Client, f func(c *Client)) { f(c) }, nil))
	t.Cleanup(func() {
		select {
		case h.reqc <- func(c *Client) { c.Leave() }:
		case <-time.After(time.Second):
		}
	})
	if waitopen {
		waitFor(t, "/sys/schema opens", func() bool {
			var open bool
			h.do(func(c *Client) { open = h.s.sid != (x2gen.StreamId{}) })
			return open
		})
	}
	return h
}

// do runs F on the loop's goroutine, and returns once it ran.
func (h *schemaHarness) do(f func(c *Client)) {
	ran := make(chan struct{})
	h.reqc <- func(c *Client) {
		f(c)
		close(ran)
	}
	<-ran
}

// hand hands the Schema each event that F returns, on the loop's goroutine,
// and returns the text of every event the Schema returned, in order.
func (h *schemaHarness) hand(f func(c *Client) []Event) []string {
	var ret []string
	h.do(func(c *Client) {
		for _, ev := range f(c) {
			for _, e := range h.s.Handle(c, ev) {
				ret = append(ret, schemaEventText(e))
			}
		}
	})
	return ret
}

// next returns the text of the next event the Schema returned for an event of
// the loop's own that PRED takes, skipping the others, and fails the test when
// none comes within 5s.
func (h *schemaHarness) next(pred func(text string) bool) string {
	h.t.Helper()
	timer := time.NewTimer(5 * time.Second)
	defer timer.Stop()
	for {
		select {
		case text := <-h.evc:
			if pred(text) {
				return text
			}
		case <-timer.C:
			h.t.Fatal("no event came")
		}
	}
}

// queries waits for the gateway to hold N key queries, and returns them.
func (h *schemaHarness) queries(n int) []fakegw.Query {
	h.t.Helper()
	waitFor(h.t, strconv.Itoa(n)+" key queries", func() bool { return len(h.gw.Queries()) >= n })
	return h.gw.Queries()
}

// schemaEventText returns a short text of EV that names its kind, its request
// id value and, for a record, its stream position.
func schemaEventText(ev Event) string {
	var txn x2gen.Txnmsg
	var answer x2gen.GUQueryRecMsg
	var end x2gen.GUEndRequestMsg
	switch e := ev.(type) {
	case Records:
		txn.Decode(e.Txnmsg)
		return fmt.Sprintf("rec %d/%d", e.RequestId.Value, txn.StreamSeq.Value)
	case FetchEnd:
		return fmt.Sprintf("fetchend %d", e.RequestId.Value)
	case GwMsg:
		switch binary.LittleEndian.Uint32(e.Msg) {
		case x2gen.GUQueryRecMsg_Type:
			answer.Decode(e.Msg)
			return fmt.Sprintf("answer %d", answer.RequestId.Value)
		case x2gen.GUEndRequestMsg_Type:
			end.Decode(e.Msg)
			return fmt.Sprintf("end %d", end.RequestId.Value)
		}
	case GwError:
		return fmt.Sprintf("error %d", e.RequestId.Value)
	}
	return fmt.Sprintf("%T", ev)
}

// frame returns the encoded frame of MSG.
func frame(msg interface {
	Size() int
	Encode([]byte) int
}) []byte {
	buf := make([]byte, msg.Size())
	msg.Encode(buf)
	return buf
}

// schemaBody returns 27 bytes that hold qty 7, delta -3, ioc set, px 1.5 and
// sym "AB" at the offsets of schemaLayout, under the header of an app message
// of type TYP that is LEN bytes long.  A LEN below 27 leaves bytes past the
// message end in the buffer.
func schemaBody(typ uint32, ln int) []byte {
	buf := make([]byte, 27)
	binary.LittleEndian.PutUint32(buf[0:], typ)
	binary.LittleEndian.PutUint32(buf[4:], uint32(ln))
	binary.LittleEndian.PutUint32(buf[8:], 7)
	binary.LittleEndian.PutUint16(buf[12:], uint16(0xfffd))
	buf[14] = 1
	binary.LittleEndian.PutUint64(buf[15:], math.Float64bits(1.5))
	copy(buf[23:], "AB")
	return buf
}

// rawBody returns an x2.RawMsg that carries TEXT, a message no layout reads.
func rawBody(text string) []byte {
	return frame(&x2gen.RawMsg{Data: []byte(text)})
}

// txn returns a record at stream position SEQ that carries the messages MSGS.
func txn(seq uint64, msgs ...[]byte) []byte {
	var payload []byte
	for _, m := range msgs {
		payload = append(payload, m...)
	}
	return frame(&x2gen.Txnmsg{StreamSeq: algo.SeqType{Value: seq}, PartSeq: algo.SeqType{Value: seq}, Nmsg: uint16(len(msgs)), Payload: payload})
}

// records returns the event of the record at SEQ of the fetch of VALUE that
// carries MSGS.
func records(c *Client, value, seq uint64, msgs ...[]byte) Event {
	return Records{&x2gen.UARecordsMsg{RequestId: c.RequestId(value), Txnmsg: txn(seq, msgs...)}}
}

// keyedAnswer returns the answer to key query Q that carries one record, whose
// message is the keyed message KEY with PAYLOAD; a nil PAYLOAD is a miss, and
// the answer then carries the bare keyed message.
func keyedAnswer(q fakegw.Query, payload []byte) Event {
	keyed := frame(&x2gen.KeyedMsg{Key: []byte(q.Key), Payload: payload})
	rec := keyed
	if payload != nil {
		rec = txn(0, keyed)
	}
	return GwMsg{&x2gen.UAGwMsg{Msg: frame(&x2gen.GUQueryRecMsg{RequestId: q.RequestId, Rec: rec})}}
}

// appmsgRow returns the x2.SsimMsg of the x2db.appmsg row that gives TYP to the
// layout ID.
func appmsgRow(id x2gen.SchemaId, typ uint32) []byte {
	row := "x2db.appmsg  appmsg:" + lib_x2prot.SchemaIdText(id) + "  type:" + strconv.FormatUint(uint64(typ), 10) + "  ctype:ams.SchemaTestMsg  comment:\"\""
	return frame(&x2gen.SsimMsg{Data: []byte(row)})
}

// layoutMsg returns the x2.SchemaMsg of the openacr layout TEXT of ctype NAME.
func layoutMsg(name, text string) []byte {
	return frame(&x2gen.SchemaMsg{Kind: x2gen.Schemakind{Value: x2gen.Schemakind_openacr}, Name: []byte(name), Text: []byte(text)})
}

// gwEnd returns the end of request ID as a GwMsg event.
func gwEnd(id x2gen.RequestId) Event {
	return GwMsg{&x2gen.UAGwMsg{Msg: frame(&x2gen.GUEndRequestMsg{RequestId: id})}}
}

// settleLayout answers the key query of appmsg/schemaType with the row that
// names schemaLayout, waits for the key query of the layout, and returns the
// events the row released and that query.
func (h *schemaHarness) settleLayout() ([]string, fakegw.Query) {
	h.t.Helper()
	qs := h.queries(1)
	got := h.hand(func(c *Client) []Event {
		return []Event{keyedAnswer(qs[0], appmsgRow(schemaLayoutId(), schemaType))}
	})
	qs = h.queries(2)
	return got, qs[1]
}

// check fails the test when GOT is not WANT.
func check(t *testing.T, what string, got, want []string) {
	t.Helper()
	if !reflect.DeepEqual(got, want) {
		t.Errorf("%s: got %q, want %q", what, got, want)
	}
}

// Hand the loader a fetch whose records carry an app message, and check that
// the records park while the record of the type number and then the layout are
// asked for, and leave in order once both settle:
//  1. Open /sys/schema, and hand two records of fetch 1 that carry an app
//     message of schemaType, then the fetch's end.  Check that none returns.
//  2. Hand a record of fetch 2 that carries a raw message.  Check that it
//     returns at once.
//  3. Check that one key query went out, for appmsg/<schemaType>.
//  4. Answer it with the x2db.appmsg row that names the layout.  Check that no
//     event returns, and that a key query for the layout's id goes out.
//  5. Answer that query with the layout.  Check that the two records and the
//     end of fetch 1 return, in order.
//  6. Check that the first record's qty reads 7 by the layout.
func TestSchemaParksFetch(t *testing.T) {
	h := schemaStart(t, fakegw.New(t), true)
	got := h.hand(func(c *Client) []Event {
		return []Event{
			records(c, 1, 0, schemaBody(schemaType, 27)),
			records(c, 1, 1, schemaBody(schemaType, 27)),
			FetchEnd{&x2gen.UAFetchEndMsg{RequestId: c.RequestId(1)}},
		}
	})
	check(t, "the parked fetch", got, nil)
	got = h.hand(func(c *Client) []Event { return []Event{records(c, 2, 0, rawBody("x"))} })
	check(t, "the other fetch", got, []string{"rec 2/0"})
	qs := h.queries(1)
	if want := lib_x2prot.GetAppmsgKey(schemaType); len(qs) != 1 || qs[0].Key != want {
		t.Fatalf("the key queries are %+v, want one of %s", qs, want)
	}
	got, layoutq := h.settleLayout()
	check(t, "the row's answer", got, nil)
	if want := lib_x2prot.SchemaIdText(schemaLayoutId()); layoutq.Key != want {
		t.Fatalf("the second key query asks %s, want %s", layoutq.Key, want)
	}
	var qty lib_x2cli.Fieldval
	got = h.hand(func(c *Client) []Event {
		return []Event{keyedAnswer(layoutq, layoutMsg("ams.SchemaTestMsg", schemaLayout))}
	})
	h.do(func(c *Client) { qty = h.s.Field(c, schemaBody(schemaType, 27), "qty", lib_x2cli.Fieldkind_any) })
	check(t, "the layout's answer", got, []string{"rec 1/0", "rec 1/1", "fetchend 1"})
	if qty.Kind.Value != lib_x2cli.Fieldkind_int_ || qty.I != 7 {
		t.Errorf("qty reads %s, want int 7", FieldvalText(qty))
	}
}

// Hand the loader the answer of the app's query, whose record carries an app
// message, then the query's end, and check that the end waits behind the
// answer:
//  1. Open /sys/schema, and hand the answer to query 9 and the end of query 9.
//     Check that neither returns.
//  2. Answer the key query of the type number with the row.  Check that
//     nothing returns.
//  3. Answer the key query of the layout with the layout.  Check that the
//     answer and then the end return.
func TestSchemaQueryEndParks(t *testing.T) {
	h := schemaStart(t, fakegw.New(t), true)
	got := h.hand(func(c *Client) []Event {
		answer := frame(&x2gen.GUQueryRecMsg{RequestId: c.RequestId(9), Rec: txn(4, schemaBody(schemaType, 27))})
		return []Event{GwMsg{&x2gen.UAGwMsg{Msg: answer}}, gwEnd(c.RequestId(9))}
	})
	check(t, "the app's answer and end", got, nil)
	got, layoutq := h.settleLayout()
	check(t, "the row's answer", got, nil)
	got = h.hand(func(c *Client) []Event {
		return []Event{keyedAnswer(layoutq, layoutMsg("ams.SchemaTestMsg", schemaLayout))}
	})
	check(t, "the layout's answer", got, []string{"answer 9", "end 9"})
}

// Lose the connection while a key query is out, and check that the loader asks
// again after the next login and that the answer to the new query releases the
// record:
//  1. Open /sys/schema, and hand a record of fetch 1 that carries an app
//     message.  Check that one key query goes out.
//  2. Cut the connection.  Check that a second key query goes out, for the same
//     key under another request id, once the loop logs in again and
//     /sys/schema opens again.
//  3. Answer the second query with the row and the layout's query with the
//     layout.  Check that the record returns.
func TestSchemaAsksAgainAfterLogin(t *testing.T) {
	h := schemaStart(t, fakegw.New(t), true)
	got := h.hand(func(c *Client) []Event { return []Event{records(c, 1, 0, schemaBody(schemaType, 27))} })
	check(t, "the record", got, nil)
	first := h.queries(1)[0]
	h.gw.Cut()
	qs := h.queries(2)
	if qs[1].Key != first.Key || qs[1].RequestId == first.RequestId {
		t.Fatalf("the key queries are %+v, want the same key under two request ids", qs)
	}
	got = h.hand(func(c *Client) []Event {
		return []Event{keyedAnswer(qs[1], appmsgRow(schemaLayoutId(), schemaType))}
	})
	check(t, "the row's answer", got, nil)
	layoutq := h.queries(3)[2]
	got = h.hand(func(c *Client) []Event {
		return []Event{keyedAnswer(layoutq, layoutMsg("ams.SchemaTestMsg", schemaLayout))}
	})
	check(t, "the layout's answer", got, []string{"rec 1/0"})
}

// Have the gateway refuse the open of /sys/schema while a record waits for it,
// and check that the refusal releases the record, unread, and that a later
// record waits for nothing:
//  1. Make the gateway refuse /sys/schema, and hold its answer to opens.
//  2. Start the loop, and hand a record of fetch 1 that carries an app message
//     once the loader sent its open.  Check that it does not return.
//  3. Release the open's answer.  Check that the record returns, and that the
//     app sees no error of the open.
//  4. Hand a second record.  Check that it returns at once, that no key query
//     went out, and that its qty reads as unparsed.
func TestSchemaOpenRefused(t *testing.T) {
	gw := fakegw.New(t)
	gw.Refuse["/sys/schema"] = true
	gw.HoldOpen = make(chan struct{})
	h := schemaStart(t, gw, false)
	waitFor(t, "the open of /sys/schema", func() bool { return gw.Count(x2gen.UGOpenStreamMsg_Type) == 1 })
	got := h.hand(func(c *Client) []Event { return []Event{records(c, 1, 0, schemaBody(schemaType, 27))} })
	check(t, "the record", got, nil)
	close(gw.HoldOpen)
	if text := h.next(func(text string) bool { return text != "x2.AuthOk" }); text != "rec 1/0" {
		t.Errorf("the refusal returned %s, want rec 1/0", text)
	}
	var qty lib_x2cli.Fieldval
	got = h.hand(func(c *Client) []Event { return []Event{records(c, 1, 1, schemaBody(schemaType, 27))} })
	h.do(func(c *Client) { qty = h.s.Field(c, schemaBody(schemaType, 27), "qty", lib_x2cli.Fieldkind_any) })
	check(t, "the second record", got, []string{"rec 1/1"})
	if qs := gw.Queries(); len(qs) != 0 {
		t.Errorf("key queries went out: %+v", qs)
	}
	if qty.Absent.Value != lib_x2cli.Absent_unparsed {
		t.Errorf("qty reads %s, want absent unparsed", FieldvalText(qty))
	}
	select {
	case text := <-h.evc:
		t.Errorf("the app saw %s after the record", text)
	case <-time.After(50 * time.Millisecond):
	}
}

// Answer the key query of the layout with a layout whose text is not the one
// its key names, and check that the layout settles unknown and releases the
// record, whose fields read as unparsed:
//  1. Open /sys/schema, hand a record that carries an app message, and answer
//     the key query of the type number with the row.
//  2. Answer the key query of the layout with another layout's text under the
//     layout's key.  Check that the record returns.
//  3. Check that the record's qty reads as unparsed.
func TestSchemaBadLayoutId(t *testing.T) {
	h := schemaStart(t, fakegw.New(t), true)
	h.hand(func(c *Client) []Event { return []Event{records(c, 1, 0, schemaBody(schemaType, 27))} })
	_, layoutq := h.settleLayout()
	other := "gendb.msg  ctype:ams.SchemaTestMsg  payloadhdr:ams.MsgHeader  type:2005  len:12  comment:\"\"\n"
	var qty lib_x2cli.Fieldval
	got := h.hand(func(c *Client) []Event { return []Event{keyedAnswer(layoutq, layoutMsg("ams.SchemaTestMsg", other))} })
	h.do(func(c *Client) { qty = h.s.Field(c, schemaBody(schemaType, 27), "qty", lib_x2cli.Fieldkind_any) })
	check(t, "the layout's answer", got, []string{"rec 1/0"})
	if qty.Absent.Value != lib_x2cli.Absent_unparsed {
		t.Errorf("qty reads %s, want absent unparsed", FieldvalText(qty))
	}
}

// Answer the key query of a type number in each way that settles the number
// unknown, and check that each releases its record with no key query for a
// layout, and that the record's fields read as unparsed:
//  1. Open /sys/schema, and hand a record of fetch 1 of schemaType.  Answer its
//     key query with a row that gives the layout another type number.
//  2. Hand a record of fetch 2 of schemaType+1, and answer its key query with a
//     miss, a keyed message with no payload.
//  3. Hand a record of fetch 3 of schemaType+2, and end its key query with no
//     answer.
//  4. Hand a record of fetch 4 of schemaType+3, and answer its key query with
//     the gateway's error.
//  5. Check that each record returned on its answer, and that the gateway got
//     four key queries, none of them for a layout.
//  6. Check that a field of schemaType reads as unparsed.
func TestSchemaAppmsgUnknown(t *testing.T) {
	h := schemaStart(t, fakegw.New(t), true)
	answers := []func(q fakegw.Query) Event{
		func(q fakegw.Query) Event { return keyedAnswer(q, appmsgRow(schemaLayoutId(), schemaType+9)) },
		func(q fakegw.Query) Event { return keyedAnswer(q, nil) },
		func(q fakegw.Query) Event { return gwEnd(q.RequestId) },
		func(q fakegw.Query) Event {
			return GwError{&x2gen.UAGwErrorMsg{RequestId: q.RequestId, Reason: x2gen.Reason{Value: x2gen.Reason_Request_timeout}}}
		},
	}
	for i, answer := range answers {
		value := uint64(i + 1)
		h.hand(func(c *Client) []Event { return []Event{records(c, value, 0, schemaBody(schemaType+uint32(i), 27))} })
		q := h.queries(i + 1)[i]
		if want := lib_x2prot.GetAppmsgKey(schemaType + uint32(i)); q.Key != want {
			t.Fatalf("key query %d asks %s, want %s", i, q.Key, want)
		}
		got := h.hand(func(c *Client) []Event { return []Event{answer(q)} })
		check(t, "answer "+strconv.Itoa(i), got, []string{"rec " + strconv.FormatUint(value, 10) + "/0"})
	}
	if qs := h.gw.Queries(); len(qs) != len(answers) {
		t.Errorf("the gateway got the key queries %+v, want %d", qs, len(answers))
	}
	var qty lib_x2cli.Fieldval
	h.do(func(c *Client) { qty = h.s.Field(c, schemaBody(schemaType, 27), "qty", lib_x2cli.Fieldkind_any) })
	if qty.Absent.Value != lib_x2cli.Absent_unparsed {
		t.Errorf("qty reads %s, want absent unparsed", FieldvalText(qty))
	}
}

// Read each field of a message of the loaded layout by name, and check that
// each reads as lib_x2cli's OpenacrField reads it, and that a field past the
// message end reads as unparsed:
//  1. Open /sys/schema, hand a record that carries an app message, and settle
//     the row and the layout.
//  2. Read qty, delta, ioc, px and sym of a 27-byte message.  Check that they
//     read int 7, int -3, bool 1, float 1.5 and the string "AB".
//  3. Read far, which the layout places at bytes 40 to 44.  Check that it reads
//     as unparsed.
//  4. Read px of a message whose header gives 20 bytes, which end inside px,
//     in a buffer of 27, and of the same message cut to its 20 bytes.  Check
//     that both read as unparsed, and that qty of the cut message reads 7.
//  5. Read a name the layout lacks, qty as a string, and the computed field
//     MsgType.  Check that they read as missing, as mismatch and as mismatch.
//  6. Read qty and @key of a keyed message that wraps the message.  Check that
//     they read int 7 and the key.
func TestSchemaFieldRead(t *testing.T) {
	h := schemaStart(t, fakegw.New(t), true)
	h.hand(func(c *Client) []Event { return []Event{records(c, 1, 0, schemaBody(schemaType, 27))} })
	_, layoutq := h.settleLayout()
	h.hand(func(c *Client) []Event {
		return []Event{keyedAnswer(layoutq, layoutMsg("ams.SchemaTestMsg", schemaLayout))}
	})
	full := schemaBody(schemaType, 27)
	keyed := frame(&x2gen.KeyedMsg{Key: []byte("k1"), Payload: full})
	reads := []struct {
		msg  []byte
		path string
		want uint8
		val  lib_x2cli.Fieldval
	}{
		{full, "qty", lib_x2cli.Fieldkind_any, lib_x2cli.Fieldval{Kind: lib_x2cli.Fieldkind{Value: lib_x2cli.Fieldkind_int_}, I: 7}},
		{full, "delta", lib_x2cli.Fieldkind_int_, lib_x2cli.Fieldval{Kind: lib_x2cli.Fieldkind{Value: lib_x2cli.Fieldkind_int_}, I: -3}},
		{full, "ioc", lib_x2cli.Fieldkind_bool_, lib_x2cli.Fieldval{Kind: lib_x2cli.Fieldkind{Value: lib_x2cli.Fieldkind_bool_}, I: 1}},
		{full, "px", lib_x2cli.Fieldkind_float_, lib_x2cli.Fieldval{Kind: lib_x2cli.Fieldkind{Value: lib_x2cli.Fieldkind_float_}, D: 1.5}},
		{full, "sym", lib_x2cli.Fieldkind_string, fieldString([]byte("AB"))},
		{full, "far", lib_x2cli.Fieldkind_any, fieldAbsent(lib_x2cli.Absent_unparsed)},
		{schemaBody(schemaType, 20), "px", lib_x2cli.Fieldkind_any, fieldAbsent(lib_x2cli.Absent_unparsed)},
		{schemaBody(schemaType, 20)[:20], "px", lib_x2cli.Fieldkind_any, fieldAbsent(lib_x2cli.Absent_unparsed)},
		{schemaBody(schemaType, 20)[:20], "qty", lib_x2cli.Fieldkind_any, lib_x2cli.Fieldval{Kind: lib_x2cli.Fieldkind{Value: lib_x2cli.Fieldkind_int_}, I: 7}},
		{full, "nope", lib_x2cli.Fieldkind_any, fieldAbsent(lib_x2cli.Absent_missing)},
		{full, "qty", lib_x2cli.Fieldkind_string, fieldAbsent(lib_x2cli.Absent_mismatch)},
		{full, "MsgType", lib_x2cli.Fieldkind_any, fieldAbsent(lib_x2cli.Absent_mismatch)},
		{keyed, "qty", lib_x2cli.Fieldkind_any, lib_x2cli.Fieldval{Kind: lib_x2cli.Fieldkind{Value: lib_x2cli.Fieldkind_int_}, I: 7}},
		{keyed, "@key", lib_x2cli.Fieldkind_any, fieldString([]byte("k1"))},
	}
	for _, r := range reads {
		var got lib_x2cli.Fieldval
		h.do(func(c *Client) { got = h.s.Field(c, r.msg, r.path, r.want) })
		if got != r.val {
			t.Errorf("%s of %x reads %s, want %s", r.path, r.msg, FieldvalText(got), FieldvalText(r.val))
		}
	}
}

// Settle a type number unknown, meet it again within the second and after it,
// and check that only the later record asks for the number again and waits for
// the answer, as the C++ unit test lib_x2cli.AppmsgReask checks lib_x2cli:
//  1. Open /sys/schema, hand a record of fetch 1 of schemaType, and answer its
//     key query with a miss.  Check that the record returns.
//  2. Hand a record of fetch 2 of schemaType.  Check that it returns at once
//     and that no second key query went out.
//  3. Move the time the number settled unknown two seconds back, and hand a
//     record of fetch 3.  Check that it does not return, and that a second key
//     query for appmsg/<schemaType> goes out.
//  4. Answer it with the row, then the layout's key query with the layout.
//     Check that the record of fetch 3 returns, and that its qty reads 7.
func TestSchemaAppmsgReask(t *testing.T) {
	h := schemaStart(t, fakegw.New(t), true)
	h.hand(func(c *Client) []Event { return []Event{records(c, 1, 0, schemaBody(schemaType, 27))} })
	q := h.queries(1)[0]
	got := h.hand(func(c *Client) []Event { return []Event{keyedAnswer(q, nil)} })
	check(t, "the miss", got, []string{"rec 1/0"})
	got = h.hand(func(c *Client) []Event { return []Event{records(c, 2, 0, schemaBody(schemaType, 27))} })
	check(t, "the record within the second", got, []string{"rec 2/0"})
	if qs := h.gw.Queries(); len(qs) != 1 {
		t.Fatalf("the record within the second asked %+v", qs)
	}
	got = h.hand(func(c *Client) []Event {
		h.s.entries[lib_x2prot.GetAppmsgSchemaId(schemaType)].unknownAt = time.Now().Add(-2 * time.Second)
		return []Event{records(c, 3, 0, schemaBody(schemaType, 27))}
	})
	check(t, "the record after the second", got, nil)
	q = h.queries(2)[1]
	if want := lib_x2prot.GetAppmsgKey(schemaType); q.Key != want {
		t.Fatalf("the second key query asks %s, want %s", q.Key, want)
	}
	h.hand(func(c *Client) []Event { return []Event{keyedAnswer(q, appmsgRow(schemaLayoutId(), schemaType))} })
	layoutq := h.queries(3)[2]
	got = h.hand(func(c *Client) []Event {
		return []Event{keyedAnswer(layoutq, layoutMsg("ams.SchemaTestMsg", schemaLayout))}
	})
	check(t, "the layout's answer", got, []string{"rec 3/0"})
	var qty lib_x2cli.Fieldval
	h.do(func(c *Client) { qty = h.s.Field(c, schemaBody(schemaType, 27), "qty", lib_x2cli.Fieldkind_any) })
	if qty.I != 7 || qty.Absent.Value != lib_x2cli.Absent_none {
		t.Errorf("qty reads %s, want 7", FieldvalText(qty))
	}
}

// Answer a key query with a record of a type number that no record named
// before, and check that the loader learns the number without asking for it:
//  1. Open /sys/schema, and hand a record of fetch 1 of schemaType.
//  2. Answer its key query with the row of schemaType and, in the same
//     answer, the row of schemaType+1 under appmsg/<schemaType+1>.
//  3. Check that the loader sent two key queries, the one of schemaType and the
//     one of the layout, and that schemaType+1 is known.
func TestSchemaLearnUnasked(t *testing.T) {
	h := schemaStart(t, fakegw.New(t), true)
	h.hand(func(c *Client) []Event { return []Event{records(c, 1, 0, schemaBody(schemaType, 27))} })
	q := h.queries(1)[0]
	other := frame(&x2gen.KeyedMsg{Key: []byte(lib_x2prot.GetAppmsgKey(schemaType + 1)), Payload: appmsgRow(schemaLayoutId(), schemaType+1)})
	mine := frame(&x2gen.KeyedMsg{Key: []byte(q.Key), Payload: appmsgRow(schemaLayoutId(), schemaType)})
	h.hand(func(c *Client) []Event {
		return []Event{GwMsg{&x2gen.UAGwMsg{Msg: frame(&x2gen.GUQueryRecMsg{RequestId: q.RequestId, Rec: txn(0, mine, other)})}}}
	})
	qs := h.queries(2)
	var next uint64
	var state int
	h.do(func(c *Client) {
		next = h.s.next
		state = h.s.entries[lib_x2prot.GetAppmsgSchemaId(schemaType+1)].state
	})
	// the loader's requests: the open and two key queries
	if next != schemaBase+3 || qs[1].Key != lib_x2prot.SchemaIdText(schemaLayoutId()) {
		t.Errorf("the loader sent %d requests, and its second key query asks %s", next-schemaBase, qs[1].Key)
	}
	if state != schemaKnown {
		t.Errorf("schemaType+1 is in state %d, want known", state)
	}
}
