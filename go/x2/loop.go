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
// Source: go/x2/loop.go
//

// Package x2 is the Go client of X2.  Run runs a standard event loop: one
// goroutine waits for the next input and handles each one to completion before
// it takes the next.  The inputs are the bytes the gateway sends, a timer, and
// the inputs the app registers (Lines, Chan).  The loop hands each input to the
// x2cli library, package algox2/go/x2/x2cli, which holds the protocol logic,
// and calls the app's handler with each event the x2cli library makes, in the
// order it makes them.
//
// The app makes its requests through the Client the handler gets: Open, Fetch,
// Publish, Sync and the rest.  Each call returns at once, with the x2cli
// library's refusal or nil, and its answers come later as events.  A handler
// and an input's function run on the loop's goroutine and return without
// waiting, since the heartbeat and every other input wait for them.  The app
// keeps its state in plain fields that only those functions touch, so it needs
// no lock: every event reaches the handler before the loop takes the next
// input, and a request the app makes after an event comes after it for the
// x2cli library too.
//
// A connection runs over TCP to a gateway's x2 port, or, when the process is a
// native-api userproc, over the shm pair x2sup names in the -proc: argument it
// appends; ProcArg finds that argument, and Options.Proc takes it.  The events
// are the types of Event, such as Opened, and each holds the UA message of the
// generated codec, package algox2/go/gen/x2, that txt/x2/x2cli.md defines.  That
// page says what each one means and which request it answers.
//
// An example: open a stream for writing, publish two records, and leave once
// the gateway sequenced them.
//
//	err := x2.Run(x2.Options{Gw: []string{"localhost:8850"}, Heartbeat: true}, func(c *x2.Client, ev x2.Event) {
//		switch ev := ev.(type) {
//		case x2.AuthOk:
//			c.Open(c.RequestId(1), x2gen.Openmode_lane, 'A', "/public/hello")
//		case x2.Opened:
//			c.Publish(ev.StreamId, ev.Eof, x2.RawRecord([]byte("one")), x2.RawRecord([]byte("two")))
//			c.CloseStream(ev.StreamId)
//		case x2.Closed:
//			c.Leave()
//		}
//	})
package x2

import (
	"context"
	"errors"
	"fmt"
	"net"
	"reflect"
	"sync"
	"time"

	"algox2/go/gen/algo"
	"algox2/go/gen/ams"
	x2gen "algox2/go/gen/x2"
	"algox2/go/lib_ams"
	"algox2/go/x2/x2cli"
)

const (
	// how often the loop hands the x2cli library the time while the other
	// inputs are quiet
	tickEvery = 100 * time.Millisecond
	// the bytes taken for the gateway and not yet written past which the loop
	// holds the app's inputs, so a producer runs at the pace of the link
	sendMax = 4 << 20
)

// Tail, as the end of a Fetch, reads the live tail, so the fetch never ends on
// its own.
const Tail = ^uint64(0)

// Refusal is the x2cli library's answer to a request it will not carry, built
// on x2gen.Refusal: Why, one of the x2gen.Refusal_why_ constants, and for a
// Publish, Seq, the first record that did not go out.
type Refusal = x2cli.Refusal

// Metric is one metric the app publishes through its session (MetricDef).
type Metric = x2cli.Metric

// errDialTimeout is the failure of a dial that the x2cli library hung up for
// its deadline, ConnTimeout.
var errDialTimeout = fmt.Errorf("x2: the dial did not answer within ConnTimeout: %w", context.DeadlineExceeded)

