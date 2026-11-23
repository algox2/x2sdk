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
// Source: go/x2/loop_test.go
//

// The loop against the gateway in memory: the order of events and inputs,
// the x2cli library's refusals, and the dials.

package x2

import (
	"context"
	"errors"
	"fmt"
	"io"
	"net"
	"strings"
	"sync"
	"testing"
	"time"

	x2gen "algox2/go/gen/x2"
	"algox2/go/internal/fakegw"
	"algox2/go/x2/x2cli"
)

func TestMain(m *testing.M) {
	// every x2cli library of these tests checks that its tidy and its settle
	// skipped no stream that was due one
	x2cli.Check = true
	m.Run()
}

// waitFor waits up to 5s for COND, and fails the test with WHAT when it does
// not come.
func waitFor(t *testing.T, what string, cond func() bool) {
	t.Helper()
	for deadline := time.Now().Add(5 * time.Second); !cond(); time.Sleep(time.Millisecond) {
		if time.Now().After(deadline) {
			t.Fatalf("no %s", what)
		}
	}
}

// ended returns the error Run sent on DONE, and fails the test when Run has
// not returned within 10s.
func ended(t *testing.T, done <-chan error) error {
	t.Helper()
	select {
	case err := <-done:
		return err
	case <-time.After(10 * time.Second):
		t.Fatal("the run did not end")
	}
	return nil
}

// producer is an app that writes one stream: every value it takes is the
// record r<value>, kept in its source by seqno, and it publishes each at the
// stream's next seqno.  It keeps the next seqno in a plain field, which each
// Opened sets to the eof the open answered; it then publishes again from
// there, so a record a lost connection took goes again.  Once its input ends
// and every record went out, it syncs, and it leaves once a sync answers that
// the stream holds them all.  It tells the test on LOST when its connection
// ended.
type producer struct {
	stream   string
	asked    bool
	sid      x2gen.StreamId
	opened   bool
	source   []string
	next     uint64
	done     bool
	syncing  bool
	rejected int
	lost     chan struct{}
}

// event takes each event of the client.
func (p *producer) event(c *Client, ev Event) {
	switch e := ev.(type) {
	case AuthOk:
		if !p.asked {
			p.asked = true
			c.Open(c.RequestId(1), x2gen.Openmode_lane, 'A', p.stream)
		}
	case Opened:
		p.opened = true
		p.sid = e.StreamId
		p.next = e.Eof
		p.publish(c)
	case Disconnected:
		p.lost <- struct{}{}
	case SyncEnd:
		p.syncing = false
		if e.Why == x2gen.UASyncEndMsg_why_answered && e.Eof == uint64(len(p.source)) {
			c.Leave()
		} else {
			p.publish(c)
		}
	case Rejected:
		p.rejected++
	}
}

// take takes the value V of the input: the record r<V> goes out.
func (p *producer) take(c *Client, v int) {
	p.source = append(p.source, fmt.Sprintf("r%d", v))
	p.publish(c)
}

// end takes the end of the input.
func (p *producer) end(c *Client) {
	p.done = true
	p.publish(c)
}

// publish publishes every record of the source from the next seqno on, until
// the x2cli library refuses one, and syncs once the input ended and every
// record went out.
func (p *producer) publish(c *Client) {
	for p.opened && p.next < uint64(len(p.source)) {
		if c.Publish(p.sid, p.next, RawRecord([]byte(p.source[p.next]))) != nil {
			return
		}
		p.next++
	}
	if p.opened && p.done && !p.syncing && p.next == uint64(len(p.source)) {
		p.syncing = c.Sync(p.sid) == nil
	}
}

