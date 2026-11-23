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
// Source: go/examples/schema/main.go
//

// Command schema gives a stream's records a schema.  It registers an Avro schema
// on /sys/schema, publishes fills encoded by it on a stream, and reads the
// stream back, decoding each record into a Fill.  It leaves once every fill it
// published came back.
//
// Usage: go run ./examples/schema -gw host:port -token t [-stream path]
//
// Writing /sys/schema takes a grant that root holds,
// so -token is root's token; for a local X2,
// x2cfg -token -user:root prints it.
//
// An Avro record carries its values and no field names.  Each record names its
// schema by an id instead: 16 bytes of the SHA-256 of the schema's kind, name and
// text, which lib_x2prot.GetSchemaId computes.  The cluster keeps every schema on /sys/schema under its id, and a
// reader looks the id up to decode a record.  A producer therefore publishes a
// record only once the schema it names is committed, and the program goes
// through four steps, each started by the event that ends the one before:
//
//  0. create the stream of fills, which leaves a stream that exists as it is;
//  1. open /sys/schema, publish the schema keyed by its id, and read the
//     stream at the cluster's acklevel, which delivers only committed records;
//  2. once the schema comes back on that read, open the stream of fills, read
//     it from the start, and publish the fills;
//  3. print each record the read delivers, and leave once every fill came back.
//
// The program computes the id and encodes the Avro itself, since the client
// library knows nothing of schemas.  Registering the same text again gives the
// same id and changes nothing.
package main

import (
	"bytes"
	"encoding/binary"
	"errors"
	"flag"
	"fmt"
	"math"
	"os"
	"time"

	x2gen "algox2/go/gen/x2"
	"algox2/go/lib_x2prot"
	"algox2/go/x2"
)

// fillSchema is the schema of a Fill, in the compact JSON that x2write
// registers, so both register the same text under the same id.
const fillSchema = `{"type":"record","name":"Fill","fields":[{"name":"symbol","type":"string"},{"name":"qty","type":"int"},{"name":"price","type":"double"}]}`

// Fill is one trade, the Go value of a record of fillSchema.
type Fill struct {
	Symbol string
	Qty    int32
	Price  float64
}

// fills are the records the program publishes.
var fills = []Fill{
	{Symbol: "ACME", Qty: 100, Price: 12.5},
	{Symbol: "ACME", Qty: 40, Price: 12.75},
	{Symbol: "INIT", Qty: 7, Price: 101.25},
}

// The request ids the program picks: an open and a read of each stream, and
// the create of the stream of fills.
const (
	openSchemaValue  = 1
	fetchSchemaValue = 2
	openStreamValue  = 3
	fetchValue       = 4
	createValue      = 5
)

// writer is the state of the program.
type writer struct {
	stream    string
	admin     x2.Admin       // creates the stream of fills
	id        x2gen.SchemaId // the id of fillSchema
	schemaRec []byte         // the record that registers fillSchema
	acklevel  uint8          // the acklevel the cluster promises, from AuthOk
	asked     bool           // the create of the stream of fills went out
	reading   bool           // the read of /sys/schema went out
	schemaSid x2gen.StreamId // /sys/schema's stream id, from its first Opened
	committed bool           // the schema came back committed; the fills may go out
	opened    bool           // the stream's first Opened came
	sid       x2gen.StreamId // the stream's id
	history   uint64         // the stream's eof at the first open: a record below it is history
	next      uint64         // the seqno the next fill takes
	unsent    [][]byte       // fills encoded and not yet published
	pending   [][]byte       // fills published that have not come back, oldest first
}

func main() {
	gw := flag.String("gw", "", "gateway x2 port, host:port")
	stream := flag.String("stream", "/public/fills", "the stream of fills")
	token := flag.String("token", "", "root's bearer token")
	flag.Parse()
	id := lib_x2prot.GetSchemaId(x2gen.Schemakind_avsc, "", fillSchema)
	w := &writer{stream: *stream, id: id, schemaRec: schemaRecord(id, fillSchema)}
	fmt.Printf("schema %s\n", lib_x2prot.SchemaIdText(w.id))
	opts := x2.Options{Gw: []string{*gw}, Token: *token, Heartbeat: true, Pubcredit: true, ConnMaxRetry: 30, ConnBackoff: time.Second, ConnTimeout: 10 * time.Second}
	if err := x2.Run(opts, w.event); err != nil {
		fmt.Fprintln(os.Stderr, "schema:", err)
		os.Exit(1)
	}
}