// Options says which gateways the loop dials and what the x2cli library is
// made with.
type Options struct {
	// Gw lists the gateways' x2 ports, host:port, or a path holding a slash for
	// a gateway's unix-domain socket, dialed in turn.  Proc, the text after
	// -proc: of a native-api userproc, attaches its shm pair instead, and
	// Dialer replaces the dial of Gw.
	Gw   []string
	Proc string
	// Token is the bearer token; empty logs in with no credentials.
	Token string
	// Env is the cluster a gateway must announce in its connect answer before
	// the token goes out; a gateway that announces another ends the Client
	// (Unauthorized, with Ended's Intended and Announced).  Empty checks none.
	Env string
	// Heartbeat asks for heartbeats: the x2cli library then beats once a second
	// and hangs up a connection silent for 10s.  A userproc beats whatever this
	// says, since the gateway drops a silent one.  Hbtimeout is the gateway's
	// idle drop to ask for, in seconds; 0 keeps the gateway's.
	Heartbeat bool
	Hbtimeout uint32
	// Pubcredit asks the gateway for pubcredit: a publish that does not fit is
	// then refused (x2gen.Refusal_why_no_room), and PubRoom says when to
	// publish again.
	Pubcredit bool
	// ConnMaxRetry is the passes over the gateways per outage before the client
	// ends; 0 dials each gateway once.  The dials before the first login are an
	// outage too.  ConnBackoff is the least time between two dials of one
	// gateway, and ConnTimeout the time a dial has to answer; 0 waits as long
	// as the dial takes.
	ConnMaxRetry uint32
	ConnBackoff  time.Duration
	ConnTimeout  time.Duration
	// Fsid is the filesystem the cluster must name; zero takes the first one a
	// gateway names.
	Fsid algo.Uuid
	// ProcId is the proc id of the app's request ids (Client.RequestId) and of
	// the x2cli library's own, and the source of each record; zero takes the
	// x2write process type, and a userproc takes the id x2sup gave it.
	ProcId ams.ProcId
	// Dialer, when set, dials gateway GW of the rotation (0 to len(Gw)-1, or 0
	// when Gw is empty) in place of DialGw: a TLS connection, a proxy, a test's
	// in-memory pipe, or the connection DialGw returns, wrapped to watch it.  It
	// runs on a goroutine of its own, and CTX ends when the loop gives up on the
	// dial.
	Dialer func(ctx context.Context, gw int) (net.Conn, error)
}

// Handler is the app's function for events.  The loop calls it on its own
// goroutine with each event the x2cli library makes, in order: one of the types
// of Event (AuthOk, Opened, Records and the rest).  The byte slices an event
// holds are valid only during the call, so the handler copies what it keeps.
// The last event is Ended, after which Run returns.
type Handler func(c *Client, ev Event)

// Client is the app's side of the loop: the requests it makes of the x2cli
// library.  Its methods run on the loop's goroutine alone: in a handler or in
// an input's function.  Each request returns at once, with the x2cli library's
// refusal, or nil when the x2cli library took it, and its answers come later
// as events.
type Client struct {
	l *loop
}

// EndError is Run's error when the x2cli library ended for a reason other than
// the app leaving.  Reason is the x2.Reason value of the Ended.  Last is the
// transport's last failure, a dial's or a connection's, which says why the
// gateways stayed unreachable; it is nil for a connection that the x2cli
// library hung up.  Addr is the gateway address, from Options.Gw, of the dial
// or the connection that failed, and Dial says it failed as a dial.
type EndError struct {
	Reason uint16
	Last   error
	Addr   string
	Dial   bool
}

// Error says why the client ended.
func (e *EndError) Error() string {
	text := map[uint16]string{
		x2gen.Reason_Gateway_unreachable: "x2: the gateways stayed unreachable through the retry budget",
		x2gen.Reason_Bad_signature:       "x2: the gateway refuses this client's protocol version or signature",
		x2gen.Reason_Unauthorized:        "x2: the gateway refused the login",
		x2gen.Reason_Protocol_error:      "x2: the gateway broke the protocol",
		x2gen.Reason_Bad_filesystem:      "x2: the gateway serves another filesystem",
	}[e.Reason]
	if text == "" {
		text = fmt.Sprintf("x2: the client ended, reason %d", e.Reason)
	}
	if e.Reason == x2gen.Reason_Gateway_unreachable && e.Last != nil {
		text += ": " + e.Last.Error()
	}
	return text
}

// Unwrap returns the transport's last failure.
func (e *EndError) Unwrap() error {
	return e.Last
}

// dialDone is what a dial's goroutine tells the loop: the link of dial GEN to
// the gateway address ADDR, or why it failed.
type dialDone struct {
	gen  uint64
	addr string
	l    link
	err  error
}

