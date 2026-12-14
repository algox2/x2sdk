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
// Source: go/x2/schema.go
//
// The schema loader of an app that reads fields of app messages, as
// lib_x2cli's schema.cpp loads them.  A record of an app message carries the
// cluster's type number of its layout.  /sys/schema keeps the x2db.appmsg row
// of each number under appmsg/<type>, and the row names the layout's id, under
// which /sys/schema keeps the layout's text.  A reader that meets a number it
// has not met asks /sys/schema for the row, then for the layout, with one key
// query each, and holds back the records that need them until both settle.
//
// While MaxSchemaMiss key queries are out or queued, a schema to ask for gets no entry: the
// park waits for room (zdParkRoom), and the settle of any query delivers it again
// (schemaRoomDrain).  Past MaxSchemaMiss unknown entries that no parked event pins, the oldest is deleted
// (schemaUnknownKeep).  A writer that names fresh schema ids so grows no more
// than MaxSchemaMiss unknown entries that no parked event pins, plus those the
// parked events name, and no more than MaxSchemaMiss key queries (security issue
// #2287).
//
// The loader runs in the loop beside the app, as Admin does, and the contract
// of the x2cli library leaves it out (txt/x2/x2cli.md, Out of scope).  The app
// hands it every event, and it returns the events to hand on: the event itself,
// none while the event waits behind a record that needs a schema, or the
// events a settled schema releases, in the order they came.

package x2

import (
	"encoding/binary"
	"strings"
	"time"

	"algox2/go/algo_lib"
	"algox2/go/gen/algo"
	x2gen "algox2/go/gen/x2"
	"algox2/go/lib_x2prot"
)

// The states of a schema the loader knows of.
const (
	schemaAsk     = iota // waits for /sys/schema to open, to be asked for
	schemaAsked          // its key query is out
	schemaKnown          // /sys/schema holds it
	schemaUnknown        // /sys/schema holds none, or the read of it failed
)

// schemaEntry is one schema the loader knows of (lib_x2cli's FSchema): a layout
// filed by its own id, or the record of a cluster type number, filed by
// lib_x2prot.GetAppmsgSchemaId of the number, which names the layout the
// office gave the number.  Each park that waits for it is on waiting.
type schemaEntry struct {
	id        x2gen.SchemaId
	apptype   uint32 // the type number of a record; 0 for a layout
	state     int
	unknownAt time.Time       // when it last settled unknown
	answered  bool            // the gateway answered the key query (lib_x2cli's FSchema.answered)
	reqId     x2gen.RequestId // the key query out
	layoutId  x2gen.SchemaId  // the layout a known record names
	msg       lib_x2prot.Msg  // the gendb.msg row of a known layout
	fields    []lib_x2prot.Msgfield
	waiting   []*schemaPark
	pins      int  // lib_x2cli's zd_pin: the parked events whose last walk named it
	settling  bool // settle hands on its parks (lib_x2cli's FSchema.settling)
}

// settledQ says whether entry E is known or unknown.
func (e *schemaEntry) settledQ() bool {
	return e.state == schemaKnown || e.state == schemaUnknown
}

// staleQ says whether entry E, unknown, settled so long ago for a record that
// arrived at SINCE that a walk of the record asks for it again: it settled
// before SINCE, and a second ago or more (lib_x2cli's StaleQ).  A schema that
// settled while the record waited is the answer to the record's own query, so
// each schema is asked again at most once for a record, and its walk ends.
func staleQ(e *schemaEntry, since time.Time) bool {
	return e.state == schemaUnknown && e.unknownAt.Before(since) && time.Since(e.unknownAt) >= time.Second
}

// schemaPark is the events of one request held back (lib_x2cli's FPark): the
// records of a fetch, or the answer of a query, in the order they came, behind
// the first that needs a schema still missing.  Each event is a copy, since an
// event's bytes are valid only during the handler's call.
type schemaPark struct {
	key    x2gen.RequestId
	events []parkedEvent
	wait   *schemaEntry
}

