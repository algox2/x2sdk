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
// Source: go/cmd/gox2bench/main.go
//

// Command gox2bench is the x2bench worker on the Go client, which a flow with
// impl:go runs.  It speaks the C++ worker's protocol on the command stream
// (cpp/x2bench/worker.cpp), which txt/rule/x2bench.md describes under "The
// worker protocol and its impls", and each function names the C++ one it
// stands for.
//
//	gox2bench -wname:<x2bench-R-N> [-cmd_stream:PATH] [-gw:<gateways>] [-datagw:<gateway>]
//	          [-attach:sock|shm] [-pubcredit:Y|N] [-ack] [-acklevel:N] [-netproto:x2]
package main

import (
	"errors"
	"fmt"
	"math"
	"math/rand"
	"os"
	"slices"
	"strconv"
	"strings"
	"time"

	"algox2/go/algo_lib"
	"algox2/go/gen/ams"
	x2gen "algox2/go/gen/x2"
	"algox2/go/internal/x2tool"
	"algox2/go/lib_ams"
	"algox2/go/x2"
)

const (
	// passMax is the bytes one pass of the writers publishes.  The loop holds
	// the pump while the connection holds 4 MB unwritten, so the client holds
	// at most the two together, as the C++ worker's OutFullQ bounds it.
	passMax = 1 << 20
	// outRoom is the bytes the client may hold for the gateway before the
	// writers wait for out-buffer room, the 4 MB at which the loop holds the
	// pump, as the C++ worker's OutFullQ
	outRoom = 4 << 20
	// lineMax is the longest command-stream line, a quarter of the default
	// maxpayload, as the C++ BusLineAdd.
	lineMax = 16384
	// runDefault is the messages one writer sends per visit when the open
	// names no run.
	runDefault = 100
	// paceDebt is the debt a paced schedule may carry.
	paceDebt = 0.010
	// waitCredit and waitOut are what a writer waits for, the index of its
	// wait in batch.wait: pubcredit, and out-buffer room or a connection for
	// its stream.
	waitCredit = 0
	waitOut    = 1
)

// epoch is the instant the worker's clock counts from.
var epoch = time.Now()

// now returns the seconds since the worker started, the clock its paces run on.
func now() float64 {
	return time.Since(epoch).Seconds()
}

// shape is a traffic shape, as atfdb.benchprofile names it.
type shape int

const (
	steady shape = iota
	poisson
	onoff
	opra
)

// pace is a pace as the open names it, the phase of its shape and the deadline
// of its next message.  Times are seconds on the worker's clock (now).  A pace
// whose rate is 0 holds nothing back.
type pace struct {
	rate, period, duty, quiet, decay, peak float64
	shape                                  shape
	bursting                               bool
	burstBeg, phaseBeg, phaseEnd, next     float64
}

// restart starts the shape's cycle and the schedule at NOW (RestartPace).
func (p *pace) restart(now float64) {
	p.bursting = false
	p.phaseBeg, p.phaseEnd, p.next = now, now, now
}

// phase returns how far NOW sits into the onoff period.
func (p *pace) phase(now float64) float64 {
	if p.period > 0 {
		return math.Mod(now-p.phaseBeg, p.period)
	}
	return 0
}

// interval returns the seconds until the pace next allows a message, drawn at
// NOW (NextInterval).  A draw is uniform in (0, 1].
func (p *pace) interval(now float64) float64 {
	quietRate := p.quiet * p.rate
	secs := 1 / max(p.rate, 1e-9)
	switch p.shape {
	case poisson:
		secs = -math.Log(1-rand.Float64()) / max(p.rate, 1e-9)
	case onoff:
		phase := p.phase(now)
		switch {
		case phase < p.duty*p.period:
			secs = 1 / max(p.peak, 1e-9)
		case quietRate > 0:
			secs = 1 / quietRate
		default:
			secs = max(p.period-phase, 1e-9)
		}
	case opra:
		if now >= p.phaseEnd {
			p.bursting = !p.bursting
			if p.bursting {
				p.burstBeg = now
				p.phaseEnd = now + max(p.period*p.duty, 1e-6)*(1.5-rand.Float64())
			} else {
				p.phaseEnd = now - math.Log(1-rand.Float64())*max(p.period*(1-p.duty), 1e-6)
			}
		}
		progress := 1.0
		if span := p.phaseEnd - p.burstBeg; span > 0 {
			progress = min((now-p.burstBeg)/span, 1)
		}
		switch {
		case p.bursting:
			secs = 1 / max(p.peak*(1-(1-p.decay)*progress), 1e-9)
		case quietRate > 0:
			secs = 1 / quietRate
		default:
			secs = max(p.phaseEnd-now, 1e-9)
		}
	}
	return secs
}