// loop is the state of one Run: the x2cli library, the transport, the clock and
// the app's inputs and handler.  The loop's goroutine alone touches it.
type loop struct {
	cli    *x2cli.X2cli
	h      Handler
	client *Client
	inputs []*Input
	procId ams.ProcId
	dial   func(ctx context.Context, gw int) (link, error) // dials gateway GW of the rotation
	ngw    int
	gws    []string // the gateway address of each gateway of the rotation, from Options.Gw

	inc  chan any       // what the goroutines of the dials and the writers tell the loop
	quit chan struct{}  // closed when the loop ends, which ends those goroutines
	wg   sync.WaitGroup // the goroutines of the dials and the links

	cur      *linkState         // the current connection's link; nil while none
	rest     []byte             // the frames of the current link's last read that the loop has not handed over
	restBuf  []byte             // the read buffer REST lies in
	dialing  bool               // a dial is out
	dialStop context.CancelFunc // ends the dial out
	dialGen  uint64             // counts dials, so a dial that answers late knows it
	dialAddr string             // the gateway address of the dial out
	gwNext   int                // the gateway the next dial dials
	paused   bool               // the app holds the gateway's input (ReadPause)

	// the transport's last failure: the gateway address of the dial or the
	// connection that failed, its error, nil for a connection the loop hung up
	// on the x2cli library's order, and whether it failed as a dial
	lastAddr string
	lastErr  error
	lastDial bool

	tickc   <-chan time.Time // the ticker's channel
	evq     []Event          // events the x2cli library made that the handler has not had
	ended   bool             // the handler had Ended
	reason  uint16           // its reason
	failErr error            // the app's error (Fail)
	join    []byte           // the records of a Publish, back to back
	cases   []reflect.SelectCase
}

// The fixed cases of the loop's wait, ahead of one case per input.
const (
	caseInc = iota
	caseTick
	caseRead
	caseInput
)

// Run runs the loop: it starts the x2cli library, which dials the gateway, and
// handles each input until the x2cli library ends, calling H with every event
// and each input's function with its items.  It returns nil when the app left
// (Client.Leave), the error the app ended the run with (Client.Fail), and an
// *EndError when the x2cli library ended for another reason.  Before it
// returns, the connection is closed and every goroutine of the loop's
// transport has stopped.
func Run(opts Options, h Handler, inputs ...*Input) error {
	l, err := newLoop(opts, h, inputs)
	if err != nil {
		return err
	}
	return l.run()
}

// newLoop returns the loop of OPTS, H and INPUTS, not yet started.
func newLoop(opts Options, h Handler, inputs []*Input) (*loop, error) {
	l := &loop{h: h, inputs: inputs, procId: opts.ProcId, ngw: 1, inc: make(chan any, 4), quit: make(chan struct{})}
	if l.procId.Value == 0 {
		l.procId.Init()
		l.procId.SetProctype(ams.Proctype_x2write)
	}
	switch {
	case opts.Proc != "":
		spec, err := lib_ams.ParseProcSpec(opts.Proc)
		if err != nil {
			return nil, err
		}
		if opts.ProcId.Value == 0 {
			l.procId = spec.ProcId
		}
		l.dial = func(ctx context.Context, gw int) (link, error) { return dialShm(spec) }
	case opts.Dialer != nil:
		l.ngw = max(len(opts.Gw), 1)
		l.gws = append([]string(nil), opts.Gw...)
		dialer := opts.Dialer
		l.dial = func(ctx context.Context, gw int) (link, error) {
			nc, err := dialer(ctx, gw)
			if err != nil {
				return nil, err
			}
			return &tcpLink{nc: nc}, nil
		}
	case len(opts.Gw) > 0:
		gws := append([]string(nil), opts.Gw...)
		l.ngw = len(gws)
		l.gws = gws
		l.dial = func(ctx context.Context, gw int) (link, error) {
			nc, err := DialGw(ctx, gws[gw])
			if err != nil {
				return nil, err
			}
			return &tcpLink{nc: nc}, nil
		}
	default:
		return nil, errors.New("x2: no gateway named")
	}
	l.cli = x2cli.New(x2cli.Config{
		ProcId:       l.procId,
		Ngw:          uint32(l.ngw),
		Hb:           opts.Heartbeat || opts.Proc != "",
		Hbtimeout:    opts.Hbtimeout,
		Pubcredit:    opts.Pubcredit,
		ConnMaxRetry: opts.ConnMaxRetry,
		ConnBackoff:  uint64(max(opts.ConnBackoff, 0)),
		ConnTimeout:  uint64(max(opts.ConnTimeout, 0)),
		Fsid:         opts.Fsid,
		Token:        []byte(opts.Token),
		Env:          opts.Env,
	})
	l.client = &Client{l: l}
	return l, nil
}

