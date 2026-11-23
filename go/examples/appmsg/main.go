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
// Source: go/examples/appmsg/main.go
//

// Command appmsg publishes an app's own openacr messages, the orders of
// ams.SampMengNewOrderReqMsg, and reads their fields back by the message's
// layout.  The app numbers the message 2004, a number X2 or another app may
// use too, so it registers the layout, and the cluster gives the layout a type
// number of its own, from 0x80000000 up.  The client sends each order under
// that number and hands the app each record under 2004 again.  The example
// also declares an index over the user field, as <schemaid>/user.
//
// Usage: go run ./examples/appmsg -gw host:port [-stream path] [-token t]
//
// It creates the stream when it is missing, stores and registers the layout,
// declares the index, publishes three orders, reads them back, prints each
// order's user, qty and symbol, and exits.  The index is declared on a stream
// that holds no record yet, so run it against a fresh stream.
package main

import (
	"encoding/binary"
	"errors"
	"flag"
	"fmt"
	"os"
	"time"

	"algox2/go/gen/algo"
	"algox2/go/gen/ams"
	"algox2/go/gen/lib_x2cli"
	x2gen "algox2/go/gen/x2"
	"algox2/go/lib_x2prot"
	"algox2/go/x2"
)

// The request id values the example picks.  The layout store and the schema
// loader take values of their own, from layoutValue and schemaValue on.
const (
	createValue = 1
	indexValue  = 2
	openValue   = 3
	fetchValue  = 4
	layoutValue = 100
	schemaValue = 200
)

// orders are the orders the example publishes.
var orders = []ams.SampMengNewOrderReqMsg{
	{Qty: 100, Price: ams.I64Price8{Value: 1250000000}, Symbol: ams.SampMengSymbol{Symbol: algo.RnullStr8{Ch: "ACME"}}, User: 7},
	{Qty: -40, Price: ams.I64Price8{Value: 1275000000}, Symbol: ams.SampMengSymbol{Symbol: algo.RnullStr8{Ch: "ACME"}}, User: 9},
	{Ioc: true, Qty: 5, Price: ams.I64Price8{Value: 10125000000}, Symbol: ams.SampMengSymbol{Symbol: algo.RnullStr8{Ch: "INIT"}}, User: 7},
}

// app is the state of the example.
type app struct {
	stream  string
	admin   x2.Admin
	layout  *x2.LayoutStore // stores and registers the order's layout
	schema  *x2.Schema      // reads the orders' fields by the layout
	created bool            // the stream's create answered
	settled bool            // the layout got its number
	indexed bool            // the index over the user field is declared
	opened  bool            // the write open answered
	sid     x2gen.StreamId
	eof     uint64 // the stream's eof at the open, where the orders go
}

func main() {
	gw := flag.String("gw", "", "gateway x2 port, host:port")
	stream := flag.String("stream", "/public/orders", "the stream of orders")
	token := flag.String("token", "", "the bearer token")
	flag.Parse()
	layout, err := x2.NewLayoutStore(layoutValue, ams.SampMengNewOrderReqMsg_Openacr)
	if err != nil {
		fmt.Fprintln(os.Stderr, "appmsg:", err)
		os.Exit(1)
	}
	a := &app{stream: *stream, layout: layout, schema: x2.NewSchema(schemaValue)}
	opts := x2.Options{Gw: []string{*gw}, Token: *token, Heartbeat: true, Pubcredit: true, ConnMaxRetry: 30, ConnBackoff: time.Second, ConnTimeout: 10 * time.Second}
	if err := x2.Run(opts, a.event); err != nil {
		fmt.Fprintln(os.Stderr, "appmsg:", err)
		os.Exit(1)
	}
}

// event takes each event of the client: the layout store and the schema
// loader take theirs first, and hand on the rest.
func (a *app) event(c *x2.Client, ev x2.Event) {
	for _, e := range a.layout.Handle(c, ev) {
		for _, e2 := range a.schema.Handle(c, e) {
			a.take(c, e2)
		}
	}
}