// parkedEvent is one event held on a park (lib_x2cli's FParked).  Pins is
// lib_x2cli's zd_pin: the entries its last walk pinned, oldest first (see miss).
// Arrived is lib_x2cli's arrived_at: when the event came, for staleQ.
type parkedEvent struct {
	ev      Event
	arrived time.Time
	pins    []*schemaEntry
}

// Schema loads the openacr layouts of the app messages an app reads, from
// /sys/schema, and reads their fields (Field).  Make it with NewSchema, hand it
// every event of the client (Handle), and act on the events it returns.  It
// keeps the requests it sends under the request ids of the values from base on,
// so the app keeps those values for it.
type Schema struct {
	// MaxSchemaMiss is lib_x2cli's FDb.max_schema_miss: the most unknown entries
	// that no parked event pins, plus those the parked events name, and the most key
	// queries outstanding.  NewSchema sets 1024.  A
	// negative value acts as 0 (maxMiss): no key query is sent, every schema
	// settles unknown at once, and one unknown entry is kept.
	MaxSchemaMiss int
	base          uint64
	next          uint64
	openSent      bool
	openId        x2gen.RequestId
	sid           x2gen.StreamId // /sys/schema's stream id, from the open's answer
	refused       bool           // the gateway refused this client /sys/schema
	entries       map[x2gen.SchemaId]*schemaEntry
	asks          []*schemaEntry
	askBy         map[x2gen.RequestId]*schemaEntry
	parks         map[x2gen.RequestId]*schemaPark
	out           []Event
	// zdSchemaUnknown is lib_x2cli's zd_schema_unknown: the entries settled
	// unknown, oldest first.
	zdSchemaUnknown []*schemaEntry
	// zdParkRoom is lib_x2cli's zd_park_room: the parks whose event names a new
	// schema while MaxSchemaMiss key queries are out or queued, oldest first.
	zdParkRoom []*schemaPark
	// nSchemaAskFull and nSchemaEvict are lib_x2cli's trace.n_schema_ask_full and
	// trace.n_schema_evict.
	nSchemaAskFull int
	nSchemaEvict   int
}

// NewSchema returns a schema loader that keeps its requests under the request
// ids of the values from BASE on, which the app does not use.
func NewSchema(base uint64) *Schema {
	return &Schema{MaxSchemaMiss: 1024, base: base, next: base, entries: map[x2gen.SchemaId]*schemaEntry{},
		askBy: map[x2gen.RequestId]*schemaEntry{}, parks: map[x2gen.RequestId]*schemaPark{}}
}

// nextId returns the loader's next request id on client C.
func (s *Schema) nextId(c *Client) x2gen.RequestId {
	id := c.RequestId(s.next)
	s.next++
	return id
}

// find returns the entry of schema ID, made unasked when no record named it
// before (lib_x2cli's SchemaFind).  APPTYPE, when not 0, makes it the record of
// that type number.
func (s *Schema) find(id x2gen.SchemaId, apptype uint32) *schemaEntry {
	e := s.entries[id]
	if e == nil {
		e = &schemaEntry{id: id, apptype: apptype, state: schemaAsk}
		s.entries[id] = e
	}
	return e
}

// maxMiss returns MaxSchemaMiss, with a negative value read as 0.
func (s *Schema) maxMiss() int {
	if s.MaxSchemaMiss < 0 {
		return 0
	}
	return s.MaxSchemaMiss
}

// fullQ says whether MaxSchemaMiss key queries are out or queued, so that a
// schema to ask for waits for room (lib_x2cli's SchemaFullQ).  A refused
// /sys/schema asks nothing, and a MaxSchemaMiss of 0 frees no room, so neither
// waits.
func (s *Schema) fullQ() bool {
	n := len(s.asks) + len(s.askBy)
	return !s.refused && n > 0 && n >= s.maxMiss()
}