// run runs the loop until the handler had Ended, then closes the
// connection, waits for the transport's goroutines, and returns Run's answer.
func (l *loop) run() error {
	for _, in := range l.inputs {
		if in.start != nil {
			in.start(l.quit)
		}
	}
	l.cases = make([]reflect.SelectCase, caseInput+len(l.inputs))
	for i := range l.cases {
		l.cases[i].Dir = reflect.SelectRecv
	}
	ticker := time.NewTicker(tickEvery)
	defer ticker.Stop()
	l.tickc = ticker.C
	l.cases[caseInc].Chan = reflect.ValueOf(l.inc)
	l.cases[caseTick].Chan = reflect.ValueOf(ticker.C)
	l.tick()
	l.cli.Start()
	l.drain()
	l.flush()
	for !l.ended {
		l.step()
		l.flush()
	}
	end := &EndError{Reason: l.reason, Last: l.lastErr, Addr: l.lastAddr, Dial: l.lastDial}
	l.hangup()
	close(l.quit)
	l.wg.Wait()
	l.dropLateDial()
	switch {
	case l.failErr != nil:
		return l.failErr
	case l.reason == x2gen.Reason_Success:
		return nil
	}
	return end
}

// step waits for the next input and handles it.  The frames left of the
// connection's last read come first, unless the app holds the gateway's
// input.  The app's inputs wait while the app holds them, and while the bytes
// the gateway has not been written pass sendMax.  While no input of the app is
// open to take, the wait is a select statement, which costs less than the
// reflect.Select that a wait on the inputs needs.
func (l *loop) step() {
	if len(l.rest) > 0 && !l.paused {
		l.tick()
		l.takeFrames()
		return
	}
	cur := l.cur
	var readc chan readChunk
	if cur != nil && !l.paused {
		readc = cur.readc
	}
	room := cur == nil || cur.unsent() < sendMax
	ninput := 0
	for i, in := range l.inputs {
		l.cases[caseInput+i].Chan = reflect.Value{}
		if room && !in.held && !in.ended {
			l.cases[caseInput+i].Chan = in.ch
			ninput++
		}
	}
	if ninput == 0 {
		select {
		case msg := <-l.inc:
			l.tick()
			l.report(msg)
		case <-l.tickc:
			l.tick()
		case rc := <-readc:
			l.tick()
			l.readOf(cur, rc)
		}
		return
	}
	l.cases[caseRead].Chan = reflect.Value{}
	if readc != nil {
		l.cases[caseRead].Chan = reflect.ValueOf(readc)
	}
	chosen, v, ok := reflect.Select(l.cases)
	l.tick()
	switch {
	case chosen == caseInc:
		l.report(v.Interface())
	case chosen == caseTick:
	case chosen == caseRead:
		l.readOf(cur, v.Interface().(readChunk))
	default:
		in := l.inputs[chosen-caseInput]
		in.ended = in.take(l.client, v, ok)
		l.drain()
	}
}

// readOf takes RC, what the reader of link CUR read, unless the tick before it
// hung CUR up.
func (l *loop) readOf(cur *linkState, rc readChunk) {
	if l.cur == cur {
		l.read(rc)
	}
}

// tick hands the x2cli library the time.
func (l *loop) tick() {
	l.cli.Tick(uint64(time.Now().UnixNano()))
	l.drain()
}