// silent reports whether NOW sits in a phase whose quiet floor is zero, which
// promises silence (PaceSilentQ).
func (p *pace) silent(now float64) bool {
	floor0 := p.rate > 0 && p.quiet*p.rate <= 0
	switch p.shape {
	case onoff:
		return floor0 && p.phase(now) >= p.duty*p.period
	case opra:
		return floor0 && !p.bursting && now < p.phaseEnd
	}
	return false
}

// ahead reports whether the pace holds the next message past NOW (PaceFullQ).
func (p *pace) ahead(now float64) bool {
	return p.rate > 0 && p.next > now
}

// advance moves the deadline past the message just released: from the last
// deadline, so the wake latency never adds to the interval, or from NOW past a
// debt of paceDebt (PaceNextDeadline).
func (p *pace) advance(now float64) {
	base := p.next
	if p.next+paceDebt < now {
		base = now
	}
	p.next = base + p.interval(now)
}

// forfeit forfeits the message a passed deadline owed while NOW sits in a
// silent phase, and moves the deadline to the phase's end (PaceForfeitSilent).
func (p *pace) forfeit(now float64) {
	if p.next <= now && p.silent(now) {
		p.next = now + p.interval(now)
	}
}

// traf is one stream of the current open, and what it moves in the current
// batch.
type traf struct {
	name  string
	write bool // the stream is written; else it is read
	open  uint64
	sid   x2gen.StreamId
	bound bool   // the open answered, with eof
	eof   uint64 // the eof the open answered with
	seq   uint64 // a writer's next seq, or where a follow reader's next batch begins
	nseq  uint64 // the messages a writer sent since the open, its TrafMsg.seq_x2traf
	pace  pace
	// the batch: the messages to move, those released so far (all at the
	// begin, one per read of a relay, or one per deadline of a paced reader),
	// those moved and their bytes, and a reader's first seq; a live read is
	// timed
	max, rel, tot, bytes, beg uint64
	live                      bool
	fetch                     uint64 // a reader's read in flight, 0 when none
	// a writer's wait: since blockBeg, for blockWhy (waitCredit, waitOut)
	blocked  bool
	blockBeg float64
	blockWhy int
}

// batch is the batch, open from its begin to its report.
type batch struct {
	open                       bool
	no                         uint32
	tbeg                       time.Time
	nsync                      uint32
	ackPending, nAck, nAckLost uint64
	nReject                    uint32
	reason                     uint16
	hasReason                  bool
	latNneg                    uint64
	wait                       [2]float64 // the seconds the writers waited, for pubcredit and for room
}

// worker is the worker's state.  The loop's handlers and inputs alone touch it.
type worker struct {
	wname, cmdStream, attach string
	ack                      bool
	acklevel                 uint8
	gw                       string // the gateway the connection reached, for the report
	lastId                   uint64 // the value of the last request id the worker took
	// the command stream: its open, its handle and its read, and the leading
	// chunks of a directive, joined at its last
	busOpen  uint64
	busSid   x2gen.StreamId
	busFetch uint64
	busHeld  []string // the bus lines the client refused, in order, which a later tick sends
	part     string
	// the open: its generation, its payload record, its streams, the readers
	// by their read in flight, and a relay's outputs with the next one a read
	// releases a write onto
	openGen string
	msgSize uint64
	run     uint64 // the messages a writer sends to one stream per visit
	record  []byte
	trafs   []traf
	rot     int // the traf a pass of the writers starts at
	byFetch map[uint64]int
	echo    bool
	outputs []int
	rr      int
	batch   batch
	lat     *lib_ams.Lathist
	// held is a begin held until heldAt
	held       *algo_lib.Tuple
	heldAt     float64
	nextStatus float64
	fatal      bool
	pumpc      chan struct{} // one item while a pass of the writers is owed
	buf        []byte
	msg        x2gen.TrafMsg
}

// rid returns a request id the worker has not used, under the client's proc id.
func (w *worker) rid(c *x2.Client) x2gen.RequestId {
	w.lastId++
	return c.RequestId(w.lastId)
}

