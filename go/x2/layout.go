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
// Source: go/x2/layout.go
//
// LayoutStore stores the openacr layouts of an app's messages on /sys/schema
// and registers each with the cluster, as x2write -payload:layout does.  The
// office gives a layout a type number only once /sys/schema holds it, so the
// store waits for its records to commit before it registers them.  Writing
// /sys/schema is an operator's grant, and the office gives a stored layout its
// number on any principal's ask, so a store that may not write /sys/schema
// registers its layouts without storing them, and an operator stores them
// first.  The app then hears Appmsg for each layout, and publishes its
// messages once the layout has its number.

package x2

import (
	"errors"

	x2gen "algox2/go/gen/x2"
	"algox2/go/lib_x2prot"
)

// LayoutStore stores layouts on /sys/schema and registers them.  Make it with
// NewLayoutStore, and hand it every event of the client (Handle).  It opens
// /sys/schema under the request id of the value it is made with, and fetches
// the stream under the next value, both of which the app keeps for it.
type LayoutStore struct {
	text       []string
	record     [][]byte // the /sys/schema record of each layout
	openValue  uint64
	openSent   bool
	written    bool           // the open answered /sys/schema for write
	sid        x2gen.StreamId // /sys/schema's write handle, from the open's answer
	acklevel   uint8          // the cluster's acklevel, from the login
	fetchEnd   uint64         // the end of the fetch that is out; 0 when none is
	fetched    bool           // the fetch that is out delivered its record at fetchEnd-1
	registered bool           // the records committed, and the layouts are registered
	out        []Event
}

// NewLayoutStore returns a store of the layouts TEXT, each the canonical text
// of an openacr layout, such as the <Ctype>_Openacr constant of a Go codec.  It
// opens /sys/schema under the request id value OPEN, and fetches it under
// OPEN+1.  A text whose first row is no gendb.msg row is an error.
func NewLayoutStore(open uint64, text ...string) (*LayoutStore, error) {
	ret := &LayoutStore{openValue: open, text: text}
	for _, t := range text {
		msg, ok := lib_x2prot.ReadMsg(lib_x2prot.GetOpenacrFirstRow(t))
		if !ok {
			return nil, errors.New("x2: a layout's first row is no gendb.msg row")
		}
		schema := x2gen.SchemaMsg{Kind: x2gen.Schemakind{Value: x2gen.Schemakind_openacr}, Name: []byte(msg.Ctype), Text: []byte(t)}
		sbuf := make([]byte, schema.Size())
		schema.Encode(sbuf)
		id := lib_x2prot.GetSchemaId(x2gen.Schemakind_openacr, msg.Ctype, t)
		keyed := x2gen.KeyedMsg{Key: []byte(lib_x2prot.SchemaIdText(id)), Payload: sbuf}
		kbuf := make([]byte, keyed.Size())
		keyed.Encode(kbuf)
		ret.record = append(ret.record, kbuf)
	}
	return ret, nil
}

// fetch fetches the last record below EOF, the eof a sync of /sys/schema
// answered, on client C at the cluster's acklevel.  The gateway delivers a
// record of such a fetch once the record is held at that acklevel, so the
// fetch ends once the store's records have committed.  A fetch still out from
// an earlier sync stays out, and its end registers the layouts, since the
// records it waits for are the store's own as well.
func (l *LayoutStore) fetch(c *Client, eof uint64) {
	var flags x2gen.FetchFlags
	flags.SetAcklevel(l.acklevel)
	if c.Fetch(c.RequestId(l.openValue+1), l.sid, eof-1, eof, flags) == nil {
		l.fetchEnd = eof
		l.fetched = false
	}
}

// register registers every layout once on client C, and lets /sys/schema go.
func (l *LayoutStore) register(c *Client) {
	l.registered = true
	for _, t := range l.text {
		c.AppmsgRegister([]byte(t))
	}
	c.CloseOpen(c.RequestId(l.openValue))
}

// Handle takes event EV of client C and returns the events the app acts on.
// The store's own events -- the open of /sys/schema, its sync, its fetch and
// its close -- return none.  The first login opens /sys/schema in lane mode.
// An open that ends with no write answer, because the gateway refused it,
// registers every layout without publishing, and the app sees neither the
// refusal nor the open's end; the office then gives a number only to a layout
// an operator stored.  Each write answer of the open publishes every layout
// from the eof it gives, and syncs.  A sync answer says only that the records
// are sequenced, and the office reads a layout through a key query that finds
// committed records.  So the store fetches the last record below the eof that
// the sync answered, at the cluster's acklevel.  A fetch end with retcode 0,
// after the fetch delivered that record, registers every layout once, and the
// store lets /sys/schema go.  A fetch that ends otherwise registers nothing.
// A reopen that the x2cli library makes answers the open again, and the store
// then publishes, syncs and fetches again.
func (l *LayoutStore) Handle(c *Client, ev Event) []Event {
	l.out = l.out[:0]
	open := c.RequestId(l.openValue)
	fetch := c.RequestId(l.openValue + 1)
	switch e := ev.(type) {
	case AuthOk:
		l.acklevel = e.Acklevel
		if !l.openSent {
			l.openSent = true
			c.Open(open, x2gen.Openmode_lane, 'A', "/sys/schema")
		}
		l.out = append(l.out, ev)
	case Opened:
		if e.RequestId != open {
			l.out = append(l.out, ev)
		} else if e.Write && !l.registered {
			l.written = true
			l.sid = e.StreamId
			c.Publish(l.sid, e.Eof, l.record...)
			c.Sync(l.sid)
		}
	case OpenEnd:
		if e.RequestId != open {
			l.out = append(l.out, ev)
		} else if !l.written && !l.registered {
			l.register(c)
		}
	case GwError:
		switch {
		case !l.openSent || (e.RequestId != open && e.RequestId != fetch):
			l.out = append(l.out, ev)
		case e.RequestId == fetch:
			// an error is a fetch's own end, and no FetchEnd follows it
			l.fetchEnd = 0
		}
	case SyncEnd:
		switch {
		case !l.openSent || e.StreamId != l.sid:
			l.out = append(l.out, ev)
		case e.Why == x2gen.UASyncEndMsg_why_answered && !l.registered && e.Eof == 0:
			l.register(c)
		case e.Why == x2gen.UASyncEndMsg_why_answered && !l.registered:
			l.fetch(c, e.Eof)
		}
	case Records:
		if !l.openSent || e.RequestId != fetch {
			l.out = append(l.out, ev)
		} else if l.fetchEnd != 0 {
			EachMessage(e, l.sid, func(rec *Rec) bool {
				l.fetched = l.fetched || rec.Seq == l.fetchEnd-1
				return true
			})
		}
	case Gap:
		if !l.openSent || e.RequestId != fetch {
			l.out = append(l.out, ev)
		}
	case FetchEnd:
		if !l.openSent || e.RequestId != fetch {
			l.out = append(l.out, ev)
		} else {
			if e.Retcode == 0 && l.fetched && !l.registered {
				l.register(c)
			}
			l.fetchEnd = 0
			l.fetched = false
		}
	case WriteEnd:
		if e.RequestId != open {
			l.out = append(l.out, ev)
		}
	case Closed:
		if !l.openSent || e.StreamId != l.sid {
			l.out = append(l.out, ev)
		}
	case Rejected:
		if !l.openSent || e.StreamId != l.sid {
			l.out = append(l.out, ev)
		}
	default:
		l.out = append(l.out, ev)
	}
	return l.out
}
