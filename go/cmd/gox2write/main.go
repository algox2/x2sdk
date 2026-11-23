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
// Source: go/cmd/gox2write/main.go
//

// Command gox2write is the Go x2write: it takes the C++ x2write's command line
// and does what that x2write does with it, so a test may run either.  It
// publishes each line of its input as one record on a stream, skipping an empty
// line, and exits once the gateway has sequenced every record.  It carries the
// options below and refuses any other.
//
//	gox2write [-gw:<gateways>] [<stream>] [-mode:lane] [-payload:text] [-in_file:FILE]
//	          [-max_batch_size:N] [-printacks:N] [-q] [-conn_max_retry:N]
//	          [-conn_backoff:SEC] [-conn_timeout:SEC] [-token:TOKEN] [-user:USER] [-r] [-env:ENV]
//
// The stream defaults to /public/anon.  -max_batch_size is taken and changes
// nothing the gateway sees, since the client batches its records by pubcredit.
// Its connection prints the C++ x2write's connect lines on stderr
// (x2tool.Log).
//
// The tool runs on the loop of package x2, and each of its handlers stands for
// a handler of the C++ x2write.  The login opens the stream, and the open's end
// starts the input.  Each line is published at the stream's next seqno.  At
// the end of the input the tool closes the stream, and the gateway's answer to
// the close, which comes once every record is sequenced, ends the run.  A
// refused record, a gateway close of the stream and a gateway error end the
// run with code 1.
//
// After a lost connection the tool takes the stream's reopen as the C++
// x2write does, when its Opened arrives.  An eof below the position past
// the last record it published is a gap: the tool prints x2write.gap on stderr
// and exits 1.  Otherwise it prints x2write.resume_unverified on stderr and
// publishes on from the eof.
package main

import (
	"errors"
	"fmt"
	"io"
	"os"
	"strconv"

	"algox2/go/algo_lib"
	x2gen "algox2/go/gen/x2"
	"algox2/go/internal/x2tool"
	"algox2/go/x2"
)

func main() {
	x2tool.LimitProcs()
	if err := run(); err != nil {
		if !errors.Is(err, x2tool.ErrPrinted) {
			fmt.Fprintln(os.Stderr, "x2write.error", strconv.Quote(err.Error()))
		}
		os.Exit(1)
	}
}

// openValue is the request id value of the writer's one open.
const openValue = 1

// writer is the state of one run: the stream it writes, where the next record
// goes, and the records of the lines it has read and not yet published.  The
// loop's handlers alone touch it.
type writer struct {
	log     *x2tool.Log
	stream  string         // the stream the command line names
	in      *x2.Input      // the input's lines
	stdout  io.Writer      // where the stream_closed line goes
	stderr  io.Writer      // where every other line goes
	asked   bool           // the open went out
	have    bool           // the open answered a stream
	name    string         // the stream as the gateway resolved it
	sid     x2gen.StreamId // its id
	next    uint64         // the seqno of the next record
	ready   bool           // the open ended with a stream, and the input is read
	unsent  [][]byte       // the records of the lines read and not yet published: they wait for pubcredit or for the reopen
	eof     bool           // the input ended
	closing bool           // the close went out
}

// run reads the command line, and publishes the input.
func run() error {
	cmd, err := x2tool.Parse(x2.Args(), []string{"gw", "stream", "mode", "payload", "in_file", "max_batch_size", "printacks", "q", "conn_max_retry", "conn_backoff", "conn_timeout", "token", "user", "r", "env"})
	if err != nil {
		return err
	}
	streams := append(cmd.List("stream"), cmd.Pos...)
	if len(streams) > 1 {
		return fmt.Errorf("one stream to write, got %d", len(streams))
	}
	w := &writer{stream: "/public/anon", stdout: os.Stdout, stderr: os.Stderr}
	if len(streams) == 1 && streams[0] != "" {
		w.stream = streams[0]
	}
	if mode := cmd.Str("mode", "lane"); mode != "lane" {
		return fmt.Errorf("-mode:%s is not supported", mode)
	}
	if payload := cmd.Str("payload", "text"); payload != "text" {
		return fmt.Errorf("-payload:%s is not supported", payload)
	}
	// the C++ x2write prints acks unless told not to, and this one prints none
	if printacks := cmd.Str("printacks", "Y"); printacks != "N" && printacks != "false" && printacks != "0" {
		return fmt.Errorf("-printacks:%s is not supported; pass -printacks:N", printacks)
	}
	var in io.Reader = os.Stdin
	if file := cmd.Str("in_file", "-"); file != "-" {
		f, err := os.Open(file)
		if err != nil {
			return err
		}
		defer f.Close()
		in = f
	}
	opts, log, err := x2tool.Options(cmd, "x2write", "lb")
	if err != nil {
		return err
	}
	w.log = log
	return w.run(opts, in)
}

// run runs the loop of OPTS until the gateway answers the close that follows
// the last line of IN, and returns why it ended.  The input waits until the
// open ends.
func (w *writer) run(opts x2.Options, in io.Reader) error {
	w.in = x2.Lines(in, w.line, w.end)
	w.in.Hold(true)
	return w.log.End(x2.Run(opts, w.log.Watch(w.event), w.in))
}