// bus publishes LINE on the command stream, as one acked record the gateway
// numbers.  A line before the stream opened is dropped.  A line the client
// refuses waits, with the lines after it, until a tick finds the stream taking
// them (busFlush).  So a report or fatal line made while the connection is lost
// reaches the orchestrator after the reconnect, as a pyx2 publish waits for its
// stream to open.
func (w *worker) bus(c *x2.Client, line string) {
	if w.busSid != (x2gen.StreamId{}) {
		w.busHeld = append(w.busHeld, line)
		w.busFlush(c)
	}
}

// busFlush sends the held bus lines in order, up to the first that the client
// refuses.
func (w *worker) busFlush(c *x2.Client) {
	n := 0
	for n < len(w.busHeld) && c.PublishAck(w.rid(c), w.busSid, x2.RawRecord([]byte(w.busHeld[n]))) == nil {
		n++
	}
	w.busHeld = w.busHeld[n:]
}

// busAdd adds FRAG to LINE, which begins with HEAD; a LINE that would grow past
// lineMax goes out first marked more:Y (BusLineAdd).
func (w *worker) busAdd(c *x2.Client, line *string, head, frag string) {
	if len(*line) > len(head) && len(*line)+len(frag) > lineMax {
		w.bus(c, *line+algo_lib.Keyval("more", "Y"))
		*line = head
	}
	*line += frag
}

// kick owes the pump a pass of the writers.  The loop takes the pass once the
// connection has room.
func (w *worker) kick() {
	select {
	case w.pumpc <- struct{}{}:
	default:
	}
}

// pubOne publishes one message of writer I: a TrafMsg stamped with its send
// time, holding the record of the current payload, and advances its pace from
// NOW (PubOne).  It returns whether the writer has to hold the publish, and
// for what: one pubcredit had no room for (waitCredit), and one refused while
// the stream is not open on a logged-in connection (waitOut), which the C++
// worker holds while its stream has no connection.  The reopen sends the held
// publish.  Any other refusal counts as a publish made, as the C++ worker
// counts one, so the writer still ends its batch.
func (w *worker) pubOne(c *x2.Client, i int, now float64) (bool, int) {
	t := &w.trafs[i]
	w.msg = x2gen.TrafMsg{StreamId: t.sid, Src: c.RequestId(0).ProcId, SeqX2traf: t.nseq, BytesTotal: t.bytes + w.msgSize, Payload: w.record}
	w.msg.Timestamps.X2traf.Value = time.Now().UnixNano()
	w.buf = slices.Grow(w.buf[:0], w.msg.Size())[:w.msg.Size()]
	w.msg.Encode(w.buf)
	var r *x2.Refusal
	if w.ack {
		r = c.PublishAck(w.rid(c), t.sid, w.buf)
	} else {
		r = c.Publish(t.sid, t.seq, w.buf)
	}
	switch {
	case r != nil && r.Why == x2gen.Refusal_why_no_room:
		return true, waitCredit
	case r != nil && r.Why == x2gen.Refusal_why_not_open:
		return true, waitOut
	case r == nil && w.ack:
		w.batch.ackPending++
	case r == nil:
		t.seq++
	}
	t.nseq++
	t.tot++
	t.bytes += w.msgSize
	if t.pace.rate > 0 {
		t.pace.advance(now)
	}
	return false, 0
}

// pump takes one pass of the writers (WorkerOutflow).  A writer with a
// released message sends up to a run of them while its pace, the pass's
// passMax bytes and the client's outRoom allow, then waits for pubcredit,
// out-buffer room, its stream's reopen or the next pass, and syncs
// once it sent its count, unless acks confirm each publish.  The pass owes the
// next one while a writer may send now.  The loop holds that pass while the
// connection is full, and PubRoom, the tick, a relay's read and a reopen each
// owe one.  A pass starts at the first writer the one before it had no budget
// left for, as the C++ worker rotates its send list, so the writers share the
// passes; a writer passed over for the budget waits for nothing it is charged
// for.
func (w *worker) pump(c *x2.Client, _ struct{}) {
	now := now()
	spent := 0
	more := false
	next := -1
	for k := range w.trafs {
		i := (w.rot + k) % len(w.trafs)
		t := &w.trafs[i]
		if !t.write || t.tot >= t.rel {
			continue
		}
		if c.Queued() >= outRoom {
			if !t.blocked {
				t.blocked, t.blockBeg, t.blockWhy = true, now, waitOut
			}
			more = true
			continue
		}
		if spent >= passMax {
			if next < 0 {
				next = i
			}
			more = true
			continue
		}
		if t.blocked {
			t.blocked = false
			w.batch.wait[t.blockWhy] += now - t.blockBeg
		}
		t.pace.forfeit(now)
		hold, why := false, 0
		for n := uint64(0); n < w.run && !hold && t.tot < t.rel && !t.pace.ahead(now) && spent < passMax && c.Queued() < outRoom; n++ {
			hold, why = w.pubOne(c, i, now)
			spent += len(w.buf)
		}
		if hold {
			t.blocked, t.blockBeg, t.blockWhy = true, now, why
		}
		if t.tot >= t.max && !w.ack && c.Sync(t.sid) == nil {
			w.batch.nsync++
		}
		more = more || !hold && t.tot < t.rel && !t.pace.ahead(now)
	}
	if next >= 0 {
		w.rot = next
	}
	if more {
		w.kick()
	}
	w.maybeReport(c)
}