// unknownList puts entry E, unknown, on the list of unknown entries unless a
// parked event pins it, and deletes the oldest past MaxSchemaMiss (lib_x2cli's
// SchemaUnknownList).  A pinned entry stays off the list, so a record that names
// more unknown schemas than MaxSchemaMiss keeps them all until it goes out.  An
// entry that settles stays off the list too, since settle reads it after the
// delivery.  Its caller holds E: E itself stays, so a MaxSchemaMiss of 0 keeps
// one unknown entry.  An id met again after it was deleted is asked for again.
func (s *Schema) unknownList(e *schemaEntry) {
	s.unknownRemove(e)
	if e.pins == 0 && !e.settling {
		s.zdSchemaUnknown = append(s.zdSchemaUnknown, e)
	}
	for len(s.zdSchemaUnknown) > s.maxMiss() && s.zdSchemaUnknown[0] != e {
		old := s.zdSchemaUnknown[0]
		s.zdSchemaUnknown = s.zdSchemaUnknown[1:]
		s.nSchemaEvict++
		delete(s.entries, old.id)
	}
}

// unknownKeep keeps entry E, just settled unknown, and stamps the time
// (lib_x2cli's SchemaUnknownKeep).
func (s *Schema) unknownKeep(e *schemaEntry) {
	e.unknownAt = time.Now()
	s.unknownList(e)
}

// pin pins entry E for the parked event PE, whose walk names it, so it is not
// deleted while PE waits (lib_x2cli's SchemaPin).  A pinned entry is never on
// the list of unknown entries, so the first pin takes E off it.
func (s *Schema) pin(pe *parkedEvent, e *schemaEntry) {
	e.pins++
	pe.pins = append(pe.pins, e)
	if e.pins == 1 {
		s.unknownRemove(e)
	}
}

// unpin drops the N oldest pins of parked event PE, those of a walk before the
// last (lib_x2cli's ParkedUnpin).  An unknown entry that no parked event pins
// any more goes back on the list of unknown entries.
func (s *Schema) unpin(pe *parkedEvent, n int) {
	for _, e := range pe.pins[:n] {
		e.pins--
		if e.pins == 0 && e.state == schemaUnknown {
			s.unknownList(e)
		}
	}
	pe.pins = append([]*schemaEntry(nil), pe.pins[n:]...)
}

// pinMaybe returns entry E, pinned for PINNER when both are set
// (lib_x2cli's SchemaPinMaybe).
func (s *Schema) pinMaybe(pinner *parkedEvent, e *schemaEntry) *schemaEntry {
	if pinner != nil && e != nil {
		s.pin(pinner, e)
	}
	return e
}

// unknownRemove takes entry E off the list of unknown entries (lib_x2cli's
// zd_schema_unknown_Remove).
func (s *Schema) unknownRemove(e *schemaEntry) {
	for i, a := range s.zdSchemaUnknown {
		if a == e {
			s.zdSchemaUnknown = append(s.zdSchemaUnknown[:i:i], s.zdSchemaUnknown[i+1:]...)
			return
		}
	}
}

// ask asks /sys/schema for entry E now, or settles it unknown when the gateway
// refused this client /sys/schema, or when MaxSchemaMiss queries are already
// out, which get and miss let happen only while MaxSchemaMiss is 0 (lib_x2cli's
// SchemaAsk).
func (s *Schema) ask(c *Client, e *schemaEntry) {
	full := len(s.asks)+len(s.askBy) >= s.maxMiss()
	s.unknownRemove(e)
	e.answered = false
	if s.refused || full {
		e.state = schemaUnknown
		s.unknownKeep(e)
	} else {
		e.state = schemaAsk
		s.asks = append(s.asks, e)
		s.askDrain(c)
	}
}