// report takes what a goroutine of a dial or a writer told the loop, MSG.
func (l *loop) report(msg any) {
	switch m := msg.(type) {
	case dialDone:
		l.dialed(m)
	case wrote:
		if m.ls != l.cur {
			return
		}
		m.ls.out = nil
		m.ls.free = m.buf[:0]
		if m.err != nil {
			l.lost(m.err)
		}
	}
}

// read takes RC, what the current link's reader read: a run of frames, which
// the loop hands the x2cli library one at a time (takeFrames), or the end of
// the link.  A link that ended under the loop is lost.  A bad frame is the
// x2cli library's to judge, and it hangs the link up.
func (l *loop) read(rc readChunk) {
	switch {
	case rc.bad:
		// the loop lets go of the link first, so the framing error is the
		// failure that Disconnected carries, and the x2cli library's hangup
		// finds no link left
		l.hangup()
		l.lastErr = rc.err
		l.cli.BadFrame()
		l.drain()
	case rc.err != nil:
		l.lost(rc.err)
	default:
		l.rest = rc.buf
		l.restBuf = rc.buf
		l.takeFrames()
	}
}

// takeFrames hands the x2cli library each frame left of the current link's
// last read, one at a time, and delivers each frame's events before the next
// frame.  It stops when the app holds the gateway's input, when the link goes,
// which takes the frames left with it (hangup), and when the client ends; the
// frames left wait for the next step.
func (l *loop) takeFrames() {
	cur := l.cur
	for len(l.rest) > 0 && !l.paused && !l.ended {
		n := frameLength(l.rest)
		frame := l.rest[:n]
		l.rest = l.rest[n:]
		l.cli.Frame(frame)
		l.drain()
	}
	if l.ended {
		l.rest = nil
	}
	if len(l.rest) == 0 && l.restBuf != nil && cur != nil && l.cur == cur {
		select {
		case cur.spare <- l.restBuf:
		default:
		}
		l.restBuf = nil
	}
}

// drain takes the outputs of the x2cli library and acts on each in order: a
// frame for the gateway goes to the send buffer, an order dials or hangs up,
// and an event joins the events for the handler, with what the loop knows of
// the transport at that point (eventOf).  Then it calls the handler with the
// oldest event, takes the outputs the handler's requests made, and goes on
// until no event is left.
func (l *loop) drain() {
	for {
		for _, o := range l.cli.Take() {
			switch o.Kind {
			case x2cli.OutSend:
				if l.cur != nil {
					l.cur.wbuf = append(l.cur.wbuf, o.Frame...)
				}
			case x2cli.OutDial:
				l.startDial()
			case x2cli.OutHangup:
				l.hangup()
			case x2cli.OutEvent:
				l.evq = append(l.evq, l.eventOf(o.Event))
			}
		}
		if len(l.evq) == 0 {
			return
		}
		e := l.evq[0]
		l.evq[0] = nil
		l.evq = l.evq[1:]
		if end, ok := e.(Ended); ok {
			l.ended = true
			l.reason = end.Reason.Value
		}
		l.h(l.client, e)
	}
}

// flush hands the send buffer of the current link to its writer, when the
// writer holds no buffer.  While the writer writes, frames gather in the send
// buffer, so a steady producer is written in few large writes.
func (l *loop) flush() {
	ls := l.cur
	if ls == nil || ls.out != nil || len(ls.wbuf) == 0 {
		return
	}
	ls.out = ls.wbuf
	ls.wbuf = ls.free
	ls.free = nil
	ls.wc <- ls.out
}

// startDial carries out the x2cli library's order to dial: a goroutine dials
// the gateway after the one dialed last, as the x2cli library counts its
// rotation, and tells the loop how it went.  The x2cli library keeps the
// backoff between dials, so the dial goes at once.
func (l *loop) startDial() {
	gw := l.gwNext % l.ngw
	l.gwNext++
	ctx, stop := context.WithCancel(context.Background())
	l.dialGen++
	gen := l.dialGen
	l.dialing = true
	l.dialStop = stop
	l.dialAddr = ""
	if gw < len(l.gws) {
		l.dialAddr = l.gws[gw]
	}
	addr := l.dialAddr
	l.wg.Add(1)
	go func() {
		defer l.wg.Done()
		lk, err := l.dial(ctx, gw)
		select {
		case l.inc <- dialDone{gen: gen, addr: addr, l: lk, err: err}:
		case <-l.quit:
			if lk != nil {
				lk.shutdown()
				lk.abandon()
			}
		}
	}()
}