// read reads what reader I's batch released and it has not read (FetchTraf),
// after a paced reader releases one message per deadline its pace passed
// (FetchPaced).  A stream carries one read, so a read in flight holds the next
// until its end.
func (w *worker) read(c *x2.Client, i int) {
	now := now()
	t := &w.trafs[i]
	if t.fetch != 0 {
		return
	}
	if t.pace.rate > 0 && t.tot >= t.rel {
		t.pace.forfeit(now)
		for t.rel < t.max && !t.pace.ahead(now) {
			t.pace.advance(now)
			t.rel++
		}
	}
	if t.tot < t.rel {
		id := w.rid(c)
		var flags x2gen.FetchFlags
		flags.SetAcklevel(w.acklevel)
		if c.Fetch(id, t.sid, t.beg+t.tot, t.beg+t.rel, flags) == nil {
			t.fetch = id.Value
			w.byFetch[id.Value] = i
		}
	}
}

// count counts one message of BYTES bytes that reader I read, and releases one
// write of a relay onto its outputs in turn (CountSubMsg).
func (w *worker) count(i int, bytes uint64) {
	w.trafs[i].tot++
	w.trafs[i].bytes += bytes
	if w.echo && len(w.outputs) > 0 {
		w.trafs[w.outputs[w.rr%len(w.outputs)]].rel++
		w.rr++
		w.kick()
	}
}

// totals returns what the batch moved: the writers' messages and bytes, the
// readers' messages and bytes, and the writers.
func (w *worker) totals() [5]uint64 {
	var ret [5]uint64
	for i := range w.trafs {
		t := &w.trafs[i]
		k := 2
		if t.write {
			k = 0
			ret[4]++
		}
		ret[k] += t.tot
		ret[k+1] += t.bytes
	}
	return ret
}

// maybeReport reports the batch once it owes nothing: every traf moved its
// count, every sync answered and every acked publish settled (MaybeEmitReport).
func (w *worker) maybeReport(c *x2.Client) {
	b := &w.batch
	if b.open && b.nsync == 0 && b.ackPending == 0 &&
		!slices.ContainsFunc(w.trafs, func(t traf) bool { return t.tot < t.max }) {
		w.report(c)
	}
}

// report publishes the report of the batch, and closes it (EmitReport).
// Closing the histogram's window freezes its summary, and a batch that timed
// nothing reports none.
func (w *worker) report(c *x2.Client) {
	b := w.batch
	w.batch = batch{}
	tot := w.totals()
	now := time.Now()
	nwrite := float64(max(tot[4], 1))
	role := "sub"
	switch {
	case w.echo:
		role = "echo"
	case tot[4] > 0:
		role = "pub"
	}
	kv, d := algo_lib.Keyval, algo_lib.Double
	u := func(v uint64) string { return strconv.FormatUint(v, 10) }
	line := w.wname + " report.x2bench" + kv("role", role) + kv("gw", w.gw) + kv("time", algo_lib.UnTime(now)) +
		kv("elapsed", d(now.Sub(b.tbeg).Seconds())) + "  pub_msgs:" + u(tot[0]) + "  pub_bytes:" + u(tot[1]) +
		"  sub_msgs:" + u(tot[2]) + "  sub_bytes:" + u(tot[3]) + "  n_reject:" + u(uint64(b.nReject)) + "  n_ack:" + u(b.nAck)
	if b.hasReason {
		line += kv("reason", x2gen.Reason_Print(b.reason))
	}
	line += "  batch:" + u(uint64(b.no)) + kv("tbeg", algo_lib.UnTime(b.tbeg)) + kv("attach", w.attach) +
		kv("wait_credit", d(b.wait[waitCredit]/nwrite)) + kv("wait_out", d(b.wait[waitOut]/nwrite)) + "  n_ack_lost:" + u(b.nAckLost)
	ntimed := w.lat.NSample()
	w.lat.Snapshot()
	if ntimed > 0 {
		lat := w.lat.Report()
		line += "  lat_nmsg:" + u(ntimed) + kv("lat_p50_usec", d(lat.P50Usec)) + kv("lat_p99_usec", d(lat.P99Usec)) +
			kv("lat_p999_usec", d(lat.P999Usec)) + kv("lat_max_usec", d(lat.MaxUsec))
	}
	w.bus(c, line+"  lat_nneg:"+u(b.latNneg))
}