// Publish records from another goroutine across three lost connections, with
// records arriving while the client reopens the stream and right after, and
// check that each record after a reopen goes at the reopen's eof, so the
// gateway drops no record as a resend and the stream holds every record once,
// in order:
// 1. Run a producer whose records come from a Chan input that the test feeds.
// 2. Three times: feed ten records, wait until the gateway holds every record
// fed, cut the connection, wait until the client heard of the loss, and feed
// a thousand records at once, which the client takes while it dials, logs in
// and reopens the stream, and after.
// 3. End the input, and check that the run ended on its own, with no record
// rejected, after four dials.
// 4. Check that the gateway dropped no Seqmsg as a resend, and that the stream
// holds every record fed, in order.
//
// At each cut the producer's next seqno is the eof the reopen answers.  A
// producer that published a record at that eof before it heard of the reopen
// would move its next seqno back to the eof when it did, and publish its next
// record there again, which the gateway drops as a resend.  The loop delivers
// the reopen's Opened before it takes the next value, so that cannot
// happen.
func TestPublishAfterReopenTakesItsEof(t *testing.T) {
	gw := fakegw.New(t)
	p := &producer{stream: "/public/p", lost: make(chan struct{}, 8)}
	vals := make(chan int, 4096)
	done := make(chan error, 1)
	go func() {
		done <- Run(Options{Dialer: gw.Dialer, ConnMaxRetry: 5}, p.event, Chan(vals, p.take, p.end))
	}()
	n := 0
	feed := func(k int) {
		for i := 0; i < k; i++ {
			vals <- n
			n++
		}
	}
	for round := 0; round < 3; round++ {
		feed(10)
		waitFor(t, "records landed", func() bool { return len(gw.Records(p.stream)) == n })
		gw.Cut()
		<-p.lost
		feed(1000)
	}
	close(vals)
	if err := ended(t, done); err != nil {
		t.Fatalf("the run failed: %v", err)
	}
	if p.rejected != 0 {
		t.Errorf("the gateway rejected %d records", p.rejected)
	}
	if got := gw.Resent(); got != 0 {
		t.Errorf("the gateway dropped %d records as resends", got)
	}
	var want []string
	for i := 0; i < n; i++ {
		want = append(want, fmt.Sprintf("r%d", i))
	}
	if got := gw.Records(p.stream); strings.Join(got, " ") != strings.Join(want, " ") {
		t.Errorf("the stream holds %d records, want %d in order", len(got), n)
	}
	if gw.Ndial != 4 {
		t.Errorf("the client dialed %d times, want 4", gw.Ndial)
	}
}

// harness runs the loop against a gateway in memory, and lets a test make
// requests on the loop's goroutine and read the events.  An event's byte
// slices are not valid past the handler, so a test reads its other fields.
type harness struct {
	t      *testing.T
	gw     *fakegw.Gw
	evc    chan any
	reqc   chan func(c *Client)
	done   chan error
	onEnd  func(c *Client) // runs in the handler of Ended
	refuse *Refusal        // what the request onEnd made returned
}

// start runs the loop of OPTS against GW, and returns the harness.
func start(t *testing.T, gw *fakegw.Gw, opts Options) *harness {
	t.Helper()
	h := &harness{t: t, gw: gw, evc: make(chan any, 4096), reqc: make(chan func(c *Client)), done: make(chan error, 1)}
	opts.Dialer = gw.Dialer
	go func() {
		h.done <- Run(opts, func(c *Client, ev Event) {
			if _, ok := ev.(Ended); ok && h.onEnd != nil {
				h.onEnd(c)
			}
			h.evc <- ev
		}, Chan(h.reqc, func(c *Client, f func(c *Client)) { f(c) }, nil))
	}()
	return h
}

// do runs F on the loop's goroutine, and returns once it ran.
func (h *harness) do(f func(c *Client)) {
	ran := make(chan struct{})
	h.reqc <- func(c *Client) {
		f(c)
		close(ran)
	}
	<-ran
}

// refusal makes the request F returns the refusal of on the loop's goroutine,
// and returns that refusal.
func (h *harness) refusal(f func(c *Client) *Refusal) *Refusal {
	var r *Refusal
	h.do(func(c *Client) { r = f(c) })
	return r
}