// get returns the entry of schema ID, made when no record named it before
// (lib_x2cli's SchemaGet).  A new entry is asked for at once (ask).  An entry
// that settled unknown with no answer (its query was not sent or failed) is
// asked for again when a record that arrived at SINCE names it (staleQ), unless
// /sys/schema was refused; one the gateway answered unknown stays so.  A schema
// to ask for while MaxSchemaMiss queries are out returns nil, sets *ROOM, and
// gets no entry.  APPTYPE is as for find.
func (s *Schema) get(c *Client, id x2gen.SchemaId, apptype uint32, room *bool, since time.Time) *schemaEntry {
	e := s.entries[id]
	again := e != nil && !e.answered && !s.refused && staleQ(e, since)
	ask := e == nil || again
	if ask && s.fullQ() {
		s.nSchemaAskFull++
		*room = true
		return nil
	}
	e = s.find(id, apptype)
	if ask {
		s.ask(c, e)
	}
	return e
}

// askDrain sends the key query of every schema waiting to be asked for, once
// /sys/schema is open (lib_x2cli's SchemaAskDrain): one query per schema, under
// a request id of its own, so an error names the schema it is about.
func (s *Schema) askDrain(c *Client) {
	for s.sid != (x2gen.StreamId{}) && len(s.asks) > 0 {
		e := s.asks[0]
		s.asks = s.asks[1:]
		e.reqId = s.nextId(c)
		e.state = schemaAsked
		s.askBy[e.reqId] = e
		key := lib_x2prot.SchemaIdText(e.id)
		if e.apptype != 0 {
			key = lib_x2prot.GetAppmsgKey(e.apptype)
		}
		k := x2gen.Key{Key: []byte(key)}
		kbuf := make([]byte, k.Size())
		k.Encode(kbuf)
		q := x2gen.UGQueryKeyMsg{RequestId: e.reqId, StreamId: s.sid, Key: kbuf}
		frame := make([]byte, q.Size())
		q.Encode(frame)
		c.Send(frame)
	}
}

// settle settles entry E in STATE, known or unknown, and hands on every park
// that waited for it (lib_x2cli's SchemaSettle).  ANSWERED says the gateway
// answered; a failed or unsent query settles unknown with no answer.  While the
// parks go on, E is settling and stays off the list of unknown entries, so no
// eviction in the delivery deletes it.
func (s *Schema) settle(c *Client, e *schemaEntry, state int, answered bool) {
	e.state = state
	e.answered = answered
	if state == schemaUnknown {
		e.unknownAt = time.Now()
	}
	s.unknownRemove(e)
	if e.reqId != (x2gen.RequestId{}) {
		delete(s.askBy, e.reqId)
		e.reqId = x2gen.RequestId{}
	}
	for i, a := range s.asks {
		if a == e {
			s.asks = append(s.asks[:i], s.asks[i+1:]...)
			break
		}
	}
	waiting := e.waiting
	e.waiting = nil
	e.settling = true
	for _, p := range waiting {
		p.wait = nil
		s.deliver(c, p)
	}
	e.settling = false
	if state == schemaUnknown {
		s.unknownKeep(e)
	}
	s.roomDrain(c)
}

// roomDrain delivers the parks that wait for room, oldest first, while fewer
// than MaxSchemaMiss key queries are out or queued; a park whose event still
// finds no room waits again (lib_x2cli's SchemaRoomDrain).
func (s *Schema) roomDrain(c *Client) {
	for len(s.zdParkRoom) > 0 && !s.fullQ() {
		p := s.zdParkRoom[0]
		s.zdParkRoom = s.zdParkRoom[1:]
		s.deliver(c, p)
	}
}

// missed settles schema ID unknown when it is still asked for: a key query that
// found nothing (ANSWERED), or failed (lib_x2cli's SchemaMissed).  An id
// /sys/schema does not hold now it never will, so an answered id is not asked
// for again; a failed query leaves it not answered, and get asks again for a
// record that arrives later (staleQ).
func (s *Schema) missed(c *Client, id x2gen.SchemaId, answered bool) {
	if e := s.entries[id]; e != nil && !e.settledQ() {
		s.settle(c, e, schemaUnknown, answered)
	}
}

