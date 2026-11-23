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
// Source: go/cmd/gox2read/main.go
//

// Command gox2read is the Go x2read: it takes the C++ x2read's command line and
// does what that x2read does with it, so a test may run either.  It reads one or
// more streams, each over a range of its own, and prints one line per message:
// the data of an x2.RawMsg, and the raw bytes of any other payload.  It carries
// the options below and refuses any other.
//
//	gox2read [-gw:<gateways>] <stream>[@<range>]... [-format:human|none] [-report] [-progress:SEC] [-q]
//	         [-conn_max_retry:N] [-conn_backoff:SEC] [-conn_timeout:SEC] [-token:TOKEN] [-user:USER] [-r] [-env:ENV]
//	         [-schema:none|lazy] [-field:PATH] [-watch:0]
//
// A range takes every form of a position range that the x2read README defines,
// eof-relative ones included, and a bare stream name reads as `..`.  The tool
// splits each positional with lib_x2prot.SplitKeyAddr and parses and resolves
// its range with lib_x2prot, as the C++ x2read does.  It refuses a positional
// with a key part, such as /sys/cmd[key], which the C++ x2read reads.
// Each range resolves against the eof that its own open answers.  The lines of
// several streams interleave as their records arrive, and no line names its
// stream, as in the C++ x2read.  The run ends once every read has reached the
// end of its range, so a read that follows the tail keeps it going.
// -format:none prints no message and turns on -q, as in the C++ x2read.
// -field prints the field at PATH of each message in place of the message, as a
// lib_x2cli.Fieldval row.  -schema:lazy loads the layout of each app message
// the read meets from /sys/schema, and holds its record back until the layout
// arrives, so a field of an app message reads by its layout (x2.Schema).  A
// field of a JSON or Avro body reads as unparsed.
//
// The tool prints the C++ x2read's report.x2read line with the same fields in
// the same order.  It counts the messages read (tot_msgs) and their bytes,
// headers included (tot_bytes), over every stream, and its stream field joins
// the streams as the command line names them with commas.  The C++ x2read
// counts each record's whole length, so its tot_bytes also holds the records'
// own headers.  -progress prints the line as the loop starts and every SEC
// seconds after, with the rates since the last line.  -report or -progress
// prints it once more when the run ends, however it ends, with the rates over
// the whole run.  SIGTERM and SIGUSR1 end the run, as they end the C++ x2read,
// so a caller that bounds a read with timeout reads its count from that line.
// Its connection prints the C++ x2read's connect lines on stderr (x2tool.Log).
//
// The tool runs on the loop of package x2, and each of its handlers stands for
// a handler of the C++ x2read.  The login opens every stream, the end of each
// open fetches the ranges its answers resolved, each record prints, and the end
// of the last fetch ends the run.  The x2cli library carries each read on after
// a lost connection from the position it consumed.  A ticker prints each
// progress report, and a signal channel ends the run; both are inputs of the
// loop.
package main

import (
	"bufio"
	"errors"
	"fmt"
	"io"
	"os"
	"strconv"
	"strings"
	"time"

	"algox2/go/algo_lib"
	"algox2/go/gen/lib_x2cli"
	x2gen "algox2/go/gen/x2"
	"algox2/go/internal/x2tool"
	"algox2/go/lib_x2prot"
	"algox2/go/x2"
)

func main() {
	x2tool.LimitProcs()
	if err := run(); err != nil {
		if !errors.Is(err, x2tool.ErrPrinted) {
			fmt.Fprintln(os.Stderr, "x2read.error", strconv.Quote(err.Error()))
		}
		os.Exit(1)
	}
}

// spec is one stream the command line names: its text, range included, the
// stream, the range, and the value of its open's request id.  OPENED says an
// answer came, and ENDED that the open ended.
type spec struct {
	text   string
	name   string
	rng    x2gen.Msgrange
	open   uint64
	opened bool
	ended  bool
}