// maybeReady publishes ready once every stream of the open has answered, with
// each stream's eof (MaybeReady).
func (w *worker) maybeReady(c *x2.Client) {
	if !slices.ContainsFunc(w.trafs, func(t traf) bool { return !t.bound }) {
		head := w.wname + " ready" + algo_lib.Keyval("gen", w.openGen)
		line := head
		for i := range w.trafs {
			w.busAdd(c, &line, head, algo_lib.Keyval("stream", w.trafs[i].name)+"  eof:"+strconv.FormatUint(w.trafs[i].eof, 10))
		}
		w.bus(c, line)
	}
}

// openSet replaces the worker's streams with the set the open TUP names: it
// closes every stream it held, and opens the named ones (OpenSet).  The pace
// paces the reads of a worker that reads, and the writes otherwise.
func (w *worker) openSet(c *x2.Client, tup *algo_lib.Tuple) {
	for i := range w.trafs {
		if t := &w.trafs[i]; t.fetch != 0 {
			c.FetchAbort(c.RequestId(t.fetch), "the traf closed")
		}
		c.CloseOpen(c.RequestId(w.trafs[i].open))
	}
	w.trafs, w.outputs, w.batch, w.rot = w.trafs[:0], w.outputs[:0], batch{}, 0
	clear(w.byFetch)
	var p pace
	field := map[string]*float64{"rate": &p.rate, "period": &p.period, "duty": &p.duty, "quiet": &p.quiet, "decay": &p.decay, "peak": &p.peak}
	reads, writes := false, false
	for _, a := range tup.Attrs {
		if f := field[a.Name]; f != nil {
			*f, _ = strconv.ParseFloat(a.Value, 64)
		}
		reads = reads || a.Name == "istream"
		writes = writes || a.Name == "ostream"
	}
	p.shape = map[string]shape{"poisson": poisson, "onoff": onoff, "opra": opra}[tup.Get("shape")]
	w.openGen = tup.Get("gen")
	w.msgSize, _ = strconv.ParseUint(tup.Get("msg_size"), 10, 64)
	w.run = runDefault
	if run, err := strconv.ParseUint(tup.Get("run"), 10, 64); err == nil && run > 0 {
		w.run = run
	}
	payload := make([]byte, w.msgSize)
	for i := range payload {
		payload[i] = 'a' + byte(i%26)
	}
	w.record = x2.RawRecord(payload)
	w.echo = reads && writes
	for _, a := range tup.Attrs {
		write := a.Name == "ostream"
		if (write || a.Name == "istream") && !slices.ContainsFunc(w.trafs, func(t traf) bool { return t.name == a.Value }) {
			t := traf{name: a.Value, write: write, open: w.rid(c).Value}
			mode := x2gen.Openmode_read
			if write {
				mode = x2gen.Openmode_lane
				w.outputs = append(w.outputs, len(w.trafs))
			}
			if write != reads {
				t.pace = p
			}
			w.trafs = append(w.trafs, t)
			if r := c.Open(c.RequestId(t.open), mode, 0, a.Value); r != nil {
				w.failLine(c, "open", x2tool.RefusalText("open", r))
			}
		}
	}
	w.maybeReady(c)
}