// take acts on one event of the client.
func (a *app) take(c *x2.Client, ev x2.Event) {
	for _, end := range a.admin.Handle(ev) {
		a.ended(c, end)
	}
	switch e := ev.(type) {
	case x2.AuthOk:
		if !a.created {
			a.admin.CreateStream(c, c.RequestId(createValue), a.stream)
		}
	case x2.Appmsg:
		if e.ClusterType == 0 {
			c.Fail(fmt.Errorf("the cluster gave the layout no type number: %s", e.Error))
			return
		}
		fmt.Printf("layout %s type %d is cluster type %d\n", lib_x2prot.SchemaIdText(e.SchemaId), e.LocalType, e.ClusterType)
		a.settled = true
		// a keyed index is declared on a stream that holds no record yet, so
		// the orders wait for the declaration to end
		a.admin.CreateIndex(c, c.RequestId(indexValue), a.stream+":byuser", lib_x2prot.SchemaIdText(e.SchemaId)+"/user")
	case x2.Opened:
		if e.RequestId == c.RequestId(openValue) && e.Write && !a.opened {
			a.opened = true
			a.sid = e.StreamId
			a.eof = e.Eof
			a.publish(c)
		}
	case x2.SyncEnd:
		if e.Why == x2gen.UASyncEndMsg_why_answered {
			var flags x2gen.FetchFlags
			flags.SetAcklevel(1)
			c.Fetch(c.RequestId(fetchValue), a.sid, a.eof, a.eof+uint64(len(orders)), flags)
		}
	case x2.Records:
		x2.EachMessage(e, a.sid, func(rec *x2.Rec) bool {
			user := a.schema.Field(c, rec.Payload, "user", lib_x2cli.Fieldkind_int_)
			qty := a.schema.Field(c, rec.Payload, "qty", lib_x2cli.Fieldkind_int_)
			sym := a.schema.Field(c, rec.Payload, "symbol", lib_x2cli.Fieldkind_string)
			// the record reaches the app under its own number, and the cluster
			// keeps it under the layout's
			fmt.Printf("order type %d cluster type %d user %d qty %d symbol %s\n",
				binary.LittleEndian.Uint32(rec.Payload), c.AppmsgClusterType(rec.Payload), user.I, qty.I, sym.Str)
			return true
		})
	case x2.FetchEnd:
		c.Leave()
	case x2.GwError:
		c.Fail(fmt.Errorf("the gateway refused: %s", e.Text))
	}
}

// ended takes a command that ended: the create opens the stream for append.
func (a *app) ended(c *x2.Client, end x2.AdminEnd) {
	switch {
	case errors.Is(end.Err, x2.ErrAdminLost):
		if end.RequestId == c.RequestId(createValue) {
			a.admin.CreateStream(c, c.RequestId(createValue), a.stream)
		}
	case end.Err != nil:
		c.Fail(end.Err)
	case end.RequestId == c.RequestId(createValue):
		a.created = true
		c.Open(c.RequestId(openValue), x2gen.Openmode_append, 'A', a.stream)
	case end.RequestId == c.RequestId(indexValue):
		a.indexed = true
		a.publish(c)
	}
}

// publish publishes the orders once the stream is open, the layout has its
// number and the index is declared, and syncs.  Each order goes out under its own type number, 2004,
// and the client sends it under the cluster's.
func (a *app) publish(c *x2.Client) {
	if !a.opened || !a.indexed {
		return
	}
	var recs [][]byte
	for i := range orders {
		buf := make([]byte, orders[i].Size())
		orders[i].Encode(buf)
		recs = append(recs, buf)
	}
	if r := c.Publish(a.sid, a.eof, recs...); r != nil {
		c.Fail(r)
		return
	}
	c.Sync(a.sid)
}