// followAll is the range of a stream named without one: from where the open
// says a reader starts, following the tail, as the C++ x2read reads it.
var followAll = x2gen.Msgrange{
	Beg:    x2gen.Seqexpr{Symbol: x2gen.Seqexpr_symbol_open},
	End:    x2gen.Seqexpr{Symbol: x2gen.Seqexpr_symbol_inf},
	Follow: true,
}

// resolve returns the positions [BEG, END) that the range of SP names for an
// open that answered START and EOF (lib_x2prot.MsgrangeResolve), and an END of
// x2.Tail for a range that follows the tail.
func (sp *spec) resolve(start, eof uint64) (beg, end uint64) {
	b, e := lib_x2prot.MsgrangeResolve(sp.rng, int64(eof), int64(start))
	beg, end = uint64(b), uint64(e)
	if sp.rng.Follow {
		end = x2.Tail
	}
	return beg, end
}

// fetch is the read of one stream that an open answered: the stream as the
// command line names it, its id, the range resolved against the answer, and the
// value of its fetch's request id once the fetch went out.  LIVE says the range
// reaches past the eof at the open, so each message prints as it comes.  DONE
// says the range is read.
type fetch struct {
	name string
	sid  x2gen.StreamId
	beg  uint64
	end  uint64
	live bool
	req  uint64
	done bool
}

// reader is the state of one run: the streams it reads, the reads their opens
// answered, and what it printed.  The loop's handlers and inputs alone touch it.
type reader struct {
	log      *x2tool.Log
	specs    []*spec       // the streams, in command line order; spec i opens under value i+1
	fetches  []*fetch      // the reads, in the order the opens answered them
	format   string        // -format
	field    string        // -field: the path printed in place of each message, or ""
	fieldOn  bool          // -field names a path
	schema   *x2.Schema    // the schema loader, which -schema:lazy runs
	lazy     bool          // -schema:lazy: events pass through the loader
	report   bool          // -report
	progress time.Duration // -progress: the time between two reports, zero for none
	gw       string        // the gateways the loop dials, as the report names them
	id       string        // the proc id of the client's request ids, as the report names it
	out      *bufio.Writer // stdout
	asked    bool          // the opens went out
	nreq     uint64        // the request id values given out so far
	nmsg     uint64        // messages read
	nbyte    uint64        // their bytes, headers included
	start    time.Time     // when the run started
	last     sample        // what the last report counted
}

// sample is what one report counted: when it printed, and the messages read by
// then and their bytes.  The next report's rates run from it.
type sample struct {
	at    time.Time
	nmsg  uint64
	nbyte uint64
}

// run reads the command line, the stream and the range, and runs the loop
// until the read ends.
func run() error {
	r, opts, err := newReader(x2.Args())
	if err != nil {
		return err
	}
	return r.run(opts, os.Stdout)
}