// next returns the next event of type T that PRED takes, skipping the others,
// and fails the test when none comes within 5s.
func next[T any](h *harness, pred func(T) bool) T {
	h.t.Helper()
	timer := time.NewTimer(5 * time.Second)
	defer timer.Stop()
	for {
		select {
		case ev := <-h.evc:
			if e, ok := ev.(T); ok && (pred == nil || pred(e)) {
				return e
			}
		case <-timer.C:
			var zero T
			h.t.Fatalf("no %T came", zero)
		}
	}
}

// open opens NAME in MODE under the id of VALUE, and returns the stream's id and
// its eof once the open ended.
func (h *harness) open(value uint64, mode uint8, name string) (x2gen.StreamId, uint64) {
	h.t.Helper()
	var id x2gen.RequestId
	h.do(func(c *Client) {
		id = c.RequestId(value)
		if r := c.Open(id, mode, 'A', name); r != nil {
			h.t.Errorf("open %s refused: %v", name, r)
		}
	})
	o := next(h, func(e Opened) bool { return e.RequestId == id })
	next(h, func(e OpenEnd) bool { return e.RequestId == id })
	return o.StreamId, o.Eof
}

// why returns the reason of refusal R, or 0 when the request was taken.
func why(r *Refusal) uint8 {
	if r == nil {
		return 0
	}
	return r.Why
}