// event takes the event EV, as the C++ x2write's handlers take the messages
// lib_x2cli hands them.
func (w *writer) event(c *x2.Client, ev x2.Event) {
	switch e := ev.(type) {
	case x2.AuthOk:
		// the x2cli library holds the open and opens the stream again after a
		// lost connection, so the open goes out once (lib_x2cli's OpenHeldQ)
		if !w.asked {
			w.asked = true
			c.Open(c.RequestId(openValue), x2gen.Openmode_lane, 'A', w.stream)
		}
	case x2.Opened:
		w.opened(c, e)
	case x2.OpenEnd:
		w.openEnd(c)
	case x2.PubRoom:
		w.publish(c)
	case x2.Closed:
		// the answer to the tool's close: every record got past the gateway
		if e.Reason.Value == x2gen.Closereason_userreq {
			w.log.Leave(c)
		}
	case x2.WriteEnd:
		// the gateway took the write role, so no record of the tool's lands on
		// the stream after it
		if e.Why == x2gen.UAWriteEndMsg_why_refused {
			fmt.Fprintln(w.stderr, x2tool.GwErrorLine("x2write", e.Reason.Value, e.Text))
		} else {
			fmt.Fprintln(w.stdout, x2tool.StreamClosedLine("x2write", e.StreamId, e.Closereason.Value))
		}
		w.log.Fail(c, x2tool.ErrPrinted)
	case x2.Rejected:
		// a record the gateway refused leaves the producer out of sequence
		if e.Reason.Value != x2gen.Reason_Success && e.Reason.Value != x2gen.Reason_Duplicate_seqno {
			fmt.Fprintln(w.stderr, x2tool.RejectLine("x2write", e))
			w.log.Fail(c, x2tool.ErrPrinted)
		}
	case x2.GwError:
		fmt.Fprintln(w.stderr, x2tool.GwErrorLine("x2write", e.Reason.Value, e.Text))
		w.log.Fail(c, x2tool.ErrPrinted)
	}
}

// opened takes an answer to the open (In_GUOpenStreamResponseMsg).  The first
// one names the stream and its eof, the seqno the first record takes.  A later
// one is the reopen after a lost connection, and the tool judges it as the C++
// x2write does:
//  1. An eof below the seqno of the next record is a gap.  The records
//     published into the outage reached no sequencer, so the tool ends with
//     x2write.gap.
//  2. Otherwise it prints x2write.resume_unverified.  A lane eof counts every
//     writer of the stream, so another writer's records may stand where the
//     tool's lost ones would, and the resume cannot confirm that the stream is
//     whole.
//
// Either way the next record goes at the eof, and the lines that waited for
// the reopen go out.
func (w *writer) opened(c *x2.Client, e x2.Opened) {
	switch {
	case !w.have:
		w.have = true
		w.name = string(e.Name)
		w.sid = e.StreamId
	case e.StreamId != w.sid:
		// another stream of a pattern the tool opened; it writes the first one
		return
	case e.Eof < w.next:
		fmt.Fprintln(w.stderr, "x2write.gap"+w.fields(e.Eof)+algo_lib.Keyval("nrecord", strconv.FormatUint(w.next-e.Eof, 10))+
			algo_lib.Keyval("comment", "records published into the outage reached no sequencer"))
		w.log.Fail(c, x2tool.ErrPrinted)
		return
	default:
		fmt.Fprintln(w.stderr, "x2write.resume_unverified"+w.fields(e.Eof)+
			algo_lib.Keyval("comment", "a lane eof counts every writer, so this resume cannot confirm the stream is whole"))
	}
	w.next = e.Eof
	w.publish(c)
}

// fields returns the fields of a reopen's line: the stream, the eof HELD that
// the reopen answered, and the seqno of the next record, past the last one the
// tool published.
func (w *writer) fields(held uint64) string {
	return algo_lib.Keyval("name", w.name) + algo_lib.Keyval("held", strconv.FormatUint(held, 10)) + algo_lib.Keyval("sent", strconv.FormatUint(w.next, 10))
}

// openEnd takes the end of the open (In_GUEndRequestMsg): the input starts.  An
// open that answered no stream ends the run.
func (w *writer) openEnd(c *x2.Client) {
	if !w.have {
		w.log.Fail(c, fmt.Errorf("x2: refused: no stream matches %q", w.stream))
		return
	}
	w.ready = true
	w.publish(c)
}

// line takes LINE of the input: an empty line is skipped, and any other is the
// next record, an x2.RawMsg.
func (w *writer) line(c *x2.Client, line []byte) {
	if len(line) > 0 {
		w.unsent = append(w.unsent, x2.RawRecord(line))
		w.publish(c)
	}
}

// end takes the end of the input: an input that failed ends the run, and one
// that ended closes the stream once every line is published.
func (w *writer) end(c *x2.Client, err error) {
	if err != nil {
		w.log.Fail(c, err)
		return
	}
	w.eof = true
	w.publish(c)
}

// publish publishes the records that wait, from the next seqno on.  A refusal
// for want of pubcredit leaves the records from the refused one on to wait for
// PubRoom, and a writer that is not open leaves them to wait for the reopen's
// Opened; any other refusal ends the run.  The input waits while records do,
// and once none waits after the end of the input, the tool closes the stream.
func (w *writer) publish(c *x2.Client) {
	if w.ready && len(w.unsent) > 0 {
		refusal := c.Publish(w.sid, w.next, w.unsent...)
		switch {
		case refusal == nil:
			w.next += uint64(len(w.unsent))
			w.unsent = w.unsent[:0]
		case refusal.Why == x2gen.Refusal_why_no_room:
			w.unsent = w.unsent[refusal.Seq-w.next:]
			w.next = refusal.Seq
		case refusal.Why == x2gen.Refusal_why_not_open || refusal.Why == x2gen.Refusal_why_past_next:
		default:
			w.log.Fail(c, refusal)
			return
		}
	}
	w.in.Hold(!w.ready || len(w.unsent) > 0)
	if w.ready && w.eof && len(w.unsent) == 0 && !w.closing {
		w.closing = true
		if refusal := c.CloseStream(w.sid); refusal != nil {
			w.log.Fail(c, refusal)
		}
	}
}
