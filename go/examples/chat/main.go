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
// Source: go/examples/chat/main.go
//

// Command chat is a chat room on one X2 stream.  It prints the room's history,
// then follows the room and prints each message as it arrives, while it
// publishes each line you type as "<name>: <line>".  When its input ends it
// waits until every message it sent has come back on the room, so the room it
// printed ends with its own last message, and exits.
//
// Usage: go run ./examples/chat -gw host:port -name alice [-room path] [-token t]
//
// The chat creates the room's stream when it is missing.
//
// The chat runs on the loop of package x2.  Its state is the plain fields of
// one struct, which only its handler and its input functions touch, and the
// loop calls them one at a time: the handler with each event, line with each
// line of standard input, and end once the input ends.
package main

import (
	"bytes"
	"errors"
	"flag"
	"fmt"
	"os"
	"strings"
	"time"

	x2gen "algox2/go/gen/x2"
	"algox2/go/x2"
)

// The request ids the chat picks: the room's create, its open, and the fetch
// that reads it.
const (
	openValue   = 1
	fetchValue  = 2
	createValue = 3
)

// shown returns DATA, a record's bytes, as a terminal shows it and acts on none
// of it: a control character other than tab, DEL and a C1 control are written as
// \xHH, and a byte of no UTF-8 character reads as U+FFFD.
func shown(data []byte) string {
	var b strings.Builder
	for _, r := range string(data) {
		if r != '\t' && (r < 0x20 || (r >= 0x7f && r < 0xa0)) {
			fmt.Fprintf(&b, "\\x%02x", r)
		} else {
			b.WriteRune(r)
		}
	}
	return b.String()
}

// chat is the state of one member of the room.
type chat struct {
	name    string
	room    string
	admin   x2.Admin       // creates the room
	asked   bool           // the create went out
	opened  bool           // the room's first Opened came
	sid     x2gen.StreamId // the room's stream id
	history uint64         // the room's eof at the first open: a message below it is history
	next    uint64         // the seqno the next message takes
	unsent  [][]byte       // messages typed and not yet published
	pending [][]byte       // messages published that have not come back on the room, oldest first
	done    bool           // the input ended
}

func main() {
	gw := flag.String("gw", "", "gateway x2 port, host:port")
	room := flag.String("room", "/public/chat", "the room's stream")
	name := flag.String("name", "", "your name in the room")
	token := flag.String("token", "", "bearer token; none joins as anon")
	flag.Parse()
	if *name == "" {
		fmt.Fprintln(os.Stderr, "chat: -name is required")
		os.Exit(2)
	}
	ch := &chat{name: *name, room: *room}
	opts := x2.Options{Gw: []string{*gw}, Token: *token, Heartbeat: true, Pubcredit: true, ConnMaxRetry: 30, ConnBackoff: time.Second, ConnTimeout: 10 * time.Second}
	if err := x2.Run(opts, ch.event, x2.Lines(os.Stdin, ch.line, ch.end)); err != nil {
		fmt.Fprintln(os.Stderr, "chat:", err)
		os.Exit(1)
	}
}

// event takes each event of the client.
func (ch *chat) event(c *x2.Client, ev x2.Event) {
	for _, end := range ch.admin.Handle(ev) {
		ch.created(c, end)
	}
	switch e := ev.(type) {
	case x2.AuthOk:
		// the chat creates the room once, which leaves a room that exists as it
		// is, and opens it when the create ends
		if !ch.asked {
			ch.asked = true
			if r := ch.admin.CreateStream(c, c.RequestId(createValue), ch.room); r != nil {
				c.Fail(fmt.Errorf("the x2cli library refused the create: %w", r))
			}
		}
	case x2.Opened:
		if !ch.opened {
			// the room's history ends at the eof of the first open; read it
			// all, and follow the tail
			ch.opened = true
			ch.sid = e.StreamId
			ch.history = e.Eof
			var flags x2gen.FetchFlags
			flags.SetAcklevel(1)
			c.Fetch(c.RequestId(fetchValue), ch.sid, 0, x2.Tail, flags)
		}
		// the next message goes at the eof.  A message sent before a lost
		// connection may not have landed, so it goes again; one that did land
		// then shows twice, which a chat room can live with
		ch.next = e.Eof
		ch.unsent = append(ch.pending, ch.unsent...)
		ch.pending = nil
		ch.publish(c)
	case x2.Records:
		x2.EachMessage(e, ch.sid, func(rec *x2.Rec) bool {
			fmt.Printf("%s\n", shown(rec.Data))
			// a message at or past the history equal to the oldest pending one
			// is this chat's own coming back
			if rec.Seq >= ch.history && len(ch.pending) > 0 && bytes.Equal(ch.pending[0], rec.Data) {
				ch.pending = ch.pending[1:]
			}
			return true
		})
		ch.leaveMaybe(c)
	case x2.PubRoom:
		ch.publish(c)
	case x2.GwError:
		c.Fail(fmt.Errorf("the gateway refused: %s", e.Text))
	case x2.WriteEnd:
		c.Fail(errors.New("the gateway took the room's write role"))
	case x2.FetchEnd:
		c.Fail(fmt.Errorf("the room's read ended: %s", e.Text))
	}
}

// created takes the end of the room's create.  The client opens the room again
// after a lost connection, so the chat opens it once, in lane mode, which reads
// the room and writes it.  A create that a lost connection ended goes again.
func (ch *chat) created(c *x2.Client, end x2.AdminEnd) {
	switch {
	case errors.Is(end.Err, x2.ErrAdminLost):
		ch.asked = false
	case end.Err != nil:
		c.Fail(end.Err)
	default:
		c.Open(c.RequestId(openValue), x2gen.Openmode_lane, 'A', ch.room)
	}
}

// line takes a line of input: the message "<name>: <line>" waits to go out.
func (ch *chat) line(c *x2.Client, line []byte) {
	if len(line) > 0 {
		ch.unsent = append(ch.unsent, []byte(ch.name+": "+string(line)))
		ch.publish(c)
	}
}

// end takes the end of the input: the chat leaves once every message it sent
// came back.
func (ch *chat) end(c *x2.Client, err error) {
	if err != nil {
		c.Fail(err)
		return
	}
	ch.done = true
	ch.leaveMaybe(c)
}

// publish publishes the messages that wait, each at the next seqno.  A refusal
// leaves the rest to wait: for PubRoom when pubcredit had no room, and
// for the next Opened when the room is not open.
func (ch *chat) publish(c *x2.Client) {
	for ch.opened && len(ch.unsent) > 0 {
		if c.Publish(ch.sid, ch.next, x2.RawRecord(ch.unsent[0])) != nil {
			return
		}
		ch.next++
		ch.pending = append(ch.pending, ch.unsent[0])
		ch.unsent = ch.unsent[1:]
	}
}

// leaveMaybe leaves once the input ended and every message sent came back.
func (ch *chat) leaveMaybe(c *x2.Client) {
	if ch.done && len(ch.unsent) == 0 && len(ch.pending) == 0 {
		c.Leave()
	}
}