// miss returns the first schema the messages of record TXN need that has not
// settled, or nil (lib_x2cli's SchemaMiss).  An app's message waits for the
// record of its cluster type number, then for the layout the record names.
// Every schema a message names is asked for while there is room, so one needed
// after the first is on its way too.  A schema that waits for room (get) sets
// *ROOM and is no miss.  An avro body is not decoded here, so it waits for
// nothing.  PINNER, when not nil, is the parked event the walk is of: it pins every
// entry the walk names, so none is deleted before the event goes out
// (unknownList).  SINCE is when the event arrived (staleQ).
func (s *Schema) miss(c *Client, txn []byte, room *bool, pinner *parkedEvent, since time.Time) *schemaEntry {
	var t x2gen.Txnmsg
	if t.Decode(txn) != nil {
		return nil
	}
	var ret *schemaEntry
	for msgs := t.Payload; len(msgs) >= 8; {
		n := int(binary.LittleEndian.Uint32(msgs[4:]))
		if n < 8 || n > len(msgs) {
			break
		}
		var leafMiss *schemaEntry
		if apptype := c.AppmsgClusterType(msgs[:n]); apptype != 0 {
			record := s.pinMaybe(pinner, s.get(c, lib_x2prot.GetAppmsgSchemaId(apptype), apptype, room, since))
			// a number is known to its app once its record is acked, but a
			// reader's key query can reach a committer that does not hold the
			// record yet, so a number that settled unknown is asked again by
			// a later record that meets it (staleQ)
			if record != nil && staleQ(record, since) {
				if s.fullQ() {
					*room = true
				} else {
					s.ask(c, record)
				}
			}
			var layout *schemaEntry
			if record != nil && record.state == schemaKnown {
				layout = s.pinMaybe(pinner, s.get(c, record.layoutId, 0, room, since))
			}
			switch {
			case record != nil && !record.settledQ():
				leafMiss = record
			case layout != nil && !layout.settledQ():
				leafMiss = layout
			}
		}
		if ret == nil {
			ret = leafMiss
		}
		msgs = msgs[n:]
	}
	return ret
}

// parkedMiss returns the first schema that event EV needs and that has not
// settled, or nil (lib_x2cli's ParkedMiss): a fetched record needs those of its
// messages, and a query answer those of every record it carries.  ROOM, PINNER
// and SINCE are as for miss.
func (s *Schema) parkedMiss(c *Client, ev Event, room *bool, pinner *parkedEvent, since time.Time) *schemaEntry {
	var ret *schemaEntry
	switch e := ev.(type) {
	case Records:
		ret = s.miss(c, e.Txnmsg, room, pinner, since)
	case GwMsg:
		var answer x2gen.GUQueryRecMsg
		if binary.LittleEndian.Uint32(e.Msg) == x2gen.GUQueryRecMsg_Type && answer.Decode(e.Msg) == nil {
			for recs := answer.Rec; len(recs) >= 8; {
				n := int(binary.LittleEndian.Uint32(recs[4:]))
				if n < 8 || n > len(recs) {
					break
				}
				if binary.LittleEndian.Uint32(recs) == x2gen.Txnmsg_Type {
					if m := s.miss(c, recs[:n], room, pinner, since); ret == nil {
						ret = m
					}
				}
				recs = recs[n:]
			}
		}
	}
	return ret
}

// copyEvent returns EV with copies of the bytes it holds, to keep past the
// handler's call.
func copyEvent(ev Event) Event {
	switch e := ev.(type) {
	case Records:
		m := *e.UARecordsMsg
		m.Txnmsg = append([]byte(nil), m.Txnmsg...)
		return Records{&m}
	case GwMsg:
		m := *e.UAGwMsg
		m.Msg = append([]byte(nil), m.Msg...)
		return GwMsg{&m}
	case FetchEnd:
		m := *e.UAFetchEndMsg
		m.Text = append([]byte(nil), m.Text...)
		return FetchEnd{&m}
	case Gap:
		m := *e.UAGapMsg
		return Gap{&m}
	}
	return ev
}