// startBatch begins the batch the begin TUP names (StartBatch): wmsgs per write
// stream, rmsgs per follow read, and the range of every other read.  A relay's
// outputs share its reads in turn.
func (w *worker) startBatch(c *x2.Client, tup *algo_lib.Tuple) {
	num := func(k string) uint64 {
		v, _ := strconv.ParseUint(tup.Get(k), 10, 64)
		return v
	}
	w.batch = batch{open: true, no: uint32(num("batch")), tbeg: time.Now()}
	// a message that arrived after the last batch's report belongs to no batch,
	// so the window the report closes starts empty
	w.lat.Snapshot()
	now := now()
	for i := range w.trafs {
		t := &w.trafs[i]
		t.max = num("rmsgs")
		if t.write {
			t.max = num("wmsgs")
		}
		t.tot, t.bytes, t.beg, t.live, t.blocked = 0, 0, t.seq, !t.write, false
		t.pace.restart(now)
	}
	rng := -1
	for _, a := range tup.Attrs {
		v, _ := strconv.ParseUint(a.Value, 10, 64)
		switch {
		case a.Name == "istream":
			rng = slices.IndexFunc(w.trafs, func(t traf) bool { return t.name == a.Value })
		case a.Name == "beg" && rng >= 0:
			w.trafs[rng].beg, w.trafs[rng].live = v, false
		case a.Name == "end" && rng >= 0:
			w.trafs[rng].max = v - min(v, w.trafs[rng].beg)
		}
	}
	nread := uint64(0)
	for i := range w.trafs {
		if t := &w.trafs[i]; !t.write {
			t.seq = t.beg + t.max
			nread += t.max
		}
	}
	for k, out := range w.outputs {
		if nout := uint64(len(w.outputs)); w.echo {
			w.trafs[out].max = nread / nout
			if uint64(k) < nread%nout {
				w.trafs[out].max++
			}
		}
	}
	w.rr = 0
	for i := range w.trafs {
		t := &w.trafs[i]
		t.rel = t.max
		if t.write && w.echo || !t.write && t.pace.rate > 0 {
			t.rel = 0
		}
	}
	for i := range w.trafs {
		if !w.trafs[i].write {
			w.read(c, i)
		}
	}
	w.kick()
	w.maybeReport(c)
}

// onBusLine acts on one command-stream LINE addressed to this worker; a
// directive's leading chunks wait for its last (WorkerOnBusLine).
func (w *worker) onBusLine(c *x2.Client, line string) {
	tup := algo_lib.ReadTuple(line)
	wname := tup.Get("wname")
	ours := wname == w.wname || wname == "%"
	switch {
	case ours && tup.Get("more") == "Y":
		for _, a := range tup.Attrs {
			if a.Name != "more" {
				w.part += algo_lib.Keyval(a.Name, a.Value)
			}
		}
	case ours:
		whole := algo_lib.ReadTuple(line + w.part)
		w.part = ""
		start, _ := strconv.ParseInt(whole.Get("start"), 10, 64)
		wait := float64(start-time.Now().UnixNano()) / 1e9
		switch {
		case whole.Head == "begin" && wait > 0:
			w.held, w.heldAt = &whole, now()+wait
		case whole.Head == "begin":
			w.startBatch(c, &whole)
		case whole.Head == "open":
			w.openSet(c, &whole)
		}
	}
}

// failLine publishes the worker's first refusal from the gateway, or of a
// request, as a fatal line, so the orchestrator ends the run naming it.  REASON
// names the refusal and TEXT says what was refused.
func (w *worker) failLine(c *x2.Client, reason, text string) {
	if !w.fatal {
		w.fatal = true
		w.bus(c, w.wname+" fatal"+algo_lib.Keyval("reason", reason)+algo_lib.Keyval("text", text))
	}
}

// tick takes one tick of the clock: the held bus lines, the status line every
// 5 seconds (WorkerStatusStep), a held begin whose instant came (BeginFire), and
// the paced trafs, since their deadlines pass with time alone.
func (w *worker) tick(c *x2.Client, _ time.Time) {
	now := now()
	w.busFlush(c)
	if now >= w.nextStatus {
		w.nextStatus = now + 5
		tot := w.totals()
		w.bus(c, fmt.Sprintf("%s status  pub_msgs:%d  sub_msgs:%d", w.wname, tot[0], tot[2]))
	}
	if w.held != nil && now >= w.heldAt {
		held := w.held
		w.held = nil
		w.startBatch(c, held)
	}
	for i := range w.trafs {
		if t := &w.trafs[i]; t.pace.rate > 0 && t.tot < t.max && t.write {
			w.kick()
		} else if t.pace.rate > 0 && t.tot < t.max {
			w.read(c, i)
		}
	}
}