// dropLateDial gives back the link of every dial that answered after the loop
// ended.  Call it once the transport's goroutines have returned, so l.inc holds
// all it will ever hold.
//
// Say the app leaves while a dial is under way.  The loop ends and closes
// l.quit, and the dial then answers.  Its goroutine chooses between l.quit and
// l.inc, and l.inc has room, so either may take the answer.  An answer put on
// l.inc reaches no loop.  A ring pair it carries stays mapped and keeps the
// writer lock, and the next client on the same rings fails its dial with EAGAIN.
// So the answers left on l.inc are given back here.
func (l *loop) dropLateDial() {
	for {
		select {
		case msg := <-l.inc:
			if d, ok := msg.(dialDone); ok && d.l != nil {
				d.l.shutdown()
				d.l.abandon()
			}
		default:
			return
		}
	}
}

// dialed takes the answer D of a dial.  A dial the x2cli library hung up
// meanwhile is thrown away.  A link that is up becomes the current one, with
// its reader and its writer, and the x2cli library hears that the dial came
// up; a failed dial it hears as failed.
func (l *loop) dialed(d dialDone) {
	if d.gen != l.dialGen || !l.dialing {
		if d.l != nil {
			d.l.shutdown()
			d.l.abandon()
		}
		return
	}
	l.dialing = false
	l.dialStop()
	if d.err != nil {
		l.lastAddr, l.lastErr, l.lastDial = d.addr, d.err, true
		l.cli.Dialed(false)
		l.drain()
		return
	}
	ls := &linkState{
		addr:  d.addr,
		l:     d.l,
		readc: make(chan readChunk, 2),
		spare: make(chan []byte, 4),
		wc:    make(chan []byte, 1),
		stop:  make(chan struct{}),
	}
	ls.users.Store(3)
	l.cur = ls
	l.wg.Add(2)
	go func() {
		defer l.wg.Done()
		readLoop(ls)
	}()
	go func() {
		defer l.wg.Done()
		writeLoop(ls, l.inc, l.quit)
	}()
	l.cli.Dialed(true)
	l.drain()
}

// hangup carries out the x2cli library's order to hang up: the current link
// goes, with the frames not yet written, or the dial out is abandoned, which
// then failed for its deadline.  Either is the transport's last failure.
func (l *loop) hangup() {
	if l.cur != nil {
		ls := l.cur
		l.cur = nil
		// the frames left of its last read go with it
		l.rest = nil
		l.restBuf = nil
		close(ls.stop)
		close(ls.wc)
		ls.l.shutdown()
		ls.release()
		l.lastAddr, l.lastErr, l.lastDial = ls.addr, nil, false
	} else if l.dialing {
		l.dialing = false
		l.dialStop()
		l.dialGen++
		l.lastAddr, l.lastErr, l.lastDial = l.dialAddr, errDialTimeout, true
	}
}

// lost takes the end of the current link, which failed with ERR: the link goes,
// and the x2cli library hears that the connection was lost.
func (l *loop) lost(err error) {
	if l.cur == nil {
		return
	}
	l.hangup()
	l.lastErr = err
	l.cli.Lost()
	l.drain()
}

// dialShm opens the ring pair SPEC names, the link of a native-api userproc.
func dialShm(spec lib_ams.ProcSpec) (link, error) {
	pair, err := lib_ams.OpenShmPair(spec)
	if err != nil {
		return nil, err
	}
	return &shmLink{pair: pair}, nil
}

// RequestId returns the request id of the app's value VALUE, under the
// client's proc id.  The app picks the value of each open, fetch and publish
// with an ack, and of each request it formats into a Send, and keeps the
// values of the opens and fetches it holds distinct.  A value is below 2^40,
// since the x2cli library's own ids start there.
func (c *Client) RequestId(value uint64) x2gen.RequestId {
	return x2gen.RequestId{ProcId: c.l.procId, Value: value}
}