// newReader returns the read that the command line ARGS asks for, and the
// options of the loop it runs on.
func newReader(args []string) (*reader, x2.Options, error) {
	cmd, err := x2tool.Parse(args, []string{"gw", "stream", "format", "report", "progress", "q", "conn_max_retry", "conn_backoff", "conn_timeout", "token", "schema", "field", "watch", "user", "r", "env"})
	if err != nil {
		return nil, x2.Options{}, err
	}
	// amc writes an enum option even at its default, so these come with every
	// command line a test builds; only their defaults are carried out
	schema := cmd.Str("schema", "none")
	if schema != "none" && schema != "lazy" {
		return nil, x2.Options{}, fmt.Errorf("-schema:%s is not supported", schema)
	}
	// the empty -watch prints as its number, 0
	if watch := cmd.Str("watch", ""); watch != "" && watch != "0" {
		return nil, x2.Options{}, fmt.Errorf("-watch:%s is not supported", watch)
	}
	streams := append(cmd.List("stream"), cmd.Pos...)
	if len(streams) == 0 {
		return nil, x2.Options{}, errors.New("no stream to read")
	}
	// the loader keeps its requests under values the read's own never reach
	r := &reader{format: cmd.Str("format", "human"), field: cmd.Str("field", ""), lazy: schema == "lazy", schema: x2.NewSchema(1 << 32)}
	r.fieldOn = r.field != ""
	if r.format != "human" && r.format != "none" {
		return nil, x2.Options{}, fmt.Errorf("-format:%s is not supported", r.format)
	}
	if r.report, err = cmd.Bool("report"); err != nil {
		return nil, x2.Options{}, err
	}
	if r.progress, err = cmd.Seconds("progress", 0); err != nil {
		return nil, x2.Options{}, err
	}
	for _, text := range streams {
		name, rngstr, keyspec, ok := lib_x2prot.SplitKeyAddr(text)
		if !ok {
			return nil, x2.Options{}, fmt.Errorf("bad key address %s", text)
		}
		if keyspec.Keyed {
			return nil, x2.Options{}, fmt.Errorf("key address %s: read it with the C++ x2read", text)
		}
		sp := &spec{text: text, name: name, rng: followAll}
		if rngstr != "" {
			if sp.rng, ok = lib_x2prot.MsgrangeParseStr(rngstr); !ok {
				return nil, x2.Options{}, fmt.Errorf("bad range %s", rngstr)
			}
		}
		r.nreq++
		sp.open = r.nreq
		r.specs = append(r.specs, sp)
	}
	opts, log, err := x2tool.Options(cmd, "x2read", "random")
	if err != nil {
		return nil, x2.Options{}, err
	}
	r.log = log
	if r.format == "none" {
		// the C++ x2read prints no text beside output that is not text
		log.Quiet()
	}
	// the C++ x2read names the gateways it resolved, as it dials them
	r.gw = strings.Join(opts.Gw, ",")
	return r, opts, nil
}

// run runs the loop of OPTS until the read ends, printing to STDOUT, and
// returns why it ended.  SIGTERM and SIGUSR1 reach the loop on a channel, and
// the run leaves at the first one, as the C++ x2read's handler asks its main
// loop to end.  Under -progress two more inputs of the loop print the reports:
// a channel that holds one tick prints the first as the loop starts, as the C++
// x2read's recurring timer first runs at once, and a ticker prints one every
// interval after it.  The ticker's goroutine sends the time and touches nothing
// of the read.  The final report prints once the loop returns, as the C++
// x2read prints it after its main loop.
func (r *reader) run(opts x2.Options, stdout io.Writer) error {
	r.out = bufio.NewWriterSize(stdout, 1<<20)
	stop, unwatch := x2tool.StopOnSignal(r.log.Leave)
	defer unwatch()
	inputs := []*x2.Input{stop}
	if r.progress > 0 {
		first := make(chan time.Time, 1)
		first <- time.Now()
		close(first)
		ticker := time.NewTicker(r.progress)
		defer ticker.Stop()
		tick := func(c *x2.Client, _ time.Time) {
			r.takeId(c)
			r.progressReport()
		}
		inputs = append(inputs, x2.Chan(first, tick, nil), x2.Chan(ticker.C, tick, nil))
	}
	r.start = time.Now()
	r.last = sample{at: r.start}
	err := r.log.End(x2.Run(opts, r.log.Watch(r.event), inputs...))
	if r.report || r.progress > 0 {
		r.last = sample{at: r.start}
		r.progressReport()
	}
	if ferr := r.out.Flush(); err == nil {
		err = ferr
	}
	return err
}

// takeId takes the proc id of the requests of the client C, which the report
// names, once.
func (r *reader) takeId(c *x2.Client) {
	if r.id == "" {
		r.id = x2tool.ProcIdText(c.RequestId(0).ProcId)
	}
}