// event takes the event EV of the client C.
func (w *worker) event(c *x2.Client, ev x2.Event) {
	switch e := ev.(type) {
	case x2.AuthOk:
		w.gw = e.Addr
		if w.busOpen == 0 {
			w.busOpen = w.rid(c).Value
			if r := c.Open(c.RequestId(w.busOpen), x2gen.Openmode_lane, 0, w.cmdStream); r != nil {
				c.Fail(errors.New(x2tool.RefusalText("open", r)))
			}
		}
	case x2.Opened:
		w.opened(c, e)
	case x2.Records:
		w.records(c, e)
	case x2.FetchEnd:
		if i, ok := w.byFetch[e.RequestId.Value]; ok {
			delete(w.byFetch, e.RequestId.Value)
			w.trafs[i].fetch = 0
			w.read(c, i)
		}
	case x2.SyncEnd:
		w.batch.nsync -= min(w.batch.nsync, 1)
		w.maybeReport(c)
	// every reject counts, the bus's own included, and only an answer to a
	// traffic publish pays an ack the batch owes (In_GUAckMsg)
	case x2.Acked:
		if b := &w.batch; e.StreamId.Stream() != w.busSid.Stream() && w.ack && b.ackPending > 0 {
			b.ackPending--
			b.nAck++
		}
		w.maybeReport(c)
	case x2.Rejected:
		b := &w.batch
		b.nReject++
		if !b.hasReason {
			b.hasReason, b.reason = true, e.Reason.Value
		}
		if e.StreamId.Stream() != w.busSid.Stream() && w.ack && b.ackPending > 0 {
			b.ackPending--
		}
		w.maybeReport(c)
	case x2.PubRoom:
		w.kick()
	case x2.GwError:
		w.failLine(c, x2gen.Reason_Print(e.Reason.Value), string(e.Text))
	case x2.WriteEnd:
		// the gateway closed a writer's stream or refused its reopen, so no
		// reopen comes to send what the writer holds: the run ends on the
		// gateway's reason, as the C++ worker's In_GUErrorMsg ends it.  A write
		// role the worker's own open closed belongs to no traf now
		writer := slices.IndexFunc(w.trafs, func(t traf) bool { return t.write && t.open == e.RequestId.Value }) >= 0
		switch {
		case writer && e.Why == x2gen.UAWriteEndMsg_why_closed:
			w.failLine(c, x2gen.Closereason_Print(e.Closereason.Value), "the gateway closed the stream")
		case writer:
			w.failLine(c, x2gen.Reason_Print(e.Reason.Value), string(e.Text))
		}
	case x2.Disconnected:
		// a lost connection loses the acks it owed: the client holds one
		// connection, so its drop settles every ack a batch owes, where the C++
		// worker waits out the gateway's deadline (AckWaitTimeout).  The report
		// waits with the bus lines for the reconnect (bus)
		w.batch.nAckLost += w.batch.ackPending
		w.batch.ackPending = 0
		w.maybeReport(c)
	}
}

// opened takes an answer to an open E.  The bus's first answer starts its read
// from the eof and says hello.  A traf's first answer binds it (TrafBind), and a
// writer's later one, after a lost connection, publishes on from the eof.
func (w *worker) opened(c *x2.Client, e x2.Opened) {
	if e.RequestId.Value == w.busOpen {
		w.busSid = e.StreamId
		if !e.Reopen {
			w.busFetch = w.rid(c).Value
			var flags x2gen.FetchFlags
			flags.SetAcklevel(1)
			c.Fetch(c.RequestId(w.busFetch), e.StreamId, e.Eof, x2.Tail, flags)
			w.bus(c, w.wname+" hello")
		}
		return
	}
	i := slices.IndexFunc(w.trafs, func(t traf) bool { return t.open == e.RequestId.Value })
	if i < 0 {
		return
	}
	t := &w.trafs[i]
	t.sid = e.StreamId
	switch {
	case !t.bound:
		t.bound, t.eof, t.seq = true, e.Eof, e.Eof
		w.maybeReady(c)
	case t.write:
		t.seq = e.Eof
		w.kick()
	}
}

// records takes one record E that a fetch delivered: the bus's lines, each
// acted on in turn, or a traf's messages, each counted, and timed while the
// read is live.  A message stamped later than it arrived came from a host whose
// clock runs ahead: it is timed at zero, and counted (OnTrafRecord).
func (w *worker) records(c *x2.Client, e x2.Records) {
	if e.RequestId.Value == w.busFetch {
		x2.EachMessage(e, w.busSid, func(rec *x2.Rec) bool {
			w.onBusLine(c, strings.TrimRight(string(rec.Data), "\n"))
			return true
		})
		return
	}
	i, ok := w.byFetch[e.RequestId.Value]
	if !ok {
		return
	}
	// each message counts its share of the record's header (OnTrafRecord)
	var txn x2gen.Txnmsg
	share := uint64(0)
	if txn.Decode(e.Txnmsg) == nil {
		share = uint64(txn.Size()-len(txn.Payload)) / uint64(max(txn.Nmsg, 1))
	}
	now := time.Now().UnixNano()
	x2.EachMessage(e, w.trafs[i].sid, func(rec *x2.Rec) bool {
		if t := &w.trafs[i]; t.tot < t.max {
			sent := int64(0)
			if w.msg.Decode(rec.Payload) == nil {
				sent = w.msg.Timestamps.X2traf.Value
			}
			if t.live && sent != 0 {
				w.lat.Record(uint64(max(now-sent, 0)), 1)
				if sent > now {
					w.batch.latNneg++
				}
			}
			w.count(i, uint64(len(rec.Payload))+share)
		}
		return true
	})
	w.maybeReport(c)
}