// event takes each event of the client.
func (w *writer) event(c *x2.Client, ev x2.Event) {
	for _, end := range w.admin.Handle(ev) {
		w.created(c, end)
	}
	switch e := ev.(type) {
	case x2.AuthOk:
		w.acklevel = e.Acklevel
		if !w.asked {
			w.asked = true
			if r := w.admin.CreateStream(c, c.RequestId(createValue), w.stream); r != nil {
				c.Fail(fmt.Errorf("the x2cli library refused the create: %w", r))
			}
		}
	case x2.Opened:
		switch e.RequestId {
		case c.RequestId(openSchemaValue):
			w.schemaOpened(c, e)
		case c.RequestId(openStreamValue):
			w.streamOpened(c, e)
		}
	case x2.Records:
		if e.RequestId == c.RequestId(fetchSchemaValue) {
			x2.EachMessage(e, w.schemaSid, func(rec *x2.Rec) bool {
				w.schemaCommitMaybe(c, rec.Data)
				return true
			})
		} else {
			w.fills(c, e)
		}
	case x2.PubRoom:
		w.publish(c)
	case x2.GwError:
		c.Fail(fmt.Errorf("the gateway refused: %s", e.Text))
	case x2.WriteEnd:
		c.Fail(errors.New("the gateway took a write role"))
	case x2.FetchEnd:
		c.Fail(fmt.Errorf("the read ended: %s", e.Text))
	}
}

// created takes the END of the create of the stream of fills.  A create that a
// lost connection ended goes again at the next AuthOk, and one that succeeds
// opens /sys/schema, which the client opens again after a lost connection.
func (w *writer) created(c *x2.Client, end x2.AdminEnd) {
	switch {
	case errors.Is(end.Err, x2.ErrAdminLost):
		w.asked = false
	case end.Err != nil:
		c.Fail(end.Err)
	default:
		c.Open(c.RequestId(openSchemaValue), x2gen.Openmode_lane, 'A', "/sys/schema")
	}
}

// schemaOpened takes an Opened of /sys/schema.  The first one reads the stream
// from its eof at the cluster's acklevel, so the read delivers a record only
// once the cluster holds it committed.  Until the schema comes back, every
// Opened publishes it at the eof, again after a lost connection: a second copy
// is the same bytes under the same key, so it changes nothing.
func (w *writer) schemaOpened(c *x2.Client, e x2.Opened) {
	if !w.reading {
		w.reading = true
		w.schemaSid = e.StreamId
		var flags x2gen.FetchFlags
		flags.SetAcklevel(w.acklevel)
		c.Fetch(c.RequestId(fetchSchemaValue), w.schemaSid, e.Eof, x2.Tail, flags)
	}
	if !w.committed {
		c.Publish(w.schemaSid, e.Eof, w.schemaRec)
	}
}

// schemaCommitMaybe takes a record DATA of the read of /sys/schema.  The first
// record equal to the program's own schema record says the schema is committed,
// and the program opens the stream of fills.
func (w *writer) schemaCommitMaybe(c *x2.Client, data []byte) {
	if !w.committed && bytes.Equal(data, w.schemaRec) {
		w.committed = true
		fmt.Printf("committed\n")
		c.Open(c.RequestId(openStreamValue), x2gen.Openmode_lane, 'A', w.stream)
	}
}

// streamOpened takes an Opened of the stream of fills.  The first one reads the
// stream from the start and follows its tail, and encodes the fills.  Every one
// publishes what waits, from the eof: a fill sent before a lost connection may
// not have landed, so it goes again.
func (w *writer) streamOpened(c *x2.Client, e x2.Opened) {
	if !w.opened {
		w.opened = true
		w.sid = e.StreamId
		w.history = e.Eof
		var flags x2gen.FetchFlags
		flags.SetAcklevel(1)
		c.Fetch(c.RequestId(fetchValue), w.sid, 0, x2.Tail, flags)
		for _, f := range fills {
			w.unsent = append(w.unsent, avroRecord(w.id, encodeFill(f)))
		}
	}
	w.next = e.Eof
	w.unsent = append(w.pending, w.unsent...)
	w.pending = nil
	w.publish(c)
}