// progressReport prints the report.x2read line and flushes stdout, as the C++
// x2read's ProgressReport prints it: the messages read and their bytes, their
// rates since the last report, the seconds since the run started, the time, the
// logins, and the connections lost.  The line names the read as the C++ line
// does: by the proc id of its requests, its stream as the command line names it,
// and the gateways the loop dials.
func (r *reader) progressReport() {
	now := time.Now()
	dt := max(1e-10, now.Sub(r.last.at).Seconds())
	fmt.Fprintln(r.out, "report.x2read"+
		algo_lib.Keyval("id", r.id)+
		algo_lib.Keyval("stream", r.streamText())+
		algo_lib.Keyval("gw", r.gw)+
		algo_lib.Keyval("msg_sec", algo_lib.Double(float64(r.nmsg-r.last.nmsg)/dt))+
		algo_lib.Keyval("mb_sec", algo_lib.Double(float64(r.nbyte-r.last.nbyte)/dt/1e6))+
		algo_lib.Keyval("tot_bytes", strconv.FormatUint(r.nbyte, 10))+
		algo_lib.Keyval("tot_msgs", strconv.FormatUint(r.nmsg, 10))+
		algo_lib.Keyval("elapsed", algo_lib.Double(now.Sub(r.start).Seconds()))+
		algo_lib.Keyval("time", algo_lib.UnTime(now))+
		algo_lib.Keyval("n_connect", strconv.Itoa(r.log.Logins()))+
		algo_lib.Keyval("n_disconnect", strconv.Itoa(r.log.Drops())))
	r.out.Flush()
	r.last = sample{at: now, nmsg: r.nmsg, nbyte: r.nbyte}
}

// streamText returns the streams as the report names them: each as the command
// line names it, joined by commas.
func (r *reader) streamText() string {
	texts := make([]string, len(r.specs))
	for i, sp := range r.specs {
		texts[i] = sp.text
	}
	return strings.Join(texts, ",")
}

// event takes the event EV of the client.  Under -schema:lazy the loader takes
// it first, and hands on the events to act on, holding a record back until the
// layouts it needs arrive, as lib_x2cli's loader parks one.
func (r *reader) event(c *x2.Client, ev x2.Event) {
	if !r.lazy {
		r.handle(c, ev)
		return
	}
	for _, e := range r.schema.Handle(c, ev) {
		r.handle(c, e)
	}
}

// handle takes the event EV, as the C++ x2read's handlers take the messages
// lib_x2cli hands them.
func (r *reader) handle(c *x2.Client, ev x2.Event) {
	r.takeId(c)
	switch e := ev.(type) {
	case x2.AuthOk:
		r.authOk(c)
	case x2.Opened:
		r.opened(e)
	case x2.OpenEnd:
		r.openEnd(c, e)
	case x2.Records:
		r.records(c, e)
	case x2.FetchEnd:
		r.fetchEnd(c, e)
	case x2.GwError:
		// a refused open, fetch or reopen ends the read, as a gateway error ends
		// the C++ x2read under its error policy
		fmt.Fprintln(os.Stderr, x2tool.GwErrorLine("x2read", e.Reason.Value, e.Text))
		r.log.Fail(c, x2tool.ErrPrinted)
	case x2.Closed:
		if e.Reason.Value == x2gen.Closereason_preempted {
			fmt.Fprintln(r.out, x2tool.StreamClosedLine("x2read", e.StreamId, e.Reason.Value))
			r.log.Fail(c, x2tool.ErrPrinted)
		}
	}
}

// authOk takes the first login (AuthOkCb, SendOpenStream): it opens every
// stream, one open per stream the command line names.  The x2cli library opens
// each stream again after a lost connection and carries its fetch on from where
// it got to, so the opens go out once.
func (r *reader) authOk(c *x2.Client) {
	if r.asked {
		return
	}
	r.asked = true
	for _, sp := range r.specs {
		if refusal := c.Open(c.RequestId(sp.open), x2gen.Openmode_read, 'A', sp.name); refusal != nil {
			r.log.Fail(c, refusal)
			return
		}
	}
}

// openOf returns the stream whose open has the request id value V and has not
// ended, or nil.
func (r *reader) openOf(v uint64) *spec {
	if v == 0 || v > uint64(len(r.specs)) || r.specs[v-1].ended {
		return nil
	}
	return r.specs[v-1]
}