// Make each request the x2cli library refuses, and check that the call
// returns the refusal at once, with its reason, and that nothing of the
// request went out:
// 1. Publish and sync a stream no open answered, and check unknown.
// 2. Open under an id of proc 0, and check reserved; open twice under one id,
// and check in use.
// 3. Open a stream for reading, and check that a publish and a sync of it are
// read only.
// 4. Open a stream in lane mode at eof 2.  Publish at 3, and check past next,
// naming seqno 3.  Publish a payload that is not whole frames, and check
// unknown.  Sync twice, and check that the second is in use.
// 5. Fetch the lane stream under the open's id, and check in use; fetch it
// twice, and check that the second fetch of the stream is in use.
// 6. Send a sync frame, which the x2cli library sends itself, and check
// reserved; send bytes that are no frame, and check unknown.
// 7. Close the lane stream, and check that a publish of it and a second close
// are refused, not open and in use.
// 8. Leave, and check that a request in the handler of Ended is refused
// not running.
// 9. Check that the gateway saw one Seqmsg, the record published at eof 2
// ahead of the closes.
func TestRefusals(t *testing.T) {
	gw := fakegw.New(t)
	gw.Put("/public/w", "a", "b")
	h := start(t, gw, Options{ConnMaxRetry: 5})
	next[AuthOk](h, nil)
	var bogus x2gen.StreamId
	bogus.Init()
	bogus.SetPart(9)
	if w := why(h.refusal(func(c *Client) *Refusal { return c.Publish(bogus, 0, RawRecord([]byte("x"))) })); w != x2gen.Refusal_why_unknown {
		t.Errorf("publish of an unknown stream: why %d", w)
	}
	if w := why(h.refusal(func(c *Client) *Refusal { return c.Sync(bogus) })); w != x2gen.Refusal_why_unknown {
		t.Errorf("sync of an unknown stream: why %d", w)
	}
	if w := why(h.refusal(func(c *Client) *Refusal {
		return c.Open(x2gen.RequestId{Value: 5}, x2gen.Openmode_read, 'A', "/public/r")
	})); w != x2gen.Refusal_why_reserved {
		t.Errorf("open under proc 0: why %d", w)
	}
	rsid, _ := h.open(1, x2gen.Openmode_read, "/public/r")
	if w := why(h.refusal(func(c *Client) *Refusal { return c.Open(c.RequestId(1), x2gen.Openmode_read, 'A', "/public/r2") })); w != x2gen.Refusal_why_in_use {
		t.Errorf("second open under one id: why %d", w)
	}
	if w := why(h.refusal(func(c *Client) *Refusal { return c.Publish(rsid, 0, RawRecord([]byte("x"))) })); w != x2gen.Refusal_why_read_only {
		t.Errorf("publish of a read stream: why %d", w)
	}
	if w := why(h.refusal(func(c *Client) *Refusal { return c.Sync(rsid) })); w != x2gen.Refusal_why_read_only {
		t.Errorf("sync of a read stream: why %d", w)
	}
	wsid, eof := h.open(2, x2gen.Openmode_lane, "/public/w")
	if eof != 2 {
		t.Fatalf("the lane open answered eof %d", eof)
	}
	r := h.refusal(func(c *Client) *Refusal { return c.Publish(wsid, 3, RawRecord([]byte("x"))) })
	if why(r) != x2gen.Refusal_why_past_next || r.Seq != 3 {
		t.Errorf("publish past next: %v", r)
	}
	if w := why(h.refusal(func(c *Client) *Refusal { return c.Publish(wsid, 2, []byte("not a frame")) })); w != x2gen.Refusal_why_unknown {
		t.Errorf("publish of a payload that is not whole frames: why %d", w)
	}
	if w := why(h.refusal(func(c *Client) *Refusal { return c.Publish(wsid, 2, RawRecord([]byte("c"))) })); w != 0 {
		t.Errorf("publish at the eof: why %d", w)
	}
	// both syncs go in one input, so the gateway's answer comes after them
	var sync1, sync2 *Refusal
	h.do(func(c *Client) {
		sync1 = c.Sync(wsid)
		sync2 = c.Sync(wsid)
	})
	if why(sync1) != 0 || why(sync2) != x2gen.Refusal_why_in_use {
		t.Errorf("sync, second sync: why %d %d", why(sync1), why(sync2))
	}
	var flags x2gen.FetchFlags
	if w := why(h.refusal(func(c *Client) *Refusal { return c.Fetch(c.RequestId(2), wsid, 0, Tail, flags) })); w != x2gen.Refusal_why_in_use {
		t.Errorf("fetch under the open's id: why %d", w)
	}
	if w := why(h.refusal(func(c *Client) *Refusal { return c.Fetch(c.RequestId(3), wsid, 0, Tail, flags) })); w != 0 {
		t.Errorf("fetch: why %d", w)
	}
	if w := why(h.refusal(func(c *Client) *Refusal { return c.Fetch(c.RequestId(4), wsid, 0, Tail, flags) })); w != x2gen.Refusal_why_in_use {
		t.Errorf("second fetch of a stream: why %d", w)
	}
	syncMsg := x2gen.UGSyncMsg{StreamId: wsid}
	frame := make([]byte, syncMsg.Size())
	syncMsg.Encode(frame)
	if w := why(h.refusal(func(c *Client) *Refusal { return c.Send(frame) })); w != x2gen.Refusal_why_reserved {
		t.Errorf("send of a sync: why %d", w)
	}
	if w := why(h.refusal(func(c *Client) *Refusal { return c.Send([]byte("no frame")) })); w != x2gen.Refusal_why_unknown {
		t.Errorf("send of no frame: why %d", w)
	}
	// the three requests go in one input, so the gateway's answer to the close
	// comes after them
	var closed, pub, again *Refusal
	h.do(func(c *Client) {
		closed = c.CloseStream(wsid)
		pub = c.Publish(wsid, 3, RawRecord([]byte("d")))
		again = c.CloseStream(wsid)
	})
	if why(closed) != 0 || why(pub) != x2gen.Refusal_why_not_open || why(again) != x2gen.Refusal_why_in_use {
		t.Errorf("close, publish while the close is owed, second close: why %d %d %d", why(closed), why(pub), why(again))
	}
	next(h, func(e Closed) bool { return e.StreamId == wsid })
	h.onEnd = func(c *Client) {
		h.refuse = c.Open(c.RequestId(9), x2gen.Openmode_read, 'A', "/public/r")
	}
	h.do(func(c *Client) { c.Leave() })
	if err := ended(t, h.done); err != nil {
		t.Fatalf("the run ended with %v", err)
	}
	if why(h.refuse) != x2gen.Refusal_why_not_running {
		t.Errorf("open after the end: %v", h.refuse)
	}
	if got := gw.Count(x2gen.Seqmsg_Type); got != 1 {
		t.Errorf("the gateway saw %d Seqmsgs, want 1", got)
	}
	if got := strings.Join(gw.Records("/public/w"), " "); got != "a b c" {
		t.Errorf("the stream holds %s", got)
	}
}