// park puts a copy of event EV of request KEY behind the events held for KEY,
// making a park that waits for MISS, or for room when MISS is nil and ROOM is
// set, when none holds any (lib_x2cli's SchemaRecord), and returns whether it
// did.  An event of a request nothing holds back, and that needs nothing
// missing, is not parked.  ARRIVED is when the event came.
func (s *Schema) park(key x2gen.RequestId, ev Event, miss *schemaEntry, room bool, arrived time.Time) bool {
	p := s.parks[key]
	if p == nil && (miss != nil || room) {
		p = &schemaPark{key: key}
		s.hold(p, miss)
		s.parks[key] = p
	}
	if p != nil {
		p.events = append(p.events, parkedEvent{ev: copyEvent(ev), arrived: arrived})
	}
	return p != nil
}

// hold makes park P wait for MISS, delivered when that schema settles, or with
// MISS nil for room, delivered when a key query settles (roomDrain; lib_x2cli's
// ParkHold).
func (s *Schema) hold(p *schemaPark, miss *schemaEntry) {
	p.wait = miss
	if miss != nil {
		miss.waiting = append(miss.waiting, p)
	} else {
		s.zdParkRoom = append(s.zdParkRoom, p)
	}
}

// deliver hands on the events of park P in order, up to the first that needs a
// schema still missing, and makes the park wait for that schema, or for room
// (lib_x2cli's ParkDeliver).  The walk of an event pins the entries it names
// before it unpins those of its walk before, so an entry both walks name is
// never deleted in between.  A park that empties is dropped.
func (s *Schema) deliver(c *Client, p *schemaPark) {
	for len(p.events) > 0 {
		var room bool
		pe := &p.events[0]
		nold := len(pe.pins)
		miss := s.parkedMiss(c, pe.ev, &room, pe, pe.arrived)
		s.unpin(pe, nold)
		if miss != nil || room {
			s.hold(p, miss)
			return
		}
		s.unpin(pe, len(pe.pins))
		s.out = append(s.out, p.events[0].ev)
		p.events = p.events[1:]
	}
	delete(s.parks, p.key)
}

// learnAppmsg learns KEYED, the /sys/schema record of the type number APPTYPE
// (lib_x2cli's AppmsgLearn): an x2.SsimMsg of the x2db.appmsg row that names the
// layout the office gave the number.  The record settles known, and the layout
// it names is asked for next.  A record that names another number, or no row,
// settles the number unknown.  A record that comes before any record named the
// number is learned here, so it is never asked for.
func (s *Schema) learnAppmsg(c *Client, apptype uint32, keyed *x2gen.KeyedMsg) {
	var ssim x2gen.SsimMsg
	read := !keyed.Flags.Del() && len(keyed.Payload) >= 8 && ssim.Decode(keyed.Payload) == nil
	tup := algo_lib.ReadTuple(string(ssim.Data))
	layout, uuid := algo_lib.ReadUuid(tup.Get("appmsg"))
	read = read && tup.Head == "x2db.appmsg" && uuid && lib_x2prot.ReadAppmsgType(tup.Get("type")) == apptype
	record := s.find(lib_x2prot.GetAppmsgSchemaId(apptype), apptype)
	if read {
		record.layoutId = x2gen.SchemaId{Value: algo.Uuid{Value: layout}}
		s.settle(c, record, schemaKnown, true)
	} else {
		s.settle(c, record, schemaUnknown, true)
	}
}

// learnSchema learns MSG, the schema /sys/schema holds under key ID, and
// settles the id (lib_x2cli's SchemaLearn).  A schema whose key is not the id
// of its own text settles unknown, since decoding with it would read every
// field wrong.  An openacr layout is loaded, and one whose text does not parse
// leaves its records' fields unparsed.
func (s *Schema) learnSchema(c *Client, id x2gen.SchemaId, msg *x2gen.SchemaMsg) {
	e := s.entries[id]
	if e == nil || e.settledQ() {
		return
	}
	badid := lib_x2prot.GetSchemaId(msg.Kind.Value, string(msg.Name), string(msg.Text)) != id
	if !badid && msg.Kind.Value == x2gen.Schemakind_openacr {
		layoutLoad(e, string(msg.Name), string(msg.Text))
	}
	state := schemaKnown
	if badid {
		state = schemaUnknown
	}
	s.settle(c, e, state, true)
}