// run reads the command line, connects, and runs the worker until it is
// stopped.
func run() error {
	cmd, err := x2tool.Parse(x2.Args(), []string{"wname", "cmd_stream", "gw", "datagw", "attach", "pubcredit", "ack", "acklevel", "netproto", "user", "r", "hbtimeout"})
	if err != nil {
		return err
	}
	if netproto := cmd.Str("netproto", "x2"); netproto != "x2" {
		return fmt.Errorf("-netproto:%s: only the C++ x2bench speaks a facade protocol", netproto)
	}
	ack, err := cmd.Bool("ack")
	if err != nil {
		return err
	}
	acklevel, err := cmd.Uint32("acklevel", 1)
	if err != nil || acklevel > math.MaxUint8 {
		return fmt.Errorf("-acklevel:%s is not an acklevel", cmd.Str("acklevel", ""))
	}
	opts, _, err := x2tool.Options(cmd, "x2bench", "0")
	if err != nil {
		return err
	}
	// the C++ worker's dials: three passes per outage, a second apart
	opts.ConnMaxRetry, opts.ConnBackoff = 3, time.Second
	if opts.Pubcredit, err = cmd.BoolOr("pubcredit", true); err != nil {
		return err
	}
	if opts.Hbtimeout, err = cmd.Uint32("hbtimeout", 0); err != nil {
		return err
	}
	wname := cmd.Str("wname", "x2bench-0-0")
	// the wname is the worker's identity, as the C++ worker's Main holds it
	procId, ok := lib_ams.ParseProcId(wname, ams.Proctype_x2bench)
	if !ok {
		return fmt.Errorf("x2bench: bad wname%s", algo_lib.Keyval("wname", wname))
	}
	if opts.Proc == "" {
		// the dealt gateway first, then the rest of the roster to pass on to;
		// the gateway tells two clients' reads apart by their proc id
		datagw := cmd.Str("datagw", "")
		opts.Gw = slices.DeleteFunc(opts.Gw, func(g string) bool { return g == datagw })
		if datagw != "" {
			opts.Gw = append([]string{datagw}, opts.Gw...)
		}
		opts.ProcId = procId
	}
	w := &worker{
		wname:      wname,
		cmdStream:  cmd.Str("cmd_stream", "/public/perfcmd"),
		attach:     cmd.Str("attach", "sock"),
		ack:        ack,
		acklevel:   uint8(acklevel),
		byFetch:    map[uint64]int{},
		lat:        lib_ams.NewLathist("lat-x2bench", 0.05),
		nextStatus: 5,
		pumpc:      make(chan struct{}, 1),
	}
	ticker := time.NewTicker(time.Millisecond)
	defer ticker.Stop()
	// x2sup stops a userproc with SIGTERM, which leaves the loop as the C++
	// worker's handler ends its main loop
	stop, unwatch := x2tool.StopOnSignal(func(c *x2.Client) { c.Leave() })
	defer unwatch()
	inputs := []*x2.Input{x2.Chan(w.pumpc, w.pump, nil), x2.Chan(ticker.C, w.tick, nil), stop}
	watchStdin := opts.Proc == ""
	if watchStdin {
		// the orchestrator holds this worker's standard input, and closes it
		// when the run ends
		inputs = append(inputs, x2.Lines(os.Stdin, func(*x2.Client, []byte) {}, func(c *x2.Client, _ error) { c.Leave() }))
	}
	err = x2.Run(opts, w.event, inputs...)
	// say why the loop ended, as the C++ worker does
	code, stdin := "0", "N"
	if err != nil {
		code = "1"
	}
	if watchStdin {
		stdin = "Y"
	}
	fmt.Println("x2bench.loop_end" + algo_lib.Keyval("watch_stdin", stdin) + algo_lib.Keyval("exit_code", code))
	return err
}

func main() {
	x2tool.LimitProcs()
	if err := run(); err != nil {
		fmt.Fprintln(os.Stderr, "x2bench.error", strconv.Quote(err.Error()))
		os.Exit(1)
	}
}