// Open opens every stream NAME selects, in MODE (x2gen.Openmode_read, _lane,
// _append or _held) under the append replica tag REPLICA, 0 taking 'A', under
// the request id ID.  Each stream answers with Opened, which carries its
// stream id and its eof, and OpenEnd ends the open.  The client opens each
// stream again after a lost connection, and Opened comes again, so the app
// opens each stream once and not on every AuthOk.
func (c *Client) Open(id x2gen.RequestId, mode, replica uint8, name string) *Refusal {
	return c.l.cli.Open(id, mode, replica, name)
}

// CloseOpen ends the open ID.  A stream that only this open held is closed,
// and the app hears Closed.
func (c *Client) CloseOpen(id x2gen.RequestId) *Refusal {
	return c.l.cli.CloseOpen(id)
}

// Fetch reads the positions [BEG, END) of SID, a stream, partition or lane id
// that an Opened gave, under the request id ID, with the acklevel and
// hdronly of FLAGS; an END of Tail reads the live tail.  Each record arrives
// as Records, which EachMessage walks, and FetchEnd ends the fetch.
// The client carries the fetch across a lost connection, from where it got to.
func (c *Client) Fetch(id x2gen.RequestId, sid x2gen.StreamId, beg, end uint64, flags x2gen.FetchFlags) *Refusal {
	return c.l.cli.Fetch(id, sid, beg, end, flags)
}

// FetchAbort ends the fetch ID, with TEXT as the reason the gateway echoes, and
// FetchEnd follows.  An id that names no fetch goes to the gateway as it
// is, which ends a watch or a subscription the app sent with Send.
func (c *Client) FetchAbort(id x2gen.RequestId, text string) *Refusal {
	return c.l.cli.FetchAbort(id, []byte(text))
}

// Publish publishes RECORDS on writer SID, each one whole amc frame such as
// RawRecord makes, record i at seqno SEQ+i.  The producer numbers its records,
// and after a lost connection it publishes again from the eof of the next
// Opened.  The gateway refuses a record out of sequence with Rejected.  A
// refusal with x2gen.Refusal_why_no_room names the first record that did not go
// out, and PubRoom says when to publish again from there.
func (c *Client) Publish(sid x2gen.StreamId, seq uint64, records ...[]byte) *Refusal {
	return c.l.cli.Publish(sid, seq, c.l.joined(records))
}

// Queued returns the bytes the client holds for the gateway and has not
// written to the connection yet.  The loop holds the app's inputs while the
// connection holds more than 4 MB unwritten, and a producer that publishes
// many records in one input bounds what it adds with this.
func (c *Client) Queued() int {
	ret := c.l.cli.Pending()
	if c.l.cur != nil {
		ret += c.l.cur.unsent()
	}
	return ret
}

// PublishAck publishes RECORDS on writer SID with an ack, under the request id
// ID: the gateway numbers them, and answers with Acked, which carries the
// positions they took, or Rejected.  A lost connection drops the answer.
func (c *Client) PublishAck(id x2gen.RequestId, sid x2gen.StreamId, records ...[]byte) *Refusal {
	return c.l.cli.PublishAck(id, sid, c.l.joined(records))
}

// joined returns RECORDS back to back, as the x2cli library takes the records
// of a publish.  One record is passed through as it is, and several are copied
// into the loop's join buffer, which the next publish reuses.
func (l *loop) joined(records [][]byte) []byte {
	if len(records) == 1 {
		return records[0]
	}
	l.join = l.join[:0]
	for _, r := range records {
		l.join = append(l.join, r...)
	}
	return l.join
}

// Sync asks where writer SID's stream ends once every record sent before is
// sequenced.  One SyncEnd ends it, across a lost connection too.
func (c *Client) Sync(sid x2gen.StreamId) *Refusal {
	return c.l.cli.Sync(sid)
}