// layoutLoad loads the openacr layout TEXT of ctype NAME into entry E
// (lib_x2cli's LayoutLoad).  A text that does not parse leaves E with no layout.
func layoutLoad(e *schemaEntry, name, text string) {
	msg, why := lib_x2prot.OpenacrMsgMaybe(name, text)
	var fields []lib_x2prot.Msgfield
	for i, line := range strings.Split(text, "\n") {
		if why != "" || i == 0 || line == "" {
			continue
		}
		row, ok := lib_x2prot.ReadMsgfield(line)
		switch {
		case !ok:
			why = "a row after the first is no gendb.msgfield row"
		case row.Msg() != msg.Ctype:
			why = "the row of " + row.Msgfield + " lays out another ctype than " + msg.Ctype
		default:
			fields = append(fields, row)
		}
	}
	if why == "" {
		e.msg = msg
		e.fields = fields
	}
}

// learnAnswer learns each record of ANSWER, an answer to a key query of the
// loader's (lib_x2cli's In_GUQueryRecMsg and SchemaRecord): each keyed
// x2.SchemaMsg settles its id, a record of a type number settles the number,
// and a miss or a tombstone settles its key unknown.
func (s *Schema) learnAnswer(c *Client, answer *x2gen.GUQueryRecMsg) {
	for recs := answer.Rec; len(recs) >= 8; {
		n := int(binary.LittleEndian.Uint32(recs[4:]))
		if n < 8 || n > len(recs) {
			break
		}
		rec := recs[:n]
		recs = recs[n:]
		var keyeds [][]byte
		switch binary.LittleEndian.Uint32(rec) {
		case x2gen.Txnmsg_Type:
			var t x2gen.Txnmsg
			if t.Decode(rec) == nil {
				for msgs := t.Payload; len(msgs) >= 8; {
					m := int(binary.LittleEndian.Uint32(msgs[4:]))
					if m < 8 || m > len(msgs) {
						break
					}
					keyeds = append(keyeds, msgs[:m])
					msgs = msgs[m:]
				}
			}
		case x2gen.KeyedMsg_Type:
			keyeds = append(keyeds, rec)
		}
		for _, k := range keyeds {
			s.learnKeyed(c, k)
		}
	}
}

// learnKeyed learns MSG, one message of /sys/schema under a key the loader asked
// for: the record of a type number, a schema, or a miss.
func (s *Schema) learnKeyed(c *Client, msg []byte) {
	var keyed x2gen.KeyedMsg
	if binary.LittleEndian.Uint32(msg) != x2gen.KeyedMsg_Type || keyed.Decode(msg) != nil {
		return
	}
	key := string(keyed.Key)
	var schema x2gen.SchemaMsg
	if apptype, ok := lib_x2prot.AppmsgKeyMaybe(key); ok {
		s.learnAppmsg(c, apptype, &keyed)
	} else if v, ok := algo_lib.ReadUuid(key); ok {
		id := x2gen.SchemaId{Value: algo.Uuid{Value: v}}
		if !keyed.Flags.Del() && len(keyed.Payload) >= 8 && schema.Decode(keyed.Payload) == nil {
			s.learnSchema(c, id, &schema)
		} else {
			s.missed(c, id, true)
		}
	}
}