// dialLog is a dialer that fails every dial, and logs the gateway of each and
// when it came.
type dialLog struct {
	mu    sync.Mutex
	gw    []int
	at    []time.Time
	block bool // a dial waits until the loop gives up on it
}

func (d *dialLog) dial(ctx context.Context, gw int) (net.Conn, error) {
	d.mu.Lock()
	d.gw = append(d.gw, gw)
	d.at = append(d.at, time.Now())
	d.mu.Unlock()
	if d.block {
		<-ctx.Done()
		return nil, ctx.Err()
	}
	return nil, errors.New("connection refused")
}

// Dial two gateways that refuse every dial, with two retries and a backoff,
// and check that the client spends its budget as lib_x2cli does and ends:
// 1. Run with ConnMaxRetry 2 and ConnBackoff 30ms over two gateways.
// 2. Check that it dialed six times, the two gateways in turn.
// 3. Check that no gateway was dialed twice within the backoff.
// 4. Check that Unreachable came once, naming a failed dial and its error,
// ahead of Ended, and that Run ended with the reason Gateway_unreachable and
// the error of the last dial, a dial of gateway b.
func TestDialBudgetAndBackoff(t *testing.T) {
	d := &dialLog{}
	var events []string
	err := Run(Options{Gw: []string{"a", "b"}, Dialer: d.dial, ConnMaxRetry: 2, ConnBackoff: 30 * time.Millisecond}, func(c *Client, ev Event) {
		switch e := ev.(type) {
		case Unreachable:
			events = append(events, fmt.Sprintf("unreachable %d %v", e.Why, e.Err))
		case Ended:
			events = append(events, fmt.Sprintf("ended %d", e.Reason.Value))
		}
	})
	var end *EndError
	if !errors.As(err, &end) || end.Reason != x2gen.Reason_Gateway_unreachable || end.Last == nil || !strings.Contains(err.Error(), "connection refused") {
		t.Fatalf("Run ended with %v", err)
	}
	if end.Addr != "b" || !end.Dial {
		t.Errorf("the last failure was on %q, as a dial %v", end.Addr, end.Dial)
	}
	if got := fmt.Sprint(d.gw); got != "[0 1 0 1 0 1]" {
		t.Errorf("dialed the gateways %s", got)
	}
	for i := 2; i < len(d.at); i++ {
		if gap := d.at[i].Sub(d.at[i-2]); gap < 30*time.Millisecond {
			t.Errorf("dial %d came %v after the last dial of its gateway", i, gap)
		}
	}
	if got := strings.Join(events, ", "); got != "unreachable 0 connection refused, ended 24" {
		t.Errorf("the events were %s", got)
	}
}

// Listen on [::1] alone, at a port 127.0.0.1 leaves closed, and dial
// localhost at that port with DialGw.  Check that the dial is refused and the
// [::1] socket accepts nothing: a loopback name reaches 127.0.0.1 alone, the
// address the instance judge took for the instance's gateway.
func TestDialLoopbackIPv4(t *testing.T) {
	v6, err := net.Listen("tcp6", "[::1]:0")
	if err != nil {
		t.Skip("no [::1] on this host: ", err)
	}
	defer v6.Close()
	port := v6.Addr().(*net.TCPAddr).Port
	accepted := make(chan struct{}, 1)
	go func() {
		if c, err := v6.Accept(); err == nil {
			c.Close()
			accepted <- struct{}{}
		}
	}()
	ctx, cancel := context.WithTimeout(context.Background(), 2*time.Second)
	defer cancel()
	c, err := DialGw(ctx, fmt.Sprintf("localhost:%d", port))
	if err == nil {
		c.Close()
		t.Fatalf("DialGw localhost:%d connected; want a refused IPv4 dial", port)
	}
	select {
	case <-accepted:
		t.Fatalf("the [::1] socket accepted a dial of localhost:%d", port)
	case <-time.After(100 * time.Millisecond):
	}
}