// CloseStream closes stream SID.  Closed answers once the stream's earlier
// records are sequenced.
func (c *Client) CloseStream(sid x2gen.StreamId) *Refusal {
	return c.l.cli.CloseStream(sid)
}

// Send sends the x2 message FRAME as it is: a query, a command, a watch, the
// watch rate, in-order delivery.  The answers come back as GwMsg and
// GwError.  The app states what belongs to the session again on every
// AuthOk.
func (c *Client) Send(frame []byte) *Refusal {
	return c.l.cli.Send(frame)
}

// AppmsgRegister registers TEXT, the canonical text of an openacr layout of one
// of the app's messages, which must already be on /sys/schema.  It returns at
// once, and Appmsg comes when the layout gets its cluster type number or a
// refusal.  From then on the client sends each message of the layout with the
// cluster's number, and hands the app each record with the app's own.  A
// publish of such a message is refused why 9 (x2gen.Refusal_why_unsettled)
// until the layout has its number.
func (c *Client) AppmsgRegister(text []byte) *Refusal {
	return c.l.cli.AppmsgRegister(text)
}

// AppmsgClusterType returns the cluster's type number of the outermost app
// message in MSG: its own type when that is a number of the cluster's range,
// the number the cluster gave it when the app registered its layout, or 0 when
// it is neither.
func (c *Client) AppmsgClusterType(msg []byte) uint32 {
	return c.l.cli.AppmsgClusterType(msg)
}

// MetricDef defines the metric NAME, <client>.<name>, of TYPE (an x2gen.MetricType_
// constant) in UNIT (x2gen.Unit_), which the app publishes through its session at the
// gateway, and returns it; a name defined already returns its metric.  The gateway
// keeps it as client.<principal>.<client>.<name>, and the client restates the table on
// every login.  LABEL is the label tuple, empty to keep the metric off /metrics.  A
// refusal comes back as GwError under the metric's RequestId (MetricIdQ) and ends
// nothing.
func (c *Client) MetricDef(name string, typ, unit uint8, label string) *Metric {
	return c.l.cli.MetricDef(name, typ, unit, label)
}

// MetricSet sets M to VALUE, counting one update, when it differs from M's value.
// Values set before the loop next writes go out once.
func (c *Client) MetricSet(m *Metric, value uint64) {
	c.l.cli.MetricSet(m, value)
}

// MetricSetN sets M to VALUE with N updates in all.
func (c *Client) MetricSetN(m *Metric, value, n uint64) {
	c.l.cli.MetricSetN(m, value, n)
}

// MetricUndef retires M.
func (c *Client) MetricUndef(m *Metric) {
	c.l.cli.MetricUndef(m)
}

// MetricSettleAsk asks to hear that the gateway handled every metric message sent so
// far, refusals included; MetricSettled turns true once it did.  A process that ends
// after its last metric waits for it.
func (c *Client) MetricSettleAsk() {
	c.l.cli.MetricSettleAsk()
}

// MetricSettled says whether the settle the app asked for is done.
func (c *Client) MetricSettled() bool {
	return c.l.cli.MetricSettled()
}

// MetricIdQ says whether ID is the request id of a metric definition, live or retired.
func MetricIdQ(id x2gen.RequestId) bool {
	return x2cli.MetricIdQ(id)
}

// ReadPause holds the gateway's input while PAUSED, and releases it after: the
// loop stops reading the connection, and the x2cli library stops counting
// silence.
func (c *Client) ReadPause(paused bool) *Refusal {
	r := c.l.cli.ReadPause(paused)
	if r == nil {
		c.l.paused = paused
	}
	return r
}

// Leave ends the client: the connection is hung up, with the frames not yet
// written, and Disconnected, when a connection was up, and Ended
// follow.  Run then returns nil.
func (c *Client) Leave() *Refusal {
	return c.l.cli.Leave()
}

// Fail ends the run with ERR: the client leaves, as Leave does, and Run returns
// ERR.  The first error wins, and a nil ERR leaves as Leave does.
func (c *Client) Fail(err error) {
	if c.l.failErr == nil {
		c.l.failErr = err
	}
	c.l.cli.Leave()
}