// fills takes a record that the read of the stream of fills delivered.  It
// prints each message, and leaves once every fill the program published came
// back.
func (w *writer) fills(c *x2.Client, e x2.Records) {
	x2.EachMessage(e, w.sid, func(rec *x2.Rec) bool {
		w.print(rec.Data)
		// a record at or past the history equal to the oldest pending fill is
		// the program's own coming back
		if rec.Seq >= w.history && len(w.pending) > 0 && bytes.Equal(w.pending[0], rec.Data) {
			w.pending = w.pending[1:]
		}
		return true
	})
	if w.opened && len(w.unsent) == 0 && len(w.pending) == 0 {
		c.Leave()
	}
}

// publish publishes the fills that wait, each at the next seqno.  A refusal
// leaves the rest to wait for PubRoom.
func (w *writer) publish(c *x2.Client) {
	for w.opened && len(w.unsent) > 0 {
		if c.Publish(w.sid, w.next, w.unsent[0]) != nil {
			return
		}
		w.next++
		w.pending = append(w.pending, w.unsent[0])
		w.unsent = w.unsent[1:]
	}
}

// print prints one record of the stream: a Fill when it is an Avro record of
// fillSchema, and its length otherwise.
func (w *writer) print(data []byte) {
	var msg x2gen.AvroMsg
	if len(data) < 8 || binary.LittleEndian.Uint32(data) != x2gen.AvroMsg_Type || msg.Decode(data) != nil {
		fmt.Printf("other len:%d\n", len(data))
		return
	}
	if msg.Schema != w.id {
		fmt.Printf("other schema:%s\n", lib_x2prot.SchemaIdText(msg.Schema))
		return
	}
	f, err := decodeFill(msg.Data)
	if err != nil {
		fmt.Printf("bad fill: %v\n", err)
		return
	}
	fmt.Printf("fill symbol:%s qty:%d price:%g\n", f.Symbol, f.Qty, f.Price)
}

// schemaRecord returns the record that registers schema TEXT under ID: a
// KeyedMsg keyed by the id's text, holding the SchemaMsg.
func schemaRecord(id x2gen.SchemaId, text string) []byte {
	schema := x2gen.SchemaMsg{Kind: x2gen.Schemakind{Value: x2gen.Schemakind_avsc}, Text: []byte(text)}
	keyed := x2gen.KeyedMsg{Key: []byte(lib_x2prot.SchemaIdText(id)), Payload: frame(&schema)}
	return frame(&keyed)
}

// avroRecord returns the record that carries the Avro body BODY of schema ID.
func avroRecord(id x2gen.SchemaId, body []byte) []byte {
	msg := x2gen.AvroMsg{Schema: id, Data: body}
	return frame(&msg)
}

// encodeFill returns the Avro binary encoding of F, field by field in the
// schema's order: a string is its length and its bytes, an int a zigzag
// varint, and a double 8 bytes little-endian.
func encodeFill(f Fill) []byte {
	var b []byte
	b = binary.AppendVarint(b, int64(len(f.Symbol)))
	b = append(b, f.Symbol...)
	b = binary.AppendVarint(b, int64(f.Qty))
	b = binary.LittleEndian.AppendUint64(b, math.Float64bits(f.Price))
	return b
}

// decodeFill returns the Fill that the Avro body BODY encodes.
func decodeFill(body []byte) (Fill, error) {
	var f Fill
	n, k := binary.Varint(body)
	if k <= 0 || n < 0 || int64(len(body)-k) < n {
		return f, errors.New("symbol runs past the record")
	}
	f.Symbol = string(body[k : k+int(n)])
	body = body[k+int(n):]
	qty, k := binary.Varint(body)
	if k <= 0 || qty < math.MinInt32 || qty > math.MaxInt32 {
		return f, errors.New("qty is not an int")
	}
	f.Qty = int32(qty)
	body = body[k:]
	if len(body) != 8 {
		return f, errors.New("price is not a double")
	}
	f.Price = math.Float64frombits(binary.LittleEndian.Uint64(body))
	return f, nil
}

// frame returns MSG in its wire form.
func frame(msg interface {
	Size() int
	Encode([]byte) int
}) []byte {
	buf := make([]byte, msg.Size())
	msg.Encode(buf)
	return buf
}