// Dial a gateway whose dial never answers, with a deadline, and check that the
// client hangs each dial up at the deadline and counts it as failed:
// 1. Run with ConnTimeout 20ms and ConnMaxRetry 1 over one gateway.
// 2. Check that it dialed twice, that Unreachable named a dial hung up for its
// deadline, and that the deadline is the failure Run ended with.
func TestDialTimeout(t *testing.T) {
	d := &dialLog{block: true}
	why := -1
	var whyErr error
	err := Run(Options{Gw: []string{"a"}, Dialer: d.dial, ConnMaxRetry: 1, ConnTimeout: 20 * time.Millisecond}, func(c *Client, ev Event) {
		if e, ok := ev.(Unreachable); ok {
			why, whyErr = int(e.Why), e.Err
		}
	})
	var end *EndError
	if !errors.As(err, &end) || end.Reason != x2gen.Reason_Gateway_unreachable {
		t.Fatalf("Run ended with %v", err)
	}
	if len(d.gw) != 2 || why != int(x2gen.UAUnreachableMsg_why_timeout) || !errors.Is(whyErr, context.DeadlineExceeded) {
		t.Errorf("dialed %d times, unreachable why %d, %v", len(d.gw), why, whyErr)
	}
	if !errors.Is(end.Last, context.DeadlineExceeded) || end.Addr != "a" || !end.Dial {
		t.Errorf("Run ended with %v on %q, as a dial %v", end.Last, end.Addr, end.Dial)
	}
}

// Log in, lose the connection, log in again and leave, and check what the loop
// tells of the transport on each event:
// 1. Run against gateway address gw-a, and check that AuthOk names it.
// 2. Close the gateway's side, and check that Disconnected names gw-a with the
// end of file; check that the next AuthOk names gw-a again.
// 3. Leave, and check that the Disconnected of the client's own hangup
// carries no error.
func TestTransportFacts(t *testing.T) {
	h := start(t, fakegw.New(t), Options{Gw: []string{"gw-a"}, ConnMaxRetry: 1})
	if a := next[AuthOk](h, nil); a.Addr != "gw-a" {
		t.Errorf("AuthOk names %q", a.Addr)
	}
	h.gw.Cut()
	if d := next[Disconnected](h, nil); d.Addr != "gw-a" || !errors.Is(d.Err, io.EOF) {
		t.Errorf("Disconnected names %q with %v", d.Addr, d.Err)
	}
	if a := next[AuthOk](h, nil); a.Addr != "gw-a" {
		t.Errorf("the second AuthOk names %q", a.Addr)
	}
	h.do(func(c *Client) { c.Leave() })
	if d := next[Disconnected](h, nil); d.Addr != "gw-a" || d.Err != nil {
		t.Errorf("the leave's Disconnected names %q with %v", d.Addr, d.Err)
	}
	if err := ended(t, h.done); err != nil {
		t.Fatal(err)
	}
}

// Feed the loop the lines of a reader, holding the input after the second
// line, and check that each line comes whole and in order, that a held input
// gives nothing, and that its end comes last:
// 1. Run with a Lines input of "a\nb\n\nc", no newline after c.
// 2. Hold the input in the function of line b, and release it from a Chan
// input the test closes once it saw that nothing came meanwhile.
// 3. Check the lines a, b, the empty line and c, then the end with no error.
func TestLinesHold(t *testing.T) {
	gw := fakegw.New(t)
	var got []string
	release := make(chan struct{})
	seen := make(chan struct{}, 1)
	var lines *Input
	lines = Lines(strings.NewReader("a\nb\n\nc"), func(c *Client, line []byte) {
		got = append(got, string(line))
		if string(line) == "b" {
			lines.Hold(true)
			seen <- struct{}{}
		}
	}, func(c *Client, err error) {
		got = append(got, fmt.Sprintf("end %v", err))
		c.Leave()
	})
	unhold := Chan(release, func(*Client, struct{}) {}, func(c *Client) {
		if len(got) != 2 {
			t.Errorf("a held input gave %v", got)
		}
		lines.Hold(false)
	})
	done := make(chan error, 1)
	go func() {
		done <- Run(Options{Dialer: gw.Dialer}, func(*Client, Event) {}, lines, unhold)
	}()
	<-seen
	time.Sleep(20 * time.Millisecond)
	close(release)
	if err := ended(t, done); err != nil {
		t.Fatal(err)
	}
	if got, want := strings.Join(got, "|"), "a|b||c|end <nil>"; got != want {
		t.Errorf("the lines were %q, want %q", got, want)
	}
}