// opened takes an answer to an open (In_GUOpenStreamResponseMsg, OpenAnswer):
// the open's range resolves against the two positions it states, where a reader
// of the open starts and the stream eof, and the stream it names gets a read.
// A read that the answer's stream already has, of another stream on the command
// line or of the same open sent again after a lost connection, takes the new end
// while its fetch has not gone out.  An answer after the open ended is a reopen,
// and the x2cli library goes on with the fetch from the position consumed.
func (r *reader) opened(e x2.Opened) {
	sp := r.openOf(e.RequestId.Value)
	if sp == nil {
		return
	}
	sp.opened = true
	beg, end := sp.resolve(e.BegSeq, e.Eof)
	for _, f := range r.fetches {
		if f.sid == e.StreamId {
			if f.req == 0 {
				f.end = end
				f.live = end > e.Eof
			}
			return
		}
	}
	r.fetches = append(r.fetches, &fetch{name: sp.name, sid: e.StreamId, beg: beg, end: end, live: end > e.Eof})
}

// openEnd takes the end of an open (In_GUEndRequestMsg of an open,
// IssueHeldWork): every read whose fetch has not gone out fetches its range,
// and a read whose range is empty is done.  An open that answered no stream
// ends the run with an error.
func (r *reader) openEnd(c *x2.Client, e x2.OpenEnd) {
	sp := r.openOf(e.RequestId.Value)
	if sp == nil {
		return
	}
	sp.ended = true
	if !sp.opened {
		r.log.Fail(c, fmt.Errorf("x2: refused: no stream matches %q", sp.name))
		return
	}
	var flags x2gen.FetchFlags
	flags.SetAcklevel(1)
	for _, f := range r.fetches {
		switch {
		case f.req != 0 || f.done:
		case f.beg >= f.end:
			f.done = true
		default:
			r.nreq++
			f.req = r.nreq
			if refusal := c.Fetch(c.RequestId(f.req), f.sid, f.beg, f.end, flags); refusal != nil {
				r.log.Fail(c, refusal)
				return
			}
		}
	}
	r.doneMaybe(c)
}

// fetchOf returns the read whose fetch has the request id value V, or nil.
func (r *reader) fetchOf(v uint64) *fetch {
	for _, f := range r.fetches {
		if f.req == v {
			return f
		}
	}
	return nil
}

// records prints each message of the record E that lies in its read's range,
// one line each, and counts it (In_Txnmsg).  A read that reaches past the eof
// prints each record as it comes, as the C++ x2read does, and one below the eof
// prints at the end.
func (r *reader) records(c *x2.Client, e x2.Records) {
	f := r.fetchOf(e.RequestId.Value)
	if f == nil {
		return
	}
	x2.EachMessage(e, f.sid, func(rec *x2.Rec) bool {
		if rec.Seq >= f.end {
			return false
		}
		r.nmsg++
		r.nbyte += uint64(len(rec.Payload))
		switch {
		case r.format == "none":
		case r.fieldOn:
			r.out.WriteString(x2.FieldvalText(r.schema.Field(c, rec.Payload, r.field, lib_x2cli.Fieldkind_any)))
			r.out.WriteByte('\n')
		default:
			r.out.Write(rec.Data)
			r.out.WriteByte('\n')
		}
		return true
	})
	if f.live {
		r.out.Flush()
	}
}

// fetchEnd takes the end of a fetch: its range is read, and the run ends once
// every range is.  A fetch that ended short ends the run with an error.
func (r *reader) fetchEnd(c *x2.Client, e x2.FetchEnd) {
	f := r.fetchOf(e.RequestId.Value)
	if f == nil {
		return
	}
	if e.Retcode != 0 {
		r.log.Fail(c, fmt.Errorf("x2: refused: the read of %s ended short, code %d: %s", f.name, e.Retcode, e.Text))
		return
	}
	f.done = true
	r.doneMaybe(c)
}

// doneMaybe leaves once every open has ended and every read is done (AllDoneQ).
func (r *reader) doneMaybe(c *x2.Client) {
	for _, sp := range r.specs {
		if !sp.ended {
			return
		}
	}
	for _, f := range r.fetches {
		if !f.done {
			return
		}
	}
	r.log.Leave(c)
}