// Handle takes event EV of client C and returns the events the app acts on, in
// order.  The loader's own events -- the open of /sys/schema, its key queries
// and their answers -- return none.  A fetched record, or a query answer, that
// needs a schema not settled yet is held back with every later event of its
// request, and the events a settled schema releases return with the event
// that settled it.  The login opens /sys/schema for read once; the x2cli
// library opens it again after a lost connection.
func (s *Schema) Handle(c *Client, ev Event) []Event {
	s.out = s.out[:0]
	switch e := ev.(type) {
	case AuthOk:
		if !s.openSent {
			s.openSent = true
			s.openId = s.nextId(c)
			c.Open(s.openId, x2gen.Openmode_read, 'A', "/sys/schema")
		}
		s.out = append(s.out, ev)
	case Opened:
		if e.RequestId != s.openId {
			s.out = append(s.out, ev)
		} else {
			s.sid = e.StreamId
			s.askDrain(c)
		}
	case OpenEnd:
		if e.RequestId != s.openId {
			s.out = append(s.out, ev)
		}
	case Disconnected:
		// a key query out on the lost connection is answered nowhere, so it
		// is asked again once /sys/schema opens again
		for id, a := range s.askBy {
			delete(s.askBy, id)
			a.reqId = x2gen.RequestId{}
			a.state = schemaAsk
			s.asks = append(s.asks, a)
		}
		s.sid = x2gen.StreamId{}
		s.out = append(s.out, ev)
	case GwError:
		s.gwError(c, e)
	case GwMsg:
		s.gwMsg(c, e)
	case Records:
		var room bool
		now := time.Now()
		if !s.park(e.RequestId, ev, s.parkedMiss(c, ev, &room, nil, now), room, now) {
			s.out = append(s.out, ev)
		}
	case FetchEnd:
		if !s.park(e.RequestId, ev, nil, false, time.Now()) {
			s.out = append(s.out, ev)
		}
	case Gap:
		if !s.park(e.RequestId, ev, nil, false, time.Now()) {
			s.out = append(s.out, ev)
		}
	default:
		s.out = append(s.out, ev)
	}
	return s.out
}

// gwError takes the gateway's error E (lib_x2cli's SchemaError).  A refused
// open of /sys/schema makes every schema unknown, from now on, and a failed key
// query makes its schema unknown.  Any other error is the app's.
func (s *Schema) gwError(c *Client, e GwError) {
	if s.openSent && e.RequestId == s.openId {
		s.refused = true
		for _, a := range append(append([]*schemaEntry(nil), s.asks...), s.asked()...) {
			s.missed(c, a.id, false)
		}
	} else if a := s.askBy[e.RequestId]; a != nil {
		s.missed(c, a.id, false)
	} else {
		s.out = append(s.out, e)
	}
}

// asked returns the schemas whose key query is out.
func (s *Schema) asked() []*schemaEntry {
	var ret []*schemaEntry
	for _, a := range s.askBy {
		ret = append(ret, a)
	}
	return ret
}

// gwMsg takes the gateway message E.  An answer to a key query of the loader's
// is the loader's, and so is its end, which settles a schema still asked
// unknown, since the answer came first.  An answer to the app's query is held
// back while one of its records needs a schema, and the end of that query is
// held behind it (lib_x2cli's SchemaQueryEnd).  Any other message is the app's.
func (s *Schema) gwMsg(c *Client, e GwMsg) {
	var answer x2gen.GUQueryRecMsg
	var end x2gen.GUEndRequestMsg
	typ := binary.LittleEndian.Uint32(e.Msg)
	switch {
	case typ == x2gen.GUQueryRecMsg_Type && answer.Decode(e.Msg) == nil && s.askBy[answer.RequestId] != nil:
		s.learnAnswer(c, &answer)
	case typ == x2gen.GUQueryRecMsg_Type && answer.Decode(e.Msg) == nil:
		var room bool
		now := time.Now()
		if !s.park(answer.RequestId, e, s.parkedMiss(c, e, &room, nil, now), room, now) {
			s.out = append(s.out, e)
		}
	case typ == x2gen.GUEndRequestMsg_Type && end.Decode(e.Msg) == nil && s.askBy[end.RequestId] != nil:
		s.missed(c, s.askBy[end.RequestId].id, true)
	case typ == x2gen.GUEndRequestMsg_Type && end.Decode(e.Msg) == nil:
		if !s.park(end.RequestId, e, nil, false, time.Now()) {
			s.out = append(s.out, e)
		}
	default:
		s.out = append(s.out, e)
	}
}