// Frame messages of the x2cli library's range of types as a connection would
// deliver them, and check that the loop refuses each one, since no gateway
// sends one; then frame a gateway heartbeat, and check that it is taken whole.
func TestPeekFrameRefusesX2cliTypes(t *testing.T) {
	for _, msg := range []interface {
		Size() int
		Encode([]byte) int
	}{&x2gen.UAAuthOkMsg{}, &x2gen.UAEndedMsg{}, &x2gen.UAWriteEndMsg{}} {
		frame := make([]byte, msg.Size())
		msg.Encode(frame)
		if _, err := peekFrame(frame); err == nil {
			t.Errorf("peekFrame took %T from the connection", msg)
		}
	}
	hb := make([]byte, (&x2gen.HbMsg{}).Size())
	(&x2gen.HbMsg{}).Encode(hb)
	if n, err := peekFrame(hb); err != nil || n != len(hb) {
		t.Errorf("peekFrame refused a gateway heartbeat: %d %v", n, err)
	}
}

// Hold the gateway's input from the handler of the first record of a fetch,
// and check that no record reaches the handler until the app releases it:
// 1. Put six records on a stream, which the gateway sends two to a frame.
// 2. Open the stream and fetch it, and hold the input in the handler of the
// first record.
// 3. Wait 20ms, and check that the handler saw only the first record's frame.
// 4. Release the input from a Chan input the test closes, and check that the
// rest of the records arrive, each once, and the fetch ends.
func TestReadPauseHoldsRecords(t *testing.T) {
	gw := fakegw.New(t)
	gw.Put("/public/rp", "a", "b", "c", "d", "e", "f")
	release := make(chan struct{})
	paused := make(chan struct{}, 1)
	var mu sync.Mutex
	var got []string
	var sid x2gen.StreamId
	handler := func(c *Client, ev Event) {
		switch e := ev.(type) {
		case AuthOk:
			c.Open(c.RequestId(1), x2gen.Openmode_read, 'A', "/public/rp")
		case Opened:
			sid = e.StreamId
		case OpenEnd:
			c.Fetch(c.RequestId(2), sid, 0, 6, x2gen.FetchFlags{})
		case Records:
			mu.Lock()
			EachMessage(e, sid, func(rec *Rec) bool {
				got = append(got, string(rec.Data))
				return true
			})
			first := len(got) == 2
			mu.Unlock()
			if first {
				c.ReadPause(true)
				paused <- struct{}{}
			}
		case FetchEnd:
			c.Leave()
		}
	}
	unpause := Chan(release, func(*Client, struct{}) {}, func(c *Client) { c.ReadPause(false) })
	done := make(chan error, 1)
	go func() {
		done <- Run(Options{Dialer: gw.Dialer}, handler, unpause)
	}()
	<-paused
	time.Sleep(20 * time.Millisecond)
	mu.Lock()
	held := strings.Join(got, "")
	mu.Unlock()
	if held != "ab" {
		t.Errorf("the handler saw %q while the input was held", held)
	}
	close(release)
	if err := ended(t, done); err != nil {
		t.Fatal(err)
	}
	if got := strings.Join(got, ""); got != "abcdef" {
		t.Errorf("the handler saw %q", got)
	}
}
